#!/usr/bin/env bash
# Build the renderer natively (g++, x86-64) in the directory given as $1. $2: aspMain.cpp, the
# audio microcode through RSPRecomp (upstream aspMain.us.toml; the same bytes as California Speed's).
set -e
D="$(cd "$(dirname "$0")/../.." && pwd)"; O="$1"; mkdir -p "$O/gen"; cp "$D"/RecompiledFuncs/funcs*.[ch] "$D/RecompiledFuncs/recomp_overlays.inl" "$O/gen/"
cd "$O"; I="-I$D/include -I$(dirname "$2")/../include -Igen"
for f in gen/funcs_*.c; do b=$(basename $f .c); [ $b.o -nt "$D/include/recomp.h" ] || echo "gcc -O1 -w -fno-strict-aliasing -ffunction-sections $I -c $f -o $b.o"; done | xargs -P 8 -I{} sh -c '{}'
g++ -std=c++20 -O2 -w -msse4.1 -fno-strict-aliasing $I -c "$2" -o asp.o
g++ -std=c++20 -O2 -w -msse4.1 -fno-strict-aliasing $I -c "$D/tools/music/render.cpp" -o render.o
g++ -no-pie -Wl,--gc-sections -Wl,--unresolved-symbols=ignore-all -o render render.o asp.o funcs_*.o -lm
