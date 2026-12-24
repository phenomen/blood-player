#!/bin/sh
# Builds the Linux player into dist/linux.
set -eu
cd "$(dirname "$0")/.."
export PATH="$HOME/.blood/bin:$PATH" BLOOD_CC="$PWD/tools/cc-linux.sh"
[ -f .deps/wgpu-native/lib/libwgpu_native.so ] || tools/setup.sh
mkdir -p dist/linux
blood build app.main -o dist/linux/blood-player
cp -u .deps/wgpu-native/lib/libwgpu_native.so dist/linux/
