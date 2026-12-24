#!/bin/sh
# usage: sh tests/separate222.sh bin/v32c++
# tests/222sep: a program in two files, each transpiled by itself as standard C
# (list.cpp with -c, and with -g so its static local follows a #line marker),
# compiled and linked: delete runs a destructor only declared in the class,
# a range-for walks a class iterator, members return and assign *this.
# Self-checking: test_errors ends at 0.
V32=${1:-bin/v32c++}
CC=${CC:-cc}
if ! command -v "$CC" >/dev/null 2>&1; then echo "skip separate222 (no C compiler)"; exit 0; fi
T=${TMPDIR:-/tmp}/v32sep222.$$
mkdir -p "$T" || exit 1
rc=0
for f in list main; do
    c=-c; [ "$f" = main ] && c=
    "$V32" --no-build-scripts --target=standard -g $c -I tests/222sep -o "$T/$f.c" "tests/222sep/$f.cpp" >"$T/$f.log" 2>&1 ||
        { cat "$T/$f.log"; rc=1; }
    [ $rc = 0 ] && { "$CC" -w -Werror=incompatible-pointer-types -Werror=implicit-function-declaration -Dmain=real_main \
        -c "$T/$f.c" -o "$T/$f.o" 2>"$T/$f.cc" || { cat "$T/$f.cc"; rc=1; }; }
done
if [ $rc = 0 ]; then
    if "$CC" tests/stddriver.c "$T/list.o" "$T/main.o" -o "$T/p.exe" 2>"$T/ld" && "$T/p.exe"; then
        echo "ok   separate222"
    else
        cat "$T/ld"; echo "FAIL separate222"; rc=1
    fi
fi
rm -rf "$T"
exit $rc
