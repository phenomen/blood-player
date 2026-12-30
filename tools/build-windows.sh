#!/bin/sh
# Builds the Windows player on Linux into dist/windows.
set -eu
cd "$(dirname "$0")/.."
export PATH="$HOME/.blood/bin:$PATH" BLOOD_CC="$PWD/tools/cc-windows.sh"
[ -d .deps/mingw/usr/x86_64-w64-mingw32/include ] || tools/setup.sh windows
mkdir -p dist/windows
blood build app.main --target x86_64-pc-windows-msvc -o dist/windows/blood-player.exe
tools/credits.sh windows
