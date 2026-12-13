#!/bin/sh
# *****************************************************************************
#  tools/vircon32/check.sh — verify `make test` output with the REAL toolchain
#
#  Run after `make test` (the Makefile's `realcheck` target does both):
#
#   1. every out/NNprogram.c goes through the real Vircon32 C compiler,
#      assembler and ROM packer -- a transpile that "worked" but produced
#      C the real compiler rejects fails here;
#   2. every sample whose source declares `int test_errors` is a
#      self-checking program: its cartridge is booted headless in v32sim with the
#      standard BIOS and a fresh memory card, run until the CPU halts, and
#      the RAM word holding test_errors must read 0 (it starts at -1, so a
#      program that crashes or never reaches the end also fails). A sample
#      with a tests/NNsample.input next to it is played with that input
#      script -- see 119sample.
#
#  Needs tools/vircon32/bin (build-tools.sh) and a v32sim checkout (V32SIM_HOME, default ../v32sim, then ../v32sim.git).
#  Exit status: 0 if everything passed, 1 otherwise.
#
#  V32_CHECK_COMPILER=v32cc (the Makefile's `realcheck-v32cc`, after a `make test` with --target=v32cc) compiles
#  every program with v32cc (`$V32CC`, default v32cc on PATH: -S --target-compat=v32cxx) instead of the stock
#  compiler, and assembles it with v32as (`$V32AS`, default v32as on PATH; without one, v32cc --standard and the
#  stock assembler). The stock packer and BIOS are used either way. 137program is not run there: it checks that
#  `>>` of a signed value shifts LOGICALLY with --no-signed-shift, which is the stock compiler's `>>`, not v32cc's.
# *****************************************************************************

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
BIN="$HERE/bin"
OUT="$ROOT/out"

if [ ! -x "$BIN/compile" ] || [ ! -x "$BIN/assemble" ] || [ ! -x "$BIN/packrom" ]; then
    echo "check.sh: toolchain not built -- run tools/vircon32/build-tools.sh first" >&2
    exit 1
fi
# A toolchain without BUILD-INFO predates the current build-tools.sh (often one built before v32sim could be
# found); its compiler may not match what the tests expect, so refuse it rather than report a wall of failures.
if [ ! -f "$BIN/BUILD-INFO" ]; then
    echo "check.sh: $BIN was built by an older build-tools.sh (no BUILD-INFO) -- rebuild it with tools/vircon32/build-tools.sh" >&2
    exit 1
fi
CS_SRC=$(sed -n 's/^computersoftware=//p' "$BIN/BUILD-INFO")
CS_HEAD=$(sed -n 's/^head=//p' "$BIN/BUILD-INFO")
NOW=$(git -C "$CS_SRC" rev-parse HEAD 2>/dev/null || true)
if [ -n "$NOW" ] && [ "$CS_HEAD" != unknown ] && [ "$NOW" != "$CS_HEAD" ]; then
    echo "check.sh: warning: $CS_SRC moved to $NOW since the toolchain was built from $CS_HEAD -- rerun tools/vircon32/build-tools.sh" >&2
fi
echo "check.sh: toolchain $(sed -n 's/^compiler=//p' "$BIN/BUILD-INFO") from $CS_SRC"

V32CC_MODE=
SKIP_RUN=
case "${V32_CHECK_COMPILER:-stock}" in
    stock|compile) ;;
    v32cc)
        V32CC_MODE=1
        SKIP_RUN="137program"
        V32CC=${V32CC:-v32cc}
        command -v "$V32CC" > /dev/null 2>&1 || { echo "check.sh: no v32cc ($V32CC) -- set V32CC or PATH" >&2; exit 1; }
        V32AS=${V32AS:-v32as}
        if command -v "$V32AS" > /dev/null 2>&1; then V32CC_STD=; else V32AS=; V32CC_STD=--standard; fi
        echo "check.sh: compiling with $($V32CC --version 2>/dev/null | head -n 1), assembling with ${V32AS:-the stock assembler}"
        ;;
    *) echo "check.sh: V32_CHECK_COMPILER must be stock or v32cc" >&2; exit 1 ;;
esac

# compile_and_assemble NAME: out/NAME.c -> out/NAME.asm -> out/NAME.vbin
compile_and_assemble() {
    if [ -z "$V32CC_MODE" ]; then
        "$BIN/compile"  "$1.c"   -o "$1.asm"  > "$1.compile.log" 2>&1 &&
        "$BIN/assemble" "$1.asm" -o "$1.vbin" > "$1.asm.log"     2>&1
    elif [ -n "$V32AS" ]; then
        "$V32CC" -S --target-compat=v32cxx "$1.c" -o "$1.asm" > "$1.compile.log" 2>&1 &&
        "$V32AS" -c -o "$1.vbin" "$1.asm"                       > "$1.asm.log"     2>&1
    else
        "$V32CC" -S $V32CC_STD --target-compat=v32cxx "$1.c" -o "$1.asm" > "$1.compile.log" 2>&1 &&
        "$BIN/assemble" "$1.asm" -o "$1.vbin"                             > "$1.asm.log"     2>&1
    fi
}

failed=0
built=0
unpacked=0

