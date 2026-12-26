# C input

[Spanish version / en español](C_INPUT.es.md) | [French version / en français](C_INPUT.fr.md) <!-- langlinks -->

`v32c++ program.c` transpiles **C**, not C++. The file's extension decides:
a name ending in `.c` turns on C mode for the whole run (`g_c_mode`,
`inc/driver.h`). Everything in this document applies to C input only --
except *Variadic functions*, which now work in C++ too -- and a `.cpp`
file is otherwise read exactly as before.

v32c++ always read most of C, as a subset of C++. C mode is the rest:
the places where C and C++ disagree, where old C says less than C++
requires, and where Vircon32 C differs from both. Each item below was
found by building a real program, Rogue 5.4.4 (`demos/c/rogue`), whose
28 source files are transpiled byte-for-byte as they were written for
Unix. `tests/116sample.c` and `tests/117sample.c` are the self-checking
samples; both are also valid for a native C compiler. `tests/118sample.c`
covers tags used without their keyword, which only Vircon32 C accepts.

## What a C program can use

| C construct | What v32c++ does with it | Where |
|---|---|---|
| `#include "rogue.h"`, `#include "src/move.c"` | The program's own `.h` and `.c` files are expanded and transpiled. The Vircon32 SDK's headers (`video.h`, `string.h`, ...) still pass through to the compiler. | `prescan.c` |
| `#include <stdarg.h>` | No file is read; it provides `va_list`. | `prescan.c` |
| `#define when break;case`, function-like macros | Every use is expanded, and only constants are passed through to the generated C (`#define MAXSTR 1024`, `#define STATLINE (NUMLINES - 1)`). An octal constant is never passed through: Vircon32 C would read it as decimal. | `macro.c` |
| `struct rdes { ... } rdes[9];` | Tags have their own namespace. A tag that is also an ordinary name is renamed `rdes_tag` in the output. | `parser.y`, `cmode.c` |
| `v32key *next;` after `struct v32key { ... }` or `struct v32key;`, with no typedef | A tag used without its keyword, as Vircon32 C allows, is read as the type: members (a struct pointing at itself included), return types, parameters, locals, casts, `sizeof`. Where the same name is also a variable, member or parameter in scope, it is that instead, so `struct rdes rdes[9];` is unaffected. | `lexer.l` (`yylex`), `parser.y` (`c_tag_known`) |
| a struct, union or enum defined inside a declaration, with or without a tag | The definition moves to file scope, ahead of the declaration; unnamed ones are called `__v32_anonN`. | `parser.y` |
| `void fatal();` then `void fatal(char *s) { }`; `void leave(int);`; a prototype inside a function | One function: the first declaration is rewritten to say what the definition says. No name mangling. A function declared and never defined is dropped. | `cmode.c`, `sema.c` |
| `extern char prbuf[];` and, elsewhere, `char prbuf[2*MAXSTR];` | One variable; the declaration with the size wins. | `ast.c` |
| `extern char **environ;` inside a function, with no other declaration of `environ` | The declaration is the variable (as a file-scope `extern` nothing defines is): it moves to file scope. `extern int seed;` in a function with `int seed = 5;` elsewhere is just that one variable. `v32libc.h` declares no `environ` (it used to `#define` one, which broke the redeclaration). | `parser.y`, `ast.c` (`hoist_static_locals`) |
| `auto char buf[MAXSTR];` | `auto` is C's default storage class: accepted and dropped. (In C++ input it stays C++11 type deduction.) | `lexer.l` |
| `main(int argc, char **argv, char **envp)`, no return type | `void main(void)` whose first statements declare `argc` (1), `argv` (`{"program", NULL}`) and `envp` (`{NULL}`). | `parser.y`, `cmode.c` |
| `new_item(sizeof (THING))` where the definition is `new_item()` | The arguments are dropped, with a warning. | `cmode.c` |
| a program-defined `char **v32_main_args(int *argc, char **argv)` | Called at the top of `main` (`argv = v32_main_args(&argc, argv);`): lets a title screen choose the program's command line. | `cmode.c` |
| `int printf(char *fmt, ...)`, `va_start`, `va_arg`, `va_end` | See *Variadic functions* below. | `parser.y`, `sema.c`, `cmode.c` |
| `char **argv`, `char **a, *b;` | Pointers to pointers (up to three levels). | `parser.y` |
| `void (*func)()` as a parameter, `(void (*)())fn`; `void f(char *)` written as a parameter, named or not (`int run(void f(char *), char *s)`, `void apply(void (char *))`) | Function pointer parameters and casts; a parameter of function type is the pointer to that function, as in C. | `parser.y` |
| `thing == ptr` with a `void *ptr` | Compared as addresses. | `lower.c` phase 12 |
| `(p = f()) == 0`, `((char *)q) != 0`, `wait(0)`, `gettoken(ps, es, 0, 0)` | The `0` is a null pointer wherever a pointer is wanted: beside an assignment or a cast, or as an argument for a pointer parameter. | `lower.c`, `sema.c` |
| `if (p < 0)` on a pointer; `(void *)p + n` (GNU) | A pointer compared with an integer is read as the integer it is; arithmetic on a `void *` steps one word, like a `char *`. | `lower.c` |
| `const char *s`, `const struct S *p` | `const` is dropped from the output of C input: Vircon32 C enforces it where C does not (`*d++ = *s++` through a `const char *`, `&x` of a const `x` for a plain pointer parameter). | `codegen.c` |
| `struct cpu *cpu;` where no `struct cpu { }` is ever seen; `struct pipe;` beside `int pipe(int *)` | A struct that is only pointed to gets a `struct cpu;` line of its own in the output; a tag that is also a function or variable name is renamed `pipe_tag`. | `cmode.c`, `codegen.c` |
| `__atomic_load_n`, `__atomic_store_n`, `__atomic_exchange_n`, `__atomic_fetch_add/sub`, `__sync_synchronize`, `__sync_lock_test_and_set`, `__sync_lock_release`, `__ATOMIC_*` | One CPU, nothing to race with: the plain read, write or exchange (a few hidden helpers, `__v32_atomic_xchg` and friends, when a file uses them). | `prescan.c` |
| `(*d_func)(arg)` through a pointer declared `void (*d_func)();` | The pointer is cast to the type the call implies: `((void(int)*)d_func)(arg)`. | `lower.c` phase 12 |
| a function's name as a value: an argument, a table entry, `f == g` | `&name` | `lower.c` phase 12 |
| `NULL`, `p = 0`, `if (p)`, `!p`, `p && p->x` | See *The null pointer* below. | `lower.c` phase 12, `codegen.c` |
| `char buf[sizeof table / sizeof table[0]]`, `sizeof "text"` | `sizeof` is evaluated in array sizes (sizes are in words). | `parser.y` |
| `"\033[2J"`, `"\b \b"` | A string with a control character becomes a file-scope char array. | `lower.c` phase 12 |
| `struct stats s = { 16, "1x4", 12 };` with `char s_dmg[13]` | The string becomes the member's characters, zero-padded. | `lower.c` phase 12 |
| `{ [SYS_fork] = sys_fork, ... }`, `{ .b = 2, .a = 1 }`, `.s.b = 9`, `[2].x = 1` | Designated initializers become positional lists. An index is a literal, `#define`, enumerator or arithmetic on those; `[]` takes its length from the highest index; a gap is zero (a null pointer for pointers); a local gets every slot written. `[lo ... hi] = v` (GNU) writes `v` at every index from `lo` to `hi`. A union can designate only its first member. | `parser.y`, `lower.c` phase 0 |
| `__attribute__((noreturn))`, `__attribute`, `__declspec(...)`, `_Noreturn`, `noreturn` (`#include <stdnoreturn.h>`) | Ignored wherever they stand: Vircon32 C does not mind a function that ends in a call that never returns. | `lexer.l`, `prescan.c` |
| `(char *[]){"/init", 0}`, `(struct P){1, 2}`, `&(struct P){...}` | A hidden local `T __v32_cl_tmpN = {...};` ahead of the statement; in a file-scope initializer (`struct P *p = &(struct P){1, 2};`) a hidden global `__v32_cl_gN`. Not supported in a for-step / do-while condition (the same limits as variadic calls). | `parser.y`, `cmode.c` |
| `enum { N = 250 };` inside a function | Hoisted to file scope; if another enum already has an enumerator `N`, this one becomes `N__eK` and the rest of its block is rewritten. | `parser.y` |
| `_Static_assert(cond, "msg")`, `static_assert(cond)` | Evaluated while transpiling (literals, `#define`, enumerators, `sizeof`, arithmetic); a zero is an error with the message; a condition it cannot evaluate is a warning. Nothing is emitted. | `parser.y` |
| a call through a prototype-only function: `me()->x += n;` | Lowered with one call, as when the definition is visible. | `cmode.c`, `sema.c` |
| `class`, `new`, `this`, `delete`, `virtual`, ... as names | Ordinary identifiers, written with a trailing underscore (`this_`). | `lexer.l` |
| `auto`, `register`, `(void) f();` | Accepted and dropped. | `lexer.l`, `lower.c` |

