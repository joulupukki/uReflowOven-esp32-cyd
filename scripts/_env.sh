#!/usr/bin/env bash
# Common setup sourced by the build/flash/monitor scripts.
# Sources ESP-IDF v5.4.1 and pins the target serial port.

set -euo pipefail

# Project root (parent of scripts/)
PROJECT_DIR="$(cd -- "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export PROJECT_DIR

# Override with PORT=... in the environment if needed.
PORT="${PORT:-/dev/tty.usbserial-21410}"
export PORT

IDF_EXPORT="${IDF_EXPORT:-$HOME/esp/v5.4.1/esp-idf/export.sh}"
if [[ ! -f "$IDF_EXPORT" ]]; then
    echo "ESP-IDF export.sh not found at $IDF_EXPORT" >&2
    echo "Set IDF_EXPORT=/path/to/esp-idf/export.sh to override." >&2
    exit 1
fi

# shellcheck disable=SC1090
source "$IDF_EXPORT" >/dev/null
