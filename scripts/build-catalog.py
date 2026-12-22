#!/usr/bin/env python3
"""Build message declarations and native locale.library catalogs."""

import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

SOURCE = Path(__file__).resolve().parents[1] / 'assets/catalogs/independent'
PRODUCT = Path(__file__).resolve().parents[1] / 'config/product.mk'
PRINTF_TYPES = {'%s': 'const char *', '%ld': 'long', '%d': 'int'}
PRINTF_TOKEN = re.compile(r'%(?:%|ld|d|s)?')
KEY = re.compile(r'[a-z][a-z0-9_]*(?:\.[a-z][a-z0-9_]*)+')
LANGUAGE = re.compile(r'[a-z][a-z0-9_-]*')
BYTE_CODESETS = {
    'iso-8859-1': {0, 4},
    'iso-8859-2': {5},
    'iso-8859-7': {10},
    'iso-8859-9': {12},
    'amiga-1251': {2104},
    'amiga-serbian': {0},
}
APP_NAME_TOKEN = '{app_name}'


def encode_catalog_text(text, encoding):
    if encoding == 'amiga-serbian':
        # The external SrpskiWB v1.1 TopazSrpski bitmap maps these Serbian
        # Latin glyphs to C0-C4/E0-E4; locale catalogs still use CSET 0.
        special = {
            0x010C: 0xC0, 0x0106: 0xC1, 0x0110: 0xC2, 0x0160: 0xC3, 0x017D: 0xC4,
            0x010D: 0xE0, 0x0107: 0xE1, 0x0111: 0xE2, 0x0161: 0xE3, 0x017E: 0xE4,
        }
        aliases = {0x00C0, 0x00C1, 0x00C2, 0x00C3, 0x00C4,
                   0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E4}
        output = bytearray()
        for index, character in enumerate(text):
            codepoint = ord(character)
            if codepoint < 0x80:
                output.append(codepoint)
            elif codepoint in special:
                output.append(special[codepoint])
            elif codepoint in aliases:
                raise UnicodeEncodeError(encoding, text, index, index + 1,
                                         f'Latin-1 character {character!r} aliases a Serbian glyph')
            else:
                raise UnicodeEncodeError(encoding, text, index, index + 1,
                                         f'character {character!r} is not in the Serbian mapping')
        return bytes(output)

    if encoding != 'amiga-1251':
        return text.encode(encoding)

    # Amiga-1251 follows Latin-1, with Euro/Numero and Russian code points
    # replacing the registered byte positions. Reject colliding Latin-1
    # characters instead of silently emitting a different glyph.
    special = {0x20AC: 0xA4, 0x0401: 0xA8, 0x2116: 0xAA, 0x0451: 0xB8}
    aliases = {0x00A4, 0x00A8, 0x00AA, 0x00B8}
    output = bytearray()
    for index, character in enumerate(text):
        codepoint = ord(character)
        if codepoint < 0x80:
            output.append(codepoint)
        elif codepoint in special:
            output.append(special[codepoint])
        elif codepoint in aliases:
            raise UnicodeEncodeError(encoding, text, index, index + 1,
                                     f'Latin-1 character {character!r} aliases an Amiga-1251 glyph')
        elif 0xA0 <= codepoint <= 0xBF:
            output.append(codepoint)
        elif 0x0410 <= codepoint <= 0x044F:
            output.extend(character.encode('cp1251'))
        else:
            raise UnicodeEncodeError(encoding, text, index, index + 1,
                                     f'character {character!r} is not in Amiga-1251')
    return bytes(output)


def validate_product_values(name, stem):
    if (not name or not name.isascii() or not name.isprintable()
        or any(char in name for char in '"\\$%@{}')):
        raise ValueError('APP_DISPLAY_NAME must be printable ASCII without " \\ $ % @ { or }')
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]*', stem):
        raise ValueError('APP_FILE_STEM must be a simple filename stem')
    return name, stem


