#!/bin/sh
# Output folders that do not exist yet are created: usage  tests/outdirs.sh <v32c++ binary>
#   -o, the cart XML, the -g debug map, the build scripts and --mklib all work in a fresh tree;
#   a plain file in the way of a folder still fails with the old message and a non-zero status.
set -eu
bin=${1:?usage: outdirs.sh <v32c++ binary>}
bin=$(cd "$(dirname "$bin")" && pwd)/$(basename "$bin")
src=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT INT TERM
fail() { echo "FAIL outdirs: $*" >&2; exit 1; }
cd "$t"
cp "$src/line_markers.cpp" a.cpp
"$bin" --no-build-scripts -g -o obj/x/a.c a.cpp >/dev/null 2>&1 || fail "-o into a missing folder"
[ -s obj/x/a.c ] || fail "obj/x/a.c not written"
[ -s obj/x/a.c.debug ] || fail "the -g debug map was not written into the created folder"
[ -s obj/x/a.xml ] || fail "the cart XML was not written into the created folder"
"$bin" --no-build-scripts -o deep/er/still/b.c a.cpp >/dev/null 2>&1 && [ -s deep/er/still/b.c ] || fail "several missing levels"
mkdir src; cp a.cpp src/a.cpp
"$bin" -o obj/z/a.c src/a.cpp >/dev/null 2>&1 || fail "the src/ + obj/ layout"
[ -s obj/z/a.c ] && [ -s obj/z/a.xml ] || fail "the src/ + obj/ layout: outputs missing"
"$bin" --no-build-scripts -c -o lib1/a.c a.cpp >/dev/null 2>&1 || fail "partial output"
"$bin" --mklib libs/out/l.v32a lib1/a.c >/dev/null 2>&1 || fail "--mklib into a missing folder"
[ -s libs/out/l.v32a ] || fail "libs/out/l.v32a not written"
: > afile
if "$bin" --no-build-scripts -o afile/o.c a.cpp >/dev/null 2>err; then fail "a file in the way of a folder accepted"; fi
grep -q "afile/o.c" err || fail "message when a file is in the way: $(cat err)"
echo "ok   outdirs"
