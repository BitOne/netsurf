#!/usr/bin/env python3
"""Turn a static i386 ELF program into a KolibriOS program.

Usage: link.py ELF OUTPUT_FOLDER
Writes NETSURF.BIN (the memory image from address 0x10000) and boot.inc.
Thread data is reached through gs on Linux. On KolibriOS each thread has its
own page behind fs, so the gs prefixes are changed to fs.
"""
import re
import struct
import subprocess
import sys

BASE = 0x10000
ACCESS = re.compile(
    rb"\x65(?=(?:\xa1|\xa3|[\x00-\xff][\x05\x0d\x15\x1d\x25\x2d\x35\x3d])[\x00\x14]\0\0\0)")


TABLES = ("ecp_nistz256_precomputed", "Camellia_set_key", "whirlpool_block_mmx",
          "aesni_set_decrypt_key")
SCREEN = ("nsfb_screen_rows",)


def listed(path):
    """Return the addresses of the thread data accesses that can be changed, and
    the ones that cannot. The OpenSSL functions in TABLES hold data that only
    looks like code. Those in SCREEN write to the screen, which is behind gs."""
    text = subprocess.run(["objdump", "-d", "--no-show-raw-insn", path],
                          capture_output=True, text=True, check=True).stdout
    good, other, function = set(), [], ""
    for line in text.splitlines():
        if line.endswith(">:"):
            function = line.split("<")[1][:-2]
        if "%gs:" not in line or function in TABLES + SCREEN:
            continue
        address, code = line.split(":", 1)
        match = re.search(r"%gs:(0x[0-9a-f]+)(?!\(|[0-9a-f])", code)
        if match and match.group(1) in ("0x0", "0x14"):
            good.add(int(address, 16))
        else:
            other.append(f"{function}: {line.strip()}")
    return good, other


def main():
    """Read the program, change the prefixes and write the image."""
    path, out = sys.argv[1:3]
    data = open(path, "rb").read()
    entry, phoff = struct.unpack_from("<2I", data, 24)
    count = struct.unpack_from("<H", data, 44)[0]
    image, end, code = bytearray(), 0, []
    for i in range(count):
        kind, offset, address, _, size, memory, flags, _ = struct.unpack_from(
            "<8I", data, phoff + 32 * i)
        if kind != 1:
            continue
        assert address >= BASE
        start = address - BASE
        image += bytes(max(0, start + size - len(image)))
        image[start:start + size] = data[offset:offset + size]
        end = max(end, address + memory)
        if flags & 1:
            code.append((start, start + size))
    good, other = listed(path)
    found = {m.start() + BASE for a, b in code for m in ACCESS.finditer(image, a, b)}
    for address in good:
        assert image[address - BASE] == 0x65, hex(address)
        image[address - BASE] = 0x64
    print(f"{len(good)} thread data accesses changed, image {len(image) >> 10} KB, "
          f"memory {end >> 10} KB")
    for address in sorted(found - good):
        print(f"not changed, looks like an access: {address:x}")
    if other:
        sys.exit(f"{len(other)} accesses cannot be changed, for example {other[0]}")
    open(out + "/NETSURF.BIN", "wb").write(image)
    with open(out + "/boot.inc", "w") as text:
        text.write(f"IMAGE_SIZE = {len(image)}\nPROGRAM_MEMORY = {end + 4095 & ~4095}\nPROGRAM_START = {entry}\n")


main()