def product_values(config=None):
    values = {}
    for line in (config or PRODUCT).read_text(encoding='ascii').splitlines():
        match = re.fullmatch(r'([A-Z_]+)\s*:=\s*(.*?)\s*(?:#.*)?', line.strip())
        if match:
            values[match.group(1)] = match.group(2)
    name, stem = validate_product_values(values.get('APP_DISPLAY_NAME', ''), values.get('APP_FILE_STEM', ''))
    if config is not None:
        return name, stem
    return validate_product_values(os.environ.get('APP_DISPLAY_NAME', name).strip(),
                                   os.environ.get('APP_FILE_STEM', stem).strip())


def render_app_name(text, app_name):
    return text.replace(APP_NAME_TOKEN, app_name)


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f'duplicate JSON key {key!r}')
        result[key] = value
    return result


def read_json(path):
    try:
        return json.loads(path.read_text(encoding='utf-8'), object_pairs_hook=unique_object)
    except ValueError as error:
        raise ValueError(f'{path}: {error}') from error


def message_symbol(key):
    return 'GLMSG_' + key.replace('.', '_').upper()


def message_bytes(key, text, message, encoding):
    if not isinstance(text, str) or not text.strip() or not text.isprintable():
        raise ValueError(f'{key}: expected nonempty, printable single-line text')
    expected = [argument['conversion'] for argument in message['printf']]
    conversions = PRINTF_TOKEN.findall(text)
    actual = [conversion for conversion in conversions if conversion != '%%']
    if actual != expected or (conversions and not expected):
        raise ValueError(f'{key}: expected printf conversions {expected}, found {conversions}')
    if message.get('requester_button') and '|' in text:
        raise ValueError(f'{key}: expected a single requester button label')
    try:
        return encode_catalog_text(text, encoding)
    except UnicodeEncodeError as error:
        raise ValueError(f'{key}: cannot encode text as {encoding}: {error}') from error


def load_english(app_name=None):
    if app_name is None:
        app_name, _ = product_values()
    source = read_json(SOURCE / 'messages.en.json')
    version = source['catalog_version']
    if type(version) is not int or not 1 <= version <= 65535:
        raise ValueError('catalog_version must be an integer from 1 through 65535')

    messages = source['messages']
    if not isinstance(messages, dict) or not messages:
        raise ValueError('English source must define messages')
    ids = set()
    symbols = set()
    for key, message in messages.items():
        symbol = message_symbol(key)
        if not KEY.fullmatch(key) or symbol in symbols:
            raise ValueError(f'{key}: invalid key or duplicate C symbol {symbol}')
        symbols.add(symbol)
        number = message['id']
        if type(number) is not int or not 1 <= number <= 0x7fffffff or number in ids:
            raise ValueError(f'{key}: invalid or duplicate numeric ID {number!r}')
        ids.add(number)
        if not isinstance(message['context'], str) or not message['context'].strip():
            raise ValueError(f'{key}: expected translator context')
        if not isinstance(message['printf'], list):
            raise ValueError(f'{key}: printf must be an ordered argument list')
        for argument in message['printf']:
            conversion = argument['conversion']
            if (conversion not in PRINTF_TYPES or PRINTF_TYPES[conversion] != argument['c_type']
                or not isinstance(argument['name'], str) or not argument['name'].strip()):
                raise ValueError(f'{key}: invalid C printf argument {argument!r}')
        button = message.get('requester_button', False)
        if type(button) is not bool or (button and message['printf']):
            raise ValueError(f'{key}: requester_button requires an unformatted label')
        message_bytes(key, render_app_name(message['text'], app_name), message, 'ascii')

    for message in messages.values():
        message['text'] = render_app_name(message['text'], app_name)

    return version, dict(sorted(messages.items(), key=lambda item: item[1]['id']))


