#!/bin/sh
# Builds the browser version into dist/web. Serve that folder over HTTP.
set -eu
cd "$(dirname "$0")/.."
export PATH="$HOME/.blood/bin:$PATH"
if ! command -v wasm-ld >/dev/null 2>&1; then
    lld="$PWD/.deps/lld/usr"
    [ -x "$lld/bin/wasm-ld" ] || { tools/setup.sh; }
    export PATH="$lld/bin:$PATH" LD_LIBRARY_PATH="$lld/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
mkdir -p dist/web
blood build web --cdylib --target wasm32-unknown-unknown -o dist/web/surface.wasm
cp pkg/ui/web/js/abi.js pkg/ui/web/js/trap.js pkg/ui/web/js/host.js pkg/ui/web/js/window.js pkg/ui/web/js/render.js pkg/ui/web/js/editor.js dist/web/
cp web/www/* dist/web/
cp assets/GeistMono-Regular.woff2 assets/GeistMono-Bold.woff2 dist/web/
ls -l dist/web/surface.wasm
tools/credits.sh web
