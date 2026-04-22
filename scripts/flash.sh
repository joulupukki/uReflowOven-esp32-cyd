#!/usr/bin/env bash
# Flash bootloader + partition table + app + SPIFFS over USB serial.
#   ./scripts/flash.sh            # build (if needed) and flash everything
#   PORT=/dev/tty.xxx ./scripts/flash.sh

set -euo pipefail
source "$(dirname "$0")/_env.sh"

cd "$PROJECT_DIR"

idf.py -p "$PORT" flash