## Variadic functions

Vircon32 C has no `...`. The extra arguments travel as one more
argument: a pointer to an array of words.

```c
int sum(int n, ...) {                    int sum(int n, int *__v32_va) {
    va_list ap;                              va_list ap;      /* int * */
    va_start(ap, n);                         ap = __v32_va;
    x = va_arg(ap, int);                     x = *((int *)((ap += 1) - 1));
    va_end(ap);                              ap = ((void *)0);
```

and each call fills an array of its own first:

```c
msg("%s hits %d", name, dmg);            int [2] __v32_va_tmp0;   /* top of the function */
                                         ...
                                         __v32_va_tmp0[0] = (int)name;
                                         __v32_va_tmp0[1] = (int)dmg;
                                         msg("%s hits %d", __v32_va_tmp0);
```

A call with no extra arguments passes a null pointer. A `va_list` can be
handed on to another function (`vsprintf(buf, fmt, ap)`).

Where the assignments go matters:

- in a `while` or `for` condition, they must run every time round, so
  the loop becomes `while (true) { <assignments> if (!(cond)) break; ... }`;
- on the right of `&&` or `||`, they must run only if that side is
  evaluated, so the expression becomes a flag set by `if` statements
  ahead of the statement;
- **not supported**, and reported as an error: a variadic call with extra
  arguments in a `do ... while` condition, in the step of a `for`, or in
  a branch of `?:`.

