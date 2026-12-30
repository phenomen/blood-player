#!/bin/sh
# Builds the Linux player into dist/linux.
set -eu
cd "$(dirname "$0")/.."
export PATH="$HOME/.blood/bin:$PATH" BLOOD_CC="$PWD/tools/cc-linux.sh"
[ -f .deps/wgpu-native/lib/libwgpu_native.so ] || tools/setup.sh
mkdir -p dist/linux
blood build app.main -o dist/linux/blood-player
# Without all the window system headers the toolkit still builds, but into a player that cannot open a window.
if grep -q "native window host unavailable" dist/linux/blood-player; then
    rm dist/linux/blood-player
    echo "Install the development files for wayland, xkbcommon and xcb (with randr), then build again." >&2
    exit 1
fi
cp -u .deps/wgpu-native/lib/libwgpu_native.so dist/linux/
tools/credits.sh linux
