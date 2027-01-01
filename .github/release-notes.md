**v32cxx** is a C/C++ transpiler for [Vircon32](https://www.vircon32.com), in the spirit of Stroustrup's original `cfront`: you write C++ (or plain C), it writes the Vircon32 C that the official toolchain already knows how to build.

## Highlights

- **A practical subset of C++.** Classes and single inheritance, constructors and destructors, virtual functions, operator and conversion operators, references, namespaces, overloading, `auto`, range-based `for`, `override`/`final`, and objects by value. Templates, exceptions, RTTI and multiple inheritance are out of scope by design.
- **Containers without templates.** `std::string`, `std::array<T, N>` and `std::vector<T>` are expanded at transpile time for each element type you use.
- **Plain C too.** `v32c` takes ordinary C and rewrites it into Vircon32's C dialect, with a small libc and curses so Unix programs build as they are: the demo is Rogue 5.4.4, from its original sources.
- **Linking, done by the transpiler.** Give `v32c` several files (or a `--mklib` library index) and it merges them into one program: prototypes and `extern`s bind across files, file-scope `static` names stay private, each file keeps its own macros, and a duplicate or undefined symbol is reported. Gap reports from porting xv6-riscv are closed: designated initializers (with `[a ... b]`), compound literals, `_Static_assert`, function-typed parameters, GCC atomic builtins, and more. xv6's 20 user programs and its whole kernel (RISC-V assembly aside) now build with the real Vircon32 compiler.
- **Two compilers to choose from.** The output is for the stock compiler by default; `--target=v32cc` writes C for v32cc instead, which also lets you transpile each file by itself (`-c`) and link the objects.
- **Music and maps from their own files.** `#tone` brings in a V32SYNTH `.tone` file (instruments, songs and sound effects written as notes) with its player, and `#tilemap` puts a layer of a [Tiled](https://www.mapeditor.org) map in ROM as a table.
- **Carts without the paperwork.** `#title`, `#texture` and `#sound` hints in your source generate the cart-packing XML and ready-to-run `Make.sh` / `Make.bat` build scripts.
- **Vircon32 API wrappers.** `<v32/video.hpp>` and friends add typed enums, overloads and RAII scope guards on top of the real C functions, plus **keyboard and mouse** support through v32io (needs a v32io device).
- **Output you can read and debug.** `-vv` explains the generated C as it goes, `-g` writes a C-line to C++-line map, and `--target=standard` emits portable C.
- **Documented.** Manual pages for the tool and every header, and the README and reference documents in English, Spanish and French.
- **Checked against the real thing.** `make realcheck` runs the output of more than 240 test programs through the official Vircon32 compiler and assembler, and boots more than 170 self-checking cartridges on a headless console (the opt-in `--alloc=arena` and `--alloc=gc` variants included).
- **Demos.** A Tempest-style tube shooter, Space Invaders++, a Star Raiders-style game, Spy vs Spy in plain C, Rogue (now playable from a v32io keyboard too), and keyboard and mouse examples.

## What's new since 20261207-release

**New**

- **`--target=v32cc`**: C written for v32cc, without the rewrites that only the stock compiler needs. `--compiler=v32cc` implies it.
- **`#tone NAME "file.tone"`**: V32SYNTH, a tone synth with 12 voices and separate volumes for music, effects and each voice (`<v32/synth.hpp>`, `SYNTH.md`), for both targets.
- **`#tilemap NAME "level.tmx" ["Layer"]`**, or `#tilemap NAME "ground.vmap" WIDTH [HEIGHT]` for a converted map: a layer of a Tiled map as `NAME[y][x]`, for both targets.
- **Files transpiled one at a time** (`-c`) and linked as objects, with classes, virtual functions, constructors and destructors shared between them (`C_INPUT.md`).
- **Operators called by name**: `a.operator+( b )`, `this->operator==( o )`.
- **A v32io keyboard in the C library** (`v32term_kbd_attach` and friends in `libc/v32term.h`).

**Changed**

- **A `new` that finds no memory stops with "OUT OF MEMORY (new)"** instead of handing on a null pointer. `--no-new-check` gives the old output.
- The demos expect the v32io keyboard on gamepad 3 and the mouse on gamepad 4, as the other v32 tools do.

**Fixed**

- Several C++ files on one command line: methods of the same name in different classes, and overloads in different files, were refused as defined twice.
- `--mklib` libraries of C++ files did not index methods or names in a namespace. **Make such libraries again with `--mklib`**; those of C files stay as they are.
- `*this == o` and other operators with `*this` on the left, range-based `for` over a class iterator, and copy constructors and destructors defined in another file.
- Windows: integer constants above `0x7FFFFFFF` came out wrong.

See [CHANGES.md](https://github.com/wedge1020/v32cxx/blob/main/CHANGES.md) for the full history.

## Downloads

Pick the zip for your system: `v32c++-@VERSION@-<os>-<arch>.zip`.

| System | Architectures |
| --- | --- |
| Windows | x86_64, arm64 |
| macOS | arm64 (Apple silicon), x86_64 (Intel), once they are built: GitHub does not always have a Mac free |
| Linux | x86_64, arm64, armv7 and armv8 (Raspberry Pi) |
| OpenBSD 7.9, Haiku R1/beta6 | included when their (optional) builds succeeded |

Each zip unpacks straight into your `v32tools` folder (`/usr/local/Vircon32/v32tools`, or `C:\Program Files\Vircon32\v32tools` on Windows) and holds `v32c++` and `v32c`, the C++ headers, the C library, the documents and the manual pages. Check a download against `SHA256SUMS.txt`. You also need the Vircon32 DevTools on your `PATH` to build cartridges, and v32cc `20261229` or later if you use `#tilemap` with `--target=v32cc`.

## Quick start

```sh
v32c++ game.cpp      # writes game.c, game.xml, Make.sh and Make.bat
bash Make.sh         # compile, assemble, convert assets, pack the cartridge
```

See the [README](https://github.com/wedge1020/v32cxx#readme) for the full feature list and the [known limitations](https://github.com/wedge1020/v32cxx#known-limitations). Bug reports and feature requests are welcome in the issues.