def load_languages():
    languages = read_json(SOURCE / 'languages.json')
    native_names = set()
    for language, spec in languages.items():
        if not LANGUAGE.fullmatch(language):
            raise ValueError(f'{language}: invalid language key')
        name = spec['native_name']
        encoding = spec['encoding']
        codeset = spec['codeset']
        if encoding not in BYTE_CODESETS or type(codeset) is not int or codeset not in BYTE_CODESETS[encoding]:
            raise ValueError(f'{language}: unsupported byte encoding and codeset pair')
        if not name.isalpha() or name != name.lower() or name == 'english':
            raise ValueError(f'{language}: expected a lowercase native Workbench language name')
        encoded = encode_catalog_text(name, encoding)
        if encoded in native_names:
            raise ValueError(f'{language}: duplicate encoded Workbench language name')
        native_names.add(encoded)
    return languages


def read_translation(path, messages, languages, reviewed=False, app_name=None):
    if app_name is None:
        app_name, _ = product_values()
    source = read_json(path)
    language = source['language']
    if language not in languages:
        raise ValueError(f'{path}: unsupported language {language!r}')
    if reviewed and language != path.stem:
        raise ValueError(f'{path}: reviewed filename must match language {language!r}')

    for credit in ('translator', 'reviewer'):
        value = source[credit]
        if not isinstance(value, str) or (reviewed and not value.strip()):
            raise ValueError(f'{path}: expected {"a named " if reviewed else "a string for "}{credit}')

    strings = {}
    for key, text in source['messages'].items():
        if key not in messages:
            raise ValueError(f'{path}: unknown key {key!r}')
        if text is not None:
            strings[key] = message_bytes(f'{path} / {key}', render_app_name(text, app_name),
                                         messages[key], languages[language]['encoding'])
    if not strings:
        raise ValueError(f'{path}: expected at least one translated message')
    return language, strings


def pack_english(raw):
    if not raw.isascii():
        raise ValueError('Embedded English messages must contain only seven-bit bytes')

    # Short literals use a flag and a four-bit index. Other literals use
    # a flag and a byte. A reference uses the spare high bit of that byte.
    counts = Counter(byte for byte in raw if 32 <= byte < 127)
    common = bytes(c for c, _ in counts.most_common(16)).ljust(16, b'\0')
    costs = [0] * (len(raw) + 1)
    choices = [(1, byte) for byte in raw]
    for pos in range(len(raw) - 1, -1, -1):
        costs[pos] = costs[pos + 1] + (5 if raw[pos] in common else 9)
        for length in range(3, min(34, len(raw) - pos) + 1):
            # The closest match costs the fewest bits. Allow overlapping copies.
            match = raw.rfind(raw[pos:pos + length], max(0, pos - 4096), pos + length - 1)
            if match < 0:
                break
            distance = pos - match - 1
            cost = costs[pos + length] + 9 + gamma_bits(length - 2) + gamma_bits((distance >> 7) + 1)
            if cost < costs[pos]:
                costs[pos] = cost
                choices[pos] = (length, distance)

    # Reserve control bytes on demand so the decoder needs only one input pointer.
    packed = bytearray(common)
    mask = 0
    index = 0

    def bit(value):
        nonlocal index, mask
        if not mask:
            index = len(packed)
            packed.append(0)
            mask = 128
        if value:
            packed[index] |= mask
        mask >>= 1

    def gamma(value):
        # Skip the leading one, prefix each remaining bit with zero, then stop with one.
        for shift in range(value.bit_length() - 2, -1, -1):
            bit(0)
            bit(value & (1 << shift))
        bit(1)

    pos = 0
    while pos < len(raw):
        length, value = choices[pos]
        if length == 1 and value in common:
            bit(0)
            code = common.index(value)
            for shift in range(3, -1, -1):
                bit(code & (1 << shift))
        elif length == 1:
            bit(1)
            packed.append(value)
        else:
            bit(1)
            packed.append(128 | (value & 127))
            gamma((value >> 7) + 1)
            gamma(length - 2)
        pos += length
    return packed


