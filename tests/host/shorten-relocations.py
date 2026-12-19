#!/usr/bin/env python3
"""Check that short relocation tables load to the same image as the 32-bit tables."""

import importlib.util
import struct
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[2] / 'scripts/shorten-relocations.py'
spec = importlib.util.spec_from_file_location('shorten_relocations', SCRIPT)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)


def longs(*values):
    return struct.pack(f'>{len(values)}L', *values)


def executable(code_longs, relocations, data_longs=(0x11111111, 0x22222222), extra=b''):
    """A code hunk with HUNK_RELOC32 entries and a data hunk. relocations: [(hunk, offsets)]."""
    table = b''.join(longs(len(offsets), hunk, *offsets) for hunk, offsets in relocations) + longs(0)
    return (longs(tool.HUNK_HEADER, 0, 2, 0, 1, len(code_longs), len(data_longs)) +
            longs(tool.HUNK_CODE, len(code_longs), *code_longs) +
            longs(tool.HUNK_RELOC32) + table + extra + longs(tool.HUNK_END) +
            longs(tool.HUNK_DATA, len(data_longs), *data_longs) + longs(tool.HUNK_END))


def load(data, bases):
    """Relocate each hunk as LoadSeg would, at the given base addresses."""
    reader = tool.Reader(data)
    assert reader.long() == tool.HUNK_HEADER and reader.long() == 0
    reader.long()
    first, last = reader.long(), reader.long()
    sizes = [reader.long() * 4 for _ in range(last - first + 1)]
    hunks = []

    def relocate(hunk, offset):
        value, = struct.unpack_from('>L', hunks[-1], offset)
        struct.pack_into('>L', hunks[-1], offset, (value + bases[hunk]) & 0xFFFFFFFF)

    while reader.offset < len(data):
        kind = reader.long()
        if kind in (tool.HUNK_CODE, tool.HUNK_DATA):
            image = bytearray(sizes[len(hunks)])
            count = reader.long()
            image[:count * 4] = reader.longs(count)
            hunks.append(image)
        elif kind == tool.HUNK_RELOC32:
            while count := reader.long():
                hunk = reader.long()
                for offset in struct.unpack(f'>{count}L', reader.longs(count)):
                    relocate(hunk, offset)
        elif kind == tool.HUNK_RELOC32SHORT:
            words = struct.unpack_from(f'>{(len(data) - reader.offset) // 2}H', data, reader.offset)
            index = 0
            while count := words[index]:
                hunk = words[index + 1]
                for offset in words[index + 2:index + 2 + count]:
                    relocate(hunk, offset)
                index += 2 + count
            index += 1
            reader.offset += 2 * (index + index % 2)
        elif kind != tool.HUNK_END:
            raise AssertionError(f'unexpected hunk {kind:#x}')
    return hunks


class ShortenRelocationsTests(unittest.TestCase):
    bases = (0x00201000, 0x00ABC000)

    def test_short_tables_load_the_same_image(self):
        original = executable([0, 8, 0x4E75, 4, 0], [(1, (4, 16)), (0, (12,))])
        shortened, tables = tool.shorten(original)
        self.assertEqual(tables, 1)
        self.assertLess(len(shortened), len(original))
        self.assertEqual(len(shortened) % 4, 0)
        self.assertEqual(load(shortened, self.bases), load(original, self.bases))

    def test_offsets_beyond_16_bits_keep_32_bit_entries(self):
        code = [0] * 0x4002
        original = executable(code, [(1, (4, 0x10004))])
        self.assertEqual(tool.shorten(original), (original, 0))

    def test_an_unknown_hunk_type_is_reported(self):
        original = executable([0, 0], [(1, (0,))], extra=longs(0x3F0, 0))
        with self.assertRaises(tool.UnsupportedHunk):
            tool.shorten(original)


if __name__ == '__main__':
    unittest.main()
