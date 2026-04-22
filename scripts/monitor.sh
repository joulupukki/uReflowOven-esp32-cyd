#!/usr/bin/env bash
# Attach the ESP-IDF serial monitor. Exit with Ctrl-]
#   ./scripts/monitor.sh

set -euo pipefail
source "$(dirname "$0")/_env.sh"

cd "$PROJECT_DIR"

idf.py -p "$PORT" monitor
