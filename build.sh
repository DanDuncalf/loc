#!/usr/bin/env bash
#
# build.sh  —  Build LOC for WSL/Linux
#
# This script invokes `make` with sensible defaults.
# Usage:
#   ./build.sh            # builds loc and loc_service
#   ./build.sh test       # builds and runs all tests
#   ./build.sh clean      # clean build artifacts
#   ./build.sh tsan       # rebuild with ThreadSanitizer
#   ./build.sh help       # show make targets
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

# If a target is given, pass it through to make.
if [ $# -gt 0 ]; then
    exec make "$@"
fi

# Default: build release binaries.
echo "Building LOC for WSL/Linux..."
exec make
