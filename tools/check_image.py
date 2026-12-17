"""Check the application vectors and the halfword alignment required by dapboot."""
import sys
import struct
from pathlib import Path

path = Path(sys.argv[1])
data = path.read_bytes()
words = struct.unpack_from("<44I", data)
if len(data) % 4 or len(data) > 24 * 1024 or words[0] != 0x20002000:
    sys.exit("Unexpected application size, alignment or stack pointer")
for i in (1, 15, 43):
    if not words[i] & 1 or not 0x08002000 <= words[i] - 1 < 0x08002000 + len(data):
        sys.exit(f"Bad Thumb entry {words[i]:#x} in vector {i}")
if len({words[i] for i in (1, 15, 43, 2, 3)}) != 5:
    sys.exit("Expected distinct reset, SysTick, USART, NMI and fault handlers")
print(f"{path}: {len(data)} bytes at 0x08002000, vectors OK")
