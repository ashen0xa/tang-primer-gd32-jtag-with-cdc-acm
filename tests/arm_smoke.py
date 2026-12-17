"""Optional binary smoke test. Requires Unicorn 2 and Arm binutils.

Execute the linked Thumb images, including the real USB FS v1 driver.
The fake peripheral model only implements the events exercised below.
It cannot test physical clocks, pull-ups, electrical timing or interrupt latency.
"""
from collections import defaultdict
from pathlib import Path
from struct import pack, unpack_from
from subprocess import check_output
import os
import unicorn as u
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_LR

USB, PMA, SPI = 0x40005c00, 0x40006000, 0x40013000
RCU, PA, PB = 0x40021000, 0x48000000, 0x48000400
APP, BKP = 0x08002000, 0x40002850


class Probe:
    def __init__(self, directory, legacy):
        binary = (directory / 'primer.bin').read_bytes()
        nm = os.environ.get('PREFIX', 'arm-none-eabi-') + 'nm'
        table = check_output([nm, directory / 'primer.elf'], text=True)
        uptime = next(int(s.split()[0], 16) for s in table.splitlines() if s.endswith(' uptime'))
        self.io = defaultdict(int)
        self.io[PA + 16] = 2
        self.io[BKP + 4] = 0x414e4c47 if legacy else 0
        self.io[RCU] = 0x03070003
        self.io[RCU + 4] = 0x13c40a
        self.bytes = []
        self.check_release = False
        self.invert_dir_once = False
        self.cpu = cpu = u.Uc(u.UC_ARCH_ARM, u.UC_MODE_THUMB | u.UC_MODE_MCLASS)
        cpu.mem_map(0x08000000, 65536)
        cpu.mem_write(APP, binary)
        cpu.mem_map(0x20000000, 8192)
        cpu.mem_map(0x1ffff000, 4096)
        for base, size in [(0x40000000, 0x30000), (PA, 4096), (0xe000e000, 4096)]:
            cpu.mmio_map(base, size, self.read, base, self.write, base)

        def tick(uc, access, addr, size, value, ctx):
            count = int.from_bytes(uc.mem_read(addr, 4), 'little')
            uc.mem_write(addr, pack('<I', count + 1))

        cpu.hook_add(u.UC_HOOK_MEM_READ, tick, begin=uptime, end=uptime + 3)
        sp, pc = unpack_from('<II', binary)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.reg_write(UC_ARM_REG_PC, pc)
        self.run()
        assert self.io[PB+20] & 8, 'D+ pull-up missing'
        assert self.io[RCU+4] & 0xffffff == 0x13c40a, hex(self.io[RCU+4])
        assert self.io[RCU+44] == 1 and self.io[RCU] & (1<<18)
        assert self.io[PA+4] & 0xb0 == (0xa0 if directory.name == 'open-drain' else 0)
        assert self.io[BKP+4] == 0
        self.io[USB+0x44] = 0x400
        self.run()
        assert self.io[USB+0x4c] == 128
        self.out(0, pack('<BBHHH', 0x80, 6, 0x100, 0, 18), setup=True)
        desc = self.receive(0)
        assert desc[8:12] == (b'G\x05\x02\x10' if legacy else b'\x09\x12\xca\xc0')
        self.out(0, b'')
        self.out(0, pack('<BBHHH', 0, 5, 7, 0, 0), setup=True)
        assert self.receive(0) == b'' and self.io[USB+0x4c] == 135
        self.out(0, pack('<BBHHH', 0, 9, 1, 0, 0), setup=True)
        assert self.receive(0) == b''

    def run(self, count=25000):
        pc = self.cpu.reg_read(UC_ARM_REG_PC)
        self.cpu.emu_start(pc | 1, 0, count=count)

    def service_uart(self, status, value=0):
        # Call the linked ISR without the Cortex exception stack protocol.
        self.io[0x4001381c] = status
        self.io[0x40013824] = value
        saved = self.cpu.context_save()
        entry = int.from_bytes(self.cpu.mem_read(APP+43*4, 4), 'little')
        self.cpu.reg_write(UC_ARM_REG_LR, APP-1)
        self.cpu.emu_start(entry, APP-2, count=2000)
        assert self.cpu.reg_read(UC_ARM_REG_PC) == APP-2
        self.cpu.context_restore(saved)
        return self.io[0x40013828]

    def read(self, cpu, offset, size, base):
        a = base + offset
        if a == 0xe000e018:
            self.io[a] = (self.io[a] - 600) % 72000
        if a == SPI+8:
            return 3  # TX empty and a looped-back byte available
        if a == USB+0x44:
            for s in range(8):
                flags = self.io[USB+4*s]
                if flags & 0x8080:
                    direction = 16 if flags & 0x8000 else 0
                    if self.invert_dir_once and s == 1:
                        self.invert_dir_once = False
                        direction ^= 16
                    return 0x8000 | s | direction
        return self.io[a]

    def write(self, cpu, offset, size, v, base):
        a = base + offset
        if a == RCU:
            v = (v & ~0x02020002) | ((v & 0x01010001) << 1)
        if a == RCU+4:
            v = (v & ~12) | ((v & 3) << 2)
        if a in (PA+24, PB+24):
            self.io[a-4] = (self.io[a-4] | (v & 65535)) & ~(v >> 16)
        if USB <= a < USB+32:
            old = self.io[a]
            v = ((old ^ v) & 0x7070) | (old & v & 0x8080) | (v & 0x70f)
            if self.check_release and a == USB+4 and old & 0x8000 and not v & 0x8000:
                assert v & 0x3000 == 0x3000, 'separate clear and rearm on EP1'
                assert (v ^ old) & 0x4000 == 0
            if v & 0x8000:
                v |= old & 0x800
        if a == SPI+12:
            assert self.io[SPI] & 0x3ff == 0x35c, hex(self.io[SPI])  # /16, mode 0
            assert self.io[PA] & 0xff00 == 0xa900
            self.bytes.append(v)
        self.io[a] = v

    def out(self, s, data, setup=False, overlap=False):
        ep = USB + 4*s
        assert setup or self.io[ep] & 0x3000 == 0x3000, (s, hex(self.io[ep]))
        start = PMA + self.io[PMA+16*s+8]*2
        assert PMA+128 <= start <= PMA+1024-128
        for i in range(0, len(data), 2):
            self.io[start+i*2] = int.from_bytes(data[i:i+2], 'little')
        self.io[PMA+16*s+12] = 0x8400 | len(data)
        self.io[ep] = ((self.io[ep] ^ 0x4000) & ~0x3800) | 0xa000 | (0x800 if setup else 0)
        if overlap:
            for _ in range(200):
                if self.io[ep] & 0x3000 == 0x3000:
                    break
                self.run(16)
            else:
                raise AssertionError('OUT not rearmed')
        else:
            self.run()

    def receive(self, s):
        ep = USB + 4*s
        assert self.io[ep] & 0x30 == 0x30, (s, hex(self.io[ep]))
        start = PMA + self.io[PMA+16*s]*2
        n = self.io[PMA+16*s+4]
        data = b''.join(pack('<H', self.io[start+i*2]) for i in range(0,n,2))
        self.io[ep] = (self.io[ep] & ~0x30) | 0xa0
        self.run()
        return data[:n]


