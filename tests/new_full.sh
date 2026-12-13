#!/bin/sh
# usage: sh tests/new_full.sh bin/v32c++
# tests/219full.cpp, built as standard C with the default --alloc=malloc and a
# malloc that fails from its 4th call on: the checked `new` must stop with exit
# status 1 and a message on stderr.
V32=${1:-bin/v32c++}
CC=${CC:-cc}
if ! command -v "$CC" >/dev/null 2>&1; then echo "skip new_full (no C compiler)"; exit 0; fi
T=${TMPDIR:-/tmp}/v32nf.$$
mkdir -p "$T" || exit 1
cat >"$T/fail.c" <<'EOC'
#include <stdlib.h>
static int calls = 0;
void *v32_fail_malloc(size_t n) { return ++calls > 3 ? NULL : malloc(n); }
EOC
rc=0
"$V32" --no-build-scripts --target=standard -I . -o "$T/p.c" tests/219full.cpp >"$T/log" 2>&1 || { cat "$T/log"; rm -rf "$T"; exit 1; }
if "$CC" -w -Dmain=real_main -Dmalloc=v32_fail_malloc -c "$T/p.c" -o "$T/p.o" 2>"$T/cc" &&
   "$CC" -w -c "$T/fail.c" -o "$T/fail.o" 2>>"$T/cc" && "$CC" tests/stddriver.c "$T/p.o" "$T/fail.o" -o "$T/p.exe"; then
    "$T/p.exe" >"$T/out" 2>"$T/err"
    st=$?
    if [ "$st" = 1 ] && grep -q "out of memory" "$T/err" && ! grep -q FAIL "$T/out"; then echo "ok   new_full"; else echo "FAIL new_full (status $st): $(cat "$T/err" "$T/out")"; rc=1; fi
else
    cat "$T/cc"; rc=1
fi
rm -rf "$T"
exit $rc
