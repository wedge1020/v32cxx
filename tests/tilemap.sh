#!/bin/sh
# #tilemap NAME "level.tmx" ["Layer"], and "ground.vmap" WIDTH [HEIGHT].  usage  tests/tilemap.sh <v32c++ binary> [v32cc]
#   for the stock compiler the map is a ROM table, for v32cc the line is passed on with the path from the output;
#   two linked files share one map, C input and --target=standard take it, -MD lists the .tmx, errors name the
#   hint's line; with v32cc, both outputs compile.
set -eu
bin=${1:?usage: tilemap.sh <v32c++ binary> [v32cc]}
bin=$(cd "$(dirname "$bin")" && pwd)/$(basename "$bin")
cc=${2:-}
maps=$(cd "$(dirname "$0")/maps" && pwd)
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT INT TERM
fail() { echo "FAIL tilemap: $*" >&2; exit 1; }
cd "$t"
mkdir maps src out
cp "$maps"/*.tmx maps/
cat > src/maps.hpp <<'SRC'
#pragma once
#tilemap MAP "../maps/level.tmx"
SRC
cat > src/main.cpp <<'SRC'
#include "maps.hpp"
int total();
void main() { int s = total() + MAP[1][0]; }
SRC
cat > src/sum.cpp <<'SRC'
#tilemap MAP "../maps/level.tmx"
#tilemap WALLS "../maps/level.tmx" "walls"
int total() { return MAP[2][MAP_WIDTH - 1] + WALLS[1][1]; }
SRC

"$bin" --no-build-scripts -x -MD -o out/a.c src/main.cpp src/sum.cpp >out.txt 2>&1 || fail "transpile: $(cat out.txt)"
grep -q 'flip marks dropped; 1 tiles \[-Wtilemap\]' out.txt || fail "no warning about the flipped tile: $(cat out.txt)"
[ "$(grep -c '^const int \* __v32_rom_MAP(void)$' out/a.c)" = 1 ] || fail "two files: one ROM table for MAP"
grep -q '"integer 14"' out/a.c || fail "no tiles in the ROM table"
if grep -q '^#tilemap' out/a.c; then fail "the stock compiler has no #tilemap"; fi
grep -q 'level.tmx' out/a.d || fail "-MD does not list the .tmx"

"$bin" --no-build-scripts -x --target=v32cc -o out/v.c src/main.cpp src/sum.cpp >out.txt 2>&1 || fail "--target=v32cc: $(cat out.txt)"
grep -q '^#tilemap MAP "../maps/level.tmx"$' out/v.c || fail "v32cc: no #tilemap line: $(grep tilemap out/v.c)"
grep -q '^#tilemap WALLS "../maps/level.tmx" "walls"$' out/v.c || fail "v32cc: the layer is lost"
if grep -q '__v32_rom_' out/v.c; then fail "v32cc: the numbers were copied"; fi

printf '#tilemap MAP "../maps/level.tmx"\nvoid main(void) { int *row = MAP[2]; int s = row[4]; }\n' > src/c.c
"$bin" --no-build-scripts -x -o out/c.c src/c.c >out.txt 2>&1 || fail "C input: $(cat out.txt)"
grep -q '__v32_rom_MAP' out/c.c || fail "C input: no ROM table"

"$bin" --target=standard -o out/s.c src/sum.cpp -c >out.txt 2>&1 || fail "--target=standard: $(cat out.txt)"
grep -q 'MAP\[3\]\[5\] = {{0, 1, 0, 3, 4}' out/s.c || fail "standard: the array: $(grep 'MAP\[3' out/s.c)"

# errors: the message, then the source
bad() {
    want=$1; shift
    printf '%s\n' "$@" 'void main() { }' > src/e.cpp
    if "$bin" --no-build-scripts -x -o out/e.c src/e.cpp >err 2>&1; then fail "taken: $*"; fi
    grep -q "$want" err || fail "expected '$want': $(cat err)"
}
bad 'e.cpp:1: error: #tilemap M: cannot find "../maps/none.tmx"' '#tilemap M "../maps/none.tmx"'
bad 'e.cpp:1: error: #tilemap M: .* has no layer "sky"; it has "ground", "walls"' '#tilemap M "../maps/level.tmx" "sky"'
bad 'e.cpp:1: error: #tilemap expects a name' '#tilemap "../maps/level.tmx"'
bad 'e.cpp:2: error: #tilemap M is already another file or layer' '#tilemap M "../maps/level.tmx"' '#tilemap M "../maps/level64.tmx"'
bad "cart hint name 'M' is already used" '#tilemap M "../maps/level.tmx"' '#texture M "m.png"'
printf 'not a map\n' > maps/bad.tmx
bad 'e.cpp:1: error: #tilemap M: ' '#tilemap M "../maps/bad.tmx"'

# .vmap: little-endian words, no size: 1 0 -1 5(flipped vertically) / 7 8 9 10
printf '\001\000\000\000\000\000\000\000\377\377\377\377\005\000\000\100\007\000\000\000\010\000\000\000\011\000\000\000\012\000\000\000' > maps/g.vmap
cp maps/g.vmap maps/h.VMap
cat > src/v.cpp <<'SRC'
#tilemap G "../maps/g.vmap" 4       // height worked out
#tilemap G "../maps/g.vmap" 4 2
#tilemap H "../maps/h.VMap" 2 4     /* given */
#if G_WIDTH != 4 || G_HEIGHT != 2 || H_WIDTH != 2 || H_HEIGHT != 4
#error size
#endif
#ifdef G_TILE_WIDTH
#error tile width
#endif
#ifdef G_TILE_HEIGHT
#error tile height
#endif
void main() { int s = G[1][G_WIDTH - 1] + H[3][1]; }
SRC
"$bin" --no-build-scripts -x -MD -o out/g.c src/v.cpp >out.txt 2>&1 || fail ".vmap: $(cat out.txt)"
grep -q 'flip marks dropped; 1 tiles \[-Wtilemap\]' out.txt || fail ".vmap: no warning about the flipped tile: $(cat out.txt)"
for n in '-1' '5' '10'; do grep -q "\"integer $n\"" out/g.c || fail ".vmap: no tile $n in the ROM table"; done
grep -q 'g.vmap' out/g.d && grep -q 'h.VMap' out/g.d || fail "-MD does not list the .vmap"
"$bin" --no-build-scripts -x --target=v32cc -o out/gv.c src/v.cpp >out.txt 2>&1 || fail ".vmap, --target=v32cc: $(cat out.txt)"
grep -q '^#tilemap G "../maps/g.vmap" 4 2$' out/gv.c || fail "v32cc: the size is lost: $(grep tilemap out/gv.c)"
grep -q '^#tilemap H "../maps/h.VMap" 2 4$' out/gv.c || fail "v32cc: the size is lost: $(grep tilemap out/gv.c)"
"$bin" --target=standard -o out/gs.c src/v.cpp -c >out.txt 2>&1 || fail ".vmap, --target=standard: $(cat out.txt)"
grep -q 'G\[2\]\[4\] = {{1, 0, (-1), 5}, {7, 8, 9, 10}}' out/gs.c || fail "standard: the .vmap array: $(grep 'G\[2' out/gs.c)"

