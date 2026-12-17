"""Run with loopback.v in FPGA SRAM. Does not program anything."""
import argparse
import re
import subprocess
from concurrent.futures import ThreadPoolExecutor


def detect(freq):
    result = subprocess.run(
        ["openFPGALoader", "-b", "licheeTang", "-c", "dirtyJtag", "--freq", str(freq), "--detect"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=10, text=True)
    ids = re.findall(r"idcode\s+0x([0-9a-f]+)", result.stdout, re.I)
    if result.returncode or not any(int(i, 16) & 0xfffffff == 0xa014c35 for i in ids):
        raise RuntimeError(result.stdout or "EG4S20 missing")


def run(port, freq):
    import serial
    with serial.Serial(port, 115200, timeout=2, write_timeout=2) as tty:
        tty.dtr = True
        tty.reset_input_buffer()
        with ThreadPoolExecutor(max_workers=1) as pool:
            for i in range(10):
                payload = bytes((j*37+i) & 255 for j in range(1024))
                job = pool.submit(detect, freq)
                tty.write(payload)
                echoed = tty.read(len(payload))
                job.result()
                if echoed != payload:
                    k = next((k for k, pair in enumerate(zip(payload, echoed))
                              if pair[0] != pair[1]), len(echoed))
                    raise RuntimeError(f"round {i}, mismatch at byte {k}, got {len(echoed)}")
    print("PASS: 10 JTAG scans and 10240 exact loopback bytes with one open tty")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="e.g. /dev/ttyACM0")
    parser.add_argument("--freq", type=int, default=100000, help="requested TCK in Hz")
    args = parser.parse_args()
    run(args.port, args.freq)
