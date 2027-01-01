<!-- {% raw %} -->
# v32c++ changes

## 20270101-release

- **`make release-build`** makes this system's release zip in `build/dist`, from a copy of the sources, and tries it out; **`make release-upload`** puts it
  into the release on GitHub with its checksum. Scripts: `scripts/release-build.sh`, `scripts/release-upload.sh`.
- `make archive` copies this version's release zips from `build/dist` to `../` before it cleans.
- Release workflow: the macOS zips are optional. They are made by a job of its own (`make release-build`) that the release does not wait for, and join the
  release when GitHub had a Mac; `with_macos` turns it off. When something else fails, the release is still made, as a draft whose text says what is missing.
- `make release-build` names its zip `v32cxx-...`; `make release-upload` and `make archive` take that name and the workflow's `v32c++-...`.
- Release workflow: a push that changes the workflow while a release is being built no longer makes its last step fail (403).
- Release workflow: the Haiku zip is made on R1/beta6. Haiku took the packages of R1/beta5 off its servers, so nothing could be installed there any more.

## 20261229-dev

- **`#tilemap NAME "ground.vmap" WIDTH [HEIGHT]`**: the directive now takes a `.vmap`, the converted map that
  `tiled2vircon` and `MEDIAtoVIRCON` write. The file holds only the tile numbers, so the width in tiles goes after it;
  the height is worked out, or checked if given. Used like a map from a `.tmx`, without `NAME_TILE_WIDTH` and
  `NAME_TILE_HEIGHT`. `-MD` lists the file. For v32cc the line is passed on with both numbers: that needs v32cc
  20261229-dev or later.
- `src/tmx.c` / `inc/tmx.h` (the reader shared by the v32 tools) read `.vmap` files.
- Tests: `tests/tilemap.sh`, `tests/221sample.cpp`.

## 20261227-dev

- **Fix: `make realcheck` and `make realcheck-v32cc` on a fresh tree.** They ran `make test` before building the stock toolchain
  into `tools/vircon32/bin`, so samples 98 and 201 were skipped for want of the SDK headers and the check then failed with
  "no cartridge built". The toolchain is built first now.
- Docs: the README counts are the current ones (249 programs compiled and assembled, 180 self-checking cartridges), and the
  Windows hint names MSYS2's UCRT64 shell, as MSYS2 is phasing out MINGW64 (all three languages).

## 20261226-dev

- **Fix: several C++ files on one command line.** Two classes with methods of the same name in different files
  (`Tile::draw()` in one, `Map::draw()` in another), and overloads of a function in different files, were refused with
  `multiple definition of 'draw'`. A method is now told apart by its class, a function by its parameters; what is
  really defined twice is still an error, and names the class (`src/link.c`).
- **Fix: `--mklib` libraries of C++ files.** Methods, and what is defined in a namespace, were not in the index, so a
  program using them did not link. The index has a new line, `c NAME`, for what several files may define parts of: a
  class that is needed brings in every member with some of its methods, by way of base classes, member objects and
  what methods return too. Remake libraries of C++ files with `--mklib`; those of C files stay as they were
  (`src/link.c`, `src/archive.c`). Test: `tests/library223.sh`, `tests/223lib`. `docs/C_INPUT.md` (en, es, fr).
- `src/v32synth.c` (the copy shared by the v32 tools): its MIDI importer follows tempo changes; nothing here uses it.

## 20261225-dev

- `src/v32synth.c` (the copy shared by the v32 tools) has a new MIDI importer; nothing here uses it.
- **Fix: the V32SYNTH player clicked.** A note that began while another sounded, a note that ended in the middle of
  its wave, and a large step of a short envelope made the sound jump, which was heard as crackling (HULLABAHUE's
  music). The player now starts a note, and moves a voice whose volume takes a large step, where its wave is as high
  as what was heard last, and lets a finished note run to the end of its wave. For `sine`, `triangle`, `nestri` and
  the soft waves; `saw`, the pulses and the noises are made of jumps and play as before.
- `v32/synth.hpp` is v32cc's `v32synth.h` again: `synth_volume_music`, `synth_volume_sfx` and `synth_volume_voice`
  were missing in it.
- `src/v32synth.c` puts 65 heights for each of these waves in the bank. `docs/SYNTH.md` (en, es, fr): "No clicks", the
  three functions, the costs. Test: `tests/synth.sh`.

## 20261224-dev

- **Tiled maps: `#tilemap NAME "level.tmx" ["Layer"]`**, the line v32cc takes. `NAME[y][x]` is a table in ROM, with
  `NAME_WIDTH`, `NAME_HEIGHT`, `NAME_TILE_WIDTH` and `NAME_TILE_HEIGHT`. With `--target=v32cc` the line is passed on to
  v32cc (20261224-dev or later); for the stock compiler the numbers are written into the generated C
  (`src/prescan.c`, `src/lower.c`, `src/codegen.c`). Works across linked files; flip marks are dropped with a warning
  (new kind `tilemap`). The reader is `src/tmx.c` / `inc/tmx.h`. Tests: `tests/tilemap.sh`, `tests/221sample.cpp`.
- Gaps found by building a data structures course (CSCS2320's Switchyard game) on v32c++, with every file transpiled
  by itself (`-c`) and linked as objects; `tests/222sep` and `tests/separate222.sh` cover them:
  - **Fix: `delete` of an object whose destructor is only declared in the class** (not virtual, defined in another
    file) ran no destructor: `v32_delete_Class` only called one with a body. It is called now whenever the output
    links objects, and so for `delete[]` and the arena's records (`src/codegen.c`, `src/lower.c`).
  - **Fix: `T b = a;` with a copy constructor declared in the class and defined in another file** copied the object
    word by word; it calls the copy constructor now, as a definition in the same file always did (`src/sema.c`).
  - **Fix: range-for over a class iterator** (`for (int id : train)` over a class whose `begin()` returns an object
    with `*`, `++` and `!=`) assumed a pointer iterator unless the element was `auto`. The iterator's type now comes
    from `begin()`; `end()` is asked for once, before the loop, into a variable of its own (as in C++), so an
    `operator!=` taking a reference gets an lvalue (`src/parser.y`).
  - **Fix: `*this` inside a member** of a class that has an `operator*` of its own called that operator; `*this` is
    the object (`src/sema.c`).
  - **Fix: a `static` local with `-g` and `-c`**: `static` came out before the `#line` marker of its declaration,
    which no C compiler takes (`src/codegen.c`).
- **Fix: the Windows build did not link.** `src/prescan.c` and `src/main.c` called `strndup()`, which MinGW's C
  library does not have; they use `compat_strndup()` now. Checked with a MinGW build under Wine: a program with two
  `.tmx` layers gives the same C as on Linux.

## 20261223-dev

- **Fix: integer constants above 0x7FFFFFFF where `long` has 32 bits** (every Windows build, 32-bit systems, WebAssembly): `0xF0000000`
  came out as `2147483647`, and so did binary and octal constants with the top bit set; `4294967296` and above, and `#if`
  arithmetic on such values, went wrong the same way. The lexer and the `#if` evaluator use `long long` now
  (`src/lexer.l`, `src/lexer.c`, `src/macro.c`, `src/prescan.c`). Output on 64-bit Linux and macOS is unchanged.

## 20261222-dev

Four gaps found by building a C++ course (CSCS1320's Lantern game) on v32c++:

- **Fix: `*this == o` inside a member** uses the class's own `operator==` (and any other operator with `*this` on
  the left: `*this + *this`, `*this < o`). Only the operators added for 20261124 had this; `==`, `!=`, `+` and the
  other older ones came out as a C struct comparison or sum, which no C compiler takes (`src/sema.c`,
  `resolve_operator_use`).
- **Operators called by name**: `operator==( o )` and `this->operator==( o )` inside a member, `a.operator+( b )`,
  `p->operator[]( 1 )` (`src/parser.y`, postfix expressions; no new grammar conflicts). They were a syntax error.
- **A C header's constant in an overloaded call**: an argument v32c++ has no type for (a `#define` or enumerator
  from a pass-through header such as `video.h`) rules out the candidates that take a class there, by value or by
  reference, since C cannot make one: `m.move( screen_width )` beside `move(int)` and `move(const V &)` is
  `move(int)`. Two scalar candidates (`int` beside `float`) still need a typed local, as before (`src/sema.c`).
- **The files of one program transpiled one at a time** and linked as objects (`-c` for all but the file with
  `main`, with `--target=v32cc` or `standard`), as `docs/C_INPUT.md`, *Transpiling the files one at a time*, describes:
  - a method declared in the file and defined in another gets its reference arguments as addresses (they were
    passed by value, with an "unlowered reference type" prototype); a constructor declared and defined elsewhere is
    called for a global or local object and by `new` (it was skipped), and so is a destructor (by `delete`, a
    derived class's destructor, a member's); a class only declared (`class Ent;`) gets `struct Ent;`, so an array of
    pointers to it compiles; a method only declared prints `const` on a const method's `this`;
  - a class's vtable is defined by the file that defines its key function and declared `extern` by the others; one
    with no key function is `static` in each `-c` file that makes one of its objects; a slot whose method is defined
    in another file points at it (it was 0, when the output links objects);
  - in a `-c` file, the methods written in a class, implicit members, pure virtuals' bodies and the `new`/`delete`
    helpers are `static` and written only when used; `extern int x;` stays `extern` (the file with `main` still defines what nothing defines, as a single program does).
  The files given together to one v32c++ run still make one program, and the stock target is unchanged.