def gamma_bits(value):
    return value.bit_length() * 2 - 1


def byte_array(name, data):
    lines = [f'static const unsigned char {name}[] =', '{']
    for offset in range(0, len(data), 16):
        lines.append('\t' + ', '.join(map(str, data[offset:offset + 16])) + ',')
    return lines + ['};', '']


def generate_header(version, messages):
    lines = [
        '/* Generated by scripts/build-catalog.py. */',
        '#ifndef CATALOG_MESSAGE_DATA_H',
        '#define CATALOG_MESSAGE_DATA_H',
        '',
        f'#define CATALOG_VERSION {version}',
        '',
        'enum CatalogMessageId',
        '{',
    ]
    ids = [message['id'] for message in messages.values()]
    first, last = ids[0], ids[-1]
    dense = last - first + 1 <= 2 * len(ids)
    # Dense catalogs use one-based slots in the app. Zero means no label.
    # GetCatalogStr still receives the original IDs, including any gaps.
    for key, message in messages.items():
        slot = message['id'] - first + 1 if dense else message['id']
        lines.append(f'\t{message_symbol(key)} = {slot},')
    lines.extend(('};', ''))
    if dense:
        lines.extend((f'#define CATALOG_FIRST_MESSAGE_ID {first}u',
                      f'#define CATALOG_MESSAGE_COUNT {last - first + 1}u'))
    lines.append('#ifdef CATALOG_MESSAGE_TABLE')
    # Match enum MessageUsage in native_locale.c. The leading byte must be
    # nonzero because startup tests the first byte to detect initialization.
    usages = ('MESSAGE_PLAIN', 'MESSAGE_PRINTF', 'MESSAGE_REQUESTER_BUTTON', 'MESSAGE_MISSING')

    def message_usage(message):
        if message['printf']:
            return 'MESSAGE_PRINTF'
        if message.get('requester_button'):
            return 'MESSAGE_REQUESTER_BUTTON'
        return 'MESSAGE_PLAIN'

    english = bytearray()
    if dense:
        # The startup loop consumes the dense catalog exactly once in ID order.
        # Prefix each fallback with its usage and encode holes as empty strings.
        by_id = {message['id']: message for message in messages.values()}
        for number in range(first, last + 1):
            message = by_id.get(number)
            if message:
                english.append(usages.index(message_usage(message)) + 1)
                english.extend(message['text'].encode('ascii'))
            else:
                english.append(usages.index('MESSAGE_MISSING') + 1)
            english.append(0)
    else:
        # A shorter fallback can point into an existing string with the same ending.
        # Catalog text is immutable and every shared suffix is already NUL terminated.
        offsets = {}
        for text in sorted({message['text'] for message in messages.values()},
                           key=lambda text: (-len(text), text)):
            encoded = text.encode('ascii') + b'\0'
            offset = english.find(encoded)
            if offset < 0:
                offset = len(english)
                english.extend(encoded)
            offsets[text] = offset
    lines.append(f'#define CATALOG_ENGLISH_SIZE {len(english)}u')
    lines.extend(byte_array('englishPacked', pack_english(english)))
    if not dense:
        packed_type = 'unsigned short' if max(offsets.values()) <= 0x3fff else 'unsigned int'
        id_type = 'unsigned short' if last <= 65535 else 'unsigned int'
        lines.extend((f'static const {id_type} messageIds[] =', '{'))
        lines.extend(f'\t{message_symbol(key)},' for key in messages)
        lines.append('};')
        lines.extend((f'static const {packed_type} messageTable[] =', '{'))
        for key, message in messages.items():
            offset = offsets[message['text']]
            lines.append(f'\t( {offset}u << 2 ) | {message_usage(message)}, /* {key} */')
        lines.append('};')
    lines.extend(('#endif', '', '#endif', ''))
    return '\n'.join(lines).encode('ascii')


