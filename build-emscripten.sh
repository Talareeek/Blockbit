
#!/usr/bin/env bash
set -euo pipefail

# --- Project paths -----------------------------------------------------

PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

EMSDK_DIR="$PROJECT_ROOT/emsdk"
BUILD_DIR="$PROJECT_ROOT/build-wasm"
OUT_DIR="$PROJECT_ROOT/build-emscripten"

SHELL_DIR="$PROJECT_ROOT/emscripten"
SHELL_FILE="$SHELL_DIR/shell.html"
COI_FILE="$SHELL_DIR/coi-serviceworker.js"

# --- 1. Install Emscripten SDK -----------------------------------------

if [ ! -f "$EMSDK_DIR/emsdk" ]; then
    echo "==> Downloading Emscripten SDK"
    git clone https://github.com/emscripten-core/emsdk.git "$EMSDK_DIR"
fi

echo "==> Installing Emscripten"

cd "$EMSDK_DIR"

./emsdk install latest
./emsdk activate latest

source "$EMSDK_DIR/emsdk_env.sh"

# --- 2. Verify compiler ------------------------------------------------

echo "==> Checking Emscripten compiler"

command -v emcc
command -v em++

emcc -v

# --- 3. Verify shell files ---------------------------------------------

if [ ! -f "$SHELL_FILE" ]; then
    echo "ERROR: Missing shell.html: $SHELL_FILE"
    exit 1
fi

if [ ! -f "$COI_FILE" ]; then
    echo "ERROR: Missing coi-serviceworker.js: $COI_FILE"
    exit 1
fi

# --- 4. Configure CMake ------------------------------------------------

echo "==> Cleaning previous CMake build"

rm -rf "$BUILD_DIR"

echo "==> Configuring Emscripten build"

emcmake cmake \
    -S "$PROJECT_ROOT" \
    -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE=Release

# --- 5. Build ----------------------------------------------------------

echo "==> Building Blockbit"

NPROC="$(command -v nproc >/dev/null && nproc || echo 2)"

cmake --build "$BUILD_DIR" -j"$NPROC"

# --- 6. Prepare output directory ---------------------------------------

echo "==> Preparing output directory"

rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR"

BIN_DIR="$BUILD_DIR/bin"

if [ ! -d "$BIN_DIR" ]; then
    echo "ERROR: Build output directory not found: $BIN_DIR"
    exit 1
fi

# --- 7. Copy generated application files -------------------------------

echo "==> Copying generated files"

find "$BIN_DIR" -type f \
    \( -name "*.html" \
       -o -name "*.js" \
       -o -name "*.wasm" \
       -o -name "*.data" \
       -o -name "*.worker.js" \
       -o -name "*.mem" \
       -o -name "*.json" \
       -o -name "*.png" \
       -o -name "*.jpg" \
       -o -name "*.svg" \
       -o -name "*.webp" \
       -o -name "*.bin" \
       -o -name "*.css" \
    \) \
    -exec cp {} "$OUT_DIR/" \;

# --- 8. Configure HTML entry point -------------------------------------

HTML_FILE="$(find "$BIN_DIR" -maxdepth 1 -type f -name "*.html" | head -n 1)"

if [ -z "$HTML_FILE" ]; then
    echo "ERROR: No generated HTML file found!"
    exit 1
fi

if [ "$(basename "$HTML_FILE")" != "index.html" ]; then
    cp "$HTML_FILE" "$OUT_DIR/index.html"
fi

# --- 9. Copy Cross-Origin Isolation service worker --------------------

echo "==> Installing COI service worker"

cp "$COI_FILE" "$OUT_DIR/coi-serviceworker.js"

# --- 10. Verify output -------------------------------------------------

echo
echo "==> Build output:"
find "$OUT_DIR" -maxdepth 1 -type f -printf '%f\n' | sort

if ! find "$OUT_DIR" -maxdepth 1 -name "*.wasm" -print -quit | grep -q .; then
    echo "ERROR: No WASM file found!"
    exit 1
fi

if ! find "$OUT_DIR" -maxdepth 1 -name "*.js" -print -quit | grep -q .; then
    echo "ERROR: No JavaScript file found!"
    exit 1
fi

echo
echo "========================================"
echo "        BLOCKBIT BUILD COMPLETE"
echo "========================================"
echo
echo "Output directory: $OUT_DIR"
echo
echo "Start local server:"
echo "python3 -m http.server --directory \"$OUT_DIR\" 8080"
echo
echo "Open: http://127.0.0.1:8080/"
echo
