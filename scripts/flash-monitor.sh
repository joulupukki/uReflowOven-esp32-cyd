#!/usr/bin/env bash
# Build, flash, and immediately attach the serial monitor.
#   ./scripts/flash-monitor.sh

set -euo pipefail
source "$(dirname "$0")/_env.sh"

cd "$PROJECT_DIR"

idf.py -p "$PORT" flash monitor
