#!/bin/sh
# The native YuE2 CLI only. No server, browser UI, or models. Also works in Git Bash with MSVC.
set -eu
cd "$(dirname "$0")/.."
rev=6958f1ed508d9742451ae5e8a9ae75387ab5a8d5
case "$(uname -s)" in
    Linux) dest=dist/linux; exe=yue-synth; src=".deps/yue2-$rev";;
    MINGW*|MSYS*)
        dest=dist/windows; exe=yue-synth.exe
        # Leave room for MSBuild's nested Vulkan shader tracking files under MAX_PATH.
        src=".deps/yue2-$(printf '%.10s' "$rev")"
        ;;
    *) echo "Build yue-synth on Linux or Windows." >&2; exit 1;;
esac
mkdir -p "$dest"
if [ ! -e "$src/.git" ]; then
    git init -q "$src"
    git -C "$src" remote add origin https://github.com/ServeurpersoCom/yue2.cpp.git
fi
if ! git -C "$src" cat-file -e "$rev^{commit}" 2>/dev/null; then
    git -C "$src" fetch --depth 1 origin "$rev"
fi
git -C "$src" checkout -q --detach "$rev"
git -C "$src" submodule update --init --depth 1
if [ "$exe" = yue-synth.exe ]; then
    # The CLI opens argv paths with fopen. Keep non-ASCII Music and AppData paths in UTF-8.
    cp tools/yue-synth.manifest "$src/"
    if ! grep -q yue-synth.manifest "$src/CMakeLists.txt"; then
        printf '\ntarget_sources(yue-synth PRIVATE yue-synth.manifest)\n' >> "$src/CMakeLists.txt"
    fi
fi
cmake -S "$src" -B "$src/out" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
    -DGGML_NATIVE=OFF -DGGML_OPENMP=OFF "$@"
cmake --build "$src/out" --config Release --target yue-synth --parallel "${JOBS:-4}"
bin="$src/out/$exe"
if [ -f "$src/out/Release/$exe" ]; then bin="$src/out/Release/$exe"; fi
cp "$bin" "$dest/$exe"
{
    printf 'yue2.cpp\n\n'
    cat "$src/LICENSE"
    printf '\n\nggml (includes YaRN, Copyright (c) 2023 Jeffrey Quesnelle and Bowen Peng)\n\n'
    cat "$src/ggml/LICENSE"
    printf '\n\nyyjson\n\n'
    head -n 21 "$src/vendor/yyjson/yyjson.h"
    printf '\nminimp3\n\n'
    sed -n '3,8p' "$src/vendor/minimp3/minimp3.h"
    printf '\n'
    cat assets/Khronos-LICENSE.txt
} > "$dest/yue-synth-LICENSE.txt"
