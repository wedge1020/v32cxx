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
grep -q '^v32c++ --compiler=v32cc --no-build-scripts' Make.sh || fail "tool options on the v32c++ line: $(grep '^v32c++' Make.sh)"
tr -d '\r' < Make.bat | grep -q '^v32cc -S --target-compat=v32cxx -O1 --emit-hints hello.c -o hello.asm' || fail "compiler options in Make.bat"
tr -d '\r' < Make.bat | grep -q '^v32as -B -c "-W x" hello.asm' || fail "assembler options in Make.bat"

# 3: hint paths are relative to the source file
mkdir -p "$T/b/src" "$T/b/assets" && cd "$T/b" || exit 1
printf '#texture ship "../assets/ship.png"\n#sound boom "../assets/boom.wav"\nint main() { return 0; }\n' > src/main.cpp
"$BIN" -o obj/main.c src/main.cpp >/dev/null 2>&1 || fail "src layout"
grep -q '^png2vircon assets/ship.png -o obj/ship.vtex' Make.sh || fail "texture path: $(grep png2vircon Make.sh)"
grep -q '^wav2vircon assets/boom.wav -o obj/boom.vsnd' Make.sh || fail "sound path"
grep -q '<texture path="ship.vtex" />' obj/main.xml || fail "texture in the XML"
rm -f Make.sh Make.bat obj/*
"$BIN" --xml-preserve-paths -o obj/main.c src/main.cpp >/dev/null 2>&1 || fail "src layout, preserve"
grep -q '<texture path="assets/ship.vtex" />' main.xml || fail "preserved texture path: $(grep texture main.xml)"
grep -q '^png2vircon assets/ship.png -o assets/ship.vtex' Make.sh || fail "preserved texture command"
# run from elsewhere: the same files
rm -f Make.sh Make.bat main*.xml obj/*
cd "$T" && "$BIN" --no-build-scripts -o b/obj/main.c b/src/main.cpp >/dev/null 2>&1
grep -q '<texture path="ship.vtex" />' b/obj/main.xml || fail "run from elsewhere"
# a flat project is unchanged
mkdir "$T/c" && cd "$T/c" || exit 1
printf '#texture ship "ship.png"\nint main() { return 0; }\n' > flat.cpp
"$BIN" -o flat.c flat.cpp >/dev/null 2>&1
grep -q '^png2vircon ship.png -o ship.vtex' Make.sh || fail "flat project: $(grep png2vircon Make.sh)"

# 8: a build tree: bin/v32c++ with v32/ above it
mkdir -p "$T/tree/bin" && cd "$T/tree" || exit 1
cp "$BIN" bin/v32c++
cp -r "$HERE/v32" v32
printf '#include <v32/math.hpp>\nint main(){return 0;}\n' > t.cpp
V32CXX_INCLUDE= bin/v32c++ --no-build-scripts -o t.c t.cpp > log 2>&1
if grep -q "cannot find #include" log || [ ! -s t.c ]; then cat log; fail "build tree headers"; fi
echo "ok   buildopts"
