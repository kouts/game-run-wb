"""Check PO contexts and optionally look for unused catalog definitions."""
import argparse
from itertools import zip_longest
from pathlib import Path
import re
import sys


MESSAGE_NAME = r'MSG_[a-zA-Z0-9_]+'
CONTEXT = rf'(({MESSAGE_NAME}) \((0|[1-9][0-9]*)//\))'


def read_contexts(path, prefix, pattern):
    contexts, names, ids = [], set(), set()
    for line_number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        if not line.lstrip().startswith(prefix):
            continue
        match = pattern.fullmatch(line)
        if not match:
            sys.exit(f'{path}:{line_number}: expected an explicit MSG_NAME (id//) context')
        context, name, message_id = match.groups()
        if name in names or message_id in ids:
            sys.exit(f'{path}:{line_number}: duplicate message name or ID in {context}')
        contexts.append(context)
        names.add(name)
        ids.add(message_id)
    if not contexts:
        sys.exit(f'{path}: no message contexts found')
    return contexts


def check_unused_messages(source_dir, contexts):
    message_token = re.compile(rf'\b{MESSAGE_NAME}\b')
    used = set()
    for path in source_dir.rglob('*'):
        if path.suffix in ('.c', '.h') and path.is_file():
            used.update(message_token.findall(path.read_text(encoding='utf-8')))
    defined = {context.split()[0] for context in contexts}
    unused = defined - used
    if unused:
        sys.exit(f'Unused catalog messages: {", ".join(sorted(unused))}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('description', type=Path)
    parser.add_argument('translations', type=Path, nargs='*')
    parser.add_argument('--source-dir', type=Path, help='look for unused messages in C sources and headers')
    args = parser.parse_args()
    if not args.translations and args.source_dir is None:
        parser.error('provide a translation file or --source-dir')
    if args.source_dir is not None and not args.source_dir.is_dir():
        parser.error(f'not a source directory: {args.source_dir}')

    source = read_contexts(args.description, 'MSG_', re.compile(CONTEXT))
    po_context = re.compile(f'msgctxt "{CONTEXT}"')
    for translation in args.translations:
        translated = read_contexts(translation, 'msgctxt', po_context)
        for index, (expected, actual) in enumerate(zip_longest(source, translated)):
            if expected != actual:
                sys.exit(f'{translation}: message slot {index} expects {expected!r}, found {actual!r}. '
                         'Keep untranslated messages in catalog order with an empty msgstr.')
    if args.source_dir is not None:
        check_unused_messages(args.source_dir, source)


if __name__ == '__main__':
    main()
