"""Read the current product identity for fixture staging."""
import json
from pathlib import Path
import subprocess
import sys


BUILDER = Path(__file__).resolve().parents[2] / 'scripts/build-catalog.py'
ROOT = Path(__file__).resolve().parents[2]


def product_identity(config):
    name, stem = json.loads(subprocess.check_output(
        [sys.executable, str(BUILDER), 'identity', '--config', str(config)],
        text=True,
    ))
    return name, stem


APP_DISPLAY_NAME, APP_FILE_STEM = product_identity(ROOT / 'config/product.mk')
APP_PREFERENCES_FILE = 'whd-launcher.prefs'
APP_METADATA_FILE = 'game-metadata.txt'
APP_PREVIEW_FILE = f'{APP_FILE_STEM}.iff'
