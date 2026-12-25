#!/bin/sh
# V32SYNTH (docs/SYNTH.md): `#tone NAME "file.tone"`.  usage  tests/synth.sh <v32c++ binary> [v32cc]
#   the bank is a ROM table, each wave one #sound (its number right after the program's own sounds), the WAVs are
#   written next to the .tone, -MD lists it, NAME_member names work, C input takes it too, two linked files share one
#   bank, errors name the .tone line; with v32cc, the generated C compiles for both targets.
set -eu
bin=${1:?usage: synth.sh <v32c++ binary> [v32cc]}
bin=$(cd "$(dirname "$bin")" && pwd)/$(basename "$bin")
cc=${2:-}
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT INT TERM
fail() { echo "FAIL synth: $*" >&2; exit 1; }
cd "$t"
mkdir music
cat > music/demo.tone <<'TONE'
tempo 120
instrument lead wave=pulse25 vol=0.6 adsr=1,8,0.6,10 vibrato=0.15,6,12
instrument bass wave=nestri vol=0.8 adsr=0,4,0.8,3
instrument hat  wave=noise vol=0.3 adsr=0,2,0,0 pitch=c8
song theme loop
1: @lead o4 l8 c e g >c<
2: @bass o2 l4 c g
3: @hat l8 [r c]2
end
instrument blip wave=square vol=0.6 adsr=0,4,0.7,4 slide=0.8
sfx coin
1: @blip o6 l32 b >e8
end
TONE
cat > a.cpp <<'SRC'
#sound beep "beep.wav"
#tone tunes "music/demo.tone"
#include "time.h"
void main()
{
    synth_play( tunes_theme );
    synth_sfx( tunes_coin );
    synth_note( 12, tunes_lead, 72, 30, 12 );
    while( true ) { synth_update(); end_frame(); }
}
SRC
"$bin" --no-build-scripts -MD -o a.c a.cpp >out.txt 2>&1 || fail "transpile: $(cat out.txt)"
grep -q '__v32_rom_v32synth_bank_tunes' a.c || fail "no ROM bank"
grep -q 'synth_update' a.c || fail "the player is missing"
[ "$(grep -c '<sound path=' a.xml)" = 5 ] || fail "the XML should list beep and 4 waves: $(grep '<sound' a.xml)"
grep -q '#define v32synth_nestri 1$' a.c && grep -q '#define v32synth_pulse25 3$' a.c || fail "the waves should be sounds 1.., after beep, in wave order"
# the bank: format 1, 4 instruments, offset 3, then the first instrument's sound (lead: pulse25, 3)
sed -n '/__v32_romd_v32synth_bank_tunes:"/,+4p' a.c | tr -d ' "' | tail -4 | tr '\n' ' ' | grep -q '^integer1 integer4 integer3 integer3 $' \
    || fail "bank header: $(sed -n '/__v32_romd_v32synth_bank_tunes:"/,+4p' a.c)"
for w in pulse25 nestri noise square; do [ -s music/v32synth_$w.wav ] || fail "music/v32synth_$w.wav not written"; done
[ ! -e music/v32synth_sine.wav ] || fail "a wave the file does not use was written"
grep -q 'demo.tone' a.d || fail "-MD does not list the .tone"

# the heights of the waves without jumps: word 19 of an instrument, past its low 16 bits (bass: nestri; not lead)
"$bin" --no-build-scripts -E a.cpp > pre.txt 2>/dev/null || true
[ "$(sed -n '/__v32_romd_v32synth_bank_tunes:"/,/^ *}/p' a.c | grep -c 'integer 533"')" -ge 1 ] || fail "no heights of nestri in the bank"

# the volumes of the groups and of a voice
printf '#tone tunes "music/demo.tone"\nvoid main() { synth_volume_music( 9 ); synth_volume_sfx( 7 ); synth_volume_voice( 2, 5 ); }\n' > vol.cpp
"$bin" --no-build-scripts -o vol.c vol.cpp >out.txt 2>&1 || fail "volumes: $(cat out.txt)"

# C input
cp a.cpp c.c
"$bin" --no-build-scripts -o c_out.c c.c >out.txt 2>&1 || fail "C input: $(cat out.txt)"
grep -q '__v32_rom_v32synth_bank_tunes' c_out.c || fail "C input: no bank"

# two files, one header: one bank, the names in both
cat > tones.hpp <<'SRC'
#pragma once
#tone tunes "music/demo.tone"
SRC
cat > m1.cpp <<'SRC'
#include "tones.hpp"
#include "time.h"
void jingle();
void main() { synth_play( tunes_theme ); jingle(); while( true ) { synth_update(); end_frame(); } }
SRC
cat > m2.cpp <<'SRC'
#tone tunes "music/demo.tone"
void jingle() { synth_sfx( tunes_coin ); }
SRC
"$bin" --no-build-scripts -o m.c m1.cpp m2.cpp >out.txt 2>&1 || fail "two files: $(cat out.txt)"
[ "$(grep -c '^const int \* __v32_rom_v32synth_bank_tunes(void)$' m.c)" = 1 ] || fail "two files: the bank should be defined once"
[ "$(grep -c '<sound path=' m.xml)" = 4 ] || fail "two files: 4 sounds expected"

# errors
printf 'tempo 120\ninstrument x wave=sine\nsong s\n1: @x o4 c j\nend\n' > music/bad.tone
printf '#tone bad "music/bad.tone"\nvoid main() { }\n' > bad.cpp
if "$bin" --no-build-scripts -o bad.c bad.cpp >err 2>&1; then fail "a bad .tone was taken"; fi
grep -q 'bad.tone:4: unexpected' err || fail "the error should name bad.tone:4: $(cat err)"
printf '#tone x "music/none.tone"\nvoid main() { }\n' > none.cpp
if "$bin" --no-build-scripts -o none.c none.cpp >err 2>&1; then fail "a missing .tone was taken"; fi
grep -q 'cannot find "music/none.tone"' err || fail "missing file message: $(cat err)"
printf '#tone "music/demo.tone"\nvoid main() { }\n' > noname.cpp
if "$bin" --no-build-scripts -o noname.c noname.cpp >err 2>&1; then fail "#tone without a name was taken"; fi
printf '#tone t "music/demo.tone"\n#tone t "music/bad.tone"\nvoid main() { }\n' > twice.cpp
if "$bin" --no-build-scripts -o twice.c twice.cpp >err 2>&1; then fail "one name for two files was taken"; fi

if [ -n "$cc" ]; then
    "$bin" --no-build-scripts --target=v32cc -o v.c a.cpp >/dev/null 2>&1 || fail "--target=v32cc"
    "$cc" -S --target-compat=v32cxx v.c -o v.asm >out.txt 2>&1 || fail "v32cc on --target=v32cc output: $(cat out.txt)"
    "$cc" --stock-mode -S a.c -o s.asm >out.txt 2>&1 || fail "v32cc --stock-mode on the stock output: $(cat out.txt)"
fi
echo "ok   synth"
