#!/bin/sh
# 20261129: --compiler=v32cc implies --assembler=v32as (unless one is named); #texture/#sound paths are
# relative to the source file; <v32/...> headers are found from a build tree (bin/ beside v32/).
# 20261204: --compiler-opt / --assembler-opt add options to the compile and assemble lines.
# usage: buildopts.sh BIN
BIN=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
HERE=$(pwd)
T=$(mktemp -d) || exit 1
trap 'rm -rf "$T"' EXIT
fail() { echo "FAIL buildopts: $1"; exit 1; }

# 2: the assembler follows the compiler
mkdir "$T/a" && cd "$T/a" || exit 1
printf 'int main() { return 0; }\n' > hello.cpp
"$BIN" --compiler=v32cc -o hello.c hello.cpp >/dev/null 2>&1 || fail "--compiler=v32cc"
grep -q '^need_tool v32as$' Make.sh || fail "--compiler=v32cc does not need v32as"
grep -q '^v32as -B -c hello.asm -o hello.vbin' Make.sh || fail "--compiler=v32cc does not assemble with v32as"
! grep -q '^assemble ' Make.sh || fail "--compiler=v32cc still calls assemble"
rm -f Make.sh Make.bat
"$BIN" --compiler=v32cc --assembler=assemble -o hello.c hello.cpp >/dev/null 2>&1 || fail "--assembler given"
grep -q '^assemble ' Make.sh || fail "an explicit --assembler was overridden"
rm -f Make.sh Make.bat
V32CXX_ASSEMBLER=myasm "$BIN" --compiler=v32cc -o hello.c hello.cpp >/dev/null 2>&1 || fail "env assembler"
grep -q '^myasm ' Make.sh || fail "\$V32CXX_ASSEMBLER was overridden"
rm -f Make.sh Make.bat
"$BIN" -o hello.c hello.cpp >/dev/null 2>&1
grep -q '^assemble ' Make.sh || fail "the default assembler changed"

# 2b: options for the compiler and the assembler, in order, quoted, on both builds; not on the v32c++ line
rm -f Make.sh Make.bat
"$BIN" --compiler=v32cc --compiler-opt=-O1 --compiler-opt --emit-hints --assembler-opt='-W x' -o hello.c hello.cpp >/dev/null 2>&1 || fail "--compiler-opt"
grep -q '^v32cc -S --target-compat=v32cxx -O1 --emit-hints hello.c -o hello.asm' Make.sh || fail "compiler options: $(grep '^v32cc' Make.sh)"
grep -q "^v32as -B -c '-W x' hello.asm -o hello.vbin" Make.sh || fail "assembler options: $(grep '^v32as' Make.sh)"
grep -q "^    v32as -B -c '-W x' helloOpt.asm" Make.sh || fail "assembler options, Opt build"
grep -q '^"\$V32CXX" --compiler=v32cc --no-build-scripts' Make.sh || fail "tool options on the v32c++ line: $(grep V32CXX Make.sh)"
tr -d '\r' < Make.bat | grep -q '^v32cc -S --target-compat=v32cxx -O1 --emit-hints hello.c -o hello.asm' || fail "compiler options in Make.bat"
tr -d '\r' < Make.bat | grep -q '^v32as -B -c "-W x" hello.asm' || fail "assembler options in Make.bat"

