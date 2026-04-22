#!/usr/bin/env bash
# Build the firmware and the SPIFFS image.
#   ./scripts/build.sh            # incremental build
#   ./scripts/build.sh --clean    # fullclean + fresh build

set -euo pipefail
source "$(dirname "$0")/_env.sh"

cd "$PROJECT_DIR"

if [[ "${1:-}" == "--clean" ]]; then
    idf.py fullclean
fi

idf.py build
