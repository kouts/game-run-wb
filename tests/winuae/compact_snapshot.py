"""Encode readable CSV fixtures and inspect the native snapshot independently."""

import csv
import io
import struct

MAGIC = b'GRWBLIB\x03'
SNAPSHOT_NAME = 'games_data.snapshot'
UPDATE_DRAWER = '.games_data.snapshot-save'
PREVIOUS = 'previous.snapshot'
STAGED = 'next.snapshot'
CSV_MARKER = b'GameRunWB library 1\n'
# Backup column order, which is also the presence bit order. Text columns have a capacity.
TEXT_CAPACITY = {0: 128, 1: 32, 2: 128, 3: 128, 6: 16, 7: 128, 8: 256}
ROW_FIELDS = 16
CLEARED = 15
BAD_FRAME = b'\0\2\x80\0'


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
    return value + b'\0'


def encode_frame(payload):
    return struct.pack('>H', len(payload)) + payload


def encode_row(row, rank=0):
    if len(row) != ROW_FIELDS:
        raise ValueError('Expected exactly 16 source fields')
    present = 0
    payload = bytearray()
    for column, value in enumerate(row):
        if column in TEXT_CAPACITY:
            encoded = b'' if not value or (column == 1 and value == 'Unknown') else \
                encode_text(value, TEXT_CAPACITY[column])
        else:
            number = int(value)
            if column == CLEARED and not 0 <= number <= 127:
                raise ValueError('Invalid clear mask')
            encoded = struct.pack('>i', number) if number else b''
        if encoded:
            present |= 1 << column
            payload += encoded
    return encode_frame(struct.pack('>HH', rank & 0xffff, present) + payload)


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
        result += encode_frame(encode_text(entered[1:], 256) + encode_text(resolved[1:], 256))
    result += b'\0\0'
    rows = []
    for line in data.split(b'\n'):
        if not line.rstrip(b'\r'):
            continue
        try:
            row, = csv.reader([line.decode('latin-1').removesuffix('\r')], delimiter=';', strict=True)
            encode_row(row)
            rows.append(row)
        except (ValueError, csv.Error, struct.error):
            if not damaged_rows:
                raise
            rows.append(None)
    # A library with a damaged row keeps its ranks unknown.
    ranks = [0] * len(rows) if None in rows else [rank + 1 for rank in title_ranks(rows)]
    for row, rank in zip(rows, ranks):
        result += BAD_FRAME if row is None else encode_row(row, rank)
    return bytes(result + b'\0\0')


class Reader:
    def __init__(self, data):
        self.data = memoryview(data)
        self.offset = 0

    def take(self, size):
        end = self.offset + size
        if end > len(self.data):
            raise ValueError('Incomplete snapshot')
        value = self.data[self.offset:end]
        self.offset = end
        return value

    def number(self, size, *, signed=False):
        return int.from_bytes(self.take(size), 'big', signed=signed)

    def text(self, capacity):
        size = self.data[self.offset:self.offset + capacity].tobytes().find(b'\0')
        if size < 0:
            raise ValueError('Unterminated snapshot text')
        value = self.take(size + 1)[:-1].tobytes()
        if b'\r' in value or b'\n' in value:
            raise ValueError('Bad snapshot text')
        return value.decode('latin-1')


def decode_snapshot(data):
    """Return canonical CSV for a complete guest snapshot or a readable fixture."""
    if not data.startswith(MAGIC):
        return data
    snapshot = Reader(data)
    snapshot.take(len(MAGIC))
    locations = []
    while (length := snapshot.number(2)):
        frame = Reader(snapshot.take(length))
        locations.extend(('P' + frame.text(256), 'D' + frame.text(256)))
        if frame.offset != length or len(locations[-2]) == 1:
            raise ValueError('Invalid snapshot location')
    body = io.StringIO(newline='')
    writer = csv.writer(body, delimiter=';', quoting=csv.QUOTE_NONNUMERIC, lineterminator='\n')
    while (length := snapshot.number(2)):
        frame = Reader(snapshot.take(length))
        # The rank is a hint that the next ordering repairs.
        frame.number(2)
        present = frame.number(2)
        row = ['' if column in TEXT_CAPACITY else 0 for column in range(ROW_FIELDS)]
        for column in range(ROW_FIELDS):
            if present & (1 << column):
                row[column] = frame.text(TEXT_CAPACITY[column]) if column in TEXT_CAPACITY else \
                    frame.number(4, signed=True)
        row[1] = row[1] or 'Unknown'
        if frame.offset != length or not 0 <= row[CLEARED] <= 127:
            raise ValueError('Invalid snapshot record')
        writer.writerow(row)
    if snapshot.offset != len(data):
        raise ValueError('Unexpected bytes after the snapshot')
    return CSV_MARKER + '\n'.join([*locations, '@', body.getvalue()]).encode('latin-1')
