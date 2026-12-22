#!/bin/sh
# usage: sh tests/separate.sh bin/v32c++
# tests/220sep: a program in four files, each transpiled by itself as standard C
# (the three without main with -c), compiled to objects and linked: references to
# methods defined in another file, constructors defined in another file (a global,
# `new`), a class only forward-declared, vtables owned by the file with the key
# function, and what C++ makes inline (bodies in the class, pure virtuals, the
# new/delete helpers) private to each file. Self-checking: test_errors ends at 0.
V32=${1:-bin/v32c++}
CC=${CC:-cc}
if ! command -v "$CC" >/dev/null 2>&1; then echo "skip separate (no C compiler)"; exit 0; fi
T=${TMPDIR:-/tmp}/v32sep.$$
mkdir -p "$T" || exit 1
rc=0
for f in vec ent main; do
    c=-c; [ "$f" = main ] && c=
    "$V32" --no-build-scripts --target=standard $c -I tests/220sep -o "$T/$f.c" "tests/220sep/$f.cpp" >"$T/$f.log" 2>&1 ||
        { cat "$T/$f.log"; rc=1; }
    [ $rc = 0 ] && { "$CC" -w -Werror=incompatible-pointer-types -Werror=implicit-function-declaration -Dmain=real_main \
        -c "$T/$f.c" -o "$T/$f.o" 2>"$T/$f.cc" || { cat "$T/$f.cc"; rc=1; }; }
done
if [ $rc = 0 ]; then
    if "$CC" tests/stddriver.c "$T/vec.o" "$T/ent.o" "$T/main.o" -o "$T/p.exe" 2>"$T/ld" && "$T/p.exe"; then
        echo "ok   separate"
    else
        cat "$T/ld"; echo "FAIL separate"; rc=1
    fi
fi
rm -rf "$T"
exit $rc
