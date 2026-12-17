#!/usr/bin/env python3
"""Tang Primer DirtyJTAG v2 USB and TAP diagnostic. Requires PyUSB and libusb.

No arguments only reads USB status. --run takes over the TAP, resets it and
clocks it in reset or idle. Stop other JTAG clients first. No programming
instructions, flash operations, USB resets or automatic retries.
"""
import argparse
import struct
import time


def status(dev):
    for name, request in [('configuration', (0x80, 8, 0, 0, 1)),
                          ('EP01 halt', (0x82, 0, 0, 1, 2)),
                          ('EP82 halt', (0x82, 0, 0, 0x82, 2))]:
        try:
            data = bytes(dev.ctrl_transfer(*request, timeout=500))
            if len(data) != request[-1]:
                raise OSError('short control reply')
            print(f'EP0 {name} = {int.from_bytes(data, "little")}', flush=True)
        except OSError as exc:
            print(f'EP0 {name} failed: {exc}', flush=True)
            return False
    if getattr(dev, 'bcdDevice', 0) == 0x0101:
        try:
            if dev.manufacturer == 'Tang Primer' and dev.product == 'DirtyJTAG + UART':
                stats(dev)
        except (OSError, ValueError) as exc:
            print(f'No firmware snapshot: {exc}', flush=True)
            return False
    return True


def stats(dev):
    data = bytes(dev.ctrl_transfer(0xc1, 0x53, 0, 0, 24, timeout=500))
    if len(data) != 24:
        raise ValueError('short diagnostic report')
    (outs, ins, mismatch, ep1, ep2, istr, queue, busy, paused, forced,
     op, size) = struct.unpack('<IIIHHH6B', data)
    states = ('DISABLED', 'STALL', 'NAK', 'VALID')
    print(f'out={outs} in={ins} dir_mismatch={mismatch} last_op={op:#04x} size={size}')
    print(f'EP1={ep1:#06x} RX={states[(ep1 >> 12) & 3]} pending={ep1 >> 15} '
          f'EP2={ep2:#06x} TX={states[(ep2 >> 4) & 3]} ISTR={istr:#06x}')
    print(f'queued={queue} busy={busy} paused={paused} forced={forced}', flush=True)
    return outs


def tms(bits):
    # SETSIG mask TMS|TDI|TCK, then explicitly return TCK low.
    buf = bytearray()
    for bit in bits:
        v = int(bit) << 4
        buf.extend((4, 22, v, 4, 22, v | 2))
    buf.extend((4, 22, v, 0))
    return bytes(buf)


def usb_only(dev, pattern, count, gap_us):
    # No FREQ, no TAP activity, no reset. Verify the endpoint consumed the
    # stream by following it with one INFO and checking packet counters.
    sizes = {'mixed': (4, 64), 'short': (4,), 'full': (64,)}[pattern]
    before = stats(dev) if dev.bcdDevice == 0x0101 else None
    phase = 'STOP'
    try:
        for i in range(count):
            n = sizes[i % len(sizes)]
            if dev.write(1, bytes(n), timeout=1000) != n:
                raise ValueError('short OUT')
            if gap_us:
                time.sleep(gap_us / 1e6)
        phase = 'INFO OUT'
        if dev.write(1, b'\x01\x00', timeout=1000) != 2:
            raise ValueError('short INFO')
        phase = 'INFO IN'
        if not bytes(dev.read(0x82, 64, timeout=1000)).startswith(b'DJTAG2\n'):
            raise ValueError('unexpected INFO reply')
        if before is not None:
            got = (stats(dev) - before) & 0xffffffff
            if got != count + 1:
                raise ValueError(f'firmware saw {got} OUTs, expected {count+1}')
    except (OSError, ValueError) as exc:
        print(f'FAIL {pattern} {phase} STOP index={i+1} size={n}: {exc}', flush=True)
        status(dev)
        raise SystemExit(1) from exc
    print(f'PASS {pattern} {count} STOP packets and INFO')


