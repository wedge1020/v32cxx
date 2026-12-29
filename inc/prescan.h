#ifndef PRESCAN_H
#define PRESCAN_H

#include <stdio.h>

/*
 * The pre-scan: v32c++'s C++-side preprocessor. It resolves .hpp/.cpp
 * includes, defines and expands macros (see macro.h), and evaluates
 * #if/#ifdef/#ifndef/#elif/#else/#endif -- everything the parser must
 * see already done. Whatever should ALSO reach the generated C (.h
 * includes, #define/#undef the Vircon32 C preprocessor accepts, cart
 * hints) is left in the stream as a #-line for lexer.l's verbatim
 * pass-through (PreprocessorLines in driver.h).
 *
 * Conditionals are consumed here: only the active branch's lines reach
 * the parser (and the generated C). A condition can only test macros
 * v32c++ itself has seen -- ones #define'd in the C++ source, its .hpp
 * includes, or -D -- not ones from pass-through .h headers.
 *
 * prescan_expand() reads input_filename and copies it line-by-line
 * into a temporary stream, EXCEPT that:
 *
 *   - an #include whose target ends in .hpp or .cpp is replaced by
 *     the fully (recursively) expanded contents of that file --
 *     .cpp included so a project can pool several files into one
 *     monolithic output, the standard Vircon32 C strategy;
 *   - every other #include (.h and anything else) is copied through
 *     verbatim, so it still reaches lexer.l's existing pass-through
 *     and lands at the top of the generated .c exactly as before;
 *   - a #pragma once line is consumed (never copied), recording the
 *     file so any LATER inclusion of it emits nothing -- the whole
 *     of this project's #ifndef-guard story, without any macros.
 *
 * Nested includes resolve relative to the directory of the file that
 * physically contains the #include line; quote form additionally
 * falls back to the -I dirs and the current directory (angle form
 * searches only the -I dirs), matching real-compiler lookup order.
 * Both forms finally fall back to `system_dirs` -- the
 * $V32CXX_INCLUDE entries and V32CXX_INCLUDE_PATH, assembled by main.c
 * (see config.h for the full search-order table).
 *
 * To keep diagnostics (and -g's debug map) accurate across all this
 * splicing, each expanded file's content is preceded by a GCC-style
 * line marker -- `# <lineno> "<file>"` -- and lexer.l consumes those
 * markers to re-target g_lex_lineno/g_current_filename. Markers are
 * also re-emitted after every dropped or expanded line, so dropping
 * an #include line can never desync the line count within a file.
 *
 * Returns a tmpfile()-backed FILE* rewound to its start (the caller
 * assigns it to yyin), or NULL with a message already on stderr.
 * The tmpfile() is the caller's to fclose, but note tmpfile() also
 * unlinks on close, so "fclose and forget" is the whole cleanup.
 */
FILE *prescan_expand(const char *input_filename, char *const *include_dirs, int include_dir_count,
                     char *const *system_dirs, int system_dir_count);

/* Several source files as ONE stream (whole-program linking, link.c): the
 * macro table and #pragma once state carry from one file to the next, and
 * a marker declaration named LINK_TU_MARKER<N> precedes the Nth file (none
 * when there is a single file, whose output is then identical to
 * prescan_expand's). */
#define LINK_TU_MARKER "__v32_tu_begin_"
FILE *prescan_expand_many(const char *const *input_filenames, int nfiles, char *const *include_dirs,
                          int include_dir_count, char *const *system_dirs, int system_dir_count);

/*
 * Returns a stable, interned copy of `filename` (a new copy the first
 * time each distinct string is seen, the same pointer every time
 * after). Exists because g_current_filename is a `const char *` that
 * must keep pointing at valid storage as line markers retarget it:
 * interned copies are never freed, which for a single-shot CLI tool is
 * the same leak-tolerance trade already made for g_preprocessor_lines'
 * strdup'd entries (freed only by the OS at exit).
 */
const char *prescan_intern_filename(const char *filename);

/*
 * True iff `name` is a struct whose body was read from a pass-through
 * header (e.g. the SDK's `malloc_block`) and declared in the source stream
 * so its members and sizeof work. The header still defines it downstream,
 * so codegen leaves it out of the generated C.
 */
int prescan_is_header_struct(const char *name);
int prescan_sdk_header_defines(const char *header, const char *name);   /* does that SDK header define a function `name`? */
int prescan_is_header_var(const char *name);   /* a variable a pass-through header defines (extern redeclarations are left out) */

/* True iff the declarator `name`, on line `line` of `file`, was declared with
 * the word `extern` (not `extern "C"`): `extern int a; int b;` on one line is
 * true for a, false for b. lexer.l drops the keyword in C++ input, so the
 * prescan reads it from the text (see the comment in prescan.c). */
int prescan_decl_is_extern(const char *file, int line, const char *name);

/*
 * Queues a command-line -D (is_undef = 0; "NAME" or "NAME=VALUE") or -U
 * (is_undef = 1; "NAME"), applied in order when prescan_expand starts.
 */
void prescan_add_cmdline_macro(const char *spec, int is_undef);

/*
 * The Vircon32 SDK include directories, searched (after the normal include
 * search) for pass-through .h headers so their macros and struct/typedef
 * names are visible on the C++ side. Assembled by main.c: $V32CXX_SDK_INCLUDE,
 * the include/ folder beside the `compile` found on $PATH, then
 * V32CXX_SDK_INCLUDE_PATH (config.h). Call before prescan_expand.
 */
void prescan_set_sdk_dirs(char *const *dirs, int count);

/* 1 when `filename` names a C source file (.c). */
int prescan_is_c_source(const char *filename);

/* -MD / -MF: writes FILE, a make rule saying `target` depends on the sources, the libraries and every file this
 * run's pre-scan opened (with an empty rule for each include, so that a deleted header does not stop make).
 * 0, or -1 with errno set. */
int prescan_write_deps(const char *file, const char *target, const char *const *inputs, int ninputs,
                       const char *const *libs, int nlibs);

/* `#tilemap NAME "level.tmx" ["Layer"]` or `"ground.vmap" WIDTH [HEIGHT]`, v32cc's directive: a layer of a Tiled map. The hints are read
 * here; NAME is a global `const int NAME[height][width]`, NAME_WIDTH ... are #defines. */
typedef struct {
    char *name, *found, *canon, *layer;     /* found: the file as looked up; layer NULL: the first */
    char *ref;                              /* what the C output's own #tilemap says */
    int vmap, width, height;                /* vmap: the size is in the hint, not in the file */
} TilemapHint;
int prescan_tilemap_count(void);
const TilemapHint *prescan_tilemap(int i);
const TilemapHint *prescan_find_tilemap(const char *name);      /* NULL: not a tile map */
/* sets every map's ref: its path from the folder of `output` */
void prescan_tilemap_refs(const char *output);

#endif /* PRESCAN_H */