Every extra argument is stored as one word: an `(int)` cast for ints,
chars, enums and pointers, and for a float its bits as they are
(`((float *)__v32_va_tmp0)[1] = speed;`), which `va_arg(ap, float)`
reads back. (Before this was done, a float was converted to an int on
the way in.) A struct passed by value through `...` is not supported.

The same works in C++ (`#include <cstdarg>` or `<stdarg.h>`), in free
functions, namespaces and methods. The rewrite runs after semantic
analysis, which says which calls go through `...` -- resolving overloads
(a `...` overload ranks after every other, so `pick(1)` takes
`pick(int)` over `pick(int, ...)`), methods and namespaces, and marking
float arguments -- and rejects an object passed through `...` (pass a
pointer to it, or a string's `c_str()`). A variadic function's mangled
name ends in `va`: `Log__print__char_ptr_va`. In C, a call sema could
not resolve is still recognised by the function's name.

## The null pointer

In C the null pointer is 0, and programs depend on it: zeroed memory,
uninitialized statics, `if (p)`. Vircon32 C's `NULL` is -1, it accepts no
`int` where a pointer is expected, and no pointer where a condition is.
For C input:

- `NULL`, and a literal `0` assigned to, passed as, or initializing a
  pointer, are written `((void *)0)`;
- `p == NULL` and `p != NULL` become `((int)p) == 0`;
- a pointer used as a condition (`if`, `while`, `for`, `!`, `&&`, `||`)
  becomes `((int)p)`.

The SDK's own functions still speak -1 (`malloc` returns it on failure).
`libc/` wraps the ones a C program calls; do not hand a C null pointer to
an SDK function directly.

## The C library

`libc/` holds the slice of the standard library Rogue needed, plus
curses, written in C and transpiled with the program:

    v32c++ -I <v32c++>/libc ... program.c

(no `-I` once v32c++ is installed: C input also searches the installed
header directory's `libc/`, `/usr/local/Vircon32/v32tools/include/v32c++/libc`
by default), with `#include <v32libc.c>` (and `<v32curses.c>`) once in the program's
one file. See `libc/v32libc.h`.

| Part | What it gives a C program |
|---|---|
| `v32libc.c` | `printf` family, `sscanf`, `malloc`/`free` with a C null pointer, string and ctype functions the SDK lacks, `time`/`localtime`, `exit` (waits for START, then restarts the cartridge), `strerror` |
| `v32term.c` | An 80x24 text screen of 8x15 cells drawn from the BIOS font, with colour, reverse video and the shade blocks (characters 17-20); gamepad polling; an on-screen keyboard; a v32io v32kbd keyboard reader (`v32term_kbd_*`) |
| `v32curses.c` | curses on that screen: windows, `move`/`addch`/`printw`/`mvwinch`, `getch`, refresh |
| `v32file.c` | Files on the memory card: `fopen`, `fread`, `fwrite`, `getc`, `putc`, `fclose`, `rewind`, `fseek`, `remove`, `rename`, `unlink`, `stat` |

### Files on the memory card

The card's first 20 words are the game signature every Vircon32 game
writes (`v32file_signature`, set by the program). After it come a
directory of 8 named files and the files themselves, each a contiguous
run of words. An open file is held whole in RAM and written back when it
is closed, flushed or rewound, so files can change size freely. A card
that is missing or belongs to another game is never written: `fopen`
fails and `errno` says why. A blank card is formatted on first write.

Sizes are in words: `sizeof(int) == sizeof(char) == 1`. Code that writes
"the 4 bytes of an int" (`fwrite(&n, 1, 4, f)`) reads and writes three
words past the variable; it has to say `sizeof n`. That is the one kind
of change Rogue's save code needed.

### A command line

`main(argc, argv)` gets `argc == 1` unless the program defines
`char **v32_main_args(int *argc, char **argv)`, which v32c++ then calls
at the top of `main`. Rogue's title screen is that function: its menu
entries stand for `rogue`, `rogue -r` and `rogue -s`.

## Linking several files

    v32c main.c kernel.c lib.c -o prog.c

Give `v32c` (or `v32c++`, for C++ sources) several files and it links them
itself, as one program. The Vircon32 compiler has no linker and refuses an
undefined function or `extern` variable, so the files are merged before
it ever sees them:

- A prototype or `extern` declaration in one file binds to the definition
  in another. A header (`.h`, `.hpp`) one file has read is not read again by the
  others, guarded or not, as if it said `#pragma once`: its declarations are
  in the program once.
- A file-scope `static` function or variable is private to its file. If
  another file has anything of the same name, it is renamed in the file
  that owns it (`helper` in `b.c` becomes `helper__b`), uses included; a
  local variable or parameter of the same name still hides it. A `static
  inline` in a header exists once and is shared.
- A function defined in two files, or a variable initialised in two, is
  an error: `multiple definition of 'f' (first defined at a.c:3)`.
- A function or `extern` variable that is used and never defined is an
  error: `undefined reference to 'read'`. A prototype nobody calls is
  fine. `--allow-undefined` makes it a warning: the Vircon32 SDK declares
  its own functions, so a prototype for one of those would otherwise be
  reported (an SDK function declared by the SDK header itself needs
  nothing).
- All inputs must be C, or all C++ (the undefined-reference check is for C
  only). The cart XML, `Make.sh` and `Make.bat` are named after the first
  file; the build scripts repeat the other files.
- Each file has macros of its own: what one file `#define`s is not defined
  in the next (`-D` and `-U` apply to every file), as in a real build. A
  struct, typedef or enum with the same name in two files must be the same
  type. A function declared inside another function's body (`extern int
  userret();` there) is not seen by the undefined-reference check.
- C++ files link the same way (classes in a shared `.hpp`, methods defined in
  another file); only C gets the undefined-reference check. The library
  step starts a second copy of the program through `popen` (`_popen` on
  Windows, which has not been tried).

### Transpiling the files one at a time

The C++ files of one program can also be transpiled separately and linked as
objects by v32cc (or a standard C compiler), as a C++ compiler would: each file
but the one with `main` with `-c`, and `--target=v32cc` (or `standard`):

    v32c++ --target=v32cc -c -o obj/vec.c src/vec.cpp
    v32c++ --target=v32cc -c -o obj/ent.c src/ent.cpp
    v32c++ --target=v32cc    -o obj/main.c src/main.cpp
    v32cc -c --target-compat=v32cxx obj/vec.c -o obj/vec.v32o    # and the others
    v32cc obj/main.v32o obj/ent.v32o obj/vec.v32o -o obj/game.asm

- A method declared in a header and defined in another file is called with its
  reference arguments as addresses, constructors and destructors declared and
  defined elsewhere are called (a global object, `new`, `delete`, a derived
  class's destructor), and a class only declared (`class Ent;`) can be
  pointed to. `extern int x;` stays a declaration in a `-c` file; the file
  with `main` defines what nothing defines, as a single program does.
- A class's vtable is defined by the file that defines its key function (the
  first virtual method declared in the class that is neither pure nor written
  in the class body), and declared `extern` by the others. A class with no key
  function gets a `static` vtable in each `-c` file that makes one of its
  objects.
- What C++ makes inline (a method written in the class, an implicit member, a
  pure virtual's do-nothing body, the `new` and `delete` helpers) is `static`
  in each `-c` file that uses it, and left out of a file that does not.
- Giving v32c++ every file at once (above) still makes one program of them and
  needs none of this; the stock compiler has no linker, so this is for v32cc
  and standard C only. `tests/separate.sh` builds `tests/220sep` this way.

### Libraries

    v32c --mklib libm.v32a -I inc src/add.c src/mul.c src/deep.c
    v32c main.c libm.v32a -o prog.c           # or:  -L dir -lm

A library is an index, `libname.v32a`, over its member source files: for
each member, the symbols it defines (external linkage) and the names its
code uses. Linking `main.c` with it takes in only the members that define
something the program needs, and then the members those need, and so on;
the rest are left out, so their code and data cost nothing. A member is
linked like any other input file, so its `static` names are renamed on a
clash and its errors are reported as usual. Listing a member on the
command line as well is fine (it is not taken twice).

- The index holds relative paths and each member's size: keep the members
  where they were, and rebuild the index after changing one (a changed
  member is an error, `library ... is out of date`, not a silent mismatch).
- `-I` and `-D` given to `--mklib` are used to read the members; give the
  same to the link.
- A reference is matched by name: a local variable of the same name as a
  library function inside one function hides that reference there.
- The members are source, not object code, so they are read again at
  every link. `--list-symbols` (internal) is what `--mklib` and the link
  run, as a second copy of the program, to read the symbols of the files.
- `v32c++` makes and links libraries of C++ files the same way. A class counts
  as a whole: when the program needs it, every member that has some of its
  methods is taken. Overloads of a function, and functions of a namespace, may
  each be in a file of their own.

## Low-level helpers

| You write | v32c++ does |
|---|---|
| `__builtin_frame_address(0)`, `__builtin_return_address(0)` (levels 0 and up) | Reads the compiler's frame chain (`[BP]` = caller's BP, `[BP+1]` = return address); a hidden `__v32_get_bp` helper is added when a file uses them. |
| `asm { "mov R1, {&buf}" }`, `{&func}`, `{*p}` | The SDK compiler only interpolates plain variables. `{&x}` becomes a hidden local `int *__v32_a_x = &x;` before the asm (also keeps a function that only asm names alive); `{*p}` a hidden `int __v32_d_p = *p;`. |
| `const int t[] __attribute__((rom)) = {...};` (file scope; integer, char or float literals) | The words are emitted as assembler data in the program image behind a hidden `int *__v32_rom_t(void)`; every use of `t` becomes that call, `sizeof(t)` the element count. Read-only; anything else is reported (`-Wrom`) and kept as a normal global. |
| `unsigned` `<`, `>`, `<=`, `>=`, `/`, `%` | Done as unsigned operations (`--no-unsigned-ops` prints them as written). |
| `--rename old=new` | Renames a function, variable or parameter program-wide, for names that clash with the SDK (struct members are untouched). The SDK headers define their functions: a C function that `misc.h` (added for `new` and `--alloc`) or `video.h` (added for `--alloc`) also defines is an error naming the header (QUIRKS #38). |
| `--yield-points[=N]` | Inserts `if (get_cycle_counter() > N) yield();` at function entry, loop bodies and labels (`--yield-func=`, `--yield-counter=` rename the two functions); `__attribute__((no_yield))`, functions with asm and `__v32_*` helpers are skipped. |
| `--warn-error[=kind,...]`, `--list-warnings` | Turns v32c++'s own warnings (or just the listed kinds) into a failed build with no output file. |

## Limits

- Several files are linked (see above); a single file has one translation
  unit, and there `static` at file scope means nothing.
- `unsigned` is `int` (warned once); `char`, `short` and `long` are one
  32-bit word, so `sizeof(char) == sizeof(int) == 1`.
- `double` and `long double` are `float`, the one 32-bit floating type
  on Vircon32 (the generated C says `float`).
- A union cannot be brace-initialized (Vircon32 C).
- Inline `asm` written for another CPU (RISC-V `asm volatile("wfi")`, CSR accessors) is passed on as it is and means nothing to the Vircon32 assembler: such a function has to be written again.
- Code that assumes `sizeof(int) == 4` (see *Files on the memory card*).
- A compound assignment whose target has a side effect, used as a value
  inside a larger expression, is miscompiled by Vircon32 C (quirk 25 in
  `VIRCON32_QUIRKS.md`); as a statement it is handled.
- K&R parameter declarations (`f(a, b) int a; char *b; { }`) are not
  parsed; prototype-style definitions are.
- Bit-fields: as for C++ (a warning, or `--reject-bit-fields`).
