#!/usr/bin/env bash
# Install the system packages needed to build LinApp-WS on Arch Linux
# and Debian/Ubuntu. Go is not installed here on purpose: distro Go
# packages are often too old for core/go.mod, so install a current Go
# yourself from https://go.dev/dl/ (1.26 or newer).
set -euo pipefail

if [ -f /etc/arch-release ]; then
    echo "Arch Linux detected. Installing packages with pacman..."
    sudo pacman -S --needed \
        base-devel cmake pkgconf \
        gtk4 libadwaita \
        gstreamer gst-plugins-base gst-plugins-good gst-plugins-bad \
        pipewire
elif [ -f /etc/debian_version ]; then
    echo "Debian/Ubuntu detected. Installing packages with apt..."
    sudo apt update
    sudo apt install -y \
        build-essential cmake pkg-config \
        libgtk-4-dev libadwaita-1-dev libjson-glib-dev \
        libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev \
        gstreamer1.0-plugins-good gstreamer1.0-plugins-bad \
        gstreamer1.0-plugins-ugly \
        pipewire
else
    echo "error: distribution not recognized (expected Arch or Debian/Ubuntu)." >&2
    echo "Install these by hand: a C/C++ compiler, CMake, pkg-config," >&2
    echo "GTK4, libadwaita, json-glib and GStreamer development packages," >&2
    echo "GStreamer plugins (base/good/bad) and PipeWire." >&2
    exit 1
fi

echo
echo "System packages installed."
echo "You also need Go 1.26 or newer to build the core; this script does"
echo "not install it. Get it from https://go.dev/dl/ and make sure 'go'"
echo "is in your PATH, then run:"
echo "    ./build.sh"
