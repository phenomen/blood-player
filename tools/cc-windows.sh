#!/bin/sh
# Clang wrapper for building the Windows player on Linux, with mingw-w64's free headers and import libraries.
# Blood's own code keeps its MSVC target; the C code and the link use the GNU one. Both share the x64 ABI and ucrt.
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mingw="$root/.deps/mingw/usr/x86_64-w64-mingw32"
mode=link
for a in "$@"; do
    case $a in
        *.ll|*.bc|--version) exec clang "$@";;
        -c|-E|-M|-MM|-fsyntax-only) mode=c;;
    esac
done
n=$#
while [ "$n" -gt 0 ]; do
    a=$1; shift; n=$((n - 1))
    case $a in
        --target=x86_64-pc-windows-msvc) set -- "$@" --target=x86_64-w64-windows-gnu;;
        -fms-runtime-lib=*|-fuse-ld=*) ;;
        -Wl,/STACK:*) set -- "$@" "-Wl,--stack,${a#-Wl,/STACK:}";;
        -Wl,/*|-llegacy_stdio_definitions|-lmsvcrt|-lucrt|-lvcruntime) ;;
        *) set -- "$@" "$a";;
    esac
done
if [ $mode = c ]; then exec clang -isystem "$root/tools/mingw" -isystem "$mingw/include" "$@"; fi
rt="$root/.deps/mingw/rt.o"
[ "$rt" -nt "$root/tools/mingw/rt.S" ] || clang --target=x86_64-w64-windows-gnu -c -o "$rt" "$root/tools/mingw/rt.S" || exit 1
ld=$(command -v ld.lld) || {
    ld="$root/.deps/lld/usr/bin/ld.lld"
    export LD_LIBRARY_PATH="$root/.deps/lld/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
}
exec clang --ld-path="$ld" -nostdlib -L"$mingw/lib" "$mingw/lib/crt2.o" "$@" "$rt" "$root/assets/blood-player.res" \
    -Wl,--subsystem,windows -Wl,--gc-sections -Wl,--icf=safe -Wl,-s -Wl,--no-insert-timestamp -Wl,--start-group -lmingw32 -lmingwex -lucrt -lkernel32 -ladvapi32 -Wl,--end-group
