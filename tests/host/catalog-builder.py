"""Exercise the message contract and, when available, the native FlexCat output."""

import importlib.util
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location('build_catalog', ROOT / 'scripts/build-catalog.py')
BUILDER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BUILDER)

FRENCH_MESSAGES = {'acknowledge.ok': 'OK', 'alert.title': 'Café', 'details.year': 'Année - %ld (100%%)'}


def iff_chunk(kind, payload):
    return struct.pack('>4sI', kind, len(payload)) + payload + bytes(len(payload) % 2)


def catalog_form(chunks):
    return struct.pack('>4sI4s', b'FORM', len(chunks) + 4, b'CTLG') + chunks


class CatalogBuilderTests(unittest.TestCase):
    def setUp(self):
        self.version, self.messages = BUILDER.load_english()
        self.languages = BUILDER.load_languages()
        _, self.file_stem = BUILDER.product_values()

    def test_identity_uses_the_explicit_config_and_keeps_an_unchanged_header(self):
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / 'product.mk'
            header = Path(directory) / 'productIdentity.h'
            config.write_text(
                "APP_DISPLAY_NAME := Sample Launcher's # comment\nAPP_FILE_STEM := SampleLauncher\n",
                encoding='ascii',
            )
            with mock.patch.dict(os.environ, APP_DISPLAY_NAME='Other launcher'):
                self.assertEqual(BUILDER.product_values(config), ("Sample Launcher's", 'SampleLauncher'))
                command = [sys.executable, str(ROOT / 'scripts/build-catalog.py'),
                           'identity', '--config', str(config), '--header', str(header)]
                subprocess.run(command, check=True)
                self.assertEqual(header.read_bytes(),
                                 b'#define APP_DISPLAY_NAME "Sample Launcher\'s"\n'
                                 b'#define APP_FILE_STEM "SampleLauncher"\n')
                before = header.stat().st_mtime_ns
                subprocess.run(command, check=True)
                self.assertEqual(header.stat().st_mtime_ns, before)

    def test_identity_rejects_unsafe_display_names_and_stems(self):
        for name in (r'Launch\Pad', 'Launch "Pad"', 'Launch %s', 'Launch @{b}', 'Launch $Pad'):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'APP_DISPLAY_NAME'):
                BUILDER.validate_product_values(name, 'SampleLauncher')
        for stem in ('Sample Launcher', '../SampleLauncher', 'Sample/Launcher'):
            with self.subTest(stem=stem), self.assertRaisesRegex(ValueError, 'APP_FILE_STEM'):
                BUILDER.validate_product_values('Sample Launcher', stem)

    def french_catalog_fixture(self):
        fver = iff_chunk(b'FVER', f'$VER: {self.file_stem}.catalog {self.version}.0\0'.encode('ascii'))
        lang = iff_chunk(b'LANG', b'fran\xe7ais\0')
        cset = iff_chunk(b'CSET', b'\0\0\0\x04' + bytes(28))
        ok = struct.pack('>II', self.messages['acknowledge.ok']['id'], 2) + b'OK\0\0'
        title = struct.pack('>II', self.messages['alert.title']['id'], 5) + b'Caf\xe9\0\0\0\0'
        year = struct.pack('>II', self.messages['details.year']['id'], 19) + b'Ann\xe9e - %ld (100%%)\0'
        return (fver, lang, cset), (ok, title, year)

    def test_formats_require_the_declared_c_conversions(self):
        year = self.messages['details.year']
        self.assertEqual(BUILDER.message_bytes('year', '%ld (100%%)', year, 'ascii'), b'%ld (100%%)')
        for text in ('%d', '%s', '%1$ld', '%*ld', '%llld', '%ld %d', '%ld %'):
            with self.subTest(text=text), self.assertRaisesRegex(ValueError, 'expected printf conversions'):
                BUILDER.message_bytes('year', text, year, 'ascii')

    def test_product_name_template_renders_from_the_product_configuration(self):
        source = BUILDER.read_json(ROOT / 'assets/catalogs/independent/messages.en.json')
        self.assertEqual(source['messages']['about.title']['text'], 'About {app_name}')
        _, rendered = BUILDER.load_english('Launcher')
        self.assertEqual(rendered['about.title']['text'], 'About Launcher')
        with mock.patch.dict('os.environ', {'APP_DISPLAY_NAME': 'Launcher', 'APP_FILE_STEM': 'Launcher'}):
            self.assertEqual(BUILDER.product_values(), ('Launcher', 'Launcher'))
            _, overridden = BUILDER.load_english()
            self.assertEqual(overridden['settings.title']['text'], 'Launcher Settings')

    def test_catalog_staging_uses_the_configured_file_stem(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            catalog = root / 'french' / 'Launcher.catalog'
            catalog.parent.mkdir()
            catalog.write_bytes(b'fixture')
            BUILDER.stage_catalogs(root / 'release', [catalog], self.languages, 'Launcher')
            native = self.languages['french']['native_name'].encode('iso-8859-1')
            staged = os.path.join(os.fsencode(root / 'release'), b'Catalogs', native, b'Launcher.catalog')
            with open(staged, 'rb') as stream:
                self.assertEqual(stream.read(), b'fixture')

    def test_translations_use_the_target_byte_encoding(self):
        title = self.messages['alert.title']
        encoding = self.languages['french']['encoding']
        self.assertEqual(BUILDER.message_bytes('title', 'Café', title, encoding), b'Caf\xe9')
        with self.assertRaisesRegex(ValueError, 'cannot encode'):
            BUILDER.message_bytes('title', 'Café — test', title, encoding)
        with self.assertRaisesRegex(ValueError, 'printable single-line'):
            BUILDER.message_bytes('title', 'Café\x00', title, encoding)

    def test_dismissal_cannot_add_gadgets_or_arguments(self):
        button = self.messages['acknowledge.ok']
        with self.assertRaisesRegex(ValueError, 'single requester button'):
            BUILDER.message_bytes('OK', 'OK|Cancel', button, 'ascii')
        with self.assertRaisesRegex(ValueError, 'expected printf conversions'):
            BUILDER.message_bytes('OK', 'OK %s', button, 'ascii')

    def unpack_english(self, packed, size, references=None):
        data = iter(packed[16:])
        bits = iter(())

        def bit():
            nonlocal bits
            value = next(bits, None)
            if value is None:
                bits = iter(f'{next(data):08b}')
                value = next(bits)
            return int(value)

        def number():
            value = 1
            while not bit():
                value = 2 * value + bit()
            return value

        decoded = bytearray()
        while len(decoded) < size:
            if not bit():
                index = sum(bit() << shift for shift in range(3, -1, -1))
                decoded.append(packed[index])
                continue
            code = next(data)
            if code < 128:
                decoded.append(code)
                continue
            distance = (number() - 1) * 128 + (code & 127) + 1
            length = number() + 2
            self.assertLessEqual(distance, min(4096, len(decoded)))
            self.assertLessEqual(length, 34)
            if references is not None:
                references.append((len(decoded), distance, length))
            for _ in range(length):
                decoded.append(decoded[-distance])
        self.assertEqual(len(decoded), size)
        self.assertIsNone(next(data, None))
        self.assertNotIn('1', bits)
        return bytes(decoded)

    def unpack_english_header(self, header):
        data = header.split('englishPacked[] =\n{', 1)[1].split('};', 1)[0]
        size = int(header.split('#define CATALOG_ENGLISH_SIZE ', 1)[1].split('u', 1)[0])
        return self.unpack_english(bytes(map(int, data.replace(',', ' ').split())), size)

    def test_english_encoding_handles_literals_and_reference_lengths(self):
        cases = (
            (b'', b''),
            (bytes(range(128)), None),
            (b'abcabc', b'\x00\x45\x82\xc0'),
            (b'\x01\x02\x03' * 2, b'\xfc\x01\x02\x03\x82'),
            (b'A' * 35, b'\x06\x80\x00\x40'),
            (b'A' * 36, None),
        )
        for raw, expected in cases:
            with self.subTest(raw=raw):
                packed = BUILDER.pack_english(raw)
                self.assertEqual(self.unpack_english(packed, len(raw)), raw)
                if expected is not None:
                    self.assertEqual(packed[16:], expected)
        with self.assertRaisesRegex(ValueError, 'seven-bit'):
            BUILDER.pack_english(b'\x80')

    def test_english_encoding_distance_boundaries(self):
        prefix = b'ABCDEFGHIJKLMNO'
        for distance in (127, 128, 129, 4096, 4097):
            with self.subTest(distance=distance):
                raw = prefix.ljust(distance, b'x') + prefix
                references = []
                packed = BUILDER.pack_english(raw)
                self.assertEqual(self.unpack_english(packed, len(raw), references), raw)
                self.assertEqual((distance, distance, len(prefix)) in references, distance <= 4096)

    def test_english_encoding_minimizes_total_cost(self):
        # A greedy reference to the first 'aaa' leaves two extra literals.
        raw = b'aaabaaaaa'
        references = []
        packed = BUILDER.pack_english(raw)
        self.assertEqual(self.unpack_english(packed, len(raw), references), raw)
        self.assertEqual(references, [(5, 1, 4)])

    def test_dense_english_pool_preserves_ids_and_usage(self):
        normal = BUILDER.generate_header(self.version, self.messages).decode('ascii')
        self.assertIn('#define CATALOG_FIRST_MESSAGE_ID 10000u', normal)
        self.assertNotIn('messageTable[]', normal)
        self.assertNotIn('messageIds[]', normal)
        by_id = {message['id']: message for message in self.messages.values()}
        for key, message in self.messages.items():
            slot = message['id'] - min(by_id) + 1
            self.assertIn(f'\t{BUILDER.message_symbol(key)} = {slot},', normal)
        entries = self.unpack_english_header(normal).split(b'\0')
        self.assertEqual(entries.pop(), b'')
        self.assertEqual(len(entries), max(by_id) - min(by_id) + 1)
        for number, entry in enumerate(entries, min(by_id)):
            message = by_id.get(number)
            if message:
                usage = 2 if message['printf'] else 3 if message.get('requester_button') else 1
                self.assertEqual(entry, bytes([usage]) + message['text'].encode('ascii'))
            else:
                self.assertEqual(entry, b'\x04')

    def test_sparse_english_pool_deduplicates_text_and_widens_ids_and_offsets(self):
        messages = {
            'sample.first': {'id': 1, 'text': 'x' * 16383, 'printf': []},
            'sample.second': {'id': 65536, 'text': 'Done', 'printf': []},
            'sample.third': {'id': 0x7fffffff, 'text': 'Done', 'printf': [], 'requester_button': True},
        }
        wide = BUILDER.generate_header(self.version, messages).decode('ascii')
        self.assertNotIn('CATALOG_FIRST_MESSAGE_ID', wide)
        self.assertIn('static const unsigned int messageIds[]', wide)
        self.assertIn('static const unsigned int messageTable[]', wide)
        pool = self.unpack_english_header(wide)
        self.assertEqual(pool, b'x' * 16383 + b'\0Done\0')
        self.assertIn('( 16384u << 2 ) | MESSAGE_PLAIN', wide)
        self.assertIn('( 16384u << 2 ) | MESSAGE_REQUESTER_BUTTON', wide)

    def test_csv_validation_message_fits_the_narrow_requester(self):
        # A600 640px Workbench with Topaz 8 needs room for the requester margins.
        key = 'game_edit.error.title_or_genre'
        limit = 70
        self.assertLessEqual(len(self.messages[key]['text'].encode('ascii')), limit)
        catalogs = ROOT / 'assets/catalogs/independent'
        for directory in ('drafts', 'translations'):
            for path in sorted((catalogs / directory).glob('*.json')):
                with self.subTest(translation=path.name):
                    _, messages = BUILDER.read_translation(path, self.messages, self.languages)
                    if key in messages:
                        self.assertLessEqual(len(messages[key]), limit)

    def test_invalid_flexcat_output_preserves_the_published_catalog(self):
        (fver, lang, cset), (ok, title, year) = self.french_catalog_fixture()
        metadata = fver + lang + cset
        entries = ok + title + year
        strs = iff_chunk(b'STRS', entries)
        good = catalog_form(metadata + strs)
        malformed = (
            ('FORM size', good + b'\0', 'FORM CTLG header or size'),
            ('header only', catalog_form(b''), 'FVER metadata'),
            ('partial chunk header', catalog_form(metadata + strs + b'STR'), 'truncated chunk header'),
            ('missing IFF padding', catalog_form(lang[:-1]), 'chunk boundary or padding'),
            ('nonzero IFF padding', good.replace(lang, lang[:-1] + b'!', 1), 'chunk boundary or padding'),
            ('overrunning chunk', catalog_form(metadata + strs[:-1]), 'chunk boundary or padding'),
            ('wrong FVER', catalog_form(fver.replace(b'.0\0', b'.1\0') + lang + cset + strs), 'FVER metadata'),
            ('wrong LANG', catalog_form(metadata.replace(b'fran\xe7ais', b'francais') + strs), 'LANG metadata'),
            ('wrong codeset', catalog_form(fver + lang + cset.replace(b'\x04', b'\x05') + strs), 'CSET metadata'),
            ('nonzero CSET reserved bytes', catalog_form(metadata[:-1] + b'\x01' + strs), 'CSET metadata'),
            ('duplicate chunk', catalog_form(metadata + strs + strs), 'duplicate chunk'),
            ('missing STRS chunk', catalog_form(metadata), 'missing the STRS chunk'),
            ('partial entry header', catalog_form(metadata + iff_chunk(b'STRS', entries + b'\0')),
             'truncated STRS entry header'),
            ('missing ID', catalog_form(metadata + iff_chunk(b'STRS', ok + year)), 'missing STRS ID'),
            ('unknown ID', catalog_form(metadata + iff_chunk(b'STRS', b'\0\0\0\x01' + entries[4:])),
             'unexpected or duplicate STRS ID'),
            ('duplicate ID', catalog_form(metadata + iff_chunk(b'STRS', entries + ok)),
             'unexpected or duplicate STRS ID'),
            ('wrong entry length', catalog_form(metadata + iff_chunk(b'STRS', ok[:7] + b'\x03' + entries[8:])),
             'incorrect STRS length or bytes'),
            ('bad requester bytes', good.replace(b'OK\0\0', b'|K\0\0', 1), 'incorrect STRS length or bytes'),
            ('bad printf bytes', good.replace(b'%ld', b'% d', 1), 'incorrect STRS length or bytes'),
            ('missing string terminator', good.replace(b'Caf\xe9\0', b'Caf\xe9!', 1),
             'incorrect STRS length or bytes'),
            ('nonzero string padding', good.replace(b'OK\0\0', b'OK\0!', 1), 'incorrect STRS length or bytes'),
            ('truncated entry bytes', catalog_form(metadata + iff_chunk(b'STRS', entries[:-1])),
             'incorrect STRS length or bytes'),
        )
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            translation = work / 'french.json'
            translation.write_text(json.dumps(dict(language='french', translator='Test', reviewer='Test',
                                                   messages=FRENCH_MESSAGES)), encoding='utf-8')
            fake_flexcat = work / 'flexcat'
            fake_flexcat.write_text('#!/bin/sh\ncp "$(dirname "$0")/fixture.catalog" "$4"\n',
                                    encoding='ascii')
            fake_flexcat.chmod(0o755)
            fixture = work / 'fixture.catalog'
            published = work / 'published.catalog'
            published.write_bytes(good)
            for case, data, diagnostic in malformed:
                with self.subTest(case=case):
                    fixture.write_bytes(data)
                    result = subprocess.run([sys.executable, str(ROOT / 'scripts/build-catalog.py'), 'catalog',
                                             '--reviewed', '--flexcat', str(fake_flexcat), str(translation),
                                             str(published)], capture_output=True, text=True)
                    self.assertEqual(result.returncode, 1, result.stderr)
                    self.assertIn(diagnostic, result.stderr)
                    self.assertEqual(published.read_bytes(), good)

    @unittest.skipUnless(shutil.which('flexcat'), 'FlexCat is available in the pinned toolchain images')
    def test_flexcat_preserves_metadata_and_sparse_translated_bytes(self):
        strings = {key: text.encode('iso-8859-1') for key, text in FRENCH_MESSAGES.items()}
        with tempfile.TemporaryDirectory() as directory:
            output = BUILDER.compile_catalog(Path(directory), self.version, self.messages, 'french',
                                             self.languages['french'], strings, 'flexcat')
            data = output.read_bytes()
        metadata, entries = self.french_catalog_fixture()
        self.assertEqual(data, catalog_form(b''.join(metadata) + iff_chunk(b'STRS', b''.join(entries))))

    @unittest.skipUnless(shutil.which('flexcat'), 'FlexCat is available in the pinned toolchain images')
    def test_flexcat_warnings_fail_the_build(self):
        with tempfile.TemporaryDirectory() as directory, self.assertRaises(subprocess.CalledProcessError):
            BUILDER.compile_catalog(Path(directory), self.version, self.messages, 'german',
                                    self.languages['german'], {'scan.status.drawer': b'Test %s'},
                                    'flexcat')


if __name__ == '__main__':
    unittest.main()
