<!-- {% raw %} -->
# Vircon32-specific output quirks

[Spanish version / en español](VIRCON32_QUIRKS.es.md) | [French version / en français](VIRCON32_QUIRKS.fr.md) <!-- langlinks -->

Every place this project's generated C deliberately diverges from
standard C, in one list, organized by quirk rather than by when it was
discovered. `docs/DESIGN_NOTES.md` has the full round-by-round story of
*how* each of these got found (usually the hard way, against the real
compiler); this document exists for a narrower purpose -- a checklist
for whenever a `--standard-c` (or similar) output mode gets built, so
that work is "go through this list and make each entry conditional"
rather than a re-investigation of the whole codebase.

**The `--target` flag now exists** (`vircon32`/`v32`, the default, or
`standard`/`std`) -- this checklist did exactly what it was written
for. Each entry below is now marked IMPLEMENTED, NOT YET IMPLEMENTED
(a real, deliberate gap), or N/A (nothing needed changing). See
`docs/DESIGN_NOTES.md`'s own entry on this round for the fuller story,
including two real bugs found only by testing actual
`--target=standard` output rather than trusting the plan on paper.

**Convention below**: "Vircon32 requires" is the non-standard form this
project currently always emits. "Standard C" is what a plain, portable C
compiler expects/accepts instead. "Status" says whether the Vircon32
behavior has been confirmed against the real compiler or is still
reasoned-through only. "Where" names the function(s) that would need a
conditional branch.

---

## What this document is -- and is not

**These entries describe Vircon32 C, the OUTPUT language, not what you may
write.** Your C++ (or C) source stays ordinary: v32c++ rewrites every
construct below that Vircon32 C cannot take, so none of them is a
restriction on your input unless the table says so. The headings state
the Vircon32 C rule ("no ternary operator") because the rule is what the
rewrite works around; each entry says what v32c++ does about it. For what
you can and cannot WRITE, read the table below, and the README's "Known
limitations" for the language itself.

**Also fine, and needing no entry at all:** `//` and `/* */` comments
(a backslash at the end of a `//` line continues the comment, as in C++),
adjacent string literals (`"ab" "cd"`, across lines or around a comment),
a backslash-newline inside a literal or a `#define`, function-like
macros, the ternary operator, the comma operator, hex/octal/binary
literals, `1e3`, `.5` and `5.` (`tests/133sample.cpp`, `134sample.c`,
`135sample.cpp` check these on the real toolchain and emulator).