- Tests: `tests/220sample.cpp` (self-checking, the first three), `tests/separate.sh` with `tests/220sep/` (a program
  in three files, built as standard C one file at a time, run with `tests/stddriver.c`; also checked by hand through
  v32cc, v32as and v32sim). The generated C of every other test is unchanged in the default, `--target=v32cc` and
  `--target=standard` modes; only the `-c` outputs (`*partial.c`) change, as described. `make realcheck-v32cc`:
  every self-checking cartridge passes (175).
- Docs: `docs/C_INPUT.md` (es, fr), the `-c` row of README (es, fr), `v32c++(1)` (es, fr), `docs/AGENTS.md`.

## 20261219-dev

- **Fix (V32SYNTH)**: a bracket ends an instrument's name. `[c @maj]2 d` and `@maj[c]2` were written out as `@majd` and `@majc` and refused as unknown instruments.
- **V32SYNTH: eight soft waves**: `wave=epiano`, `organ`, `strings`, `reed`, `flute`, `brass`, `marimba` and `choir`, mellower than `saw` and the pulses. They follow the old waves in the list, so every existing `.tone` file gives the same data. Documented in `docs/SYNTH.md` (en/es/fr). The same `v32synth.c` and `v32synth.h` as in v32lua 20261219-dev.

- **Docs: Spanish and French brought in line with the English.** README.es.md / README.fr.md: the `--xml-preserve-paths` clause on sources in `src/` (the XML goes in the parent when it has, or via `-o` gets, an `obj/`), the details of "Checking with the real toolchain", the option table and Installing in the English order, `game.c` / `v32c` names, inline code kept in English. `docs/C_INPUT.*`: sections in the English order and the missing details of the low-level helpers table. `docs/V32IO.*`: a missing code comment and "once attached and connected". `docs/VIRCON32_QUIRKS.*`: quirks 2, 14, 24 (French said the unsigned operations are done unsigned) and 29. No code changes.

## 20261218-dev

- **Docs: V32SYNTH in Spanish and French.** New `docs/SYNTH.es.md` and `docs/SYNTH.fr.md`, translated from
  `docs/SYNTH.md` (which gains its language-links line); README.es.md and README.fr.md gain the `#tone` section
  ("Música y efectos de sonido" / "Musique et effets sonores") and the SYNTH row of the documentation table; the Spanish
  and French `v32c++(1)` pages gain the `#tone` paragraph, pointing at the translated document. Code, commands and
  identifiers are kept as they are. No code changes.

## 20261217-dev

- **`#tone NAME "file.tone"`: V32SYNTH** (`src/prescan.c`, `src/v32synth.c`, `inc/v32synth.h`, `v32/synth.hpp`,
  [`docs/SYNTH.md`](docs/SYNTH.md)), the tone synth shared with v32lua, v32cc, V32BASIC and v32as. The directive reads
  the `.tone` file (instruments, songs and sound effects in MML) and stands for: `#include "v32/synth.hpp"` (the player),
  one `#sound v32synth_<wave>` per waveform not added yet (the WAV written next to the `.tone`), the bank as
  `const int v32synth_bank_NAME[] __attribute__((rom))`, and `#define NAME_<song|sfx|instrument>`. Line markers and
  `-MD` name the `.tone`; its errors name its line. With several linked files the bank is defined once and the names in
  each file. C++ and C input, both targets: the audio of a test song with effects and volume changes is the same,
  sample for sample, as v32lua's and v32cc's (default target checked through `v32cc --stock-mode`). 1,280 cycles a
  frame on average for 7 voices and effects.
- `src/v32synth.c` and `inc/v32synth.h` are v32lua's V32SYNTH core, unchanged; the binary links `-lm`.
- Test `tests/synth.sh` (in `make test`; with `V32CC=` it also compiles the output for both targets). Programs without
  `#tone` transpile to the same C as before (158 of the samples compared).

- **Default v32io ports: keyboard on gamepad 3, mouse on gamepad 4** (port ids 2 and 3; they were gamepad 2, and
  gamepad 3 for a mouse beside a keyboard), which leaves gamepads 1 and 2 for ordinary gamepads. The rogue demo's
  default is `ROGUE_KBD_PORT` in `demos/c/rogue/v32/title.c` (`make KBD_PORT=1` gives the old port); its KEYBOARD page
  names the new one, and `make kbdcheck` puts v32sim's keyboard on `KBD_PORT` when that is set. The `demos/cxx/v32io`
  examples and `glyphs.actions` follow. No library default changes: `v32::Keyboard`, `v32::Mouse` and
  `v32term_kbd_attach` still take the port from the program.
- Docs: README, `docs/V32IO.md`, `v32c++(1)`, `keyboard.hpp(3v32)`, `mouse.hpp(3v32)`, `v32io.hpp(3v32)` and
  `v32term(3v32)` use the new ports, with es/fr.

## 20261213-dev

- **A `new` that finds no memory stops with a message** (`src/codegen.c`, `src/generic.c`, `src/main.c`). Under the
  default `--alloc=malloc`, `new`, `new[]` and the `std::vector` buffers call `__v32_new_alloc`, which stops the
  program with "OUT OF MEMORY (new)" on the screen (stderr and exit status 1 in standard C) when `malloc` returns
  `NULL`, instead of handing the `NULL` on. It asks for at least one word, so `new T[0]` stays a valid pointer (the
  SDK's `malloc(0)` is `NULL`). The two functions, and `video.h`, are only in a program that allocates.
  `--no-new-check` gives the old output. Tests: `tests/219full.cpp`, `tests/new_full.sh`.
- **`--target=v32cc`: Vircon32 C written for v32cc** (`src/main.c`, `src/lower.c`, `inc/driver.h`). v32cc shifts `int`
  arithmetically and compares and divides `unsigned` as unsigned, so this target drops the `__v32_sar`,
  `__v32_udiv`/`__v32_umod` and sign-flip rewrites the stock compiler needs and puts an `(unsigned)` cast on the operands
  of an unsigned `>>`, `<`, `>`, `<=`, `>=`, `/` or `%` instead; `>>=`, `/=` and `%=` on an unsigned target become
  `x = (unsigned)x op y`. Everything else is `--target=vircon32`. `--compiler=v32cc` (or a `V32CXX_COMPILER` starting
  with `v32cc`) implies it unless a `--target` is given. Before this, two self-checks failed through v32cc (138, 167).
- **`make realcheck-v32cc`**: `make test` with `--target=v32cc`, then `V32_CHECK_COMPILER=v32cc
  tools/vircon32/check.sh`, which compiles every program with `v32cc -S` and assembles it with `v32as` (`V32CC`,
  `V32AS`; the stock `assemble --standard` when `v32as` is missing) before packing and booting it as `make realcheck`
  does. `137program`, a stock-compiler quirk test, is skipped there.
- **A v32io v32kbd keyboard in the C library** (`libc/v32term.h`, `libc/v32term.c`): `v32term_kbd_attach`,
  `v32term_kbd_port`, `v32term_kbd_connected`, `v32term_kbd_getc`, `v32term_kbd_pending`, `v32term_kbd_flush`,
  `v32term_kbd_down`, and `V32KBD_UP`/`DOWN`/`LEFT`/`RIGHT`, `V32KBD_F(n)`, `V32KBD_SHIFTED`. It probes once a frame from
  `v32term_flush`/`v32term_frame`, queues 64 keys and follows codepage prefixes. With a keyboard attached and connected,
  the default `v32term_key_source` takes typed keys and opens the on-screen keyboard only on a gamepad press;
  `v32_exit`'s prompt also takes Enter. Nothing changes for a program that never attaches one.
- **The rogue demo plays from a keyboard** (`demos/c/rogue`): Rogue's own commands typed directly, arrows move (shift
  runs), menus take arrows, Enter, Esc and the listed letters, text prompts take typed text, and the title screen,
  instructions (a new KEYBOARD page) and save slots work from the keyboard. The gamepad works as before, alone or
  mixed. Port 1 by default, `make KBD_PORT=N` for another; `make kbdcheck` plays four scripted v32sim sessions
  (`tests/keyboard.cmd`, `keyboard-save.cmd`, `gamepad.cmd`, `mixed.cmd`).
- Docs: README (memory management now says plainly that the default `new`/`delete` frees through `malloc`/`free`;
  `--target=v32cc`; `make realcheck-v32cc`; the C keyboard reader), `docs/V32IO.md`, `docs/C_INPUT.md`,
  `docs/AGENTS.md`, `v32c++(1)`, `v32term(3v32)`, with es/fr.

