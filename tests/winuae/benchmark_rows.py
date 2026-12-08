"""Canonical saved-library records and attached ListBrowser path/title captures."""

import hashlib
from pathlib import Path
import re
import subprocess
import sys

from product_identity import APP_FILE_STEM, APP_PREFERENCES_FILE, APP_PREVIEW_FILE


CSV_LIST = 'gameslist.csv'
RECORD_TOOL_TIMEOUT = 30
# Keep in sync with the guest guard in saved-list-input.h.
RESERVED_NAMES = {
    APP_FILE_STEM.lower(), APP_PREVIEW_FILE.lower(), 'launcher', 'genres', 'uilibrary',
    APP_PREFERENCES_FILE, APP_PREFERENCES_FILE + '.previous', APP_PREFERENCES_FILE + '.pending',
    APP_PREFERENCES_FILE + '.lock',
    'repos.prefs', 'repos.prefs.previous', 'repos.prefs.next', 'repos.prefs.lock',
}
TEXT_FIELDS = (1, 2, 3, 9, 12, 13, 14)
NUMBER_FIELDS = (0, 4, 5, 6, 7, 8, 10, 11, 15)
DUMP_TEXT = re.compile(rb'(?:[ -\x5b\x5d-~]|\\x[0-9a-f]{2})*')
DUMP_ESCAPE = re.compile(rb'\\x([0-9a-f]{2})')
DUMP_NUMBER = re.compile(rb'0|-?[1-9][0-9]{0,9}')


def saved_list_name(name):
    folded = name.lower()
    if (not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]{0,29}', name)
            or folded in RESERVED_NAMES
            or (folded == CSV_LIST and name != CSV_LIST)):
        raise ValueError(f'Invalid saved-list filename: {name!r}')
    return name


def snapshot_name(stage, filename):
    return stage + ('.csv' if filename == CSV_LIST else '.raw')


def build_csv_record_tool(output):
    script = Path(__file__).resolve().parents[2] / 'scripts/host-tests.py'
    subprocess.run([sys.executable, str(script), 'build-record-tool', '--output', str(output)], check=True)
    return output


def dump_records(tool, path):
    try:
        return subprocess.check_output([str(tool.resolve()), 'dump', str(path.resolve())],
                                       timeout=RECORD_TOOL_TIMEOUT)
    except subprocess.TimeoutExpired as error:
        raise ValueError(f'{path}: record tool timed out after {RECORD_TOOL_TIMEOUT} seconds') from error
    except subprocess.CalledProcessError as error:
        raise ValueError(f'{path}: record tool could not decode a complete library') from error


def verify_csv_framing(path, *, complete=True, allow_blank=False):
    data = path.read_bytes()
    if complete and not data.endswith(b'\n'):
        raise ValueError('Saved CSV ended in an incomplete row')
    if b'\0' in data:
        raise ValueError('Invalid saved CSV record')
    if not allow_blank and any(not line.rstrip(b'\r') for line in data.split(b'\n')[:-1]):
        raise ValueError('Blank record in generated saved CSV')


def record_rows(dump):
    """Read only the record-tool dump protocol. Text values are guest bytes."""
    lines = dump.split(b'\n')
    if len(lines) < 2 or lines[-1] or lines[-2] != b'count\t%d' % (len(lines) - 2):
        raise ValueError('Invalid record-tool dump count')
    rows = []
    for line in lines[:-2]:
        fields = line.split(b'\t')
        if (len(fields) not in (13, 14, 15, 16) or
                any(not DUMP_TEXT.fullmatch(fields[i]) for i in TEXT_FIELDS if i < len(fields))
                or any(not DUMP_NUMBER.fullmatch(fields[i]) for i in NUMBER_FIELDS if i < len(fields))):
            raise ValueError('Invalid record-tool dump row')
        for i in TEXT_FIELDS:
            if i >= len(fields):
                continue
            fields[i] = DUMP_ESCAPE.sub(lambda match: bytes.fromhex(match[1].decode('ascii')), fields[i])
        for i in NUMBER_FIELDS:
            if i >= len(fields):
                continue
            fields[i] = int(fields[i])
            if not -2147483648 <= fields[i] <= 2147483647:
                raise ValueError('Record-tool number is outside the signed 32-bit range')
        rows.append(fields)
    return rows


def normalized_snapshot(tool, path):
    dump = dump_records(tool, path)
    try:
        rows = record_rows(dump)
    except ValueError as error:
        raise ValueError(f'{path}: {error}') from error
    path.with_suffix('.records').write_bytes(dump)
    return rows, hashlib.sha256(dump).hexdigest()


def visible_saved_row(row):
    return not row[7] and row[8] in (0, -1)


def attached_rows(rows):
    expected = []
    for row in rows:
        title = row[9] or row[1]
        if not row[9] and row[0] > 0:
            title = (title + b' [%d]' % row[0])[:127]
        expected.append((row[3], title))
    # The gadget sorts the displayed title using strcmp.
    return sorted(expected, key=lambda row: row[1])


def verify_attached_rows(path, expected):
    if not path.is_file():
        raise RuntimeError(f'Guest did not capture the attached rows in {path.name}')
    fields = path.read_bytes().split(b'\0')
    if len(fields) != 2 * len(expected) + 1 or fields[-1]:
        raise RuntimeError(f'Incomplete {path.name} capture for {len(expected)} rows')
    for index, (actual, want) in enumerate(zip(zip(fields[::2], fields[1::2]), expected), 1):
        if actual != want:
            raise RuntimeError(f'{path.name} row {index} (path, title) was {actual!r}, expected {want!r}')