def run(dev, khz, gap_us=0):
    phase = 'start'
    index = 0
    last = '-'

    def out(packet):
        nonlocal last
        if dev.write(1, packet, timeout=1000) != len(packet):
            raise ValueError('short OUT')
        last = packet[:6].hex()
        if gap_us:
            time.sleep(gap_us / 1e6)

    def data(packet):
        out(packet)
        return bytes(dev.read(0x82, 64, timeout=1000))

    def fence():
        reply = data(b'\x01\x00')
        if not reply.startswith(b'DJTAG2\n'):
            raise ValueError(f'unexpected INFO reply {reply.hex()}')

    def burst(name, packets):
        nonlocal phase, index
        phase = name
        start = time.monotonic()
        for index, packet in enumerate(packets, 1):
            out(packet)
        phase = name + ' INFO fence'
        fence()
        print(f'{khz} kHz {name}: {index} packets OK in {time.monotonic()-start:.3f}s',
              flush=True)

    def check_id():
        # Test-Logic-Reset -> idle -> Select-DR -> Capture-DR -> Shift-DR
        out(tms('111110100'))
        raw = data(b'\x03\x20' + b'\xff' * 4)
        out(tms('11111'))
        fence()
        if len(raw) != 4:
            raise ValueError(f'bad IDCODE length: {raw.hex()}')
        value = int.from_bytes(raw, 'big')
        code = int(f'{value:032b}'[::-1], 2)
        print(f'{khz} kHz IDCODE {code:08x}', flush=True)
        if code & 0xfffffff != 0x0a014c35:
            raise ValueError('IDCODE mismatch with USB replies intact')

    try:
        phase = 'INFO'
        fence()
        phase = 'FREQ'
        out(struct.pack('>BHB', 2, khz, 0))
        burst('STOP only', (bytes(n) for _ in range(256) for n in (4, 64)))
        phase = 'initial IDCODE'
        check_id()
        burst('SETSIG in reset', [tms('11111')] * 256)
        burst('CLK in reset', [bytes((6, 16, 64, 0))] * 781 + [bytes((6, 16, 16, 0))])
        phase = 'enter idle'
        out(tms('0'))
        burst('CLK in idle', [bytes((6, 0, 64, 0))] * 781 + [bytes((6, 0, 16, 0))])
        # 8 x 496 bits plus 128 bits per 512-byte loader block. TMS stays low.
        full = bytes((0xc3, 240)) + b'\x55\xaa' * 31
        tail = bytes((0x83, 128)) + b'\x55\xaa' * 8
        burst('NO_READ in idle', ([full] * 8 + [tail]) * 64)
        phase = 'final IDCODE'
        check_id()
    except (OSError, ValueError) as exc:
        print(f'FAIL {khz} kHz phase={phase} burst_index={index} '
              f'last_accepted_OUT_prefix={last}: {exc}', flush=True)
        status(dev)
        raise SystemExit(1) from exc


def swd(elf):
    """Generate OpenOCD commands locally, using addresses from this exact build."""
    import subprocess
    import os
    nm = os.environ.get('PREFIX', 'arm-none-eabi-') + 'nm'
    lines = subprocess.check_output([nm, '-S', '--defined-only', elf], text=True)
    symbols = {f[3]: (int(f[0], 16), int(f[1], 16))
               for f in (line.split() for line in lines.splitlines()) if len(f) == 4}
    fields = ('configured', 'uptime', 'divider', 'half_period', 'head', 'tail',
              'jtag_busy', 'jtag_paused', 'st_usbfs_force_nak', 'errors', 'dropped')
    if not all(k in symbols for k in fields):
        raise SystemExit('Missing symbols. Use the exact unstripped primer.elf')
    if 'st_usbfs_dir_mismatches' in symbols:
        fields += ('st_usbfs_dir_mismatches',)
    print('halt')
    for name in ('pc', 'lr', 'xpsr', 'msp'):
        print('reg', name)
    print('mdw 0x40005c00 5')  # EP0..4
    print('mdw 0x40005c40 5')  # CNTR through BTABLE
    print('mdw 0x40006010 4')  # EP1 PMA descriptor
    print('mdw 0xe000ed28 6')  # Cortex fault status
    for field in fields:
        address, size = symbols[field]
        print('echo', field)
        print('mdw' if size == 4 else 'mdb', hex(address), 1 if size == 4 else size)
    print('resume')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--usb-only', choices=('short', 'full', 'mixed'),
                      help='send STOP packets and check INFO, no TCK activity')
    parser.add_argument('--count', type=int, default=4096, help='STOP packets for --usb-only')
    mode.add_argument('--swd', metavar='ELF', help='print OpenOCD snapshot commands only')
    mode.add_argument('--run', type=int, nargs='+', metavar='KHZ',
                        help='take over TAP and run each frequency in kHz')
    parser.add_argument('--gap-us', type=int, default=0, help='extra host delay after OUT')
    args = parser.parse_args()
    if args.gap_us < 0 or any(not 100 <= k <= 1000 for k in args.run or ()):
        parser.error('use 100..1000 kHz and a nonnegative delay')
    if args.count <= 0:
        parser.error('use a positive count')
    if args.swd:
        return swd(args.swd)
    import usb.core
    import usb.util
    devices = list(usb.core.find(find_all=True, idVendor=0x1209, idProduct=0xc0ca))
    if len(devices) != 1:
        raise SystemExit(f'Expected one DirtyJTAG device, found {len(devices)}')
    dev = devices[0]
    try:
        if not status(dev):
            raise SystemExit(1)
        if args.run or args.usb_only:
            if dev.manufacturer != 'Tang Primer' or dev.product != 'DirtyJTAG + UART':
                raise SystemExit('Unexpected firmware')
            usb.util.claim_interface(dev, 0)
            if args.usb_only:
                return usb_only(dev, args.usb_only, args.count, args.gap_us)
            for khz in args.run:
                run(dev, khz, args.gap_us)
    finally:
        usb.util.dispose_resources(dev)


if __name__ == '__main__':
    main()
