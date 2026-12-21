"""Encode readable CSV fixtures and inspect the native snapshot independently."""

import csv
import io
import struct

MAGIC = b'GRWBLIB\x02'
SNAPSHOT_NAME = 'games_data.snapshot'
UPDATE_DRAWER = '.games_data.snapshot-save'
PREVIOUS = 'previous.snapshot'
STAGED = 'next.snapshot'
CSV_MARKER = b'GameRunWB library 1\n'
EMPTY_COMPACT = MAGIC + b'\0\0\0\0'
TEXT_FIELDS = ((0, 128), (1, 32), (2, 128), (3, 128), (6, 16))
NUMBERS = (4, 5, 9, 10, 11, 12, 13, 14)
CSV_TEXT = {0, 1, 2, 3, 6, 7, 8}
BAD_FRAME = b'\0\2\x80\0'
MAX_TITLE_RANKS = 65536


def title_ranks(rows):
    def title(row):
        instance = int(row[9])
        value = row[0] or (f'{row[7]} [{instance}]'[:127] if instance > 0 else row[7])
        return value.encode('latin-1')

    ranks = [0] * len(rows)
    for rank, ordinal in enumerate(sorted(range(len(rows)), key=lambda index: title(rows[index]))):
        ranks[ordinal] = rank
    return ranks


def encode_text(value, capacity):
    value = value.encode('latin-1')
    if len(value) >= capacity or any(byte in value for byte in (b'\0', b'\r', b'\n')):
        raise ValueError(f'Invalid snapshot text ({capacity}-byte capacity)')
    return bytes([len(value)]) + value


def encode_row(row):
    if len(row) != 16:
        raise ValueError('Expected exactly 16 source fields')
    flags = 0
    payload = bytearray(encode_text(row[7], 128) + encode_text(row[8], 256))
    for bit, (column, capacity) in enumerate(TEXT_FIELDS):
        if row[column] and (column != 1 or row[column] != 'Unknown'):
            flags |= 1 << bit
            payload += encode_text(row[column], capacity)
    for bit, column in enumerate(NUMBERS, 5):
        value = int(row[column])
        if value:
            flags |= 1 << bit
            payload += struct.pack('>i', value)
    cleared = int(row[15])
    if not 0 <= cleared <= 127:
        raise ValueError('Invalid clear mask')
    if cleared:
        flags |= 1 << 13
        payload.append(cleared)
    return struct.pack('>HH', len(payload) + 2, flags) + payload


def encode_snapshot(source, *, damaged_rows=False):
    if source.startswith(MAGIC):
        return source
    prefix, data = source.split(b'\n@\n', 1)
    header, *locations = prefix.decode('latin-1').split('\n')
    if header + '\n' != CSV_MARKER.decode('ascii') or len(locations) % 2:
        raise ValueError('Invalid fixture location section')
    result = bytearray(MAGIC)
    for entered, resolved in zip(locations[::2], locations[1::2]):
        if not entered.startswith('P') or len(entered) == 1 or not resolved.startswith('D'):
            raise ValueError('Invalid fixture location pair')
        result += encode_text(entered[1:], 256) + encode_text(resolved[1:], 256)
    result += b'\0'
    rows = []
    skipped = False
    for line in data.split(b'\n'):
        if not line.rstrip(b'\r'):
            continue
        try:
            row, = csv.reader([line.decode('latin-1').removesuffix('\r')], delimiter=';', strict=True)
            result += encode_row(row)
            rows.append(row)
        except (ValueError, csv.Error, struct.error):
            if not damaged_rows:
                raise
            result += BAD_FRAME
            skipped = True
    result += b'\0\0'
    if not skipped and 2 <= len(rows) <= MAX_TITLE_RANKS:
        result += b'\1' + struct.pack(f'>{len(rows)}H', *title_ranks(rows))
    else:
        result += b'\0'
    return bytes(result)


class Reader:
    def __init__(self, data):
        self.data = memoryview(data)
        self.offset = 0

    def take(self, size):
        end = self.offset + size
        if end > len(self.data):
            raise ValueError('Incomplete compact snapshot')
        value = self.data[self.offset:end]
        self.offset = end
        return value

    def number(self, size, *, signed=False):
        return int.from_bytes(self.take(size), 'big', signed=signed)

    def text(self, size):
        value = self.take(size).tobytes()
        if any(c in value for c in (b'\0', b'\r', b'\n')):
            raise ValueError('Bad compact snapshot text')
        return value.decode('latin-1')

    def short_text(self, capacity):
        size = self.number(1)
        if size >= capacity:
            raise ValueError('Oversized compact snapshot text')
        return self.text(size)


def decode_snapshot(data):
    """Return canonical CSV for a complete guest snapshot or a readable fixture."""
    if not data.startswith(MAGIC):
        return data
    snapshot = Reader(data)
    snapshot.take(len(MAGIC))
    locations = []
    while (length := snapshot.number(1)):
        locations.extend(('P' + snapshot.text(length), 'D' + snapshot.short_text(256)))
    body = io.StringIO(newline='')
    writer = csv.writer(body, delimiter=';', quoting=csv.QUOTE_NONNUMERIC, lineterminator='\n')
    rows = []
    while (length := snapshot.number(2)):
        frame = Reader(snapshot.take(length))
        flags = frame.number(2)
        if flags & 0xC000:
            raise ValueError('Reserved field in compact snapshot')
        row = ['' if i in CSV_TEXT else 0 for i in range(16)]
        row[7], row[8] = frame.short_text(128), frame.short_text(256)
        for bit, (column, capacity) in enumerate(TEXT_FIELDS):
            if flags & (1 << bit):
                row[column] = frame.short_text(capacity)
        row[1] = row[1] or 'Unknown'
        for bit, column in enumerate(NUMBERS, 5):
            if flags & (1 << bit):
                row[column] = frame.number(4, signed=True)
        if flags & 0x2000:
            row[15] = frame.number(1)
        if frame.offset != length or row[15] > 127:
            raise ValueError('Invalid compact snapshot record')
        writer.writerow(row)
        rows.append(row)
    marker = snapshot.number(1)
    if marker == 1 and 2 <= len(rows) <= MAX_TITLE_RANKS:
        ranks = [snapshot.number(2) for _ in rows]
        if ranks != title_ranks(rows):
            raise ValueError('Invalid stable Title ranks in compact snapshot')
    elif marker != 0:
        raise ValueError('Invalid Title ranks marker in compact snapshot')
    if snapshot.offset != len(data):
        raise ValueError('Unexpected bytes after the compact snapshot')
    return CSV_MARKER + '\n'.join([*locations, '@', body.getvalue()]).encode('latin-1')
