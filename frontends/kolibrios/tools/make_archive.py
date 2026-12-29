#!/usr/bin/env python3
"""Pack a folder into the read-only archive that the browser uses as its root."""
import os
import stat
import struct
import sys

PAGE = 4096


def collect(root):
    """Return (path, name, parent index) for every item, parents first."""
    items = [(root, "", 0)]
    position = 0
    while position < len(items):
        path = items[position][0]
        if os.path.isdir(path) and not os.path.islink(path):
            for name in sorted(os.listdir(path)):
                items.append((os.path.join(path, name), name, position))
        position += 1
    return items


def pack(root, target):
    """Write the archive: header, index, then page-aligned file data."""
    index, files, offset = bytearray(), [], 0
    items = collect(root)
    for path, name, parent in items:
        info = os.lstat(path)
        link = os.readlink(path).encode() if stat.S_ISLNK(info.st_mode) else b""
        size = info.st_size if stat.S_ISREG(info.st_mode) else len(link)
        encoded = name.encode()
        index += struct.pack("<5I2H", info.st_mode, size, offset,
                             int(info.st_mtime) & 0xffffffff, parent,
                             len(encoded), len(link)) + encoded + link
        index += bytes(-len(index) % 4)
        if stat.S_ISREG(info.st_mode):
            files.append((path, offset, size))
            offset += (size + PAGE - 1) // PAGE * PAGE
    data_offset = (16 + len(index) + PAGE - 1) // PAGE * PAGE
    with open(target, "wb") as out:
        out.write(b"KLX1" + struct.pack("<3I", len(items), len(index), data_offset))
        out.write(index)
        for path, start, size in files:
            out.seek(data_offset + start)
            with open(path, "rb") as source:
                out.write(source.read())
        out.truncate(data_offset + offset)
    print(f"{len(items)} items, {data_offset + offset >> 20} MB")


if __name__ == "__main__":
    pack(sys.argv[1], sys.argv[2])