def flexcat_line(data):
    # FlexCat consumes a backslash as an escape, including at end of line.
    data = data.replace(b'\\', b'\\\\')
    # FlexCat counts raw %% as arguments. Only expose actual printf conversions.
    return data.replace(b'%%', rb'\x25\x25') + b'\n'


def validate_catalog_strings(payload, expected):
    remaining = expected.copy()
    offset = 0
    while offset < len(payload):
        if len(payload) - offset < 8:
            raise ValueError('FlexCat catalog has a truncated STRS entry header')
        number, size = struct.unpack_from('>II', payload, offset)
        offset += 8
        text = remaining.pop(number, None)
        if text is None:
            raise ValueError(f'FlexCat catalog has an unexpected or duplicate STRS ID {number}')

        # The string is always NUL-terminated and padded to a longword. FlexCat
        # counts the terminator in the length only when the text is aligned.
        padding = 4 - len(text) % 4
        expected_size = len(text) + (padding == 4)
        end = offset + len(text) + padding
        if size != expected_size or payload[offset:end] != text + bytes(padding):
            raise ValueError(f'FlexCat catalog has incorrect STRS length or bytes for ID {number}')
        offset = end
    if remaining:
        raise ValueError(f'FlexCat catalog is missing STRS ID {min(remaining)}')


def validate_catalog(data, version_tag, native_name, codeset, expected):
    if (len(data) < 12 or data[:4] != b'FORM' or data[8:12] != b'CTLG'
        or struct.unpack_from('>I', data, 4)[0] != len(data) - 8):
        raise ValueError('FlexCat catalog has an invalid FORM CTLG header or size')

    metadata = {b'FVER': version_tag + b'\0', b'LANG': native_name + b'\0',
                b'CSET': struct.pack('>I28x', codeset)}
    chunks = {}
    offset = 12
    while offset < len(data):
        if len(data) - offset < 8:
            raise ValueError('FlexCat catalog has a truncated chunk header')
        kind, size = struct.unpack_from('>4sI', data, offset)
        if kind in chunks or (kind not in metadata and kind != b'STRS'):
            raise ValueError(f'FlexCat catalog has an unexpected or duplicate chunk {kind!r}')
        start = offset + 8
        end = start + size
        offset = end + size % 2
        if offset > len(data) or data[end:offset] != bytes(size % 2):
            raise ValueError(f'FlexCat catalog has an invalid {kind!r} chunk boundary or padding')
        chunks[kind] = data[start:end]

    for kind, payload in metadata.items():
        if chunks.get(kind) != payload:
            raise ValueError(f'FlexCat catalog has missing or incorrect {kind.decode("ascii")} metadata')
    if b'STRS' not in chunks:
        raise ValueError('FlexCat catalog is missing the STRS chunk')
    validate_catalog_strings(chunks[b'STRS'], expected)


def compile_catalog(work, version, messages, language, spec, strings, flexcat, file_stem=None):
    if file_stem is None:
        _, file_stem = product_values()
    cd = bytearray(f'#language english\n#version {version}\n'.encode('ascii'))
    catalog_name = f'{file_stem}.catalog'
    version_tag = f'$VER: {catalog_name} {version}.0'.encode('ascii')
    native_name = encode_catalog_text(spec['native_name'], spec['encoding'])
    codeset = spec['codeset']
    ct = bytearray(b'## version ' + version_tag + b'\n## language ' + native_name + b'\n')
    ct.extend(f'## codeset {codeset}\n'.encode('ascii'))
    for key, message in messages.items():
        # FlexCat warns about gaps in the CD. Omit these IDs so locale.library
        # can serve the compiled-in text when the resulting catalog is sparse.
        if key not in strings:
            continue
        symbol = message_symbol(key).encode('ascii')
        cd.extend(symbol + f' ({message["id"]}//)\n'.encode('ascii'))
        cd.extend(flexcat_line(message['text'].encode('ascii')))
        ct.extend(symbol + b'\n')
        ct.extend(flexcat_line(strings[key]))
    cd_name = f'{file_stem}.cd'
    (work / cd_name).write_bytes(cd)
    (work / f'{language}.ct').write_bytes(ct)

    # CT is already in the target byte encoding. Keep warnings enabled.
    subprocess.run([flexcat, cd_name, f'{language}.ct', 'CATALOG',
                    catalog_name, 'NOOPTIM', 'NOLANGTOLOWER'],
                   cwd=work, env={**os.environ, 'LC_ALL': 'C'}, check=True)
    output = work / catalog_name
    expected = {messages[key]['id']: text for key, text in strings.items()}
    validate_catalog(output.read_bytes(), version_tag, native_name, codeset, expected)
    return output


