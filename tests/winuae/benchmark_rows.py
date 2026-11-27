"""Saved-list fields and attached ListBrowser path/title captures."""

import re


def saved_list_rows(path, *, complete=True, allow_blank=True):
    data = path.read_bytes()
    if complete and not data.endswith(b'\n'):
        raise ValueError('Saved CSV ended in an incomplete row')
    rows = []
    lines = data.split(b'\n')
    if not lines[-1]:
        lines.pop()
    for line in lines:
        # Match the native reader's line buffer and legacy quote handling.
        if len(line) >= 699 or b'\0' in line:
            raise ValueError('Invalid saved CSV record')
        line = line.rstrip(b'\r')
        if not line:
            if not allow_blank:
                raise ValueError('Blank record in generated saved CSV')
            continue
        fields = []
        while line is not None and len(fields) < 13:
            if line.startswith(b'"'):
                end = re.search(rb'"(?=;|$)', line[1:])
                if end is None:
                    field, line = line[1:], None
                else:
                    closing = end.start() + 1
                    field, line = line[1:closing], line[closing + 2:] if closing + 1 < len(line) else None
            else:
                field, delimiter, remaining = line.partition(b';')
                line = remaining if delimiter else None
            fields.append(field)
        if len(fields) < 9:
            raise ValueError('Invalid saved CSV record')
        rows.append(fields)
    return rows


def saved_number(field):
    """Convert the decimal prefix as the native saved-list reader does."""
    number = re.match(rb'[ \t\r\n\v\f]*[+-]?[0-9]+', field)
    return int(number[0]) if number else 0


def visible_saved_row(row):
    return not (saved_number(row[7]) or saved_number(row[8]))


def attached_rows(rows):
    expected = []
    for row in rows:
        title = row[9] if len(row) > 9 else b''
        if not title:
            title = row[1][:127]
            instance = saved_number(row[0])
            if instance > 0:
                title += b' [%d]' % instance
        expected.append((row[3][:255], title[:127]))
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