# The --alloc=arena / --alloc=gc builds of the samples (tests/real_variants.txt: the same builds `make test` runs
# as standard C) are transpiled here, so they go through the stock compiler and the emulator like the rest.
variants=""
if [ -f "$ROOT/tests/real_variants.txt" ] && [ -x "$ROOT/bin/v32c++" ]; then
    while read -r vname vsrc vflags; do
        case "$vname" in ""|"#"*) continue;; esac
        vfile="$ROOT/tests/$vsrc.cpp"; [ -f "$vfile" ] || vfile="$ROOT/tests/$vsrc.c"
        # shellcheck disable=SC2086
        if ( cd "$ROOT" && bin/v32c++ --no-build-scripts ${V32CC_MODE:+--target=v32cc} $vflags -I . -o "out/${vname}program.c" "$vfile" > "out/${vname}program.txt" 2>&1 ); then
            variants="$variants $vname:$vsrc"
        else
            echo "FAIL (transpile) $vname -- see out/${vname}program.txt"
            failed=$((failed + 1))
        fi
    done < "$ROOT/tests/real_variants.txt"
fi

for c in "$OUT"/*program.c; do
    [ -e "$c" ] || continue
    n=$(basename "$c" .c)
    if ! ( cd "$OUT" && compile_and_assemble "$n" ); then
        echo "FAIL (toolchain) $n -- see out/$n.compile.log / out/$n.asm.log"
        failed=$((failed + 1))
        continue
    fi
    built=$((built + 1))
    # Packing also needs every #texture/#sound asset converted to
    # .vtex/.vsnd next to the XML. Test samples that declare assets don't
    # ship them, so a pack that fails ONLY for a missing asset is reported
    # but not counted as a failure; any other packer error is.
    # The XML holds bare file names (packrom resolves paths relative to the
    # XML), so it packs as is; the sed is a no-op kept for older XMLs.
    sed 's|<binary path="[^"]*/\([^"/]*\)"|<binary path="\1"|' "$OUT/$n.xml" > "$OUT/$n.pack.xml"
    if ! ( cd "$OUT" && "$BIN/packrom" "$n.pack.xml" -o "$n.v32" > "$n.pack.log" 2>&1 ); then
        if grep -q "cannot open \(texture\|sound\) file" "$OUT/$n.pack.log"; then
            unpacked=$((unpacked + 1))
        else
            echo "FAIL (packrom) $n -- see out/$n.pack.log"
            failed=$((failed + 1))
        fi
    fi
done
echo "real toolchain: $built program(s) compiled and assembled" \
     "($unpacked not packed: their #texture/#sound assets aren't in tests/); $failed failed"

# The self-checking programs run in v32sim (tools/v32sim-selfcheck.sh): halted within the frame limit and
# test_errors reads 0. A tests/NNsample.input beside a sample is played by it. V32SIM_HOME is the v32sim checkout
# (V32SIM overrides the binary); V32_ORACLE=1 runs them on the stock console logic instead.
if [ -z "$V32SIM_HOME" ]; then
    # ../v32sim beside this project, or ../v32sim.git for a checkout named after its repository
    PARENT=$(cd "$ROOT/.." 2>/dev/null && pwd)
    V32SIM_HOME=$PARENT/v32sim
    [ -f "$V32SIM_HOME/tools/v32sim-selfcheck.sh" ] || [ ! -f "$PARENT/v32sim.git/tools/v32sim-selfcheck.sh" ] ||
        V32SIM_HOME=$PARENT/v32sim.git
fi
SELF="$V32SIM_HOME/tools/v32sim-selfcheck.sh"
[ -f "$SELF" ] || { echo "check.sh: no v32sim at $V32SIM_HOME (set V32SIM_HOME)" >&2; exit 1; }
carts=""
for src in "$ROOT"/tests/*sample.cpp "$ROOT"/tests/*sample.c; do
    [ -e "$src" ] || continue
    grep -q "^int test_errors" "$src" || continue
    num=$(basename "$src" | sed 's/sample\.c\(pp\)\{0,1\}$//')
    n="${num}program"
    case " $SKIP_RUN " in *" $n "*) echo "skip $n (not meaningful with V32_CHECK_COMPILER=v32cc)"; continue;; esac
    if [ ! -e "$OUT/$n.v32" ]; then
        echo "FAIL (emulator) $n -- no cartridge built"
        failed=$((failed + 1))
        continue
    fi
    # the sample's input script (v32io-script.py, now v32sim's tools/) sits beside the cartridge
    [ -e "$ROOT/tests/${num}sample.input" ] && cp "$ROOT/tests/${num}sample.input" "$OUT/$n.input"
    carts="$carts $OUT/$n.v32"
done
for v in $variants; do
    vname=${v%%:*}; vsrc=${v#*:}
    n="${vname}program"
    if [ ! -e "$OUT/$n.v32" ]; then
        echo "FAIL (emulator) $n -- no cartridge built"
        failed=$((failed + 1))
        continue
    fi
    [ -e "$ROOT/tests/$vsrc.input" ] && cp "$ROOT/tests/$vsrc.input" "$OUT/$n.input"
    carts="$carts $OUT/$n.v32"
done
ran=$(echo $carts | wc -w)
if [ -n "$carts" ]; then
    # shellcheck disable=SC2086
    V32BIOS="$BIN/StandardBios.v32" sh "$SELF" -M -F "${V32_FRAMES:-6000}" ${V32_ORACLE:+--oracle} $carts || failed=$((failed + 1))
fi
echo "emulator: $ran self-checking program(s) run"

[ "$failed" -eq 0 ]