bad 'e.cpp:1: error: #tilemap M: .*how wide.*has 8 tiles' '#tilemap M "../maps/g.vmap"'
bad 'e.cpp:1: error: #tilemap M: .*has 8 tiles, not rows of 3' '#tilemap M "../maps/g.vmap" 3'
bad 'e.cpp:1: error: #tilemap M: .*has 8 tiles, not 4 x 3' '#tilemap M "../maps/g.vmap" 4 3'
bad 'e.cpp:2: error: #tilemap M is already another file or size' '#tilemap M "../maps/g.vmap" 4' '#tilemap M "../maps/g.vmap" 2'
bad 'e.cpp:1: error: #tilemap: after a .vmap goes the size' '#tilemap M "../maps/g.vmap" "ground"'
bad 'e.cpp:2: error: #tilemap: after a .vmap goes the size' '#define W 4' '#tilemap M "../maps/g.vmap" W'
: > maps/empty.vmap
bad 'e.cpp:1: error: #tilemap M: .*is not a .vmap' '#tilemap M "../maps/empty.vmap" 4'
printf '12345' > maps/odd.vmap
bad 'e.cpp:1: error: #tilemap M: .*is not a .vmap' '#tilemap M "../maps/odd.vmap" 1'
bad 'e.cpp:1: error: #tilemap M: cannot find "../maps/none.vmap"' '#tilemap M "../maps/none.vmap" 4'

if [ -n "$cc" ]; then
    "$cc" -S --target-compat=v32cxx out/gv.c -o out/gv.asm >out.txt 2>&1 || fail "v32cc on --target=v32cc output (.vmap): $(cat out.txt)"
    "$cc" --stock-mode -S out/g.c -o out/gs.asm >out.txt 2>&1 || fail "v32cc --stock-mode on the stock output (.vmap): $(cat out.txt)"
    "$cc" -S --target-compat=v32cxx out/v.c -o out/v.asm >out.txt 2>&1 || fail "v32cc on --target=v32cc output: $(cat out.txt)"
    "$cc" --stock-mode -S out/a.c -o out/s.asm >out.txt 2>&1 || fail "v32cc --stock-mode on the stock output: $(cat out.txt)"
fi
echo "ok   tilemap"