| # | Vircon32 C rule | In your source | Status |
|---|---|---|---|
| 1 | no `struct` keyword on a type | write C++ as usual | handled |
| 2 | `type[n] name` array declarators | `int a[4]` or `int[4] a` | handled |
| 3, 4 | reversed function-pointer syntax | standard or Vircon32 form | handled |
| 5 | pointer null needs `NULL` | `p = 0;`, `p == 0`, `Node *g = 0;`, `T*&` | handled |
| 6 | `void main(void)` only | `int main()` and `return 0;` | handled |
| 7 | prototype parameters need names | names optional | handled |
| 8 | no `new`/`delete` | `new`/`delete` work (malloc-based, or an arena with `--alloc=arena`, or a garbage collector with `--alloc=gc`); `new T[n]` constructs every element, `new T[n]{a, b}` builds the listed ones and constructs the rest, and `delete[]` destroys them; with `--alloc=gc` a pointer one past the end of an array keeps it alive | handled, with caveats |
| 9 | `misc.h` for `malloc`/`rand`... | `<cstdlib>`, `<cstring>` | handled |
| 10 | no ternary operator | `?:` anywhere | **lowered** |
| 11 | one-word parameters and returns | structs and classes by value | **lowered** (unions larger than a word still can't) |
| 12 | no pointer or reference returns | return them freely | **fixed** |
| 13 | no empty structs | allowed | **fixed** |
| 14 | `>>` does not sign-extend | `-8 >> 1` is `-4`; `unsigned` shifts logically | **lowered** (`--no-signed-shift` turns it off) |
| 15 | types before use | as in C++ | n/a |
| 16 | no exponent in float literals | `1e3`, `1.5e-3f`, `.5`, `5.` | handled (printed fixed-point) |
| 17 | few escapes | octal, `\0`, `\x` | handled |
| 18 | no declarations after a `case` label | brace the case body | **your code** |
| 19 | constant array sizes | macros, enums, constant arithmetic | handled |
| 21 | no comma operator | `a, b` anywhere, `for(i=0,j=n;..;i++,j--)` | **lowered** |
| 22 | arrays decay only in `=`, init, argument | `arr + n`, `*arr`, `p == arr` | **lowered** |
| 23 | `const` follows a value that is read | read const values freely | **lowered** (not a `const T*` to `T*` discard); C input drops `const` from the output |
| 24 | no `static`, `extern`, `volatile`, `unsigned`... | accepted; `unsigned` is signed (warning); `static` class members and unnamed bit-fields are errors | handled, with caveats |
| 25 | `a op= b` evaluates the target twice | any | **lowered** as a statement; as a value inside a bigger expression: warning |
| 26 | pointer vs `void *` compare | C input: handled | handled |
| 27 | writing through a returned pointer runs the call 2-3 times | any | **lowered** as a statement |
| 28 | control codes in string literals can't be assembled | any literal, `"\025"` | **lowered** |
| 31 | a short `{...}` list zeroes nothing in a local; a pointer slot is `NULL` | `P z{};`, `int a[8] = {0};`, `R r = {1};` | **lowered** (every list written out in full) |
| 32 | no cast to `void`; no `&` of `((T *)p)[i]` | `(void)x;` | **lowered** |
| 33 | a union takes no brace list | `U u{};`, `U u = {1};` | **lowered** (declaration + assignment of the first member) |
| 34 | no int to an enumeration: `E e = 0;` | `S s{};` with an enum member, `{1, 0}` | **lowered** (`(E)0`) |
| 35 | a struct or union member of struct/union type must be defined before it | `union V { int a; B b; };` | **lowered** (every struct, class and union is written after the ones it holds by value; a cycle is an error) |
| 36 | a pointer to a union may come before the union, after `union U;` | `struct S { U *p; };` then `union U {...};` | **lowered** (`union U;` is written for every union) |
| 37 | a bare enumerator of an `enum class` is "identifier has not been declared" | `Color c = Red;` | **diagnosed** (v32c++ error: write `Color::Red`) |
| 38 | the SDK headers *define* their functions, so a program defining one of the same name is "redefinition" | `void clear_screen(int c) {...}` with `video.h` included | **diagnosed** (v32c++ error naming the header; `--rename`) |

Not covered by any entry because v32c++ has no workaround: templates,
exceptions, RTTI, multiple inheritance, `constexpr`, lambdas,
`mutable`, nested classes, `static` class members -- see the README's
"Known limitations".

---

## 1. No `struct` keyword on a type reference

- **Vircon32 requires**: `struct` only in a forward declaration
  (`struct Name;`) or a full definition (`struct Name { ... };`). Every
  other reference -- a pointer field, a parameter, a local declaration,
  a cast, a `sizeof` -- must be the bare name (`Name *next;`, never
  `struct Name *next;`). This is true from the first forward declaration
  onward, not just after the full definition appears.
- **Standard C**: `struct Name` is valid everywhere a type is named,
  with or without a `typedef`.
- **Status**: Confirmed against the real compiler (`struct Name n;`
  errors "expected '{'"; `emit_vtable_instance`'s own first version hit
  this exact error directly -- see DESIGN_NOTES.md).
- **Where**: `print_type()` (codegen.c) is the single function every
  type-reference emission funnels through, specifically so this rule
  only needs to change in one place. `emit_vtable_struct`,
  `emit_classes`, and `emit_forward_declarations` correctly keep
  `struct` themselves (they emit definitions/forward-declarations, not
  references) and would keep doing so in standard-C mode too, since
  standard C accepts `struct Name { ... };` the same way.
- **For a standard-C mode**: `print_type` needed to ADD `struct` for a
  class reference in standard mode (via `type_to_class`, confirming
  the name is actually a class and not a primitive/typedef) rather
  than the reverse -- this list's own original prediction
  ("nothing needs to change... actually the cheapest entry on this
  whole list") turned out wrong once actually built. The real
  surprise: several OTHER functions build a class's own type name by
  hand -- `emit_new_delete_runtime`, `emit_array_new_runtime`,
  `emit_vtable_struct`, `emit_vtable_instance`, `emit_method_
  prototype` -- entirely bypassing `print_type`, so fixing `print_type`
  alone silently missed all of them. Found only by actually running
  `--target=standard` against a real class-having test and reading the
  output (`struct Shape *v32_new_Shape...` next to a bare, un-prefixed
  `Shape *self = ...` a few lines later), not by re-deriving every call
  site from the plan on paper. Fixed with a new `print_class_type_name`
  helper, applied at every one of those call sites -- **IMPLEMENTED**.

## 2. Array declarators reversed

- **Vircon32 requires**: `int [8] myarray;` -- length before the name.
- **Standard C**: `int myarray[8];` -- length after.
- **Status**: CONFIRMED against the real compiler -- clean build,
  transpile, and compile of the array-using test (`tests/sample26.c`,
  Matthew's report). Function parameters (decay-to-pointer) and array
  initializer lists (`= {1, 2, 3}`), both originally scoped out here,
  are now ALSO implemented (a later round) -- see `var_decl`'s own
  grammar comments and ast.h's `AST_INIT_LIST`. The initializer-list
  VALUE syntax itself (`{1, 2, 3}`) is positional, not C99 designated (v32c++ now accepts C99 designators in its INPUT and writes them out positionally) --
  same reasoning as entry 4's cast-syntax choice below: fewer
  independent pieces of unconfirmed Vircon32-specific syntax to be
  wrong about at once. That specific piece is UNCONFIRMED as of this
  writing (this whole later round was written without bison available,
  same constraint as the original array-declarator work) -- needs
  Matthew's own build, same as every grammar change in this project
  does before being treated as settled.
- **Where**: `print_type()` (codegen.c) emits `ElementType [N]` for an
  `AST_ARRAY_TYPE` node; every call site already appends the variable
  name afterward the same way it does for every other type, so no
  caller needed to change at all once `print_type` handled the new
  kind. `parser.y`'s `var_decl` accepts array declarators on the input
  side in BOTH the standard-C form (length after the name) and an
  alternate Vircon32-native-style form (length before the name) --
  see quirk-tracking entry below, "Two accepted C++-side input forms."
  `param` separately accepts `int arr[]`/`int arr[8]`, decaying straight
  to an ordinary pointer type at parse time (real C/C++ semantics
  exactly) -- no AST_ARRAY_TYPE involved for a parameter at all, so no
  further sema/lower/codegen work was needed for that specific piece.
- **For a standard-C mode**: this prediction held up exactly --
  `print_type`'s own "prefix, then caller appends the name"
  architecture genuinely can't produce `ElementType name[N]` on its
  own, since the bracket has to come AFTER the name, not before. Fixed
  with a new `print_array_suffix` helper, called by whichever CALLER
  prints the name -- found by tracing every `print_type` call site in
  codegen.c and confirming only two actually need it
  (`print_var_decl_inline`, covering both local variables and globals;
  `emit_struct`'s own data-field loop) -- a function's own return type
  and every parameter's own type can never be arrays at all (illegal
  to return an array by value in C/C++; `param`'s own grammar decays
  an array parameter straight to a pointer at parse time, so no
  `AST_ARRAY_TYPE` node is ever built for one). Multi-dimensional
  arrays (nested `AST_ARRAY_TYPE`) work correctly in both modes with
  no extra code -- **IMPLEMENTED**. The initializer-list syntax itself
  needed no change at all, exactly as predicted -- `{1, 2, 3}` is
  valid, unmodified standard C too.

## Two accepted C++-side input forms for arrays (not a Vircon32-vs-
standard-C quirk itself, but a related design decision worth tracking
in the same place)

Matthew asked whether the C++-side input could accept EITHER standard
array syntax (`int scores[8];`) OR Vircon32's own native style
(`int [8] scores;`) as valid input, specifically so someone already
fluent in Vircon32 C -- or transitioning from it -- never has to learn
a second, unrelated declarator convention if they don't want to, while
someone coming from ordinary C++ can just write what they already know.
Both produce an identical `AST_ARRAY_TYPE`; the AST carries no memory of
which spelling was used, and output is always Vircon32's required form
regardless. Confirmed feasible without grammar ambiguity by reasoning
through the LALR(1) lookahead at each decision point (not yet confirmed
by an actual bison build -- see the array-declarators entry above).
Matthew's own framing for this, worth keeping as a standing principle
for future syntax work rather than a one-off: "let the C++ appear
normal, even if the transpile has to adjust things" -- extend the same
dual-acceptance approach to function-pointer declarators whenever that
work happens, rather than deciding it fresh each time. If dual
acceptance for some future construct turns out to create real grammar
conflicts, the fallback is the plain standard-C form alone, not the
Vircon32-native one -- ordinary C++ readability was judged the more
important default to protect.

## 3. Function-pointer declarator syntax reversed

- **Vircon32 requires**: `ReturnType(ParamTypes)* name;` -- e.g.
  `int(Shape *)* Shape__area__void;` for a vtable slot.
- **Standard C**: `ReturnType (*name)(ParamTypes);` -- e.g.
  `int (*Shape__area__void)(Shape *);`.
- **Status**: Confirmed against the real compiler (vtable struct field
  emission, `tests/sample7.cpp`/`sample14.cpp` onward).
- **Where**: `emit_vtable_struct` (codegen.c) builds this declarator
  directly, inline, rather than through `print_type` for the vtable-
  slot case specifically. A later round also added an
  `AST_FUNC_PTR_TYPE` case to `print_type` itself, for the separate
  C++-side function-pointer variable-declaration feature (`int (*fp)
  (int, int);` and Vircon32's own `int(int, int)* fp;` spelling) --
  that case has the identical reversed-declarator shape.
- **For a standard-C mode**: IMPLEMENTED, in a follow-up round.
  Solved differently than `print_type` alone could manage: a new
  `print_type_and_name` (codegen.c) builds the ENTIRE standard-mode
  declarator (return type, name, any array dimensions, parameter
  list) as one self-contained unit, at each of the two call sites
  that can ever reach a function-pointer-typed declaration
  (`print_var_decl_inline`, `emit_struct`'s own field loop -- and,
  through it, `emit_unions` too -- confirmed directly that
  `ast_wrap_func_ptr` is only ever called from `var_decl`'s own
  grammar, and `var_decl` is what both a variable declaration and a
  class member reduce to; no parameter or return type can ever be
  function-pointer-typed in this grammar). Array-of-function-pointers
  composition works too (`ReturnType (*name[N])(Params);`, standard
  C's own syntax for it), confirmed directly against
  `tests/sample66.cpp`'s own output. `emit_vtable_struct` and
  `emit_vtable_instance` (their own inline declarator/cast text,
  never routed through `print_type` at all) got the identical fix
  applied separately, confirmed against `tests/sample14.cpp`'s own
  vtable output. No grammar changes were needed for any of this --
  every part of the fix lives in codegen.c.

## 4. Function-pointer CAST syntax, same reversed pattern

- **Vircon32 requires**: `(ReturnType(ParamTypes)*)expr` -- matching
  the declarator pattern with no name inside the parens. E.g.
  `(int(Shape *)*)&Square__area__void`.
- **Standard C**: `(ReturnType (*)(ParamTypes))expr` -- e.g.
  `(int (*)(Shape *))&Square__area__void`.
- **Status**: Confirmed against the real compiler
  (`tests/sample24.c`, a clean compile end to end -- this was the one
  genuinely uncertain piece of the vtable-instance work, now settled).
- **Where**: `emit_vtable_instance` (codegen.c), the cast-insertion
  branch for a vtable slot whose current implementation's declaring
  class differs from the field's canonically-declared one.
- **For a standard-C mode**: IMPLEMENTED alongside #3 above, in
  `emit_vtable_instance`'s own cast-insertion branch -- standard C's
  own function-pointer cast has an EMPTY `()` where a declarator's
  own name would go (there's no name to give a cast), `(ReturnType
  (*)(Params))expr`, confirmed directly against `tests/sample14.cpp`'s
  own output.

## 5. Pointer null-initialization requires `NULL`, not `0` -- HANDLED

- **Vircon32 requires**: `NULL` (or an explicit cast, `(Type *)0`) for a
  null pointer. A bare `0` is rejected ("cannot assign int to ...
  pointer").
- **Standard C**: `0` and `NULL` are interchangeable for a pointer
  initializer/assignment.
- **Status**: Confirmed against the real compiler
  (`(Node *) 0` tested directly, per DESIGN_NOTES.md's receiver-cast
  round).
- **For Vircon32 mode**: **HANDLED**: a literal 0 assigned to, compared
  with or returned as a pointer is printed `NULL` (`p = 0;`, `p != 0`,
  `fn = 0;`; see #24 for the preprocessor side). `tests/135sample.cpp`.
- **For a standard-C mode**: emitting a bare `0` would already be
  correct standard C, so -- like #1 -- standard-C mode is the simpler,
  unmodified default; Vircon32 mode is the one that needs the
  substitution.

## 6. `void main(void)`, unconditionally, regardless of source declaration

- **Vircon32 requires**: the program's entry point must be exactly
  `void main(void)` -- no return value, ever, regardless of what the
  C++ source declared (`int main()`, `void main()`, or anything else).
  `return expr;` inside it becomes `expr; return;` (evaluate, discard,
  return with no value).
- **Standard C**: `main` conventionally returns `int` (`return 0;` or a
  real exit code), though a compiler-specific `void main()` is also
  widely tolerated in practice.
- **Status**: Confirmed against the real compiler (present since the
  first `-c`/`-o` round; every `main`-having test compiles clean).
- **Where**: sema.c's mangling pass special-cases the name `main` to
  stay unmangled; `emit_function_definition` (codegen.c) forces the
  return type to `void` and applies `strip_return_value` specifically
  for it.
- **For a standard-C mode**: the deliberate decision this list itself
  flagged as needed got made -- standard mode honors whatever return
  type the C++ source actually declared for `main` (typically `int`),
  preserving real `return` statements rather than stripping them, since
  forcing `void` would have changed actual program behavior (an exit
  code becoming unobservable), not just surface syntax. Implemented as
  a single `force_void_main` condition
  (`name == "main" && g_target == TARGET_VIRCON32`), computed
  identically in both `emit_function_header` and `emit_function_
  definition` rather than threaded through as a parameter, specifically
  so the two can never independently drift out of sync about whether a
  given `main` gets the void-forcing/return-stripping treatment --
  **IMPLEMENTED**.

## 7. Function prototypes require explicit parameter names

- **Vircon32 requires**: every parameter in a PROTOTYPE (not just a
  definition) needs a name -- `void foo(int x, int y);`, not
  `void foo(int, int);`.
- **Standard C**: parameter names in a prototype are optional.
- **Status**: Confirmed against the real compiler (present since the
  first working prototype-emission round).
- **Where**: `emit_function_prototype`/`emit_method_prototype`
  (codegen.c) already always print the parameter's own name, taken
  directly from the AST -- there was never a code path that omitted it,
  so there's nothing to toggle here specifically.
- **For a standard-C mode**: no change needed at all -- naming every
  parameter is valid, unremarkable standard C too. Not actually a
  divergence this project would need to reverse, just a Vircon32
  requirement that happens to already be a strict subset of what
  standard C allows.

## 8. `new`/`delete` have no native equivalent in EITHER dialect

- Not a Vircon32-vs-standard-C divergence at all -- plain C (Vircon32's
  or otherwise) has no `new`/`delete` keyword. This project's
  `v32_new_*`/`v32_delete` translation (`malloc`/`free`-based
  allocation plus an explicit constructor call) would stay exactly the
  same in a standard-C mode; only the header providing `malloc`/`free`
  changes (#9, below).
- **Where**: `lower.c`'s `new_delete_rewrite_expr`,
  `codegen.c`'s `emit_new_delete_runtime`/`emit_v32_delete`.
- **For a standard-C mode**: no change to the translation strategy
  itself -- **N/A, confirmed**. The `v32_new_`/`v32_delete` NAME
  PREFIX itself was briefly reconsidered while building `--target`
  (would a standard-C mode want a less Vircon32-flavored prefix?) and
  deliberately left alone: it's an internal naming convention
  (matching `__v32_ret_tmp0` and others), not a portability concern,
  and this entry's own framing here already said so.

## 9. `misc.h` is Vircon32's own header name for `malloc`/`free`/etc.

- **Vircon32 requires**: `#include "misc.h"` for `malloc`, `free`,
  `memset`, `memcpy`, `rand`, `srand`, `exit`, and others.
- **Standard C**: `#include <stdlib.h>` (`malloc`/`free`/`rand`/
  `srand`/`exit`), `#include <string.h>` (`memset`/`memcpy`).
- **Status**: Confirmed -- `misc.h` provided directly (Matthew's own
  copy of Vircon32's standard library source), and `#include "misc.h"`
  compiles clean end to end (`tests/sample17.c` onward).
- **Where**: `codegen_run`'s own `needs_misc` block (codegen.c).
- **For a standard-C mode**: implemented as predicted -- simple string
  substitution, `#include <stdlib.h>` in place of `"misc.h"` under the
  same `needs_misc` condition. Confirmed directly (not assumed) that
  this project's own generated code never emits a `memset`/`memcpy`
  call of its own, so `<string.h>` was never actually needed --
  **IMPLEMENTED**.

---

## 10. Vircon32 C has no ternary operator -- LOWERED (`?:` is fine in your source)

- Not a declarator-shape or keyword divergence like every entry above
  -- Matthew reported the real Vircon32 C compiler rejects `cond ? a :
  b` outright, in any form. Unlike every other entry in this list, this
  one isn't about EMITTING the right spelling; it's about not being
  able to emit the construct at all.
- **Standard C**: supports the ternary operator natively; standard-mode
  output keeps `cond ? a : b` exactly as the C++ source wrote it, no
  rewriting at all.

- **Status**: CONFIRMED  by an  actual Vircon32  compiler run:  a ternary
  nested inside a call argument (`add(x > y ? x : y, 1)`) transpiled with
  the literal  `?`/`:` characters still  in it,  and the real  Vircon32 C
  compiler  rejected it  with "character  '?' is  not a  valid identifier
  start"  --  its  own  lexer   doesn't  even  recognize  the  character,
  confirming  this  is a  hard,  unconditional  rejection, not  merely  a
  parser-level one.

- **Where**: a new, dedicated lowering phase (`lower.c`, phase 10,
  `rewrite_ternary_*`) rather than a `codegen.c` conditional -- this is
  a genuine AST-level rewrite (ternary expression -> if/else
  statement), not a printing choice, so it couldn't live in codegen.c
  the way every other entry's own fix does.
- **For Vircon32 mode**: **IMPLEMENTED**, now covering every position a
  ternary can appear in, in two tiers. A ternary that is DIRECTLY a
  var_decl's own initializer, DIRECTLY the rhs of a plain `=`
  assignment to a bare identifier, or DIRECTLY a return expression is
  rewritten with NO temporary variable at all (each of these three
  shapes already has a natural place to put the value). Chained/nested
  ternaries within that same set of shapes (`cond1 ? a : cond2 ? b :
  c`, a common, idiomatic pattern, not a rare edge case -- confirmed
  via `tests/sample58.cpp`'s own `classify`, already in this project's
  suite before this phase existed) are fully unwound via recursion on
  each newly-built branch, not just the outermost level. Every OTHER
  position -- inside a call argument, as part of a larger arithmetic/
  subscript/member expression, assigned through anything other than a
  bare identifier -- is now ALSO handled, by hoisting the ternary into
  its own freshly-declared temporary (`__v32_tern_tmpN`), set via an
  ordinary if/else inserted immediately before the current statement;
  confirmed end to end against `tests/sample71.cpp`'s own `add(x > y ?
  x : y, 1)`, which now transpiles with zero `?`/`:` characters
  anywhere in the output and, run in standard mode, computes the
  correct value (11). Two narrow boundaries remain, stated plainly
  rather than silently missed: a ternary inside a for-loop's own init/
  cond/incr clauses (restructuring the loop itself, e.g. into an
  equivalent `while`, isn't attempted); and one reachable only through
  a brace-less single-statement slot (`if (cond) foo(cond2 ? a : b);`
  with no block around it) -- inserting a preceding temp declaration
  needs a real statement list to splice into, which only a block
  provides. See `hoist_ternaries_in_expr`'s own doc comment in
  `lower.c` for the full reasoning, including why the direct-assignment
  shape specifically still needs a narrower check than "any
  assignment" (an arbitrary lvalue duplicated across both branches
  would risk double-evaluating a side effect inside it -- the generic
  hoist sidesteps this entirely, since it introduces a fresh temp
  rather than duplicating the original lvalue).
- **Update (20261001-dev): every position, with C++ evaluation rules.**
  The TEMPEST 32K demo hit a `?` that leaked through to the generated C
  despite the above. A sweep of 31 contexts found the real gaps: switch
  case bodies (never visited at all), `else if` conditions, all three
  `for` clauses, brace-less bodies, labeled statements, initializer
  lists, and a ternary used as another ternary's condition. Phase 10 was
  rewritten to cover all of them -- the two "narrow boundaries" above
  are gone -- and to keep C++'s evaluation rules, which the old hoisting
  didn't: branches are rewritten inside their own if/else (the untaken
  side never runs, so `p ? p->x : 0` is safe), a ternary on the right of
  `&&`/`||` runs only when the left side doesn't decide, and a ternary
  in a loop condition is re-evaluated every pass (the loop becomes
  `while (1)` with the test at the top; a first-pass flag handles
  do-while and the `for` increment so `continue` keeps its meaning).
  After the phase, `check_no_ternaries` guarantees no `?` reaches the
  output: a leftover outside a function body is folded if it's an
  integer constant, otherwise reported as an error at its line.
  `tests/97sample.cpp` checks all of this at run time on the emulator.

---

## 11. Parameters and return values must be exactly one word -- no by-value structs/unions/arrays larger than that -- LOWERED for structs

- **Update (20261003)**: no longer a warning for structs and classes.
  Confirmed against the real compiler ("functions cannot return values
  of size > 1", "functions cannot pass arguments of size > 1"), and
  **rewritten** in Vircon32 mode by lower.c phase 9b:
  - a function returning a multi-word struct becomes `void` and takes a
    hidden `T *__v32_ret` (right after `this` in a method); `return E;`
    becomes `*__v32_ret = E; return;`
  - a multi-word struct parameter becomes `const T *__v32_byval_name`,
    and the callee starts with `T name = *__v32_byval_name;`, so it still
    has its own copy to modify;
  - at the call, `T c = f(a);` -> `T c; f(&c, &a);`, `c = f(a);` ->
    `f(&c, &a);`, `return f(a);` -> `f(__v32_ret, &a); return;`. Anywhere
    else the result goes into a temporary declared at the top of the
    function, spliced in as `(f(&tmp, &a), tmp)` and then flattened by
    the comma lowering (#21), which keeps loop conditions and && / ||
    right;
  - function-pointer types (typedefs, variables, members, parameters,
    vtable slots) are rewritten the same way. Mangled names don't change.
  - A ONE-word struct still travels natively, but `one(42).v` is not
    accepted downstream ("cannot emit memory placement when an expression
    has none"); the result is parked in a temporary first.
  Cost: one struct copy per by-value parameter per call, and one for a
  result that isn't written straight into its destination. Not covered:
  unions. `tests/101sample.cpp` checks all of it at run time. The text
  below is the original entry.


- **Vircon32 requires**: a function's own parameters and return value
  must each be exactly one word in size. A struct, union, or array
  larger than one word cannot be passed or returned BY VALUE at all --
  a pointer to it must be used instead (matching this project's own
  existing choice for every method's own receiver, `ClassName *this`,
  already pointer-based for an unrelated reason). Reported directly by
  Matthew, quoting Vircon32's own documentation: "functions cannot use
  parameters or return values of size different from 1. That is: they
  cannot use arrays, unions or structures (unless their size is just a
  single word). Instead they must operate with pointers to them."
  Passing an array BY DECAYING TO A POINTER (`void foo(int arr[8])`,
  already how this project's own `param` grammar treats an array
  parameter -- see entry #2 above) is explicitly fine, same as
  standard C; the restriction is specifically about passing/returning
  a fixed-size AGGREGATE (struct/union/array) as a genuine, by-value
  copy.
- **Standard C**: no such restriction -- an ordinary struct, union, or
  (via a wrapping struct, since C itself doesn't allow a bare array
  parameter or return type either) array of any size can be passed or
  returned by value.
- **Status**: Reported directly by Matthew, quoting Vircon32's own
  documentation -- not yet independently confirmed against the real
  compiler by transpiling and compiling a deliberately-oversized
  by-value parameter or return type to see the specific error Vircon32
  produces, the same evidentiary gap entry #10 (ternary) already has.
- **Where**: `lower.c`'s `check_word_sizes_classes`/`check_word_sizes_
  free_functions`, run immediately after `compute_struct_layouts`
  (needs the field counts it computes) but before anything else in
  `lower_run` -- a warning-only pass, not a transformation, so it
  doesn't need a numbered phase slot of its own.
- **For a standard-C mode**: no change needed -- this restriction is
  Vircon32-specific, matching entry #1's own "vircon32 mode is the one
  that needs the extra treatment" shape; the check itself is gated on
  `g_target == TARGET_VIRCON32` at each call site.
- **IMPLEMENTED**, once Matthew confirmed the numbers this entry's own
  first version said were missing: Vircon32 is a 32-bit, word-based
  machine (1 word = 32 bits), and `int`/`float`/every pointer are
  already exactly one word -- crucially, `char`/`short`/`double`/etc
  (recent-compiler aliases) are "mere syntactic sugar" over the same
  4-byte word underneath, so EVERY field of ANY supported primitive
  type is exactly one word, with no per-type size table needed at
  all. A class/struct's own size in words is therefore just its
  `StructLayout`'s own field count (data members plus a vtable
  pointer, if any) -- `sema_warning` (exposed from sema.c, not static
  anymore, so lower.c can reuse the same counting/formatting machinery
  rather than duplicating it) fires when a bare (not pointer, not
  reference -- `const`-qualified still counts) class/struct parameter
  or return type has more than one such field.
  A real, if narrow, gap remains: an array-typed or nested-struct-
  typed DATA MEMBER only ever contributes ONE to its own `StructLayout`
  count here, even though it may itself be several words wide, so a
  struct with exactly one such field could still under-count as
  "one word" when it's actually more -- the same conservative
  direction (miss a violation rather than warn on valid code) as
  every other best-effort check in this project. Unions are
  deliberately not checked at all: an ordinary union of simple
  primitive members is already exactly one word by construction
  (members overlap, not stack), so only a union containing an array or
  nested-struct member large enough to itself exceed one word would
  violate this -- narrower still than the struct gap above, and not
  pursued this round.
- **A genuinely valuable finding from testing this against the
  existing suite, not invented for the occasion**: `tests/sample9.cpp`
  and `tests/sample15.cpp` (both exercising operator overloading on a
  `Vector2D` class -- `x`/`y`, two `int` fields, two words) both
  triggered this warning repeatedly. Matthew asked for these to be
  corrected. Originally PARTIALLY fixed: every `Vector2D` PARAMETER
  took `const Vector2D &` instead of by value, eliminating that half of
  the warnings, but the RETURN side couldn't be fixed at all -- see
  entry #12 below, the real, separate, previously-undiscovered gap this
  correction attempt is what surfaced (no function anywhere in this
  grammar could return a pointer or reference type). NOW FULLY fixed,
  once entry #12 closed: both samples were rewritten again to return
  `Vector2D *` (heap-allocated via `new`) from every value-producing
  operator, eliminating the by-value-return warning entirely rather
  than just documenting it as a known limitation.

## 12. No function can return a pointer or reference type at all -- FIXED

- Not a Vircon32-specific quirk -- a general, previously-undiscovered
  gap in this project's own grammar, surfaced while trying to fix
  entry #11's own `sample9`/`sample15` findings by having a value-
  producing operator overload return a pointer instead of a multi-word
  struct by value.
- **Confirmed directly**: `int *getPtr(int x) { return &x; }` and
  `int &getRef();` (inside a class) both used to fail to parse --
  `func_header`'s own grammar (`type_spec func_name '(' ...`) had no
  `pointer_opt` between the return type and the function name at all,
  unlike `var_decl`/`param`, which both already did. This applied to
  EVERY function in this grammar, not just operators -- an entirely
  ordinary `Shape *makeShape()` failed the same way. `out_of_line_def`
  had the identical gap in its own, separate grammar production.
- **Fix**: `pointer_opt` added to both `func_header`'s and
  `out_of_line_def`'s first alternatives, wrapping the return type via
  `ast_wrap_pointer`/`ast_wrap_reference` exactly like `var_decl`
  already does. `%expect` actually went DOWN, from 26 to 25 -- verified
  with a real `bison -d`/`bison -v` run (not assumed): giving
  `out_of_line_def` its own `pointer_opt` right after `type_spec`,
  matching `var_decl`, means the two productions now agree on shifting
  through `pointer_opt` first, eliminating a pre-existing 1-shift/
  reduce fork between them rather than adding a new one. See the
  comment on `%expect` in `parser.y` for the full, bison-verified
  reasoning.
- **Lowering, three parts**, all in `lower.c`:
  1. A reference RETURN needs the same implicit "take the address"
     treatment a reference PARAMETER already gets at its call site --
     `inject_reference_return_address_stmt` wraps `return expr` in
     `address_of_if_needed` whenever the enclosing function's return
     type is `AST_REFERENCE_TYPE`, run in phase 3/4 (before phase 5
     ever relabels `AST_REFERENCE_TYPE` to `AST_POINTER_TYPE`, the same
     ordering requirement the existing reference-parameter fix already
     documents).
  2. `fix_references_in_method`/`fix_references_free_functions` (phase
     5) now also relabel the FUNCTION'S OWN return type from
     `AST_REFERENCE_TYPE` to `AST_POINTER_TYPE` -- previously this
     phase only ever touched parameter/local types, never a function's
     own return type.
  3. A reference-returning CALL now gets an explicit dereference
     inserted at its use site (`finalize_calls_expr`'s `AST_CALL`
     case) -- the symmetric case to (1): a C++ reference return acts
     like the referent itself, so `int x = obj.getRef();` needs a
     `*` inserted around the (now pointer-returning) call, or it would
     assign the address instead of the value. Caught by actually
     compiling generated code, not guessed at (see below).
- **Two adjacent, pre-existing bugs found and fixed along the way**,
  both surfaced only once this round finally had a working bison+flex
  toolchain available to actually COMPILE generated output, not just
  parse-check it:
  - `address_of_if_needed` only recognized `AST_POINTER_TYPE` as
    "already pointer-like, don't add `&`" -- not `AST_REFERENCE_TYPE`.
    Since phase 3/4 runs before phase 5 relabels references to
    pointers, a bare reference PARAMETER forwarded as another
    reference-typed argument (e.g. `addThem(const Vector2D &a, const
    Vector2D &b)` computing `a + b`, resolving to `operator+(const
    Vector2D &other)`) got a wrongly-inserted extra `&`, producing a
    double pointer (`const Vector2D **` where `const Vector2D *` was
    expected) -- a real compile error, caught by actually building
    `tests/sample15.cpp`'s generated C. Fixed by also treating
    `AST_REFERENCE_TYPE` as "already pointer-bound" in
    `address_of_if_needed`.
  - A leftover from this same investigation, left open at the time --
    **since FIXED, in a later round, after an actual Vircon32 compiler
    run turned it from a gcc warning into a real bug report**: this
    project still doesn't MODEL const-correctness on a method's own
    `this` receiver (no error for calling a non-const method through a
    const reference in the first place -- see entry on `const` in the
    README's own "what doesn't exist yet" list), but forwarding a
    `const Shape &`/`const Shape *` as a non-const method's receiver
    now gets an explicit const-stripping cast inserted
    (`Shape__area__void((Shape *)s)`) rather than a plain, uncasted
    pointer assignment. gcc only ever gave this a
    `-Wdiscarded-qualifiers` WARNING (`const struct Vector2D *` passed
    where a plain `struct Vector2D *this` is expected); the real
    Vircon32 compiler rejects it OUTRIGHT ("cannot assign const struct
    Shape* to struct Shape*: discards const qualifier"), a hard type
    error, confirmed directly against `tests/sample68.cpp`'s own
    `getArea(const Shape &s) { return s.area(); }`. Fixed in
    `cast_receiver_if_needed` (`lower.c`): the cast this function
    already inserted for a base/derived class MISMATCH is now ALSO
    inserted whenever the object being forwarded is const-qualified but
    the target method's own injected `this` isn't (a const method
    receiving a const object needs no cast at all -- both sides already
    agree, checked via the target's own `this`-parameter type,
    `receiver_type_is_const`). This is the honest fix given this
    project's own deliberate choice not to enforce const-correctness --
    it makes the permitted-but-unchecked case actually COMPILE, the
    same way an explicit `const_cast` would in real C++, rather than
    starting to reject code this project has never rejected before.
- **Verified end-to-end**, not just parse-checked: with a real
  bison+flex toolchain built from source in this round's own sandbox
  (flex wasn't previously available here; see `docs/DESIGN_NOTES.md`),
  `tests/sample9.cpp`, `sample15.cpp`, and the new, dedicated
  `tests/sample72.cpp` (a non-operator pointer/reference-return test:
  an in-class + out-of-line pointer-returning method, a free function
  returning a pointer, and a reference-returning method) all transpile
  cleanly, and their generated C compiles with plain `gcc` with zero
  errors. `sample72.cpp` was additionally compiled and RUN directly
  (`--target=standard`), producing exactly the expected output
  (`viaPointerMethod=7 viaFreeFunction=7 viaReference=7`).
- **Where**: `func_header`/`out_of_line_def` (`parser.y`);
  `inject_reference_return_address_stmt`, `finalize_calls_in_method`,
  `finalize_calls_free_functions`, `fix_references_in_method`,
  `fix_references_free_functions`, `finalize_calls_expr`'s `AST_CALL`
  case, and `address_of_if_needed` (`lower.c`).
- **Impact on entry #11 above**: this closes the reason `sample9`/
  `sample15` could only be partially corrected -- both now return
  `Vector2D *` (heap-allocated via `new`) instead of a multi-word
  struct by value, avoiding the word-size warning entirely, and both
  are rewritten to do so as part of this fix.

---

## 13. Empty structs are rejected outright -- FIXED

- **Vircon32 requires**: every `struct` definition to have at least
  one member. A class with no data members and no vtable of its own --
  a method-only "verb" class with no state, such as a `friend`-granted
  accessor/helper class (`tests/79sample.cpp`'s own `BoxPrinter`) --
  otherwise lowers to a genuinely empty `struct BoxPrinter {\n};\n`.
- **Standard C**: an empty struct is a well-known, silent gcc extension
  -- accepted with no warning at all even under `-Wall -Wextra`, which
  is exactly why this project's own `--target=standard` + gcc
  verification sweeps never caught it; only a real Vircon32 compile
  run did.
- **Status**: Reported directly by the user, quoting the real
  compiler's own error verbatim: `structures must have at least 1
  member`.
- **Where**: `emit_struct` (`codegen.c`).
- **Fix**: when a class's own `StructLayout` has zero fields (no data
  members, no vtable pointer), `emit_struct` inserts a single unused
  `char __v32_empty_struct_pad;` placeholder field -- never referenced
  by name anywhere else in the generated code, purely there to give
  the struct one member. Applied in BOTH target dialects, not gated to
  Vircon32-mode only: a struct that's valid in one of this project's
  own output modes and not the other, for a difference the user never
  wrote themselves, would be a confusing, purely accidental divergence
  between the two.
- **IMPLEMENTED** for both `--target=vircon32` and `--target=standard`.

---

## 14. Right shift does not sign-extend negative values -- LOWERED

- **Vircon32 C**: `>>` is a logical shift. The CPU has one shift
  instruction, `SHL`, and a negative count shifts right without
  extending the sign, so `-8 >> 1` is `0x7FFFFFFC`, not `-4`. Standard C
  leaves `>>` on a negative int implementation-defined, but gcc, clang
  and every compiler a program gets tested with shift arithmetically.
- **For Vircon32 mode**: **LOWERED** (20261016, lower.c phase 11,
  `v32_signed_shift`). A `>>` or `>>=` of a SIGNED value becomes

  ```c
  x >> n    ->   ((x ^ s) >> n) ^ s        s = -(x >> 31)     // 0, or -1 if x < 0
  ```

  For a negative x, `~x` is non-negative, so shifting it logically IS
  arithmetic, and complementing the result gives `floor(x / 2^n)`. n = 0
  works; like C, n must be 0 to 31. x is written three times, so it is
  only written out when it is a variable, a member, a `*p`, or an element
  with a simple index (no calls, no `++`); any other operand goes through
  one call of `__v32_sar(x, n)`, a small function added to the top of the
  generated C when it is needed. `x >>= n` becomes `x = <the above>`
  (Vircon32 C evaluates a compound target twice itself, see #25; a target
  with a side effect has been split out of the statement before this).
- **What stays a plain, one-instruction `>>`**:
  - an `unsigned` operand, which C shifts logically too. This is what
    `unsigned` is for now: the type remembers it (`AstNode.is_unsigned`,
    set by the lexer for `unsigned`, a `u` suffix, or a literal above
    INT_MAX; through typedefs, casts and arithmetic on it), even though
    it prints as `int`;
  - a value known to be non-negative: a literal, `x & 0xFF`, a comparison;
  - a shift masked by a small positive constant, `(x >> 4) & 15`,
    `(state >> 16) & 32767`: the bits an arithmetic shift would fill in
    are masked off again;
  - `x >> 0` (just x), and two constants, which are folded (`-8 >> 1` is
    written `(-4)`).
- **Cost**: about five instructions instead of one for a variable
  operand; a call for anything else. In a hot loop of fixed-point math,
  declare the value `unsigned` if it is never negative, or build with
  `--no-signed-shift` to print every `>>` as written (then a negative
  operand shifts logically, as before; `tests/137sample.cpp`).
- `unsigned` `<`, `>`, `<=`, `>=`, `/` and `%` are lowered too (sign-bit flip for
  compares, an AST-built `__v32_udiv`/`__v32_umod` helper, a shift or mask for
  a power-of-two constant); `--no-unsigned-ops` turns it off
  (`tests/167sample.c`). **Not done**: a conversion of `unsigned` to float
  above INT_MAX still reads it as negative (the lexer says so once).
- Standard target: nothing to do. `tests/136sample.cpp` (C++),
  `tests/138sample.c` (C) and `tests/137sample.cpp` (the flag) check all of
  it on the emulator, including negative odd values, INT_MIN, a side effect
  in the target, and unsigned operands.

---

## 15. Types must be declared before use (as in C++)

types must be declared before use — an enum used before its declaration
fails with a  misleading expecting COLONCOLON error,  because the lexer's
TYPE_NAME classification  is registration-order dependent."  A friendlier
sema/lexer  diagnostic (e.g.  "GameDifficulty  used before  declaration")
would make this much easier to spot than the parser error.

---

## 16. Float literals: no exponent form, and a whole number needs its `.0` -- FIXED

- **Vircon32 C**: rejects exponent notation outright -- `1e8`, `1.0e8`
  and `1.5e-3` all fail with "bad floating point literal" (confirmed
  against the real compiler). `5.` and `0.0015` are fine; `.5` is not.
- **The bug this exposed in v32c++**: float literals were printed with
  `%.17g`, which (a) drops the decimal point from whole numbers, so
  `t / 34.0` came out as the INTEGER division `t / 34` -- compiled
  cleanly and silently produced wrong values (the TEMPEST 32K camera
  pull-back that never moved), and also hit `v32/math.hpp`'s
  `value / 2147483647.0` -- and (b) switches to exponent form below
  1e-4, which the Vircon32 lexer then rejects.
- **Input spellings (20261016)**: the lexer takes every C float form --
  `1e3`, `1e3f`, `5.`, `.5`, `1.e3`, `2E+2`, `3.14f`. (Until then only
  `digits.digits` matched: `1e3` and `.5` were syntax errors.)
  `tests/135sample.cpp`.
- **For Vircon32 mode (and standard)**: **FIXED** -- `codegen.c`'s
  `format_float_literal` prints fixed-point with the fewest decimals that
  read back as the same value (`34.0`, `0.1`, `0.00001`), never an
  exponent.

---

## 17. Escapes: no octal, no `\0`, `\x` takes exactly two digits -- FIXED

- **Vircon32 C**: its lexer knows `\n \r \t \\ \' \"` and `\xHH` with
  EXACTLY two hex digits. Anything else -- including `\0` and every octal
  escape -- draws "unknown escape character" and decodes as the character
  itself: `'\0'` becomes `'0'` (48), so a `c != '\0'` test compares
  against the wrong value.
- **For Vircon32 mode**: **FIXED** -- char literals print `'\x00'` for
  NUL (and `\xHH` for any other non-printable); string literals have
  every escape outside that set rewritten to `\xHH`
  (`print_vircon32_string`). The C++ side now decodes hex and octal
  escapes correctly too (`ast_decode_escape`): `'\x41'` used to read as
  `'x'`.

---

## 18. No declarations in a switch body after a case label -- brace the case body

- **Vircon32 C**: "variables cannot be declared in a switch after
  case/default are used" -- any declaration at the top level of a switch
  body after the first label, initialized or not (confirmed against the
  real compiler). Inside a nested `{ }` block within the case is fine.
- **For Vircon32 mode**: temporaries v32c++ itself introduces in a case
  body (the ternary rewrite's `__v32_tern_tmpN`) are wrapped in their own
  block. A declaration written directly in a case body is still the
  program's own error; brace the case body.

---

## 19. Array sizes may be constant expressions

- **Vircon32 C**: accepts macros, enum constants and constant
  arithmetic in an array dimension: `int[ M * 2 ] b;`, `int[ N2 ] c;`,
  `int[ B ] d;` all compile (confirmed against the real compiler).
- **For Vircon32 mode**: v32c++ folds the dimension to its value at
  parse time (everything downstream needs the number) and prints it back
  as written when it's only literals, named constants and arithmetic
  (`int [MAX] a;`, `int [(ROWS * COLS)] flat;`); a dimension naming an
  enum constant prints its value, since an enumerator's C name isn't
  guaranteed to match.

---

## 20. NOT a quirk: globals are writable, and const values can be read

- Recorded here because the TEMPEST 32K demo's notes (and the
  limitations write-up built from them) said otherwise: that file-scope
  variables are read-only ROM unless declared with Vircon32's `global`
  keyword, and that reading a `const` into a plain variable fails with
  "discards const qualifier".
- **Confirmed against the real compiler (v26.04.24)**: neither holds.
  `int counter = 5; ... counter += 10;` and a file-scope `int[ 4 ] table;`
  written at run time both work (globals live in RAM, initialized at
  startup), and `const int K = 7; int x = K;` compiles and reads 7. The
  self-checking samples rely on this: `test_errors` is a global the
  program writes. (Assigning a `const T*` to a plain `T*` is a different
  matter and may still be rejected.)
- **Narrower than it looked (20261003)**: that test read the const in an
  INITIALIZER, which is the one position where it works. `x = K;`,
  `f( K )` and `return K;` are all rejected -- see #23.

---

## 21. A comma operator doesn't exist -- LOWERED

- **Vircon32 C**: no comma operator (`a, b` as one expression).
- **For Vircon32 mode**: **LOWERED** (20261001-dev), in the same phase as
  the ternary rewrite (#10): the left side becomes a statement of its
  own, run first, and the expression is the right side. A loop whose
  condition or increment uses one becomes `while (1)` with the test at
  the top and a first-pass flag running the increment, so `continue`
  keeps its meaning (`for (i = 0, j = n; i < j; i++, j--)`). Standard
  mode prints it as written. `tests/97sample.cpp` checks it at run time.
- Related: `for (int i = 0, j = 5; ...)` (two declarations, not the comma
  operator) becomes a block holding the declarations, around a loop with
  an empty init clause -- the same scope, plain C either way.

---

## 22. An array is only a pointer in an assignment, initializer or argument

- **Standard C**: an array decays to a pointer to its first element almost
  everywhere, so `arr + n`, `p - arr`, `p == arr`, `*arr` and `(int)arr`
  are all pointer expressions.
- **Vircon32 C**: decays only in `p = arr;`, `T* p = arr;` and `f( arr )`.
  As an OPERAND the array stays an array:
  `g_actors + MAX_ACTORS` -> "invalid operands for addition" (followed by
  "cannot assign int to struct Actor*"), `it - g_actors` -> "invalid
  operands for subtraction", `p == arr` -> "invalid operands for equality
  comparison", `(int)arr` -> "cannot convert expression type from struct
  S[8] to int", `*arr` -> "dereference can only be applied to pointers".
- **Not the quirk it first looked like**: pointer arithmetic itself works.
  `p + 2`, `2 + p`, `p - 1`, `p += 2`, `q - p`, `p < q`, `&p[ n ]` all
  compile, for `int*` and struct pointers alike. Only the array operand
  is the problem (found by demos/c/spyvsspy, whose `Actor* end = g_actors
  + MAX_ACTORS;` was first read as "no pointer arithmetic").
- **For Vircon32 mode**: **LOWERED** (lower.c phase 11). An array-typed
  operand of `+ - == != < > <= >=`, of a cast, or of unary `*` is
  rewritten to `&arr[0]`. `sizeof arr` is left alone. Checked at run time
  by `tests/100sample.cpp`.

---

## 23. `const` follows a value that is merely read

- **Standard C**: copying a const object yields a plain value; `const`
  only restricts writing to the object itself.
- **Vircon32 C**: "cannot assign const int to int: discards const
  qualifier" for a const value in an assignment (`n = c;`), as a call
  argument (`f( c )`), in a `return c;`, and under unary minus
  (`n = -c;`). The same for anything read THROUGH const: `n = cp->x;`,
  `n = cip[ 1 ];`, `n = *cip;`, `s = *cp;` (a whole struct). All scalar
  types, and pointers stored in a const struct.
- Accepted as-is: an initializer (`int n = c;`, `{ c, c }`), a compound
  assignment (`n += c;`), any binary expression (`n = c + 1`, `c * c`), a
  condition (`if( c )`), an index (`a[ c ]`), and conversion to another
  type (`float f = c;`).
- An explicit cast to the value's own type is accepted everywhere:
  `n = (int)c;`, `q = (S*)cp->next;`.
- **For Vircon32 mode**: **LOWERED** (lower.c phase 11, which runs after
  the ternary rewrite so its temporaries are covered). At an assignment's
  right-hand side, a call argument and a return value, a const scalar or
  pointer read is wrapped in a cast to its own unqualified type; a const
  struct is read as `*((S *)&expr)`. A genuine discard on a POINTER
  (`S* q = cp;` with `const S* cp`) is left for the compiler to reject.
  `strip_const_member_read` (phase 3) is the older, member-only version
  of the same fix and still runs. `tests/100sample.cpp`.

---

## 24. No `static`, `extern`, `volatile`, `unsigned`/`signed`/`short`/`long` -- accepted, rewritten

- **Vircon32 C**: none of these keywords exist ("identifier "static" has
  not been declared"); an `extern int x;` with no definition is "declared
  but not fully defined". There is one integer type.
- **For Vircon32 mode** (all in the lexer plus two post-parse rewrites in
  ast.c, so nothing later sees them):
  - file-scope `static` and every `extern`, `volatile`: dropped. Two
    file-scope declarations of one variable (`extern int x;` ... `int x =
    5;`) are merged into one;
  - **the `extern` rule** (Vircon32 C has no `extern` and no linker, so the
    output has exactly one definition of each variable and the keyword never
    appears): an `extern` declaration with no definition anywhere IS the
    variable and is printed as a plain declaration (`extern int c_side;` in a
    namespace is `int c_side;`, keeping its bare C name); with a definition
    anywhere in the program it is dropped, also across namespace blocks and
    for a file-scope definition of the same C name (`namespace hw { extern int
    v; } int v = 3;`, or `namespace n { extern int v; } namespace n { int v =
    5; }` -> one `n__v`: `merge_extern_names`, `ast.c`). C++ input loses the
    keyword in the lexer, so the prescan reads it from the text per declarator
    (`prescan_decl_is_extern`: `extern int a; int b;` is one of each; through
    macros too). A local `extern T x;` in a C function with no other
    declaration of `x` becomes the file-scope variable. Not covered: a variable
    an SDK header defines (`malloc_first_block`), redeclared `extern`, is
    defined a second time in the output, since v32c++ does not read variables
    out of the headers;
  - a `static` LOCAL becomes a file-scope variable named
    `__static<N>_<function>_<name>`, declared ahead of its function, with
    every use renamed (shadowing respected);
  - `static` in a class body is still an error (no static members);
  - `signed`, `short`, `long`, `long long` and their `int`/`char`
    combinations are `int`. So is `unsigned`, with a warning (once per
    run): values above INT_MAX, and `/`, `%`, comparisons on them, behave
    as signed (`>>` does not: see #14). INT_MIN and `0x80000000` are
    printed `(-2147483647 - 1)`, since Vircon32 C rejects the literal
    2147483648. `4000000000u` keeps its 32-bit pattern.
- Also accepted now, passed straight through (Vircon32 C has them):
  `%=`, struct and nested braced initializers, `int a, b[ 4 ];`. `int
  t[] = { ... }` gets its length from the initializer (Vircon32 C has no
  `int[] t`), and `T* const p` is emitted as `T* p`.
- `NULL` is a KEYWORD of Vircon32 C, so `#ifndef NULL / #define NULL 0`
  used to take its fallback and poison the output; `NULL` is now
  predefined for `#ifdef` purposes. `fn = 0;` / `fn != 0` on a function
  pointer get the same 0 -> NULL rewrite data pointers already had.
- **Bit-fields** (`int level : 6;`): Vircon32 C has none. Accepted with a
  warning and stored as an ordinary full-word member, the width ignored
  -- the struct is larger and unpacked, and an out-of-range value is not
  truncated. `--reject-bit-fields` turns that into an error. Unnamed and
  zero-width bit-fields are not parsed.
- A bare function name passed as an ARGUMENT (`apply( add, a, b )`) now
  gets the `&` Vircon32 C requires, as assignments and initializers
  already did.

## 25. A compound assignment evaluates its target twice

Vircon32 C compiles `target op= value` as `target = target op value`,
writing the target out twice. A side effect in the target therefore
happens twice. Confirmed with the real compiler (v26.04.24):

```c
int[4] buf;  int* p = buf;
*(p++) ^= 16;      // reads buf[0], stores into buf[1], p ends 2 further on
rooms[rnd_room()].r_flags |= ISGONE;   // reads one random room, writes another
```

Found through Rogue: its save file's decoder (`*start++ ^= key`) produced
garbage, and its level generator was flagging the wrong rooms as "gone".

**What v32c++ does** (`lower.c`, phase 11, both C and C++ input): when the
compound assignment is a statement of its own and its target has a side
effect (`++`, `--`, an assignment, a call -- an overloaded `operator[]`
counts), the target's address is taken once:

```c
{ int * __v32_target0 = (&rooms[rnd_room()].r_flags); ((*__v32_target0) |= 2); }
```

or, where the target's type is unknown, `++`/`--` of plain variables are
moved out of it (`{ *p ^= key; p++; }`). A compound assignment with such a
target used as a VALUE inside a larger expression is left as written, with
a warning.

## 26. A pointer does not compare with a `void *`

`thing == ptr` with `THING *thing` and `void *ptr` is "invalid operands
for equality comparison"; C allows it. For C input both sides are
compared as addresses (`((int)thing) == ((int)ptr)`). See also
`docs/C_INPUT.md` for the null pointer, which is a larger subject.

---

## 27. Writing through a pointer a call returned runs the call more than once

Vircon32 C (v26.04.24) evaluates a call that produces the pointer an
assignment writes through more than once, and does the same for a member
access written as `(*call()).m`, even when only reading. Confirmed in
plain Vircon32 C, counting calls (found 20261009 while adding
`operator++`):

```c
*geti() = 5;          // geti() runs 2 times
*geti() += 1;         // 3
(*geti())++;          // 2
get()->m = 7;         // 2
get()->m += 1;        // 3
(*get()).m = 7;       // 3
r = (*get()).n;       // 2  -- a read
r = get()->n;         // 1
r = *geti();          // 1
buf[idx()] = 3;       // 1  -- subscripts are fine
*p++ = 7;             // p advances once -- fine
```

C++ makes this shape common: a call of any reference-returning function
or operator is `*call(...)` in the generated C, so `v[i] = 5` through a
user `int &operator[]`, `++it` (returning `*this`), `obj.ref() = x` and
`list[i].hp = 0` all hit it -- a side effect in the call (a counter, a
lazily-growing container) happened twice, and every such access cost two
or three calls.

**What v32c++ does** (Vircon32 mode):

- **reads**: codegen prints `(*E).m` as `(E)->m` -- the same in C, and
  evaluated once (`codegen.c`, `AST_MEMBER`);
- **writes**: lowering phase 11 (`v32_hoist_called_pointer`, `lower.c`)
  stores the pointer first when an expression statement assigns,
  compound-assigns or `++`/`--`es through a `*` or `->` whose pointer has
  a call in it:

  ```c
  get()->m = 7;   ->   { S * __v32_ptr0 = get(); (__v32_ptr0->m = 7); }
  ```

  When the pointer's type can't be worked out, it is left as written with
  a warning. As with #25, an assignment used as a VALUE inside a larger
  expression is not rewritten.

`tests/124sample.cpp` counts the calls for each shape.

## 28. Control codes in a string literal cannot be assembled -- LOWERED

- **Vircon32 C** (`compile`, v26.04.24): `EscapeCCharacter` escapes only
  the bytes from 0x80 up (as `\xHH`), NUL, `\ " '`, and `\n \r \t`. Every
  other control code -- 1 to 8, 11, 12, 14 to 31 and 127 -- goes raw into
  the `.asm` text, and `assemble` stops with "character is not valid
  (non-printable ASCII)". Hand-written C hits it the same way:
  `"\x15"` compiles, then fails to assemble. The assembler itself accepts
  `\xHH` in a string, and an `int`/`char` array initializer with the same
  codes compiles and assembles fine; only the compiler's escaping is
  missing. Codes 14 to 31 are the BIOS font's box drawing characters and shades, so
  this is what keeps them out of text (see `v32::Keyboard::glyph`).
- **What v32c++ does** (Vircon32 mode, C++ input): lowering phase 12b
  (`cxx_hoist_strings`, `lower.c`) moves each such literal into a hidden
  global array and uses that in its place, so the C++ source stays an
  ordinary literal:

  ```c
  puts( "\025\025ok" );   ->   char __v32_str0[ 5 ] = { 21, 21, 111, 107, 0 };
                                puts( &__v32_str0[ 0 ] );
  ```

  A `char s[] = "..."` initializer becomes the same list in place. Equal
  literals share one array (`__v32_strN`, declared ahead of the program).
  Literals the compiler can spell (everything else, accented letters
  included) are left alone, so ordinary programs are unchanged.
  Not rewritten: a literal inside `sizeof` (its value doesn't change) and
  inline `asm`.
  C input has the same rewrite, in phase 12 (`c_hoist_string`).
  A literal that is the initializer of a GLOBAL pointer (`const char *p =
  "..."`) is not supported by the Vircon32 compiler to begin with.
- **Standard C target**: nothing to do; any C compiler takes the literal.
- **Writing it**: prefer octal escapes (`"\025"`); a C++ `\x` escape
  swallows every hex digit after it (`"caf\xE9e"` is not café).

`tests/132sample.cpp` runs the shapes (global and local `char[]`, a
method, a ternary, a repeated literal, `\x`, DEL, mixed text) on the real
toolchain and emulator. An upstream fix would be three lines in
`EscapeCCharacter` (escape the control codes as `\xHH`), after which this
phase could be dropped.

## 29. The SDK's `NULL` is -1 (and `v32opt`, not the compiler, drops uncalled functions)

- **Vircon32 does**: define `NULL` as `-1`, so an SDK pointer that is
  "null" holds -1 (`malloc_first_block` before the first `malloc`, the
  `next` of the last `malloc_block`). The stock compiler does NOT drop a
  function that nothing calls (checked with `compile` and `v32cc`: the
  function and the data of an `asm { }` block in it stay in the program);
  the optimizer `v32opt` does drop it, and the data with it. `NULL` is -1
  with the stock compiler and 0 with `v32cc --target-compat=v32cxx`.
- **For v32c++**: a `0` used as a pointer prints as `NULL` (#5), so
  comparing an SDK pointer with `0` or `NULL` in source is right. What is
  not right is an integer view of the pointer (`(int)p == 0`, a walk over
  `int *` words that stops at 0): stop at `NULL`, or at -1. A table kept
  in an `asm` block (`#include`d from a file: see
  `INLINE_ASSEMBLY_SUPPORT.md`) lives in a function that must be called only
  if the program is run through `v32opt`.

## 30. "argument X is not used" -- warned by the compiler, quieted on request

- **Vircon32 does**: warn for every parameter a function never uses, the
  hidden `this` of a method that touches no member and a callback's
  parameter its function-pointer type requires included; it also stops
  compiling after 10 warnings, so fixing some reveals others.
- **For v32c++**: `(void)x;` in the source silences one parameter. For all
  of them, `--silence-unused-args` starts each such function with a bare
  `x;` / `this;` (Vircon32 mode only); it costs a little code, so it is off
  by default. `tests/153sample.cpp`.

## 31. A short initializer list zeroes nothing in a local, and a null pointer is not 0

- **Vircon32 does**: accept `P z = {};`, `int a[4] = {0};` and `P p = {1};` and
  write only the values listed: for a local the rest of the object keeps whatever
  the stack held (a file-scope variable is zero-filled by the loader). Zero is not
  a null pointer either (`NULL` is -1, #29), so a pointer slot the list leaves out
  of a file-scope table reads 0, not null. A bare `0` is also rejected as the
  initializer of a pointer at file scope (`Node *g = 0;`, #5).
- **For v32c++**: Vircon32 mode writes every list of an array or of a struct
  without a constructor out in full, nested lists and arrays too (`P z{}` is
  `P z = {0, 0};`, `int a[4] = {0}` is `{0, 0, 0, 0}`, a pointer is `NULL`; a
  file-scope list is completed only up to its last pointer slot, C input keeps
  its 0 null). `new P()` and `new P[n]{}` zero what they allocate, `: m{}` zeroes a
  member (`{ P __v32_zero = {0, 0}; this->m = __v32_zero; }`), and a literal 0
  initializing a pointer at file or namespace scope, or assigned or compared
  through `T*&`, prints `NULL`. `new T[n]()` is `new T[n]{}`. A pointer member (nested
  structs and arrays of them too) of `new P()`, `new P[n]{}` and `new Q{...}` is `NULL`, not
  the byte-wise 0 the first version of `new P[n]{}` wrote (its `_rest` helper assigns a complete
  zero value to each element). `tests/195sample.cpp`, `tests/196sample.cpp` (default, arena, gc).

## 32. No cast to `void`, and no `&` of an indexed cast pointer

- **Vircon32 does**: reject `(void)x;` ("cannot convert expression to type
  void") and `&((T *)p)[i]` ("reference can only be applied to a memory address").
- **For v32c++**: `(void)x;` becomes the bare statement `x;` (as `this;` is for an
  unused `this`), and the runtime helpers write `((T *)p) + i`.
  `tests/181sample.cpp`.

## 33. A union takes no brace list

- **Vircon32 does**: reject `U u = {};` ("cannot assign multiple values to union")
  and `U u = {0};` ("cannot assign int to union"), for every union.
- **For v32c++**: a declaration whose type holds a union and that has a brace list
  becomes the plain declaration plus one assignment per leaf (`U u = {1};` is
  `U u; u.a = 1;`), the C rule applied: a list initializes the FIRST member and
  the other words of the union are zeroed (`((int *)&u)[w] = 0`, a loop for more
  than 4 words); `{}` zeroes the whole union (a pointer first member is `NULL`).
  Unions inside structs and arrays work the same (`S s = {3, {4}};`, `U a[2] = {{1}, {2}};`,
  `U a[] = {...}` is sized from its list; `new S()` / `new S[n]{}` of a struct holding a
  union write their zero value as assignments). A file-scope or namespace-scope
  one is assigned at the start of `main` (phase 10b in `lower.c`, with the global
  objects), so a program without `main` keeps the list as written. A union in
  a `for` or `if` condition declaration is not lowered. `tests/197sample.cpp`
  (default, arena, gc).

## 34. No `int` to an enumeration

- **Vircon32 does**: reject `E e = 0;`, `S s = {1, 0};` with an enum member and
  `e = (int-valued expression)` ("cannot assign int to enumeration"); an enumerator or
  a cast is fine.
- **For v32c++**: the zero a list or `new` writes for an enum member is `(E)0`
  (`desig_zero`, Vircon32 mode only). Assigning an int of your own to an enum variable
  needs a cast, as in C++. `tests/196sample.cpp`.

## 35. A struct or union held by value must be defined first

- **Vircon32 does**: reject a struct or union member whose type is a struct or union defined
  after it ("structure 'B' is instanced without being fully defined"). A pointer member only
  needs the type to be declared.
- **For v32c++**: every struct, class and union is written after the ones it holds BY VALUE
  (data members, inherited ones, array elements, typedef names, namespace members), and in
  source order wherever that already works. `union V { int a; B b; };` therefore comes after
  `struct B`, wherever the source put it. Pointer members need no order (see #36). Two types
  that hold each other by value cannot exist in C: v32c++ says so
  (`'U' and 'S' hold each other by value`) and writes nothing. Before this, unions were all
  printed ahead of the structs. `tests/204sample.cpp`, `tests/204bad.cpp`.

## 36. A union can be forward-declared

- **Vircon32 does**: accept `union U;` (bare name, no `union` keyword in later uses) and a
  pointer member or parameter of that type before the union is defined.
- **For v32c++**: `union U;` is written for every union, next to the `struct S;` lines every
  class already gets, so a pointer to a union may come before it in the output (it is what
  makes #35's ordering enough). `tests/204sample.cpp`.

## 37. A bare enumerator of an `enum class`

- **Vircon32 does**: it has no scoped enumerations; v32c++ writes `Color::Red` as the C name
  `Color__Red`. A bare `Red` is a name nothing declares, and the compiler stops with
  `identifier "Red" has not been declared`, which does not say what to write.
- **For v32c++**: reports `'Red' is a scoped enumerator: write 'Color::Red'` at the line. Only
  for a name that means nothing else: a variable, parameter, member, function, class or
  plain-enum constant of that name still works, and inside the `enum class` itself the
  bare names of its own enumerators are fine (`Blue = Red + 5`). `tests/205sample.cpp`,
  `tests/205bad.cpp`.

## 38. The SDK headers define their functions

- **Vircon32 does**: `misc.h`, `video.h`, `time.h`... hold function *bodies* (`malloc`, `memset`, `clear_screen`,
  `get_cycle_counter`...), and with no linker everything is one translation unit. A program that defines a function
  of the same name as one in a header that is included is a redefinition, reported by the compiler at the second
  definition, far from the cause.
- **For v32c++**: C++ input mangles every free function, so only C input can clash. The headers v32c++ adds on its
  own are `misc.h` (`new`, the allocators) and, with `--alloc`, `video.h` (the out-of-memory screen); the allocator
  runtime does not include `time.h` (its `end_frame()` is the `wait` instruction, written directly), so
  `get_cycle_counter` is free (`tests/169sample.c`). A C function that one of those two headers defines is an error
  naming the function and the header: rename it, or `--rename old=new`. A header the program includes itself is the
  program's business (the stock compiler's message). `tests/209bad.c`.

## What this list does NOT cover

- Anything this project hasn't discovered yet -- this is a record of
  confirmed (or at least directly-reasoned) divergences found so far,
  not a claim of completeness. New Vircon32-specific requirements have
  been found in nearly every round of this project's development;
  expect more.
- Semantic/behavioral gaps that aren't about OUTPUT SYNTAX at all (no
  destructor invocation, no vtable population for a class with no
  constructor, etc.) -- those are tracked in `docs/DESIGN_NOTES.md`
  and aren't specific to Vircon32 vs. standard C; they're missing
  regardless of which C dialect this project targets.

<!-- {% endraw %} -->