# 3: hint paths are relative to the source file
mkdir -p "$T/b/src" "$T/b/assets" && cd "$T/b" || exit 1
printf '#texture ship "../assets/ship.png"\n#sound boom "../assets/boom.wav"\nint main() { return 0; }\n' > src/main.cpp
"$BIN" -o obj/main.c src/main.cpp >/dev/null 2>&1 || fail "src layout"
grep -q '^"\$TEXCONV" assets/ship.png -o obj/ship.vtex' Make.sh || fail "texture path: $(grep TEXCONV Make.sh)"
grep -q '^"\$SNDCONV" assets/boom.wav -o obj/boom.vsnd' Make.sh || fail "sound path"
grep -q '<texture path="ship.vtex" />' obj/main.xml || fail "texture in the XML"
rm -f Make.sh Make.bat obj/*
"$BIN" --xml-preserve-paths -o obj/main.c src/main.cpp >/dev/null 2>&1 || fail "src layout, preserve"
grep -q '<texture path="assets/ship.vtex" />' main.xml || fail "preserved texture path: $(grep texture main.xml)"
grep -q '^"\$TEXCONV" assets/ship.png -o assets/ship.vtex' Make.sh || fail "preserved texture command"
# run from elsewhere: the same files
rm -f Make.sh Make.bat main*.xml obj/*
cd "$T" && "$BIN" --no-build-scripts -o b/obj/main.c b/src/main.cpp >/dev/null 2>&1
grep -q '<texture path="ship.vtex" />' b/obj/main.xml || fail "run from elsewhere"
# a flat project is unchanged
mkdir "$T/c" && cd "$T/c" || exit 1
printf '#texture ship "ship.png"\nint main() { return 0; }\n' > flat.cpp
"$BIN" -o flat.c flat.cpp >/dev/null 2>&1
grep -q '^"\$TEXCONV" ship.png -o ship.vtex' Make.sh || fail "flat project: $(grep TEXCONV Make.sh)"

# 8: a build tree: bin/v32c++ with v32/ above it
mkdir -p "$T/tree/bin" && cd "$T/tree" || exit 1
cp "$BIN" bin/v32c++
cp -r "$HERE/v32" v32
printf '#include <v32/math.hpp>\nint main(){return 0;}\n' > t.cpp
V32CXX_INCLUDE= bin/v32c++ --no-build-scripts -o t.c t.cpp > log 2>&1
if grep -q "cannot find #include" log || [ ! -s t.c ]; then cat log; fail "build tree headers"; fi

# 20261205: --build-scripts=sh,bat,make, --build-script-dir, -MD/-MF, other media through MEDIAtoVIRCON, the messages
# shared by the community tools.  The DevTools and the other programs are stubs here.
mkdir -p "$T/stub" "$T/d/src" "$T/d/inc" "$T/d/assets" && cd "$T/stub" || exit 1
cat > compile <<'STUB'
#!/bin/sh
echo "compile $*" >> "$STUBLOG"; while [ "$1" != -o ]; do shift; done; echo ASM > "$2"
STUB
cat > assemble <<'STUB'
#!/bin/sh
echo "assemble $*" >> "$STUBLOG"; while [ "$1" != -o ]; do shift; done; echo VBIN > "$2"
STUB
cat > packrom <<'STUB'
#!/bin/sh
echo "packrom $*" >> "$STUBLOG"; [ -f "$1" ] || exit 3
d=$(dirname "$1")
for f in $(sed -n 's/.*<[a-z]* path="\([^"]*\)".*/\1/p' "$1"); do [ -f "$d/$f" ] || { echo "packrom: missing $d/$f"; exit 4; }; done
while [ "$1" != -o ]; do shift; done; echo ROM > "$2"
STUB
cat > v32opt <<'STUB'
#!/bin/sh
echo "v32opt $*" >> "$STUBLOG"; [ -z "$OPTFAIL" ] || exit 1; cp "$2" "$4"
STUB
for c in png2vircon wav2vircon MEDIAtoVIRCON; do
  cat > $c <<STUB
#!/bin/sh
echo "$c \$*" >> "\$STUBLOG"; [ -f "\$1" ] || exit 3; echo OUT > "\$3"
STUB
done
chmod +x *
ln -s "$BIN" v32c++
STUBLOG=$T/stub.log; export STUBLOG
unset NO_OPT OPTFAIL V32OPT V32OPT_FLAGS V32CXX PACKROM PNG2VIRCON WAV2VIRCON MEDIACONV FORCE_MEDIACONV \
      V32CXX_ASSEMBLER V32CXX_COMPILER MAKEFLAGS MFLAGS MAKELEVEL
