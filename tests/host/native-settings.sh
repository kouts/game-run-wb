#!/bin/sh
set -eu

cd "$(dirname "$0")/../.."
exec "${PYTHON:-python3}" tools/host-tests.py native-settings
