#!/bin/bash
# Builds tools/pbref (the C++ reference printer) against the native CMake build in build/, then writes the reference
# outputs into Tests/ref. Run from anywhere; needs `cmake --build build` done first.
set -e
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root/build"
yy=$(find "$root/external" "$root/third_party" -name yyjson.h -not -path "*/build*" -printf "-I%h " 2>/dev/null | head -c 300)
libs=$(ls libpb_survival.a libpb_life.a libpb_world.a libpb_editor.a libpb_core.a libpb_yyjson.a 2>/dev/null | tr '\n' ' ')
c++ -std=c++20 -O2 -I"$root/src" $yy -o "$root/sbox/tools/pbref" "$root/sbox/tools/pbref.cpp" $libs -lpthread
cd "$root"
for mode in ${@:-$(sed -n "s/^  if (mode == \"\([a-z]*\)\").*/\1/p" "$root/sbox/tools/pbref.cpp")}; do "$root/sbox/tools/pbref" "$mode" > "$root/sbox/Tests/ref/$mode.txt"; done
echo "wrote $(ls "$root/sbox/Tests/ref" | tr '\n' ' ')"
