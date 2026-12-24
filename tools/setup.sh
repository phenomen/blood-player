#!/bin/sh
# Fetches what the builds need into .deps, with pinned checksums. Nothing is installed on the system.
#   tools/setup.sh            for the Linux and web builds
#   tools/setup.sh windows    also what cross-building for Windows needs
set -eu
cd "$(dirname "$0")/.."
mkdir -p .deps
arch=https://archive.archlinux.org/packages

fetch() { # url sha256 file
    [ -f "$3" ] && echo "$2  $3" | sha256sum -c --quiet - 2>/dev/null && return
    echo "fetching ${1##*/}"
    curl -fsSL -o "$3.part" "$1"
    echo "$2  $3.part" | sha256sum -c --quiet - || { rm -f "$3.part"; echo "checksum mismatch: $1" >&2; exit 1; }
    mv "$3.part" "$3"
}

if [ ! -f .deps/wgpu-native/lib/libwgpu_native.so ]; then
    fetch https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-linux-x86_64-release.zip \
        95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a .deps/wgpu.zip
    mkdir -p .deps/wgpu-native
    bsdtar -xf .deps/wgpu.zip -C .deps/wgpu-native 2>/dev/null || unzip -qo .deps/wgpu.zip -d .deps/wgpu-native
    rm .deps/wgpu.zip
fi

if ! command -v wasm-ld >/dev/null 2>&1 && [ ! -x .deps/lld/usr/bin/wasm-ld ]; then
    # Arch's lld only runs beside the LLVM it was built with.
    [ -e /usr/lib/libLLVM.so.23.1 ] || { echo "Install your system's lld package (it provides wasm-ld and ld.lld)." >&2; exit 1; }
    fetch $arch/l/lld/lld-23.1.5-1-x86_64.pkg.tar.zst 48f8e5b8c14b30bfb8a22a67303b1fa4204535f0793a386432a57227d3d2ecb2 .deps/lld.tar.zst
    mkdir -p .deps/lld
    tar --zstd -xf .deps/lld.tar.zst -C .deps/lld usr
    rm .deps/lld.tar.zst
fi

if [ "${1:-}" = windows ] && [ ! -d .deps/mingw/usr/x86_64-w64-mingw32/include ]; then
    mkdir -p .deps/mingw
    fetch $arch/m/mingw-w64-headers/mingw-w64-headers-14.0.0-1-any.pkg.tar.zst 5b8d6e83aa5c3b456d96a12a4af51518ddd71600d66048ced4b34c0b40a3fb19 .deps/headers.tar.zst
    fetch $arch/m/mingw-w64-crt/mingw-w64-crt-14.0.0-1-any.pkg.tar.zst a809d9b6608235e5b693f1ebda97aa6c3539783c84509cb8db3306ef56ad0a4f .deps/crt.tar.zst
    for p in headers crt; do tar --zstd -xf .deps/$p.tar.zst -C .deps/mingw usr/x86_64-w64-mingw32; rm .deps/$p.tar.zst; done
fi
echo "ready"
