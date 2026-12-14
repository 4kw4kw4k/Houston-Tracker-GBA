#!/usr/bin/env python3
"""gbafix equivalent: pad ROM to a power-of-two size (>=256K for flashcarts)
and write the header complement check at 0xBD."""
import sys

path = sys.argv[1]
data = bytearray(open(path, "rb").read())
assert len(data) > 0xC0, "ROM too small"
assert data[0xB2] == 0x96, "fixed header byte missing"
chk = 0
for i in range(0xA0, 0xBD):
    chk = (chk - data[i]) & 0xFF
data[0xBD] = (chk - 0x19) & 0xFF
size = 256 * 1024
while size < len(data):
    size *= 2
data += b"\x00" * (size - len(data))
open(path, "wb").write(data)
print(f"{path}: {size} bytes, title={data[0xA0:0xAC]!r} code={data[0xAC:0xB0]!r} "
      f"complement=0x{data[0xBD]:02X}")
