"""Read the current product identity for fixture staging."""
import json
from pathlib import Path
import subprocess
import sys


BUILDER = Path(__file__).resolve().parents[2] / 'scripts/build-catalog.py'


def product_identity(config):
    name, stem = json.loads(subprocess.check_output(
        [sys.executable, str(BUILDER), 'identity', '--config', str(config)],
        text=True,
    ))
    return name, stem
