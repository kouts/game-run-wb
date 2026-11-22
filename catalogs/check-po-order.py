"""Check that FlexCat's positional PO message IDs match the catalog description."""
from itertools import zip_longest
from pathlib import Path
import re
import sys


description, translation = map(Path, sys.argv[1:])
source_ids = re.findall(r'^(MSG_\w+) \(', description.read_text(encoding='utf-8'), re.MULTILINE)
translated_ids = re.findall(r'^msgctxt "(MSG_\w+) \(',
                            translation.read_text(encoding='utf-8'), re.MULTILINE)
for index, (expected, actual) in enumerate(zip_longest(source_ids, translated_ids)):
    if expected != actual:
        sys.exit(f'{translation}: message slot {index} expects {expected}, found {actual}. '
                 'Keep untranslated messages in catalog order with an empty msgstr.')
