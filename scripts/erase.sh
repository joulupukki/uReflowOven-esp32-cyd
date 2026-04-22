#!/usr/bin/env bash
# Erase the entire flash. Use when the device is in a wedged state, or
# before reflashing a device that had a different partition layout.
#   ./scripts/erase.sh

set -euo pipefail
source "$(dirname "$0")/_env.sh"

cd "$PROJECT_DIR"

idf.py -p "$PORT" erase-flash
