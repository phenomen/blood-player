#!/bin/sh
# Collect notices next to the built player. The optional yue-synth has its own license file.
set -eu
cd "$(dirname "$0")/.."
version=$(sed -n 's/.*toolchain: "\(.*\)".*/\1/p' workspace.blood)
blood="${BLOOD_HOME:-$HOME/.blood}/toolchains/v$version"
{
    cat CREDITS.md
    printf '\n\n## Blood\n\n'
    cat pkg/LICENSE
    if [ -f "$blood/THIRD-PARTY-NOTICES.md" ]; then
        cat "$blood/THIRD-PARTY-NOTICES.md" "$blood/UNICODE-LICENSE.txt"
    fi
    printf '\n\n## Geist Mono\n\n'
    cat assets/GeistMono-OFL.txt
    if [ "$1" != web ]; then
        printf '\n\n## MiniUPnPc\n\n'
        cat native/vendor/miniupnpc/LICENSE
    fi
    if [ "$1" = windows ]; then
        printf '\n\n## MinGW-w64\n\n'
        cat assets/mingw-w64-LICENSE.txt
    elif [ "$1" = linux ]; then
        printf '\n\n## wgpu-native\n\n'
        cat assets/wgpu-native-LICENSE.txt
        for file in pkg/ui/linux/third_party/*-protocol.c; do
            printf '\n\n## %s\n\n' "${file##*/}"
            sed '/^#include/,$d' "$file"
        done
    fi
} > "dist/$1/CREDITS.txt"
