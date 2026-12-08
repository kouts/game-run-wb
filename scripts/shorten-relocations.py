#!/usr/bin/env python3
"""Rewrite an AmigaOS executable's 32-bit relocation tables with 16-bit entries.

Each HUNK_RELOC32 block whose counts, hunk numbers and offsets fit in 16 bits
becomes the short form that vlink -Rshort writes for the VBCC builds: hunk type
0x3F7, read by LoadSeg since Kickstart 2.0. The loaded program is unchanged.
A file with a hunk type this tool does not know is left as it is.
"""

import struct
import sys
from pathlib import Path

HUNK_CODE, HUNK_DATA, HUNK_BSS = 0x3E9, 0x3EA, 0x3EB
HUNK_RELOC32, HUNK_END, HUNK_HEADER = 0x3EC, 0x3F2, 0x3F3
HUNK_RELOC32SHORT = 0x3F7
MEMORY_FLAGS = 0xC0000000


class UnsupportedHunk(ValueError):
    pass


class Reader:
    def __init__(self, data):
        self.data, self.offset = data, 0

    def long(self):
        if self.offset + 4 > len(self.data):
            raise UnsupportedHunk('truncated executable')
        value, = struct.unpack_from('>L', self.data, self.offset)
        self.offset += 4
        return value

    def longs(self, count):
        start = self.offset
        self.offset += 4 * count
        if self.offset > len(self.data):
            raise UnsupportedHunk('truncated executable')
        return self.data[start:self.offset]


def short_relocations(groups):
    words = []
    for count, hunk, offsets in groups:
        words += [count, hunk, *offsets]
    words.append(0)
    if len(words) % 2:
        words.append(0)
    return struct.pack('>L', HUNK_RELOC32SHORT) + struct.pack(f'>{len(words)}H', *words)


def shorten(data):
    """Return the executable with short relocation tables, and the number of tables shortened."""
    reader = Reader(data)
    if reader.long() != HUNK_HEADER:
        raise UnsupportedHunk('not an AmigaOS executable')
    while True:
        names = reader.long()
        if not names:
            break
        reader.longs(names)
    reader.long()
    first, last = reader.long(), reader.long()
    for _ in range(last - first + 1):
        if reader.long() & MEMORY_FLAGS == MEMORY_FLAGS:
            reader.long()

    output = bytearray(data[:reader.offset])
    shortened = 0
    while reader.offset < len(data):
        start = reader.offset
        kind = reader.long()
        if kind in (HUNK_CODE, HUNK_DATA):
            reader.longs(reader.long())
        elif kind == HUNK_BSS:
            reader.long()
        elif kind == HUNK_END:
            pass
        elif kind == HUNK_RELOC32:
            groups = []
            while True:
                count = reader.long()
                if not count:
                    break
                hunk = reader.long()
                offsets = struct.unpack(f'>{count}L', reader.longs(count))
                groups.append((count, hunk, offsets))
            if all(count <= 0xFFFF and hunk <= 0xFFFF and max(offsets) <= 0xFFFF
                   for count, hunk, offsets in groups):
                output += short_relocations(groups)
                shortened += 1
                continue
        else:
            raise UnsupportedHunk(f'hunk type {kind:#x} at offset {start}')
        output += data[start:reader.offset]
    return bytes(output), shortened


def main():
    if len(sys.argv) != 2:
        raise SystemExit(f'usage: {Path(sys.argv[0]).name} EXECUTABLE')
    path = Path(sys.argv[1])
    try:
        data, shortened = shorten(path.read_bytes())
    except UnsupportedHunk as error:
        print(f'{path}: relocations left as 32-bit entries ({error})', file=sys.stderr)
        return
    if shortened:
        path.write_bytes(data)


if __name__ == '__main__':
    main()
