#ifndef DRIVER_H
#define DRIVER_H

#include "ast.h"
#include "symtab.h"

/*
 * Global driver state, shared between lexer.l and parser.y.
 *
 * SIMPLIFICATION NOTE: a production tool should make the scanner reentrant
 * (`%option reentrant bison-bridge` in flex, `%define api.pure full` in
 * bison) and thread this state through %parse-param/%lex-param instead of
 * using globals, both for thread-safety and so you can parse more than one
 * translation unit's worth of state in the same process (useful for a
 * language server, or for a driver that processes many .cpp files without
 * re-exec'ing). Globals are fine for a single-shot CLI tool and keep this
 * skeleton readable; that's the trade-off being made here.
 */

extern SymTab *g_symtab;
extern AstNode *g_program;

/* The class currently being parsed (its body), used so constructor/
 * destructor declarations and self-referential members can find "my own
 * class's" symbol. NULL outside of a class body. Single-level only --
 * nested classes aren't supported by this skeleton; turn this into a
 * stack if you add them. */
extern Symbol *g_current_class_sym;

extern int g_lex_lineno;

/* Errors a grammar action reported itself (e.g. an array size that isn't
 * a constant expression) without stopping the parse; main.c treats a
 * nonzero count like a failed parse. */
extern int g_parse_errors;
extern const char *g_current_filename;

/*
 * Preprocessor-directive pass-through (interim measure -- see lexer.l's
 * own file-header comment for why this project still has no real
 * preprocessor at all). A line starting with '#' is no longer silently
 * dropped: the lexer captures it here verbatim, in original order, and
 * codegen.c re-emits every captured line at the very top of the
 * generated file, ahead of anything else (including the conditional
 * `#include "misc.h"` codegen_run may add on its own). NOT real
 * preprocessing -- no macro expansion, no #include resolution, no
 * #ifdef evaluation, nothing interprets what a captured line actually
 * means. It only stops throwing the line away, so a `#include "video.h"`
 * a person actually wrote doesn't have to be manually re-added to every
 * transpile output by hand, the way it did before this existed.
 */
typedef struct PreprocessorLines {
    char **lines;
    int count;
    int capacity;
} PreprocessorLines;

extern PreprocessorLines g_preprocessor_lines;

/*
 * Set to 1 by lower.c's new_delete_rewrite_expr the moment it actually
 * lowers ANY `new`/`delete`/`new[]`/`delete[]` anywhere in the program
 * -- read by codegen.c to decide whether `#include "misc.h"` (and the
 * runtime functions that need it: v32_new_*, v32_delete*,
 * v32_new_arr_*) are needed at all. A real, confirmed bug this exists
 * to fix: codegen.c's OWN prior condition (program_has_any_class) is
 * false for a program that uses `new`/`delete` but declares no class at
 * all -- e.g. `new int[5]` in a program with only free functions
 * (tests/sample29.cpp is exactly this) -- which meant misc.h, and every
 * runtime function that depends on it, went completely missing from
 * the output despite being called. Caught by Matthew's own test run,
 * not here first.
 */
extern int g_uses_new_or_delete;

/* Set by lower.c when a list-initialized array new (`new T[n]{a, b}`) is lowered:
 * codegen.c then also defines the v32_new_arr_T_init(n, k) helpers (the allocation
 * that leaves the first k elements to the caller). Programs without one are unchanged. */
extern int g_uses_list_new;

/* Set by lower.c when `new T*[n]` (an array of pointers) is lowered: codegen.c then
 * also defines v32_new_arr_ptr(n), n pointer-sized words. */
extern int g_uses_ptr_array_new;
extern int g_uses_scalar_new;   /* bit k: v32_new_int(1) float(2) char(3) bool(4) ptr(5) is used */

/*
 * The output C dialect: TARGET_VIRCON32 (the default -- every quirk
 * this project has ever had to reason through against the real
 * Vircon32 compiler) or TARGET_STANDARD (plain, portable C, for using
 * this project as an ordinary C++-to-C transpiler on some OTHER
 * system entirely). Set once, in main.c, from the `--target` CLI flag
 * before lowering or codegen ever runs; read by both. A global rather
 * than a parameter threaded through every function signature that
 * might eventually need it (lower_run, codegen_run, and everything
 * each of them calls) -- the same trade-off already made for
 * g_uses_new_or_delete just above, for the same reason: this is
 * single-shot, whole-program state decided once at the very start of
 * a run, not something that varies mid-traversal or needs to differ
 * between two calls in the same process.
 *
 * See docs/VIRCON32_QUIRKS.md for the full, itemized list of exactly
 * what changes between the two targets and where -- that document was
 * written as a checklist for precisely this flag, well before it
 * existed, so treat it as the authoritative map of every conditional
 * this enum is threaded into, not just the handful mentioned in any
 * one function's own comment.
 */
typedef enum {
    TARGET_VIRCON32,
    TARGET_STANDARD
} CodegenTarget;

extern CodegenTarget g_target;

/*
 * C input. Set once, in main.c, when the file being transpiled is a .c
 * file. v32c++ has always accepted most of C as a subset of C++; this
 * flag turns on the places where C and C++ actually disagree, or where
 * old C says less than C++ requires:
 *   - #include of the program's own .h/.c files is expanded (prescan.c);
 *   - `class`, `new`, `this`, ... are ordinary identifiers (lexer.l);
 *   - struct/union/enum tags have their own namespace (parser.y, ast.c);
 *   - `void f();` says nothing about f's parameters;
 *   - the null pointer is 0 in the generated code (codegen.c).
 * Defined in prescan.c.
 */