OLDPATH=$PATH; PATH=$T/stub:$PATH; export PATH
cd "$T/d" || exit 1
printf '#pragma once\nstatic const int N = 1;\n' > inc/n.hpp
printf '#include "n.hpp"\n#texture a "../assets/a.png"\n#texture b "../assets/a.jpg"\n#sound c "../assets/s.wav"\n#sound d "../assets/s.mp3"\nint main() { return N; }\n' > src/main.cpp
: > assets/a.png; : > assets/a.jpg; : > assets/s.wav; : > assets/s.mp3
v32c++ -I inc -o obj/main.c src/main.cpp >/dev/null 2>&1 || fail "media: transpile"
[ ! -f Makefile ] || fail "a Makefile without asking"
v32c++ -I inc --build-scripts=sh,bat,make --titleopt 'My Opt' -o obj/main.c src/main.cpp >/dev/null 2>err || fail "--build-scripts=sh,bat,make: $(cat err)"
[ -f Make.sh ] && [ -f Make.bat ] && [ -f Makefile ] || fail "three scripts"
grep -q '<texture path="a.vtex" />' obj/main.xml && grep -q '<texture path="a_2.vtex" />' obj/main.xml &&
  grep -q '<sound path="s_2.vsnd" />' obj/main.xml || fail "a.png and a.jpg collide: $(cat obj/main.xml)"
grep -q 'would both be' err || fail "no warning about the shared name"
grep -q 'title="My Opt"' obj/mainOpt.xml || fail "--titleopt"
! grep -q 'build-scripts=' Make.sh || fail "--build-scripts is repeated in Make.sh"
tr -d '\r' < Make.bat | grep -q '"%MEDIACONV%" assets\\a.jpg -o obj\\a_2.vtex' || fail "Make.bat: MEDIAtoVIRCON"
NOTE='note: v32opt not used -- skipping the optimized (Opt) build'
FAILED='warning: v32opt failed -- skipping the optimized (Opt) build'
grep -qF 'echo note: v32opt not used -- skipping the optimized ^(Opt^) build' Make.bat || fail "Make.bat: the note"
: > "$STUBLOG"; ./Make.sh > log 2>&1 || { cat log; fail "Make.sh"; }
[ -f bin/main.v32 ] && [ -f bin/mainOpt.v32 ] || fail "Make.sh: both cartridges"
grep -q '^png2vircon assets/a.png -o obj/a.vtex' "$STUBLOG" && grep -q '^MEDIAtoVIRCON assets/a.jpg -o obj/a_2.vtex' "$STUBLOG" &&
  grep -q '^wav2vircon assets/s.wav -o obj/s.vsnd' "$STUBLOG" && grep -q '^MEDIAtoVIRCON assets/s.mp3 -o obj/s_2.vsnd$' "$STUBLOG" ||
  { cat "$STUBLOG"; fail "Make.sh: the converters"; }
