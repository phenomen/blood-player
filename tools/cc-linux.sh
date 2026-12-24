#!/bin/sh
# Clang wrapper: points Blood's native packages at the project-local wgpu-native (tools/setup-linux.sh).
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
wgpu="$root/.deps/wgpu-native"
exec clang -DUI_LINUX_HAS_WGPU=1 -I"$wgpu/include" -L"$wgpu/lib" "-Wl,-rpath,\$ORIGIN" "-Wl,-rpath,$wgpu/lib" "$@"