def write_header(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=path.parent) as directory:
        temporary = Path(directory) / path.name
        temporary.write_bytes(data)
        temporary.replace(path)


def stage_catalogs(destination, catalogs, languages, file_stem=None):
    if file_stem is None:
        _, file_stem = product_values()
    for catalog in catalogs:
        language = catalog.parent.name
        spec = languages[language]
        native = encode_catalog_text(spec['native_name'], spec['encoding'])
        drawer = os.path.join(os.fsencode(destination), b'Catalogs', native)
        os.makedirs(drawer, exist_ok=True)
        shutil.copyfile(os.fsencode(catalog), os.path.join(drawer, os.fsencode(file_stem + '.catalog')))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    identity = commands.add_parser('identity', help='read the product identity')
    identity.add_argument('--config', type=Path)
    identity_output = identity.add_mutually_exclusive_group()
    identity_output.add_argument('--stem', action='store_true')
    identity_output.add_argument('--header', type=Path)
    check = commands.add_parser('check', help='validate English and supplied reviewed translation files')
    check.add_argument('translations', type=Path, nargs='*')
    header = commands.add_parser('header', help='generate the C message IDs and fallback table')
    header.add_argument('output', type=Path)
    catalog = commands.add_parser('catalog', help='compile one translation with FlexCat')
    catalog.add_argument('translation', type=Path)
    catalog.add_argument('output', type=Path)
    catalog.add_argument('--reviewed', action='store_true')
    catalog.add_argument('--flexcat', default='flexcat')
    stage = commands.add_parser('stage', help='copy built catalogs into a release drawer')
    stage.add_argument('destination', type=Path)
    stage.add_argument('catalogs', type=Path, nargs='*')
    args = parser.parse_args()

    try:
        if args.command == 'identity':
            app_name, file_stem = product_values(args.config)
            if args.header:
                data = (f'#define APP_DISPLAY_NAME {json.dumps(app_name)}\n'
                        f'#define APP_FILE_STEM {json.dumps(file_stem)}\n').encode('ascii')
                if not args.header.is_file() or args.header.read_bytes() != data:
                    write_header(args.header, data)
            elif args.stem:
                print(file_stem)
            else:
                print(json.dumps([app_name, file_stem]))
            return
        app_name, file_stem = product_values()
        version, messages = load_english(app_name)
        languages = load_languages()
        if args.command == 'check':
            for path in args.translations:
                read_translation(path, messages, languages, reviewed=True)
        elif args.command == 'header':
            write_header(args.output, generate_header(version, messages))
        elif args.command == 'catalog':
            language, strings = read_translation(args.translation, messages, languages, args.reviewed, app_name)
            args.output.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=args.output.parent) as directory:
                output = compile_catalog(Path(directory), version, messages, language,
                                         languages[language], strings, args.flexcat, file_stem)
                output.replace(args.output)
        elif args.command == 'stage':
            stage_catalogs(args.destination, args.catalogs, languages, file_stem)
    except (OSError, ValueError, LookupError, TypeError, AttributeError, subprocess.CalledProcessError) as error:
        parser.exit(1, f'build-catalog: {error}\n')


if __name__ == '__main__':
    main()
