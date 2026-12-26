#!/bin/sh
# usage: sh tests/library223.sh bin/v32c++
# tests/223lib: C++ in several files, all listed and as a library (--mklib). Classes in different files have methods
# of the same name; one class is in two files; overloads and names in a namespace are in files of their own. A
# library gives the program the files it needs and no other. Self-checking: test_errors ends at 0.
V32=${1:-bin/v32c++}
CC=${CC:-cc}
T=${TMPDIR:-/tmp}/v32lib223.$$
D=tests/223lib
mkdir -p "$T" || exit 1
rc=0
fail() { echo "FAIL library223: $1"; rc=1; }
MEMBERS="$D/tile.cpp $D/map1.cpp $D/map2.cpp $D/shape.cpp $D/square.cpp $D/half.cpp $D/spark.cpp $D/pick1.cpp $D/pick2.cpp $D/unused.cpp"
"$V32" --mklib "$T/game.v32a" $MEMBERS >"$T/log" 2>&1 || { cat "$T/log"; fail "--mklib"; }
grep -q "defined in both" "$T/log" && { cat "$T/log"; fail "a duplicate that is none"; }
"$V32" --no-build-scripts --target=standard -o "$T/lib.c" $D/main.cpp "$T/game.v32a" >"$T/log" 2>&1 || { cat "$T/log"; fail "with the library"; }
"$V32" --no-build-scripts --target=standard -o "$T/all.c" $D/main.cpp $MEMBERS >"$T/log" 2>&1 || { cat "$T/log"; fail "with every file"; }
grep -q 'unused_function' "$T/lib.c" && fail "a file that nothing needs was linked"
grep -q 'nobody__void(void) *{\|nobody__void(void)$' "$T/lib.c" && fail "a file that nothing needs was linked (namespace)"
printf '#include "game.hpp"\nint Tile::draw() { return 0; }\nint pick(int b) { return b; }\n' >"$T/twice.cpp"
"$V32" --no-build-scripts -I $D -o "$T/bad.c" $D/main.cpp $MEMBERS "$T/twice.cpp" >"$T/log" 2>&1 && fail "two definitions were taken"
grep -q "multiple definition of 'Tile::draw'" "$T/log" || fail "no error for a method defined twice"
grep -q "multiple definition of 'pick'" "$T/log" || fail "no error for a function defined twice"
if command -v "$CC" >/dev/null 2>&1; then
    for f in lib all; do
        "$CC" -w -Dmain=real_main -c "$T/$f.c" -o "$T/$f.o" 2>"$T/log" && "$CC" tests/stddriver.c "$T/$f.o" -o "$T/$f.exe" 2>"$T/log" && "$T/$f.exe" || { cat "$T/log"; fail "$f.c"; }
    done
fi
rm -rf "$T"
[ $rc = 0 ] && echo "ok   library223"
exit $rc
