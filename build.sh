#!/usr/bin/env bash
# Build LinApp-WS: the Go core (core/wacore) and the GTK4 GUI (build/linapp-ws).
set -euo pipefail

cd "$(dirname "$0")"

fail() {
    echo "error: $*" >&2
    exit 1
}

# --- Check tools -----------------------------------------------------------

command -v go >/dev/null 2>&1 || fail "Go not found in PATH.
Install Go 1.26 or newer from https://go.dev/dl/ (see core/go.mod for the
exact version), then re-run ./build.sh."

command -v cmake >/dev/null 2>&1 || fail "cmake not found in PATH.
Install it with ./setup_dev.sh (Arch: cmake, Debian/Ubuntu: cmake),
then re-run ./build.sh."

command -v pkg-config >/dev/null 2>&1 || fail "pkg-config not found in PATH.
Install it with ./setup_dev.sh (Arch: pkgconf, Debian/Ubuntu: pkg-config),
then re-run ./build.sh."

# --- Check GUI libraries ---------------------------------------------------

missing=""
for lib in gtk4 libadwaita-1 json-glib-1.0 gstreamer-1.0 gstreamer-video-1.0; do
    if ! pkg-config --exists "$lib" 2>/dev/null; then
        missing="$missing $lib"
    fi
done

if [ -n "$missing" ]; then
    fail "missing development libraries:$missing
Run ./setup_dev.sh to install them (Arch: gtk4 libadwaita gstreamer
gst-plugins-base; Debian/Ubuntu: libgtk-4-dev libadwaita-1-dev
libjson-glib-dev libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev),
then re-run ./build.sh."
fi

# --- Build the Go core -----------------------------------------------------

echo "==> Building core (wacore)..."
if [ ! -f core/go.mod ]; then
    fail "core/go.mod not found; is this a complete checkout of the repository?"
fi
(cd core && go build -o wacore .)

# --- Build the GUI ---------------------------------------------------------

echo "==> Building GUI (linapp-ws)..."
cmake -B build
cmake --build build

# --- Place the core next to the GUI binary ---------------------------------

cp core/wacore build/wacore

echo
echo "Build finished. Run it with:"
echo "    ./build/linapp-ws"
echo "Mock mode (fake data, no WhatsApp connection):"
echo "    LINAPP_MOCK=1 ./build/linapp-ws"