def smoke(path):
    p = Probe(path, False)
    p.out(1, b'\x01\x00')
    assert p.receive(2).startswith(b'DJTAG2\n')
    # Fault injection, not an assumption about GD32 silicon. A stale DIR
    # must not make the driver clear the only pending OUT as an unused IN.
    p.invert_dir_once = True
    p.out(1, b'\x01\x00')
    assert p.io[USB+4] & 0xb000 == 0x3000, 'EP1 stranded after DIR mismatch'
    assert p.receive(2).startswith(b'DJTAG2\n')
    p.out(0, pack('<BBHHH', 0xc1, 0x53, 0, 0, 24), setup=True)
    report = unpack_from('<IIIHHH6B', p.receive(0))
    assert report[:3] == (2, 2, 1) and report[3] & 0x3000 == 0x3000, report
    assert report[6:] == (0, 0, 0, 0, 1, 2), report
    p.out(0, b'')
    # Replay the reported alternation. Stop the emulation as soon as
    # the next OUT is armed so the host can fill it during the callback.
    p.check_release = True
    for i in range(128):
        p.out(1, bytes(64 if i % 2 else 4), overlap=True)
    p.run()
    p.check_release = False
    p.out(0, pack('<BBHHH', 0xc1, 0x53, 0, 0, 24), setup=True)
    report = unpack_from('<IIIHHH6B', p.receive(0))
    assert report[:3] == (130, 2, 1) and report[6:] == (0, 0, 0, 0, 0, 64), report
    p.out(0, b'')
    # Backpressure must still NAK once the TX slot and eight replies fill.
    for _ in range(9):
        p.out(1, b'\x01\x00')
    assert p.io[USB+4] & 0xb000 == 0x2000
    for _ in range(9):
        assert p.receive(2).startswith(b'DJTAG2\n')
    assert p.io[USB+4] & 0xb000 == 0x3000
    p.out(0, pack('<BBHHH', 33, 34, 3, 1, 0), setup=True)
    assert p.receive(0) == b''
    assert p.io[0x4001380c] == 625 and p.io[PB] & 0xf000 == 0xa000
    p.out(4, b'UART')
    for byte in b'UART':
        assert p.service_uart(0xa0, byte) == byte
    p.run()
    assert p.receive(4) == b'UART'
    p.out(1, b'\x02\x11\x94\x00')  # 4500 kHz
    p.out(1, b'\x83\x10\x5a\xa5')
    assert p.io[USB+8] & 0x30 == 0x20
    p.out(1, b'\x03\x11\x93\x45\x00')
    assert p.receive(2) == b'\x93\x45\x00'
    assert p.bytes == [0x5a, 0xa5, 0x93, 0x45]
    assert p.io[PA] & 0xff00 == 0x4500 and not p.io[SPI] & 64
    p.out(0, pack('<BBHHH', 0x41, 0x52, 1, 0, 0), setup=True)
    assert p.receive(0) == b''
    assert p.io[BKP+4] == 0x414e4c47 and p.io[0xe000ed0c] == 0x05fa0004
    p = Probe(path, True)
    assert p.io[USB+28] & 15 == 8 and p.io[USB+16] == 0
    p.out(7, b'\x01\xe8')
    p.out(6, b'\x40' * 64)
    assert p.receive(2) == bytes(64) and not p.bytes
    p.out(7, b'\x5a\xa5')
    assert p.io[BKP] == 0x544f4f42 and p.io[0xe000ed0c] == 0x05fa0004
    print(path, 'PASS: boot, clocks, drive type, USB FS slots, UART ISR, SPI, Anlogic and DFU flags')


if __name__ == '__main__':
    for variant in ('open-drain', 'push-pull'):
        smoke(Path('build') / variant)