NO_OPT=1 ./Make.sh > log 2>&1 && grep -qxF "$NOTE" log && [ ! -f bin/mainOpt.v32 ] || fail "Make.sh: NO_OPT"
OPTFAIL=1 ./Make.sh > log 2>&1 && grep -qxF "$FAILED" log && [ -f bin/main.v32 ] && [ ! -f bin/mainOpt.v32 ] || fail "Make.sh: v32opt fails"
: > "$STUBLOG"; PNG2VIRCON=nosuchpng ./Make.sh > log 2>&1 && grep -q '^MEDIAtoVIRCON assets/a.png' "$STUBLOG" || fail "Make.sh: no png2vircon"
MEDIACONV=nosuchconv ./Make.sh > log 2>&1 && fail "Make.sh: a missing MEDIAtoVIRCON passed"
grep -qxF 'ERROR: nosuchconv is needed to convert media other than PNG and WAV, but was not found in PATH' log || fail "missing MEDIAtoVIRCON: $(cat log)"
if command -v make >/dev/null 2>&1; then
  make clean > log 2>&1; : > "$STUBLOG"; make > log 2>&1 && [ -f bin/main.v32 ] && [ -f bin/mainOpt.v32 ] || { cat log; fail "make"; }
  grep -q '^MEDIAtoVIRCON assets/s.mp3 -o obj/s_2.vsnd$' "$STUBLOG" || fail "make: the converters"
  grep -q 'inc/n.hpp' obj/main.d || fail "-MD: the included header: $(cat obj/main.d)"
  make > log 2>&1 && ! grep -q 'main\.cpp' log || fail "make: a second run transpiles again: $(cat log)"
  sleep 1; touch inc/n.hpp; make > log 2>&1 && grep -q 'main\.cpp' log || fail "make: a changed header"
  NO_OPT=1 make > log 2>&1 && grep -qxF "$NOTE" log && [ ! -f bin/mainOpt.v32 ] || fail "make: NO_OPT"
  OPTFAIL=1 make > log 2>&1 && grep -qxF "$FAILED" log && [ ! -f bin/mainOpt.v32 ] || fail "make: v32opt fails: $(cat log)"
  make clean > log 2>&1 && [ ! -f bin/main.v32 ] && [ ! -f obj/main.c ] && [ -f src/main.cpp ] && [ -f assets/a.png ] || fail "make clean"
  NO_OPT=1 make MEDIACONV=nosuchconv > log 2>&1 && fail "make: a missing MEDIAtoVIRCON passed"
  grep -q 'ERROR: nosuchconv is needed to convert media other than PNG and WAV' log || fail "make: missing MEDIAtoVIRCON message"
  # the run that writes the Makefile writes no dependency file: the first make must still learn the headers
  rm -rf obj bin Makefile; v32c++ -I inc --build-scripts=sh,make -o obj/main.c src/main.cpp >/dev/null 2>&1
  NO_OPT=1 make > log 2>&1 && grep -q 'main\.cpp' log || fail "the first make after generating: $(cat log)"
  sleep 1; touch inc/n.hpp; NO_OPT=1 make > log 2>&1 && grep -q 'main\.cpp' log || fail "make: a header touched after the first make: $(cat log)"
  sleep 1; printf '#pragma once\nstatic const int M = 2;\n' > inc/m.hpp; cp src/main.cpp main.keep; sed 's/#include "n.hpp"/#include "n.hpp"\n#include "m.hpp"/' main.keep > src/main.cpp
  NO_OPT=1 ./Make.sh > log 2>&1; NO_OPT=1 make > log 2>&1; sleep 1; touch inc/m.hpp; NO_OPT=1 make > log 2>&1 && grep -q 'main\.cpp' log || fail "make after Make.sh: a new header: $(cat log)"
  make clean > log 2>&1; [ ! -f obj/main.d ] && [ ! -f obj/main.d.made ] || fail "make clean: the dependency file and its stamp"
  cp main.keep src/main.cpp
fi
v32c++ --help > log 2>&1 && grep -q '^usage:' log && ! grep -q 'unrecognized' log || fail "--help: $(head -3 log)"
echo 'all:' > Makefile
v32c++ -I inc --build-scripts=make -o obj/main.c src/main.cpp >/dev/null 2>err && [ "$(cat Makefile)" = 'all:' ] &&
  grep -q 'Makefile exists and was not generated by v32c++' err || fail "a hand-written Makefile"
v32c++ -I inc --build-scripts=zsh -o obj/main.c src/main.cpp >/dev/null 2>err && fail "--build-scripts=zsh accepted"
grep -q "unknown build script format 'zsh' (use sh, bat and/or make)" err || fail "format message: $(cat err)"
v32c++ -I inc --build-scripts=sh --build-script-dir out/s -o obj/main.c src/main.cpp >/dev/null 2>&1 && [ -f out/s/Make.sh ] &&
  [ ! -f out/s/Make.bat ] || fail "--build-script-dir"
./out/s/Make.sh > log 2>&1 && [ -f out/s/bin/main.v32 ] || { cat log; fail "--build-script-dir: the script builds"; }
v32c++ -I inc --no-build-scripts -MF obj/deps.mk -o obj/main.c src/main.cpp >/dev/null 2>&1 &&
  grep -q '^obj/main.c: .*src/main.cpp' obj/deps.mk || fail "-MF"
rm -f Makefile
printf '#sound d "s.mp3"\n#texture a "a.png"\nvoid main() { }\nvoid error_handler() { }\n' > assets/bios.cpp; cp assets/s.mp3 assets/a.png . 2>/dev/null
cp assets/bios.cpp . && v32c++ -b --build-scripts=sh,make -o bios.c bios.cpp >/dev/null 2>err || fail "BIOS: $(cat err)"
grep -q '"\$MEDIACONV" s.mp3 -o s.vsnd --bios' Make.sh && grep -q 's.mp3 -o s.vsnd --bios' Makefile || fail "BIOS: --bios"
PATH=$OLDPATH; export PATH
echo "ok   buildopts"