## 20261205-dev

- **Fix: a `const` pointer is printed `T * const`, not `const T *`** (`src/codegen.c`). `std::vector<T *>::push_back(const T_elem &)` became `const struct Node * *`, a pointer to a pointer to *const* Node, so the call with a `struct Node **` failed with `-Wincompatible-pointer-types`: a warning in gcc 13, an error from gcc 14 (the `make test` run of `182sample --alloc=gc` on the release runner). It is now `struct Node * const *`. The Vircon32 target gets no `const` there. `tests/std_run.sh` compiles with `-Werror=incompatible-pointer-types` and `-Werror=implicit-function-declaration` now, so an older gcc catches the same thing.
- **Fix: `c ? &derivedA : &derivedB` stored in a pointer to the common base** (`tests/214sample.cpp`) emitted `(Base *)(c ? &a : &b)`: the conditional itself mixes two unrelated pointer types, which gcc 14 rejects (`pointer type mismatch in conditional expression`); gcc 13 accepted it. Each arm is cast to the base pointer now (`src/codegen.c`, `AST_CAST` over a conditional). Found by the "Test Against the Vircon32 Toolchain" job; gcc 13 here does not report it, so the test is not able to catch it locally.
- **Release workflow:** the macOS x86_64 build (cross-compiled on the Apple silicon runner, and slow to get one) is optional like OpenBSD and Haiku: a failure does not stop the release, and the release text says it is there when it built.

- **Makefile: the first `make` learns the included files.** The run that writes the `Makefile` writes no dependency file, so the first `make` took the output as current and a changed include went unnoticed. The compile rule now touches a stamp (`NAME.d.made`), and `make` compiles again whenever something else wrote the output last (the generating run, `Make.sh`, a command typed by hand).
- `--help` prints the usage and exits 0 (it printed "unrecognized option" first).
- **`--build-scripts[=sh,bat,make]`** chooses the build scripts; `make` writes a GNU `Makefile` that rebuilds what
  changed (sources, headers, libraries) and has a `clean` target. The default is still `sh,bat` with the XML.
  **`--build-script-dir=DIR`** puts them elsewhere; **`-MD` / `-MF FILE`** write a make dependency file;
  `--titleopt` is accepted as well as `--title-opt`.
- **MEDIAtoVIRCON in the asset conversion.** PNG and WAV are converted by `png2vircon` and `wav2vircon` as before;
  MEDIAtoVIRCON stands in when the stock converter is not found (`FORCE_MEDIACONV=1`: always). Other media (`.jpg`,
  `.gif`, `.bmp`, `.tga`, `.webp`, `.mp3`, `.ogg`, `.flac`, ...) are converted by it; `MEDIACONV` names the program. In
  a BIOS build the sounds it converts get `--bios`. A project with only PNG and WAV does not need it.
- **The same messages in every tool's scripts**: `note: v32opt not used -- skipping the optimized (Opt) build`,
  `warning: v32opt failed -- skipping the optimized (Opt) build`, `warning: the optimized code did not assemble --
  skipping the optimized (Opt) build`, `warning: the optimized cartridge was not packed`, `ERROR: NAME is needed to
  build, but was not found in PATH`, `ERROR: NAME is needed to convert media other than PNG and WAV, but was not found
  in PATH`. The shared part of the generators is `v32build.h`, the same file in v32as, v32cc, v32c++ and v32lua.
- **Media paths.** A `.jpg` (and the like) used to be given to `png2vircon`, which cannot read it. Two assets that
  would become the same converted file are now told apart (by folder, else `_2`, `_3`, with a warning) instead of
  sharing it.
- **`Make.sh` and `Make.bat`** take `V32CXX`, `PACKROM`, `PNG2VIRCON` and `WAV2VIRCON`.
- `src/buildscript.c`, `inc/buildscript.h`, `inc/v32build.h`, `src/cartxml.c`, `src/prescan.c`, `src/main.c`; `--help`,
  README and man pages (en/es/fr). Tests: `tests/buildopts.sh`, `tests/debug_flow.sh`, tests 146 and 149 in the
  Makefile.

## 20261204-dev

From the v32opt tutorial of v32ref: the generated scripts handle the optimized twin as v32as's, v32cc's and v32lua's do.

- **`NO_OPT`, `V32OPT` and `V32OPT_FLAGS` in `Make.sh` and `Make.bat`.** The scripts ran `v32opt -O3` by name whenever
  it was on the `PATH`. Now `NO_OPT` (any value) skips the optimized build, `V32OPT` names the optimizer (default
  `v32opt`) and `V32OPT_FLAGS` its options (default `-O3`): `V32OPT_FLAGS=-Os ./Make.sh`. Without them the scripts
  build what they built before.
