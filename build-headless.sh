#!/bin/bash
# Release build of just the headless dedicated server (target: BlockbitServer).
# No debug flags: BLOCKBIT_HEADLESS_STRIP=ON toggles -O3 + stripped -s linking
# in CMakeLists.txt. Does not touch the interactive Blockbit target.
#
# Dedicated server uses the same WebRTC transport as the client.

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build-headless"
PYTHON_VENV="${BUILD_DIR}/.venv"

RED='\033[0;31m'
GREEN='\033[0;32m'
BLUE='\033[0;34m'
NC='\033[0m'

print_status()  { echo -e "${BLUE}▶${NC} $1"; }
print_success() { echo -e "${GREEN}✓${NC} $1"; }
print_error()   { echo -e "${RED}✗${NC} $1" >&2; }

for cmd in cmake ninja; do
    if ! command -v "$cmd" &> /dev/null; then
        print_error "$cmd not found"
        echo "Install: sudo apt-get install $cmd"
        exit 1
    fi
done

mkdir -p "$BUILD_DIR"

# glad's CMake generator imports Jinja2. Keep that Python dependency inside
# this build directory instead of requiring a system-wide Python package.
if [ ! -x "${PYTHON_VENV}/bin/python" ]; then
    python3 -m venv "$PYTHON_VENV"
fi
if ! "${PYTHON_VENV}/bin/python" -c 'import jinja2' &> /dev/null; then
    "${PYTHON_VENV}/bin/python" -m pip install 'Jinja2>=2.7,<4.0'
fi

print_status "Configuring CMake (Release, headless-only)..."
cd "$BUILD_DIR"
cmake -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="${CC:-clang}" \
    -DCMAKE_CXX_COMPILER="${CXX:-clang++}" \
    -DPython_EXECUTABLE="${PYTHON_VENV}/bin/python" \
    -DFETCHCONTENT_FULLY_DISCONNECTED=OFF \
    -DFETCHCONTENT_UPDATES_DISCONNECTED=ON \
    -DBLOCKBIT_HEADLESS_STRIP=ON \
    "$SCRIPT_DIR"

print_status "Building BlockbitServer..."
# Named target: skips compilation of client-only sources entirely.
ninja BlockbitServer

cd - > /dev/null

print_success "Headless server built: ${BUILD_DIR}/bin/BlockbitServer"