extern int g_c_mode;
/* 1 when more than one input file is being linked into one program (link.c):
 * the lexer then keeps file-scope `static` for the grammar to record. */
extern int g_link_mode;

/* --reject-bit-fields. Default 0: a bit-field member (`int level : 6;`)
 * is accepted as an ordinary full-word member, with a warning that says
 * what that changes. 1: it is an error. Read by parser.y. */
extern int g_reject_bit_fields;

/* --no-signed-shift. Default 1: for the Vircon32 target, `>>` and `>>=` on
 * a SIGNED value are rewritten into an arithmetic shift (Vircon32's own
 * shift is logical, so -8 >> 1 would not be -4). 0: `>>` is printed as
 * written, for speed, when every shifted value is known to be
 * non-negative. `unsigned` values never need it: their `>>` is logical in
 * C too. Read by lower.c. */
extern int g_signed_shift;
extern int g_unsigned_ops;      /* cleared by --no-unsigned-ops */
/* --target=v32cc (also implied by a v32cc --compiler): the Vircon32 dialect for
 * v32cc, whose `>>` of an int is arithmetic and which has real unsigned
 * operations. The signed-shift and unsigned-operation rewrites above are
 * replaced by `(unsigned)` casts where C reads an operand as unsigned. */
extern int g_v32cc_ops;
/* -c on a file with no main, with v32cc or standard C output: this file is one of several
 * transpiled separately and linked as objects, so what C++ makes inline
 * (bodies written in a class, implicit members, pure virtuals' bodies,
 * new/delete helpers, vtables without a key function) is static here. */
extern int g_separate_unit;
/* C for v32cc (not --target=standard) keeps the source's #tilemap line: v32cc puts the map in ROM */
#define TILEMAPS_BY_V32CC (g_v32cc_ops && g_target == TARGET_VIRCON32)
extern int g_alloc_arena;       /* --alloc=arena */
extern int g_heap_words;        /* --heap-words=N */
extern int g_alloc_gc;          /* --alloc=gc (conservative mark-sweep; shares the arena's hook) */
extern int g_gc_threshold;      /* --gc-threshold=N words allocated between collections (0: heap/4) */
/* new/new[]/vector buffers go through __v32_alloc/__v32_release (arena or gc) */
#define V32_ALLOC_HOOK (g_alloc_arena || g_alloc_gc)
extern int g_new_check;         /* --alloc=malloc: `new` stops with a message when malloc returns NULL (--no-new-check: off) */
extern int g_silence_unused;     /* --silence-unused-args: see codegen.c */

/*
 * Cart hints: `#texture NAME "file.png"` and `#sound NAME "file.wav"`,
 * recognized directly by the lexer (a targeted special-case, NOT the
 * start of a general preprocessor -- every other `#`-line still just
 * goes through the verbatim pass-through above unchanged). Modeled
 * directly on v32lua's own `--#texture`/`--#sound` cart hints
 * (confirmed from its actual source, not guessed at) -- same "id ==
 * declaration order == XML position" invariant, same texture/sound
 * separation, same "first one gets id 0" rule.
 *
 * Where this project's own handling deliberately diverges from
 * v32lua's: v32lua emits runtime assembly that initializes a genuine
 * Lua global variable to the resource's id, since Lua has no compile-
 * time-constant concept of its own. C does -- codegen.c emits
 * `#define NAME id` for each one instead, a true compile-time
 * constant, not a global needing runtime initialization at all.
 *
 * NAME is whatever case the person wrote -- upper, lower, or mixed;
 * never forced to any particular case.
 */
typedef struct CartResource {
    char *name;     /* the C++-visible symbol, e.g. "background" */
    char *filename; /* the resource file exactly as written in the hint,
                        e.g. "background.png" -- extension swapped to
                        .vtex/.vsnd only at XML-emission time (cartxml.c),
                        not stored pre-swapped here */
} CartResource;

typedef struct CartResourceList {
    CartResource *items;
    int count;
    int capacity;
} CartResourceList;

extern CartResourceList g_cart_textures;
extern CartResourceList g_cart_sounds;

/*
 * `#title "The BIOS/CART title"` and `#version 1.0` -- same targeted,
 * lexer-level special-case treatment as #texture/#sound above, recognized
 * directly by the lexer ahead of the generic pass-through. NULL until (and
 * unless) the corresponding hint is actually seen; cartxml.c falls back to
 * v32lua's own documented defaults ("Vircon32 Program" / "1.0") when
 * either is still NULL at XML-emission time, exactly as if the hint had
 * never existed for a program that doesn't use it.
 */
extern char *g_cart_title;
extern char *g_cart_version;

/*
 * `#titleopt "..."` -- the <rom> title of the OPTIMIZED cart's XML
 * (<name>Opt.xml). NULL unless the hint (or --title-opt=) was given; the
 * Opt title is then the cart's own title with " [optimized]" appended,
 * unless g_cart_no_diff_opt_title (--no-diff-opt-title) keeps it identical
 * to the plain cart's. See cart_opt_title() in cartxml.h.
 */
extern char *g_cart_title_opt;
extern int   g_cart_no_diff_opt_title;

int yylex(void);
void yyerror(const char *msg);

#endif /* DRIVER_H */