- **A failed optimized build no longer fails the build.** An error from v32opt, or from assembling or packing its
  output, was `BUILD FAILED` (from v32opt's step, before the regular cartridge was even assembled). It is now a
  warning (`warning: v32opt failed -- skipping the optimized (Opt) build`, ...) and the regular cartridge is built.
- **An old optimized cartridge is removed.** Every run deletes `bin/NAMEOpt.v32` first, so after a build that skipped
  or failed the optimized steps, the twin in `bin/` is never one from an earlier version of the program.
- `src/buildscript.c`; README (en/es/fr); test 146 in the Makefile checks the new lines. `make test` passes.
- **`--compiler-opt=OPT` and `--assembler-opt=OPT`.** There was no way to give the C compiler or the assembler an
  option of its own: `--compiler='v32cc -O1'` became `need_tool 'v32cc -O1'`, which fails. Each `--compiler-opt` adds
  one argument to the compile line, after v32c++'s own flags; each `--assembler-opt` one to both assemble lines
  (regular and Opt). Repeatable, kept in order, quoted one by one; they are not repeated on the script's own v32c++
  line. `--compiler=v32cc --compiler-opt=-O1` gives v32opt the `;@hints` header and v32cc's `;@fn` lines.
  `src/main.c`, `src/buildscript.c`; `--help`, man pages and README (en/es/fr); `tests/buildopts.sh`.

## 20261129-dev

Fixes from the bug list CXXBUGS.md (items 1-31). The generated C changes only where a bug is fixed, plus these
deliberate differences: unused `v32_new_*`/`v32_delete*` helpers, uncalled C++ prototypes and an unneeded
`#include "misc.h"` are no longer written; `this;` starts a method that ignores `this` (no flag); `id = id;` in
`__v32_arena_dtor`. Checked with `make realcheck`: 247 programs compiled and assembled (0 failed), 178 cartridges
pass in v32sim (the `214arena` / `214gc` variants included); the demos' output differs from 20261128 only in those ways.

### Correctness

- 7: a reference parameter of a constructor, a member-initializer call or a base-constructor delegation gets its `&`
  (`fixup_ctor_reference_args` now runs on all three), also for a file-scope object passed as `const T&` (21).
- 10: a member initialized from an object of its own class (`: name(who)`) resolves its copy constructor (`ival = 1`
  plain copy when the class declares none); a qualified class name (`std::string`) is accepted.
- 9/12: overload resolution ranks four levels: exact, promotion (bool/char/enum to int), arithmetic conversion
  (int/bool/char/enum to and from float) and user conversion; an exact or better match always wins, and a reference
  argument is matched by its referred type.
- 13/14: a function pointer chosen by `?:` works in an assignment, an initializer and a struct member initializer;
  the ternary takes the target pointer type.
- 15: a literal `0` passed to a pointer parameter of a constructor prints `NULL`.
- 19: copy constructor: `T c = a;` is a direct initialization, a class argument by value is copied into a `__v32_convN`
  temp, and `return local;` copies through `__v32_retcpyN`; the caller destroys the temp. Without a declared copy
  constructor nothing changes.
- 23: `Base::f(x)` inside a member of Base or a derived class is a direct non-virtual call.
- 24: a ternary of two derived pointers assigned or initialized to a base pointer is cast to the common base.

### Build scripts and tools

- 2: `--compiler=v32cc` implies the assembler `v32as` unless `--assembler` or `$V32CXX_ASSEMBLER` names one.
- 3: `#texture` / `#sound` paths are written relative to the source file's folder in the cart XML and Make.sh
  (unchanged for a source in the current folder; tests 146 and 149 now expect `src/textures/...`).
- 8: the SDK headers are also found in a build tree: `<exe>/../v32` (and `../libc` for `v32c`).
- 31: `--yield-func=` / `--yield-counter=` accept the source name of the function or counter.

### Output

- 11: `int i;` is written in a function only when it needs a constructor or vtable loop.
- 22: the implicit `this` of a method that ignores it is silenced by default (test 153 expects `this;`).
- 25: C++ prototypes of functions nothing calls and that have no definition are dropped.
- 27: `__v32_arena_dtor` ends with `id = id;` (no unused-argument warning).
- 4: unused `v32_new_*`/`v32_delete*` helpers are not emitted; `misc.h` is included only when a helper, new/delete,
  the allocation hook or an SDK `misc.h` name (`rand`, `exit`, `memcpy`, `malloc`...) is used (Vircon32 target).
- 16: a destructor with a trailing virt-specifier (`~Name() override`) parses.
- 17: functional cast `std::string(x)` and `Type(args)` with a qualified type is a direct initialization.
- 18: `const int N = 8;` can size an array; an anonymous `enum { ... }` is accepted in C++.
- 5: `sizeof(int[10])` is accepted (standard C prints the array type).

### Errors and documentation

- 6/20: `static` class members stay unsupported; the error now suggests a file-scope variable or a namespace.
- 26: `#include <map>` (and `unordered_map`, `set`, `unordered_set`, `list`, `forward_list`, `deque`, `queue`, `stack`)
  is an error saying so. 30: `#include "x.c"` from C++ is an error. 29: a braced list as a call argument
  (`v.push_back({1, 2, 3})`) is an error with the working spelling (`std::string(x) + ...` works).
- 1: VIRCON32_QUIRKS #29 (English, Spanish, French) says the stock compiler does not drop uncalled functions and
  `v32opt` does. 28: `NULL` is -1 with the stock compiler and 0 with `v32cc --target-compat=v32cxx` (README).
- README (English, Spanish, French) has a "Behaviour in 20261129-dev" block; `docs/AGENTS.md` is updated. The manual
  pages carry only the new version stamp (their option text is not re-translated: stale for the points above).
- Grammar: `%expect 84` (was 83: `qualified_type '('` for item 17) and `%expect-rr 1`.

### Tests

New `214sample` (items 7, 21, 10, 9/12, 13, 14, 15, 23, 24; also `--alloc=arena` and `gc`), `215sample` (19, 16, 18, 5),
`216sample` (std::string cast, Vircon32 only), `217sample` / `217new` / `217link` (no unused helpers, dead prototype,
`this;`, yield names), `218bad` .. `218bad4` (error messages), `tests/buildopts.sh` (2, 3, 8). Expectations of 146,
149, 153 and 202 changed on purpose. Left as before: `std::string b(a);` has no copy-constructor candidate, and in
`--target=standard` `&call()` of a by-value string is still emitted.

## 20261128-dev

Output folders that do not exist yet are created; no change to the transpiler's output.

- v32c++ / v32c create the folder of every output file when it is missing (with its parents), so `-o obj/game.c`
  works in a fresh tree with no `mkdir` first. Covered: the generated C (`-o`, `main.c`), the cart XML(s) written
  beside it (`cart_xml`, `cartxml.c`), the `-g` debug map `<output>.debug` (`debug_map_write`, `debugmap.c`), the
  library index of `--mklib` (`archive_make`, `archive.c`) and the generated `Make.sh` / `Make.bat`
  (`write_script`, `buildscript.c`). New portable helper `v32_fopen_out()` in `src/pathutil.c` / `inc/pathutil.h`
  (`mkdir`, `_mkdir` on Windows; retried once on ENOENT), used in place of `fopen` for those outputs only.
  A plain file in the way of a folder still fails with the old message (`perror`, "cannot write ...") and status 1.
- Tests: new `tests/outdirs.sh` (run by `make test`): `-o` into a missing nested folder with `-g` and the XML, several
  missing levels, the `src/` + `obj/` layout with its build scripts, `--mklib` into a missing folder, and a file in
  the way of a folder still failing.
- README (English, Spanish, French) and the manual pages (English, Spanish, French) say it for `-o`.

## 20261126-dev

Release prep; no change to the transpiler's output.

- `make test` skips sample 201 (it reads the real SDK's `misc.h`) when no SDK headers can be found, as it already did
  for sample 98, instead of failing: it runs with `$V32CXX_SDK_INCLUDE`, the toolchain `tools/vircon32/build-tools.sh`
  builds, or an installed DevTools. Checked with the ComputerSoftware sources beside the project: `make realcheck`
  compiles and assembles 241 programs (0 failed) and all 172 self-checking cartridges pass in v32sim.

- New top-level `.gitignore`: `bin/`, `obj/`, `out/`, `put/`, `realcheck.txt`, `counterexamples.txt`, the toolchain `make realcheck` builds in `tools/vircon32/`, demo build products, `*.zip` and `*.patch`. The committed generated `src/parser.c`, `src/lexer.c` and `inc/parser.h` are not ignored.
- `make archive` now includes `.gitignore` and leaves out `bin/`, `obj/`, `put/`, `realcheck.txt`, `counterexamples.txt`, `*.zip` and `*.patch` (the name still comes from the date of `VERSION`).
- `make version VERSION=20261126-dev` re-stamped `inc/v32cxx.h` and every manual page (English, Spanish, French); `.github/release-notes.md` has current test counts.

## 20261124-dev

Every feature below has a self-checking sample that passes on the machine (`make realcheck`: 241 programs compiled and
assembled, 0 failed, 172 cartridges all passing in v32sim, the `--alloc=arena` / `--alloc=gc` variants included).

### New features

- **Memory management, opt-in (output unchanged without the flags).**
  - `--alloc=arena`, `--heap-words=N` (default 262144): `new`, `new[]` and `std::vector` buffers come from one block taken from the
    SDK's `malloc` at the start of `main` (so a restart re-acquires it); `delete` runs the destructor and frees nothing;
    `v32::arena_mark/arena_release/arena_reset/arena_used/arena_free` give space back in bulk, running the destructors of the
    objects still alive (recorded in the arena), newest first, never twice for a `delete`d object or array. Out of space:
    "OUT OF MEMORY (arena full)" on screen and `hlt` (standard C: message on stderr, `exit(1)`).
  - `--alloc=gc`, `--gc-threshold=N`: a conservative mark-sweep garbage collector on the same hook (`__v32_alloc` / `__v32_release`;
    `__v32_gc_init()` first in `main`). One block of `--heap-words=N`; block headers (size, mark, free link), exact size-class free
    lists for small blocks, first fit for large ones, coalescing sweep; a page table finds the block of any interior pointer;
    explicit mark stack with a rescan fallback on overflow. Roots: a table of the file-scope variables that can hold a pointer
    (pointers, objects, arrays, `std::vector`s, hoisted statics, namespace-scope ones under their C names) and the machine stack
    plus registers (Vircon32: `push R0..R10`, read `SP`, scan up to `0x400000`; standard C: `__builtin_unwind_init` / `setjmp` up to
    `__libc_stack_end`). Collects when an allocation does not fit (then retries; still no room: "OUT OF MEMORY (gc heap full)"),
    every `--gc-threshold=N` words (default a quarter of the heap) and on `v32::gc_collect()`; `gc_used/gc_free/gc_collections`
    report. `delete` / `delete[]` run the destructor and free at once; collected objects get no destructor. Every block has one
    trailing unit (`n = n + 1`, as in Boehm's collector), so a pointer one past the end of an array (an `end()`) keeps its own block
    alive instead of pointing into the next one's header. Not done: precise per-class pointer maps, finalizers.
  - `<v32/memory.hpp>` takes `--alloc=arena` or `--alloc=gc` (including it without the flag is a compile-time error; the other
    mode's functions do not exist). `std::string` allocates nothing.
  - Verified on the machine: the collector (`push R0-R10`, `mov {stk}, SP`, scan to 0x400000) collects cycles, keeps interior
    pointers and stack roots, survives the mark-stack overflow and the 100x-heap churn; the out-of-space paths (`181full`,
    `182full`) stop with their messages. Tests `tests/181sample.cpp`, `181full.cpp`, `181string.cpp`, `182sample.cpp`,
    `182full.cpp`, `185sample.cpp` (the one-past-the-end pointer; fails with the old runtime).
- **Array `new` / `delete[]`.**
  - `new T[n]` default-constructs every element in order (a constructor with default arguments, or the vtable setup of a class with
    virtual functions and no constructor); for a class with a destructor one header word in front of the elements holds `n` and the
    pointer returned is past it, so `delete[] p` destroys the elements last first and frees from the header. A class without a
    destructor has no header. `n == 0`, a negative `n` and `delete[]` of null work; `delete[]` through a base pointer to a derived
    array is undefined, as in C++. `tests/179sample.cpp`.
  - `delete[]` finds the element class in every spelling: `infer_expr_type` types pointer arithmetic (`p + n`, `n + p`, `p - n`) and
    calls through a function pointer; a pointer to pointers is an array of pointers (a plain release); typedef'd, member, indexed,
    returned, cast, `auto`, namespace and `std::vector<T *>` / `std::array<T *, N>` operands are found. Where the type stays
    unknown (a `void *`) and the program has a class with a destructor, it is an error asking for a cast; a primitive, or a program
    without such a class, stays a plain free. An array of a typedef'd pointer to a class (`typedef D *DP; DP a[2];`) is an array of
    pointers (`type_to_value_class`). `tests/184sample.cpp`, `184bad.cpp`, `184ok.cpp`.
  - `new T[n]{a, b, ...}`: the listed elements are built from the list (`{x, y}` calls a constructor, `T(x)` or a plain value a converting
    or copy one, a scalar is assigned), the rest are default-constructed (zero for a scalar or a class without constructors); `n` smaller
    than the list allocates the list's length. One new grammar production, no conflicts; lowered (`lower.c` phase 6) to a comma
    sequence on a function-level temporary, so it works in any expression; the helpers `v32_new_arr_T_init/_rest` are emitted only
    for a program that uses the form. `tests/187sample.cpp`, `187bad.cpp`.
  - `new T[n]()` and `new int[n]()` (value-initialized array new) were a parse error; they mean `new T[n]{}`: elements
    value-initialized (a constructor, or zero). `tests/202sample.cpp`.
  - `new T*[n]` / `new T**[n]` is an array of pointers (plain words, no constructors, no count header; `v32_new_arr_ptr(n)`), `delete[]`
    releases it plainly; `new T*[n]{p, q}` assigns the listed pointers and nulls the rest (`NULL`: -1 on Vircon32), and `new T*[n]{}` nulls
    all. Grammar only (`pointer_opt` accepts `*&`; no change to the conflict counts). `tests/190sample.cpp`, `194sample.cpp`.
  - `T*&` (reference to a pointer) is lowered to `T**` like any reference: the call site passes the address of a variable, member or
    array element, the body assigns through it, a `T*&` local binds to a variable, and a function may return one. `tests/190sample.cpp`.
  - Scalar `new`: `new int`, `new int()`, `new int(5)`, `new float(2.5)`, `new int{7}`, `new char('x')`, `new bool(true)`, `new E(v)` and
    `new Node*` (one pointer, NULL, or `new Node*(p)`) allocate one word through the hook (`v32_new_int/float/char/bool/ptr`, emitted
    only when used, every `--alloc` mode); `delete` releases them (`delete pp` of a `T **` is a plain release). `tests/199sample.cpp`.
  - `new P{}`, `new P{1, 2}`, `new Counter{3}`: list-initialization of one object (grammar `NEW type_spec braced_init`; an aggregate is
    the zeroed `v32_new_P()` plus the listed members on a function-level temporary, `new P(1, 2)` too). `tests/198sample.cpp`.
- **List-initialization.**
  - `T x{...};` and `T x = {...};` (also in a `for` initializer, a `Counter a{1}, b{2};` tail and at file scope) of a class that declares a
    constructor is `T x(...)`; `{}` is `T x;`. A scalar becomes `int k = 3;` (`{}` is `0`; two or more values is an error). An aggregate
    and an array keep their C brace list; a nested brace item in a non-aggregate (`Pair x{{1},{2}}`) is a clear error. (They were
    emitted as C brace lists: the constructor never ran while the destructor did.) `ast.c` `rewrite_list_init`. `tests/175sample.cpp`,
    `175bad.cpp`.
  - In-class defaults with braces (`P m{}; P n{1, 2}; int w{5}; Counter c{3}; int a[3]{1, 2};`; they were dropped silently, an array
    member's `a[3]{...}` was a parse error), `: w{}` / `: w{5}` on a scalar member and `: p{1, 2}` on an aggregate member. `tests/198sample.cpp`.
  - `Counter arr[3] = { Counter(1), Counter(2), Counter(3) };` builds the elements in place (C++17 guaranteed elision; it used to build
    named temporaries and destroy both them and the elements: six destructor calls for three objects). Elements left out are
    default-constructed, `{2}` calls the constructor with those arguments, an element that is an object is copy-constructed in
    place, `Counter a[] = {...}` takes its length from the list, several dimensions and global arrays work (`ast.c`
    `keep_array_elements`, `lower.c` `construct_array_from_list`, `build_dtor_call_stmt`). `tests/174sample.cpp`.
  - Array members of class type take initializers: `class Holder { Counter m[2] = { {1}, Counter(2) }; };` and
    `Holder() : m{ {1}, {2} } {}` (`parser.y`: `IDENTIFIER braced_init` / `TYPE_NAME braced_init` in `member_init`; no conflict counts
    changed). Elements left out are default-constructed with the other members before the body; multi-dimensional member arrays are
    constructed in row order and destroyed backwards (they were not constructed at all). A list for an array of plain structs
    (`Pt m[2]` with `: m{ {1}, {2} }`) is an error. `tests/176sample.cpp`, `176bad.cpp`.
  - Brace-initialized unions (QUIRKS #33): `U u = {1};`, `U u{};`, unions inside structs and arrays are lowered in Vircon32 mode to the
    plain declaration plus assignments (`lower.c` phase 10b, `ui_init`): a list initializes the first member as in C, the rest is
    zeroed, `{}` zeroes it all (a pointer first member is `NULL`); file-scope and namespace-scope ones are assigned at the start of
    `main`; `new S()` / `new S[n]{}` of a struct holding a union write the zero as assignments. Not lowered: a union declared in a
    `for`/`if` condition. `tests/197sample.cpp`.
  - A typedef of a class names the class (`typedef Counter C; C x{1}; C y = {1}; C a[2] = { C(1), {2} };`), and a typedef can be a base:
    `typedef Base B; class D : public B {...};` (also `D() : B(3) {}`; `ast.c` `class_named`, `canonicalize_typedef_bases`).
    `tests/175sample.cpp`, `183sample.cpp`.
  - A brace list (`int a[2] = { count, get(count) };`) is walked by the this-injection, call-finalization, reference and `new`/`delete`
    passes like any other expression (a member name stayed bare in a method).
- **Globals, `goto` and `extern`.**
  - Global objects are destroyed in reverse construction order at every way out of `main` (after its own locals at a `return`, and when it
    falls off its end), by `__v32_destroy_globals()` with a once-only flag; a program that uses v32libc also sets
    `v32_exit_destructors`, which `v32_exit()` (`exit()`, `abort()`) runs before `v32_exit_hook`. Objects in a namespace (nested and
    reopened too) are constructed and destroyed like top-level ones, in source order (`lower.c` phases 7b/9c). `static` class data
    members are an error. `tests/177sample.cpp` (+ `177ret.cpp`, `177end.cpp`; `tests/globals_destroy.sh` runs them as standard C under
    `tests/177driver.c`), `186sample.cpp`, `186gc.cpp`.
  - `goto` out of a scope runs destructors: the objects live at the `goto` but not at its label are destroyed last built first before the
    jump (forward, backward, out of loops and nested blocks); a `goto` past the declaration of an object with a destructor is an error,
    as in C++. A label in front of a declaration (`again: D d(1);`) is split off first (`lower.c` phases 0b and 9). `tests/180sample.cpp`,
    `180bad.cpp`.
  - `extern` is read per declaration: the prescan reads the declarator names that follow `extern` (up to the `;`, over continuation lines,
    after macro expansion; comments, strings and `extern "C"` skipped) and `ast.c` `mark_extern_decls` records it, so `extern int a; int b;`
    is one of each. Vircon32 C has no `extern` and no linker, so an `extern` nothing defines IS the variable (printed once, plain) and a
    definition of the same C name anywhere (another namespace block, or file scope) absorbs it (`merge_extern_names`); QUIRKS #24.
    `tests/192sample.cpp`, `192bad.cpp`.
  - A variable an SDK header defines (`malloc_first_block` in misc.h), redeclared `extern`, is the header's variable: the redeclaration
    is kept for sema's types and left out of the output (it was a second definition, "already declared"; `prescan.c`
    `harvest_var_names`, `prescan_is_header_var`). `tests/201sample.cpp` (real headers), `201stub.cpp` (`tests/sdkstub`).
  - C input: a local `extern T x;` with no other declaration is the variable, hoisted to file scope (`is_static_local == 2`); `libc/v32libc.h`
    no longer defines `environ` as a macro (Rogue stopped parsing at `extern char **environ;`). Rogue transpiles completely.
    `tests/191sample.c`.
  - `native X;` is accepted when the real SDK headers are found and `X` is a struct harvested from a pass-through header (`date_info`
    from `time.h`): redundant, not a conflict. A `native` that conflicts with the program's own struct or typedef is still an error.
  - Two cart hints with one name (`#texture` / `#sound`) are an error naming both lines (`prescan.c` `check_cart_hint_name`).
    `tests/178bad.cpp`, `178bad_sound.cpp`.
- **Namespaces and enums.**
  - Out-of-line definitions with namespace-qualified names: `int a::f(E e) {...}`, `void a::C::m() {...}`, `a::C::C(int x) : ... {}`,
    `a::C::~C() {}`, nested (`a::b::h`) and operators too. They mean what they would inside the namespace: the C names are the
    namespace's (`a__f__E_int`), default arguments come from the declaration, the namespace's names (variables, enumerators, types,
    functions) are visible unqualified in the parameter list and the body, overloads are told apart. `ast.c`
    `qualify_namespace_definitions` wraps such a definition, where it stands, in `namespace a { ... }` and strips the namespace names from
    its qualifier (a parameter type that spells its own namespace out, `a::b::D`, is `D`); `parser.y` `ool_enter` makes the lexer look up the
    qualifier's namespace for the parameter types. No grammar conflicts. `tests/203sample.cpp`.
  - A free function's default arguments come from its prototype: `int f(int a, int b = 7); int f(int a, int b) {...}` (any namespace) was
    "expects 2 argument(s)" for `f(1)` (`register_free_function` copies them to the definition).
  - Variables declared in a namespace are `a__x` in the C output (`a__inner__x` nested), like namespace functions; file-scope variables and
    `extern` declarations keep their names. `sema.c` registers every variable with its namespace (`GlobalVarRegEntry`,
    `resolve_global_var`: the enclosing namespaces from the innermost out, then `using` directives and declarations); `lower.c` phase 0c
    (`namespace_vars_rename`) renames the declarations and every reference (qualified, unqualified inside a reopened namespace, a method,
    `using namespace a;`, `using a::x;`, asm `{x}` operands; a local or parameter hiding it). Global construction/destruction and the gc
    root table use the C names. A call through a namespace's function-pointer variable (`n::hp(5)`) works. `tests/188sample.cpp`, `188extern.cpp`.
  - Enumerators of a namespace's enum are `a__RED` (`a__inner__RED` nested); `a::RED`, `a::E::RED`, unqualified inside the namespace,
    `using namespace a;`, `using a::RED;`, `case` labels, default arguments and array sizes (`int g[a::BLUE];`: `parse_enum_value` is
    namespace-aware, `ast_fold_int` folds a qualified id) all resolve; the enum stays a C `enum`. `tests/193sample.cpp`, `193bad.cpp`.
  - Enum TYPE names are qualified too: `a::E` is `a__E` (declaration, variables, parameters, casts, `sizeof`, the mangled names of
    functions that take it: `g__a__E`), so `namespace a { enum E } namespace b { enum E }` is legal. `tests/200sample.cpp`.
  - `enum class Color : int { Red, Green };` (the underlying type is accepted and ignored), reached as `Color::Red` (C names
    `Color__Red`, `ns__Color__Red`); `switch`/`case`, comparisons, parameters (`f(Color)` and `f(int)` overload), `static_cast<int>(c)`,
    arrays, members and default arguments work, and a conversion to `int` needs no cast (more permissive than C++). Inside the enum,
    `Blue = Red + 5` works. A bare `Red` is an error: `'Red' is a scoped enumerator: write 'Color::Red'` (only for a name that resolves to
    nothing else: a variable, parameter, member, function, class or plain-enum constant of that name still works). `tests/205sample.cpp`,
    `205bad.cpp`.
- **Function-pointer initializers at file and namespace scope** use the C name: `D *(*g)() = f;`, `int (*h)(int) = &square;`,
  `int (*ops[2])(int) = { inc, dec };` printed the source name (no such function in the output) and lacked the `&`. They go through
  `fnptr_init` (`lower.c`): the mangled name with an explicit `&`, namespace-qualified names and arrays of pointers (typedef'd too)
  included, with the function prototypes printed ahead of the variables (`g_globals_name_functions`). An overloaded name is picked by the
  pointer's own type (`int (*p)(float) = over;`, locals and plain assignments too; `sema_function_matches_pointer_type`); no match, or
  more than one, is an error. Member functions are not covered. `tests/189sample.cpp`, `189bad.cpp`.
- **Options.** `V32CXX_SDK_INCLUDE=` (set but empty) turns the SDK header search off (setting the variable only ever added folders in
  front of the search, so on a machine with the DevTools installed sample 154, "SDK header not found", failed); unset keeps the full
  search.
- **The rest of C++'s operator overloading.** A class (or a free function, a friend, one in a namespace defined out of line) can now
  define `%`, `&`, `|`, `^`, `<<`, `>>`, the compound `%=`, `&=`, `|=`, `^=`, `<<=`, `>>=`, unary `+` (new in the grammar: `+x` was a syntax
  error even on an `int`; on a built-in it prints as `(x)`), unary `-` and `~`, unary `*` (`*p` on a smart pointer), `->`, `&&`, `||` and `,`.
  Members and free functions both resolve by argument types, mixed operands included (`v * 2`, `2 * v`), const references, by-value operands,
  returns by value, by reference (`(a <<= 1) <<= 2`) and by pointer. A member operator that cannot take the operand yields to a free one that
  can (`out << pair` with a member `operator<<(int)` and a free `operator<<(Out &, const Pair &)`), and a free operator of any namespace is
  found when the operands' types fit (C++'s argument-dependent lookup, by type). Built-in operators on scalars are never rewritten, and the
  grammar's precedence is C++'s (`a << b + c`, `a & b == c`). `p->m` through an `operator->` is `(p.operator->())->m`, applied again while
  the result is an object with an `operator->` (a two- or three-level smart pointer). The overloaded `&&`, `||` and `,` evaluate both operands,
  left first; so do `<<` and `>>` (`out << f() << g()` calls `f` first: Vircon32 C evaluates a call's arguments right to left, so the
  left operand goes into a `__v32_seq_tmpN` ahead of the call when it has side effects). Mangled names: `op_mod`, `op_band`, `op_bor`, `op_bxor`,
  `op_bnot`, `op_shl`, `op_shr`, `op_modeq`, `op_andeq`, `op_oreq`, `op_xoreq`, `op_shleq`, `op_shreq`, `op_land`, `op_lor`, `op_arrow`, `op_comma`,
  and for the unary forms `op_deref` (`operator*()`) and `op_pos` (`operator+()`); unary `-` stays `op_sub`, as before. Not supported: the unary `&`
  (declaring it is the error "overloading unary operator& is not supported": `&x` is always the address), `operator->` as a free function or with
  parameters (an error), `operator new` / `delete`, and calling an operator by name (`a.operator+(b)`). `tests/213sample.cpp` (on the machine),
  `tests/213bad.cpp`.

### Fixes

- **Real-toolchain failures** found by `make realcheck` (150 programs compiled with 7 failing and a failing self-check at the time; each was a
  real bug):
  - A literal `0` initializing a pointer at file or namespace scope (`Node *g = 0;`, `void (*hook)(int) = 0;`, `Node *t[2] = {0, 0};`, a
    pointer member in `S s = {1, 0};`), or assigned / compared through a `T*&` (`p = 0`, `p != 0`) prints `NULL` (`global_null_init`,
    `type_is_plain_pointer`; samples 177, 186, 190).
  - The gc runtime declared `int __v32_gc_flist[33];` (raw text, so the `type[n] name` rewrite never saw it): the three arrays are tokens
    spelled per target (samples 182, 185). The arena's destructor switch wrote `&((T *)obj)[i]`, which Vircon32 C rejects: `((T *)obj) + i` (181).
  - `(void)x;` printed as written (rejected: "cannot convert expression to type void"); it is the bare statement `x;` now (181).
  - `DP q;` with `typedef D *DP;` got a destructor call at scope exit (`make_destructible` used `type_to_class`, which looks through pointers;
    now `type_to_value_class`; 184).
  - A short braced list zeroed nothing in a local (`P z{};`, `int a[4] = {0};`, `P p{1};`: the stock compiler writes only the listed
    values). Vircon32 mode writes every list of an array or constructor-less struct in full (`fill_init`, `lower.c` phase 0: nested structs
    and arrays, `0.0`, `NULL`; a file-scope list only up to its last pointer slot, as the loader zeroes the rest; C input keeps its 0 null
    and its short file-scope lists; unions, brace-elided lists and non-aggregates are left alone). `new P()` and `new P[n]{}` zero what they
    allocate (`v32_new_P` ends `P zero = {0, 0}; *self = zero;`; `new T[n]{}` used to be the uninitialized `new T[n]`), `: m{}` on a member of
    a plain aggregate class zeroes it. QUIRKS #31-#33. `tests/195sample.cpp`.
- **Value-initialization**: `new P[n]{}` gave pointer members 0, not NULL (-1): its `v32_new_arr_P_rest` zeroed the elements byte-wise, and now
  assigns a complete zero value to each (`P zero = {0, NULL, 0.0}; ... p[i] = zero;`, `lower_class_holds_pointer`). A zero written for an
  `enum` member is `(E)0`: the stock compiler rejects an int for an enumeration (`S s{};`, `{1, 0}` and `new S()` with an enum member did not
  compile; QUIRKS #34). `tests/196sample.cpp`.
- **Struct and union order**: every struct, class and union is written after the ones it holds by value (data members, inherited ones, array
  elements, typedef names, namespace members), in source order wherever that already works; unions used to be printed ahead of all structs, so
  `union V { int a; B b; };` failed in the stock compiler (QUIRKS #35). `union U;` is written for every union, so pointers to one may come
  first (#36). Two types that hold each other by value are an error (`'U' and 'S' hold each other by value`). `codegen.c` `agg_run`,
  `codegen_check_aggregates`. `tests/204sample.cpp`, `204bad.cpp`.
- **Scoped enumerators**: the stock compiler's answer to a bare `Red` was `identifier "Red" has not been declared`; v32c++ now says what to write
  (#37, above). `Blue = Red + 5` inside an `enum class` printed the bare `Red` and was rejected; it is `Color__Red`.
- **Definitions that spell a type differently** (`D operator+(D o)` declared, `a::b::D a::b::D::operator+(a::b::D o)` defined; `void f(D d)`
  declared in `a`, `void a::f(a::D d)` or `void b::q(a::D d)` with `using a::D;` defined) match the declaration and get **one C name**: sema's
  `canonical_type` (typedefs looked through, a qualified name reduced to its last component, as classes, unions and typedefs keep bare C names)
  now serves both `types_equal` and the mangling, so the prototype, the definition and every call agree for free functions, methods,
  constructors and operators. Before, the registry merged the pair but the output declared `b__q__D` and defined `b__q__a_D`. Visible in the
  output: parameters of a namespace-qualified class type mangle without the qualifier (`length_of__std_string_ref` is `length_of__string_ref`,
  `is__v32_String_ref_int_ptr` is `is__String_ref_int_ptr`). `tests/208sample.cpp` (greps for one prototype and one definition per name, and
  calls through every spelling).
- **A qualified definition needs a matching declaration**: `int a::zz() {}` with no `zz` in `a`, and `int a::f(float) {}` when `a` only has
  `f(int)`, were accepted as new functions. Now `no declaration of 'zz' in namespace 'a' matches this definition` (`a::in` for a nested
  one); the class form (`void a::C::nope() {}`) was already `no matching declaration for out-of-line definition of 'nope' in class 'C'`.
  `ast.c` marks the definition it wraps in `namespace a` (`ATTR_QUALIFIED_DEF`), `sema.c` `check_qualified_definition`. `tests/207bad.cpp`.
- **Zeroing of members of a namespace-qualified type**: `new Holder`, `new Holder()`, `Holder h{}`, `new Holder[n]{}` / `()` (the `_rest`
  helper), short brace lists and unions did not zero a member of type `n::K` (struct/class), `n::N` (union), `n::E` (enum), a typedef of
  one, one in a nested namespace, or one seen through `using namespace n` (the zero helpers only recognized a plain identifier, and
  `lower_find_union` only the file scope). `c_resolved_type` now reduces a qualified name to its last component, `lower_find_union` looks into
  namespaces. Tested on the machine with the stack and the heap dirtied first, in the default, arena and gc builds. `tests/206sample.cpp`.
- **`new` of a union and of an enum** (`tests/210sample.cpp`, on the machine in the default, arena and gc builds). `new U`, `new U()`, `new U{}`,
  `new U{5}`, `new U[n]`, `new U[n]{}`, `new U[n]{ {1}, {2} }`, `new n::U` called a `v32_new_U` / `v32_new_unknown` that was never defined. Phase 6 now names the
  union (`new_union_of`) and codegen defines only what the program uses (`lower_union_new_bits`: `v32_new_U`, `v32_new_arr_U`, `_init` / `_rest`), through
  the hook; `()`, `{}` and `new U` zero every word as the union lowering does (QUIRKS #33, `lower_zero_stmts` takes a union), `{v}` initializes the first member.
  `new E`, `new E(v)`, `new E[n]`, `new E[n]{a, b}`, `new E[n]()` of an enum (plain, `enum class`, in a namespace) are `int` arrays and a cast, the listed values cast to `(E)` (#34).
  `delete[]` of a pointer to a namespace-qualified union or enum no longer asks for a cast when a class has a destructor.
- **`new T[n]{ T(), T(1, 2) }` and `{ {1, 2}, {} }` of an aggregate** (no constructor; a union too) build the listed elements: they are zeroed with the `_rest`
  helper (pointer members NULL, `(E)0`, unions word by word), then the members the list names are assigned, or a value of the type is copied. A class that is not an
  aggregate (a base, a virtual function, a destructor, default member initializers) is the error `'T' is not an aggregate`. Mixed with classes with constructors and `new T*[n]{ new T(), nullptr }`.
- **Out-of-line operators of a namespaced class** whose parameter is a bare type of the namespace (`a::C a::C::operator-(D d)`, `operator+`, `*`, `==`, `!=`, `<`, `()`,
  `[]`, `+=`, `-=`, `=`, unary `-` / `!`, `++`, `operator a::D()`, `operator Mode()`) were a syntax error. The lexer's qualifier armed by `C::` was still pending when
  `D` was read, so `D` was looked up in the class; `ool_enter` now clears it, and a conversion operator enters its namespace before its type is read. (Not a bison
  mid-rule problem: the action ran in time, the stale lexer state was the cause.) `operator a::D` and `operator D` are one name. `tests/211sample.cpp`. Also fixed on the way: an
  out-of-line method with a by-value struct parameter wrote its copy (`P p = *__v32_byval_p;`) twice. (The operators `%`, `&`, `|`, `<<`... came later, see New features.)
- **A leading `::`**: `::x`, `::f()`, `::a::D`, `::a::f()`, `new ::a::D`, `: public ::B`, in expressions and types. It never reaches the grammar (whose conflict counts are
  pinned: a production adds a conflict to each of the five declaration-start states): `parse_lex` in parser.y drops it, arms the lexer's qualifier with the file scope and marks the
  name that follows. A rooted name is an `AST_QUALIFIED_ID` with `ival` 1 (`::x` has one component); sema looks it up in the file scope only (`sema_qualifier_of` writes it `::a`,
  `resolve_global_var`, `collect_qualified_free_function_candidates`), phase 0c leaves a file-scope variable under its bare name and gives a local or parameter that the
  function's `::x` would hide another name (`x__hid`). `::print_at(...)` of an SDK function resolves as an unqualified one. `::new`, `::delete`, `::operator` are a clear error. `tests/212sample.cpp`, `212bad.cpp`, `212bad2.cpp`.
- **`Counter arr[3]` and friends** no longer run constructors or destructors twice (see List-initialization).
- **Class members**: a class member named like an enumerator of an `enum class`, a local, a parameter or a function is not mistaken for it.
- **A one-word object returned by value and bound to a reference** (`x | y | z`, a call result as the receiver or as a `const T &` argument)
  made the Vircon32 compiler stop with "reference can only be applied to a memory address": it is now parked in a temporary first
  (`lower.c` `abi_expr`, `(tmp = call(), &tmp)`). A local initialized from a call (`L x = f(g())`) of a class that is not a big struct no
  longer skips the temporaries of its arguments. Neither changes any output of the tests, demos or `v32/` users.

### Vircon32 output changes users will notice

- Enum and namespace names are mangled: every enum of the `v32` wrappers is `v32__BlendMode`, `v32__Key`..., enumerators `v32__BlendAlpha`,
  `v32__FirstGamepadPort`..., and so are the mangled names of functions that take them (`g__a__E`; they were `g__a_F`). Every `<v32/*.hpp>` user
  sees this; nothing else of those headers differs.
- Namespace variables are `a__x` (the Space Invaders demo's `SINE16`, `g_rng`, `82sample`, `125sample`, `184sample`, `186sample`); enumerators of a
  namespace's enum are `a__RED`; `enum class` enumerators are `Color__Red`.
- A pointer initialized or assigned `0` prints `NULL` (globals, namespace variables, `T*&` assignments); short local brace lists are written out in
  full; `new P()` / `new P[n]{}` of a constructor-less class end with `P zero = {...}; *self = zero;` (the standard target too), and a struct
  holding a union writes the zero as assignments.
- `--alloc=arena` programs: the destructor switch uses `+ i`; `--alloc=gc` programs: the three array declarations are spelled per target and
  the runtime gains the trailing-unit line; default output is unchanged.
- `(void)x;` is the statement `x;`.
- `--alloc=arena` / `--alloc=gc` programs no longer include `time.h`: the out-of-memory screen ends with the `wait` instruction, which is all
  `end_frame()` is, instead of calling it. A program defining its own `get_cycle_counter` (`169sample.c`) now builds with the allocators.
- Mangled names of functions taking a namespace-qualified class by type lose the qualifier (`length_of__string_ref`, not
  `length_of__std_string_ref`; `is__String_ref_int_ptr`, not `is__v32_String_ref_int_ptr`), so every spelling of the type agrees.
- Every union is forward-declared (`union U;`) and structs, classes and unions are written in dependency order, so a union now stands where the
  source put it instead of before every struct.
- C input: file-scope function tables carry the `&` in the `--target=standard` output too (`156sample.c`, `159lib_a.c`, `172sample.c`).
- A namespaced global object is constructed at the start of `main` (`82sample`'s `Counter`).

### Tooling and tests

- **`make clean` removes the stock toolchain too (`tools/vircon32/bin`), and `make realcheck` runs `tools/vircon32/build-tools.sh` first when
  `tools/vircon32/bin/BUILD-INFO` is missing**, so a fresh checkout or a cleaned tree needs only `make realcheck`.
- **The toolchain records how it was built.** `tools/vircon32/build-tools.sh` writes `bin/BUILD-INFO` (the ComputerSoftware path it used, that
  checkout's git `HEAD`, the v32sim path, and `compile --version`). `tools/vircon32/check.sh` refuses a `bin/` without it ("built by an older
  build-tools.sh ... rebuild it"), prints the compiler it is about to use, and warns when the ComputerSoftware checkout has moved since the
  build. `build-tools.sh` also smoke-tests the compiler it built: it compiles a file that includes `misc.h` from a scratch
  directory, as `check.sh` does, and stops with the compiler's message if the SDK headers can't be found. That is what made every
  C++ sample fail with `FAIL (toolchain)` / `cannot open include file "misc.h"` on macOS. Running the whole check on macOS needs a v32sim with
  the macOS fixes (oracle shim `SDL_GetBasePath`, no `sed -i` in `v32sim-selfcheck.sh`); update v32sim and rerun `build-tools.sh`.
- **The ComputerSoftware sources are looked up beside the project, not cloned into it.** `build-tools.sh` uses the path it is given, else
  `../ComputerSoftware`, else `../ComputerSoftware.git` (the same rule as v32sim), and only when there is none clones one to
  `../ComputerSoftware` at the verified commit; it says which checkouts it used and notes when the checkout is not at the verified commit.
  An old `tools/vircon32/ComputerSoftware` can be deleted. The last private copies of v32sim's tools are gone (`v32run.cpp`, `v32prof.cpp`,
  `v32shot.cpp`, `v32peek.cpp`, `shim/SDL.h`, `v32io-script.py`): docs and sample comments point at `$V32SIM_HOME/tools/v32io-script.py` and
  v32sim's `tools/oracle/bin/v32shot` / `v32prof`; `tools/vircon32/` is `build-tools.sh`, `check.sh` and the toolchain's `bin/`.
- **`make clean` removes what older tooling left in the tree, and `tools/prune-release.sh` removes tracked copies.** `clean` also deletes
  `tools/vircon32/ComputerSoftware`, `tests/Make.sh` and `tests/Make.bat` (sample 98 and `tests/line_markers.sh` ran v32c++ without
  `--no-build-scripts`; both use it now, and `make test` fails if either file appears in `tests/`). `tools/prune-release.sh` (dry run by
  default, `--apply` to act; same shape as v32sim's) removes the clone, the private copies of v32sim's tools, those build scripts, bison
  reports, tracked build outputs and editor/merge leftovers, with `git rm` for tracked paths (staged) and `rm` otherwise.
- **`make realcheck` is the gate.** It runs `make test`, then compiles, assembles and packs every output with the real Vircon32 toolchain and
  runs the self-checking samples in v32sim (`-F 6000` frames; `V32_FRAMES` overrides): 240 programs compiled, 0 failed, 171 cartridges passing.
  `tests/real_variants.txt` (`name source flags`) lists the arena and gc builds of the samples that allocate (179, 184, 186gc, 187-199, 102,
  105, 108, 110-112, 114-117, 125, 169 (with `--yield-points=10`), 176, 183, 202, 206, 210, 212, plus 182/185 with `-DGC_NO_THRESHOLD`); check.sh transpiles them itself. Every sample in
  `tests/` was also transpiled in both modes and compiled and assembled by the stock compiler: the one that failed in the allocator
  builds, 169sample (it defines the SDK's `get_cycle_counter`), passes since the runtime stopped including `time.h`. **A C program that
  defines a function the SDK headers also define** (`clear_screen`, `malloc`...) cannot take a header v32c++ itself adds (`misc.h` for `new`
  and the allocators, `video.h` for the out-of-memory message): that is now one error naming the function, the header and `--rename`
  (`codegen_check_sdk_clash`, `prescan_sdk_header_defines`; `tests/209bad.c`). New self-checking
  samples: `tests/174sample.cpp` ... `212sample.cpp` (with `*bad.cpp` error checks); a `.input` file beside a sample feeds a v32io device.
- `tests/std_run.sh NAME [flags]` builds a sample as standard C with `tests/stddriver.c` and runs it (default, `--alloc=arena`, `--alloc=gc`);
  `tests/arena_full.sh` and `tests/gc_full.sh` cover the out-of-space paths. `make test` also runs sample 90 and 154 against a stub SDK
  (`tests/sdkstub`) so the SDK-present paths are covered without the SDK.
- **The build is warning-free on macOS (clang).** The flex-generated `src/lexer.c` tripped `-Wmisleading-indentation` twice, so the Makefile builds `lexer.o` with
  `-Wno-misleading-indentation` (`$(OBJ_DIR)/lexer.o: CFLAGS += ...`); nothing else changes.
- `make archive` writes `../v32cxx-project-YYYYMMDD.zip` (the date of `VERSION`); `make clean` removes `../v32cxx-project-*.zip`.

### Docs

- `docs/VIRCON32_QUIRKS.md` (en/es/fr): #24 (`extern`), #31-#34 (short lists, `void` casts, brace unions, int-to-enum), #35 rewritten (dependency
  order), #36 (forward-declared unions) and #37 (bare enumerator of an `enum class`) added.
- Man pages (en/es/fr) for `--alloc`, `--heap-words`, `--gc-threshold`, `<v32/memory.hpp>`; README (en/es/fr): the memory-management section,
  "Known limitations" and the tools section brought up to date; `docs/AGENTS.md` describes the current workflow.

## 20261109-dev

- **`-g` works with v32cc.** `-g` now implies `--line-markers` when the compiler is v32cc, and the generated Make.sh /
  Make.bat pass `-g` to v32cc and v32as. New options `--compiler=CMD` (also `$V32CXX_COMPILER`) and
  `--compiler-style=stock|v32cc` (a name starting with `v32cc` is detected). Test: `tests/debug_flow.sh`.

## 20261108-dev

- **`make sysinstall` / `sysuninstall` honour `PREFIX` and `DESTDIR`** (they wrote to `/usr/local` whatever was
  asked, even for a staged install). The default is unchanged. With another `PREFIX` the headers go to
  `PREFIX/Vircon32/v32tools/include/v32c++`, which `v32c++` finds relative to its own directory
  (`../Vircon32/v32tools/include/v32c++`), so no rebuild is needed; `mandb` is not run on a staged tree.

## 20261105-dev

- **Headers next to the program**: like v32lua, v32c++ also looks for its headers relative to the executable (`include/v32c++`, `../include/v32c++`, `../Vircon32/v32tools/include/v32c++`; only those that exist, after the compiled-in path), so an install under any prefix or an unpacked release works with no `-I` or `$V32CXX_INCLUDE`. `tests/exe_relative.sh`. Windows and macOS ask the OS for the executable's path (as v32lua does). config.h gained the Windows defaults `V32CXX_WIN32_INCLUDE_PATH` (`C:/Program Files/Vircon32/v32tools/include/v32c++`) and `V32CXX_WIN32_SDK_INCLUDE_PATH` (`C:/Program Files/Vircon32/DevTools/include`), used when `_WIN32` is defined and no `-D` overrides.
- Based on the newer archive (linker `-L`/`-l`, `warn.c`, tests 151-173, spyvsspy demo). `--line-markers` is long-only (`0x10c`) because `-L` is the library path option there.
- `v32shot.cpp` was removed with the other private runners; its late `-` (no cartridge) feature is a v32sim item (VS-16).

- **`--line-markers`** (SX-1): `#line N "file.cpp"` before each function and statement of the generated C, so
  `v32cc -g --target-compat=v32cxx` writes `;@src game.cpp:N` (and `;@var`/`;@scope` for the C locals) and
  v32sim debugs by the C++ lines. Only written where the preprocessor's count would differ; the generated
  code is unchanged and, without the option, byte-identical to before (checked on all `tests/*sample.*`).
  Test: `tests/line_markers.sh` (part of `make test`; pass `V32CC=` to push the output through v32cc too).
  README "Debugging with v32sim" lists the names a debugger meets (SX-2).
- **Headless tools moved to v32sim** (SX-3): `tools/vircon32/{v32run,v32prof,v32shot,v32peek}.cpp`, `shim/` and
  `v32io-script.py` are removed. `build-tools.sh` calls v32sim's `tools/oracle/build.sh` for the stock
  `compile`/`assemble`/`packrom`; `check.sh` runs the self-checking samples with v32sim's
  `tools/v32sim-selfcheck.sh` (`V32SIM_HOME`, default `../v32sim`; `V32_ORACLE=1` for the stock console logic).
  All 47 self-checking samples pass in v32sim.
- `make version VERSION=...` now also rewrites `inc/v32cxx.h`. Version `20261105-dev`.
- Audio demos: `tempest_32k` already converts its m4a at build time; no other demo has a compressed source.

<!-- {% endraw %} -->
