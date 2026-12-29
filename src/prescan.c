#include "warn.h"
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h> /* access() */
#include "prescan.h"
FILE *v32_fopen_out(const char *path, const char *mode);   /* pathutil.h (whose path_dirname this file has its own of) */
#include "compat.h"
#include "generic.h"
#include "stdstring.h"
#include "macro.h"
#include "v32synth.h"
char *path_relative_to(const char *from_dir, const char *target);    /* pathutil.c (path_dirname here is our own) */
#include "tmx.h"
#include "driver.h"

/* ---- tiny growable path-set --------------------------------------------
 * Used three times: the #pragma-once set, the inclusion stack, and the
 * filename intern table. All are single-shot, whole-run state that
 * only grows, so one shared implementation serves all three.
 */
typedef struct PathSet {
    char **items;
    int count;
    int capacity;
} PathSet;

static int path_set_contains(const PathSet *set, const char *path) {
    for (int i = 0; i < set->count; i++)
        if (strcmp(set->items[i], path) == 0) return 1;
    return 0;
}

static void path_set_add(PathSet *set, const char *path) {
    if (set->count == set->capacity) {
        set->capacity = set->capacity ? set->capacity * 2 : 8;
        set->items = realloc(set->items, sizeof(char *) * (size_t)set->capacity);
    }
    set->items[set->count++] = strdup(path);
}

static void path_set_pop(PathSet *set) {
    /* Stack use only -- removes the most recently added entry. */
    if (set->count > 0) free(set->items[--set->count]);
}

/* ---- file-path helpers ------------------------------------------------ */

/* Returns a malloc'd copy of `path`'s directory component (no trailing
 * slash), or "." when path has none -- so join_path(dir, "a.hpp") always
 * produces a real sibling lookup. */
static char *path_dirname(const char *path) {
    const char *slash = compat_last_separator(path);
    if (slash == NULL) return strdup(".");
    size_t len = (size_t)(slash - path);
    if (len == 0) len = 1; /* "/file" -> "/" */
    char *dir = malloc(len + 1);
    memcpy(dir, path, len);
    dir[len] = '\0';
    return dir;
}

/* malloc'd "dir/target". */
static char *join_path(const char *dir, const char *target) {
    /* "." + "src/a.cpp" is just "src/a.cpp": the name shows up in
     * diagnostics and debug maps, so keep it as the person would write it */
    if (strcmp(dir, ".") == 0) return strdup(target);
    char *joined = malloc(strlen(dir) + strlen(target) + 2);
    sprintf(joined, "%s/%s", dir, target);
    return joined;
}

static int ends_with(const char *s, const char *suffix) {
    size_t len = strlen(s), slen = strlen(suffix);
    return len >= slen && strcmp(s + len - slen, suffix) == 0;
}

/* C++ headers/sources this pre-scan takes over from the pass-through.
 * Case-sensitive on purpose: ".HPP"/".Cpp" are not C++ conventions,
 * and being conservative here means an odd extension (".hxx", ".hh")
 * simply keeps today's pass-through behavior instead of surprising
 * anyone. Add to this list if that ever changes. */
static int is_expanded_extension(const char *target) {
    return ends_with(target, ".hpp") || ends_with(target, ".cpp");
}

/* ---- C input ---------------------------------------------------------------
 *
 * When the file being transpiled is C (its name ends in .c -- see
 * g_c_mode in driver.h), the program's own .c and .h files are C the
 * transpiler must read and translate, so their #includes are expanded
 * exactly as .hpp/.cpp are. The exception is the Vircon32 SDK's own
 * headers (video.h, string.h, ...): those are already Vircon32 C, belong
 * to the downstream compiler, and keep passing through (and being
 * harvested for macros and type names) as they always have. */
int g_c_mode = 0;
int g_link_mode = 0;

int prescan_is_c_source(const char *filename) {
    return ends_with(filename, ".c");
}

static int is_sdk_header_name(const char *target) {
    static const char *const names[] = {
        "audio.h", "input.h", "math.h", "memcard.h", "misc.h",
        "string.h", "time.h", "video.h", NULL
    };
    const char *base = strrchr(target, '/');
    base = base ? base + 1 : target;
    for (int i = 0; names[i] != NULL; i++)
        if (strcmp(base, names[i]) == 0) return 1;
    return 0;
}

/* A C file's #include that is this program's own C, to be expanded. */
static int is_c_header_candidate(const char *target) {
    if (!g_c_mode) return 0;
    if (!ends_with(target, ".h") && !ends_with(target, ".c")) return 0;
    return !is_sdk_header_name(target);
}

/* Canonical identity for #pragma-once and cycle detection. realpath()
 * resolves "../", symlinks, and repeated-inclusion-via-different-
 * relative-paths, which is exactly the identity #pragma once needs.
 * Falls back to the path as-given when realpath fails (e.g. a path
 * through a nonexistent-but-irrelevant component), which can only
 * make detection MORE conservative, never wrong. */
static char *canonical_path(const char *path) {
    char *resolved = compat_realpath(path);
    return resolved ? resolved : strdup(path);
}

/* ---- directive scanning -------------------------------------------------
 *
 * Walks one source line with a small state machine (block comment,
 * line comment, string literal, char literal -- backslash escapes
 * honored in both literal kinds) so a "#" inside any of those is
 * never mistaken for a directive. Reports the "#" if it is the
 * first non-whitespace CODE on the line (comments before it don't
 * count -- same rule real cpp applies, since comment removal comes
 * before directive processing). Also carries *in_block_comment
 * across lines, so directives inside multi-line comments are
 * correctly ignored too.
 */
static const char *find_directive(const char *line, int *in_block_comment) {
    const char *p = line;
    const char *hash = NULL;
    int in_comment = *in_block_comment;
    int in_str = 0, in_chr = 0;
    int saw_code = 0;

    while (*p) {
        if (in_comment) {
            if (p[0] == '*' && p[1] == '/') { in_comment = 0; p++; }
            else p++;
            continue;
        }
        if (in_str) {
            if (p[0] == '\\' && p[1]) p++;
            else if (*p == '"') in_str = 0;
            p++;
            continue;
        }
        if (in_chr) {
            if (p[0] == '\\' && p[1]) p++;
            else if (*p == '\'') in_chr = 0;
            p++;
            continue;
        }
        if (p[0] == '/' && p[1] == '/') break;      /* rest is comment */
        if (p[0] == '/' && p[1] == '*') { in_comment = 1; p += 2; continue; }
        if (*p == '"') { in_str = 1; saw_code = 1; p++; continue; }
        if (*p == '\'') { in_chr = 1; saw_code = 1; p++; continue; }
        if (*p == '#') {
            if (!saw_code) hash = p;
            /* keep scanning: in_comment state must be carried
             * past this point for whatever follows on the line */
            saw_code = 1;
            p++;
            continue;
        }
        if (*p != ' ' && *p != '\t') saw_code = 1;
        p++;
    }
    *in_block_comment = in_comment;
    return hash;
}

/* Parses the directive word after '#' ("include", "pragma", ...).
 * Returns a pointer into `hash`'s line and sets *rest past the word. */
static char *directive_word(const char *hash, const char **rest) {
    const char *p = hash + 1;
    while (*p == ' ' || *p == '\t') p++;
    const char *start = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    char *word = malloc((size_t)(p - start) + 1);
    memcpy(word, start, (size_t)(p - start));
    word[p - start] = '\0';
    *rest = p;
    return word;
}

/* From the text after the "include" word, extracts the target of
 * "..." (sets *angle=0) or <...> (sets *angle=1). Returns a malloc'd
 * target, or NULL when the line doesn't look like any #include this
 * pre-scan recognizes -- in which case the caller passes the whole
 * line through verbatim, exactly like any other unrecognized #-line
 * (a deliberately conservative "do nothing surprising" stance). */
static char *include_target(const char *rest, int *angle) {
    const char *p = rest;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') {
        *angle = 0;
        const char *start = ++p;
        while (*p && *p != '"') p++;
        if (*p != '"') return NULL;
        char *target = malloc((size_t)(p - start) + 1);
        memcpy(target, start, (size_t)(p - start));
        target[p - start] = '\0';
        return target;
    }
    if (*p == '<') {
        *angle = 1;
        const char *start = ++p;
        while (*p && *p != '>') p++;
        if (*p != '>') return NULL;
        char *target = malloc((size_t)(p - start) + 1);
        memcpy(target, start, (size_t)(p - start));
        target[p - start] = '\0';
        return target;
    }
    return NULL;
}

/* ---- include resolution -------------------------------------------------
 * Quote form: includer's own dir, then -I dirs, then the path as-is
 * (relative to the current directory), then the system dirs.
 * Angle form: -I dirs, then the system dirs -- deliberately NOT also
 * "next to the includer", since angle form means "library header".
 * The system dirs ($V32CXX_INCLUDE, then V32CXX_INCLUDE_PATH -- see
 * config.h) come LAST in both forms so a project-local copy of a header
 * always wins over an installed one. */
static char *const *g_system_dirs = NULL;
static int g_system_dir_count = 0;

static char *search_dirs(const char *target, char *const *dirs, int ndirs) {
    for (int i = 0; i < ndirs; i++) {
        char *candidate = join_path(dirs[i], target);
        if (access(candidate, R_OK) == 0) return candidate;
        free(candidate);
    }
    return NULL;
}

static char *resolve_include(const char *target, int angle, const char *including_file,
                              char *const *dirs, int ndirs) {
    char *found;
    if (!angle) {
        char *dir = path_dirname(including_file);
        char *candidate = join_path(dir, target);
        free(dir);
        if (access(candidate, R_OK) == 0) return candidate;
        free(candidate);
    }
    if ((found = search_dirs(target, dirs, ndirs)) != NULL) return found;
    if (!angle && access(target, R_OK) == 0) return strdup(target);
    return search_dirs(target, g_system_dirs, g_system_dir_count);
}

/* ---- the pre-scan itself ------------------------------------------------ */

static PathSet g_once_set;    /* canonical paths of #pragma once files */
static PathSet g_stack;       /* canonical paths currently being expanded */
static PathSet g_interned;    /* see prescan_intern_filename */
/* Files whose #include line was already EMITTED verbatim once
 * this run -- a second include of the same file (by any path
 * spelling) drops the line instead. g_once_set already does
 * exactly this job for #pragma-once .hpp/.cpp expansions; this
 * extends the same canonical-path discipline to the lines that
 * pass through instead of expanding. */
static PathSet g_verbatim_set;   /* same struct family as g_once_set */

/* INVARIANT: every set above is static, zero-initialized, whole-run state
 * that only grows -- nothing here is ever reset, so prescan_expand() must
 * be called AT MOST ONCE per process. A second call would inherit stale
 * g_once_set/g_verbatim_set/g_interned entries and wrongly suppress
 * legitimate re-inclusion (g_stack alone self-cleans via path_set_pop).
 * If multi-file transpiles in one process ever arrive, each set needs an
 * explicit reset at the top of prescan_expand -- added then, not now. */


const char *prescan_intern_filename(const char *filename) {
    for (int i = 0; i < g_interned.count; i++)
        if (strcmp(g_interned.items[i], filename) == 0)
            return g_interned.items[i];
    path_set_add(&g_interned, filename);
    return g_interned.items[g_interned.count - 1];
}

static void emit_marker(FILE *out, int lineno, const char *file) {
    /* GCC-style line marker, consumed by lexer.l's marker rule to
     * re-target g_lex_lineno/g_current_filename. Written onto its own
     * full line (own trailing newline) so that rule's pattern --
     * which includes the newline -- always matches it whole. */
    fprintf(out, "# %d \"%s\"\n", lineno, file);
}

/* ---- logical lines ------------------------------------------------------
 * Physical lines ending in a backslash are spliced onto the next one
 * before anything else looks at them (translation phase 2), so a long
 * #define can be continued the usual way. One line of pushback lets the
 * macro expander peek ahead when a function-like invocation's arguments
 * continue onto the following line. */
typedef struct LineReader {
    FILE *in;
    int lineno;          /* physical lines consumed so far */
    char *pushed;        /* pushed-back logical line, or NULL */
    int pushed_nphys;
    int pushed_first;
} LineReader;

/* Returns a malloc'd logical line (no trailing newline) or NULL at EOF;
 * *first = its first physical line number, *nphys = physical lines used. */
static char *read_logical(LineReader *r, int *first, int *nphys) {
    if (r->pushed) {
        char *l = r->pushed;
        r->pushed = NULL;
        *first = r->pushed_first;
        *nphys = r->pushed_nphys;
        return l;
    }
    char *line = NULL;
    size_t cap = 0;
    long len = compat_getline(&line, &cap, r->in);
    if (len == -1) { free(line); return NULL; }
    *first = ++r->lineno;
    *nphys = 1;
    for (;;) {
        /* strip the newline getline kept, so a marker can never end up
         * glued to the last line of a file that lacks a final newline */
        if (len > 0 && line[len - 1] == '\n') line[--len] = '\0';
        size_t chk = (size_t)len;
        while (chk > 0 && line[chk - 1] == '\r') chk--;
        if (chk == 0 || line[chk - 1] != '\\') break;
        line[chk - 1] = '\0';                /* splice: drop "\\" (+ any \r) */
        len = (long)(chk - 1);
        char *next = NULL;
        size_t ncap = 0;
        long nlen = compat_getline(&next, &ncap, r->in);
        if (nlen == -1) { free(next); break; }
        r->lineno++;
        (*nphys)++;
        line = realloc(line, (size_t)len + (size_t)nlen + 1);
        memcpy(line + len, next, (size_t)nlen + 1);
        len += nlen;
        free(next);
    }
    return line;
}

static void unread_logical(LineReader *r, char *line, int first, int nphys) {
    r->pushed = line;
    r->pushed_first = first;
    r->pushed_nphys = nphys;
}

/* ---- conditional stack -------------------------------------------------- */

typedef struct Cond {
    int parent_active;   /* was the enclosing region active? */
    int active;          /* is the current branch active? */
    int taken;           /* has any branch of this group been taken? */
    int seen_else;
    int line;            /* the opening #if's line, for diagnostics */
} Cond;

typedef struct CondStack {
    Cond *items;
    int count;
    int cap;
} CondStack;

static int cond_active(const CondStack *c) {
    return c->count == 0 || c->items[c->count - 1].active;
}

static void cond_push(CondStack *c, int value, int line) {
    if (c->count == c->cap) {
        c->cap = c->cap ? c->cap * 2 : 8;
        c->items = realloc(c->items, sizeof(Cond) * (size_t)c->cap);
    }
    int parent = cond_active(c);
    Cond *n = &c->items[c->count++];
    n->parent_active = parent;
    n->active = parent && value;
    n->taken = n->active;
    n->seen_else = 0;
    n->line = line;
}

/* The single identifier operand of #ifdef/#ifndef/#undef; malloc'd, or
 * NULL when missing/malformed. Trailing comments are allowed. */
static char *directive_ident(const char *rest) {
    const char *p = rest;
    while (*p == ' ' || *p == '\t') p++;
    if (!macro_is_ident_start((unsigned char)*p)) return NULL;
    const char *st = p;
    while (macro_is_ident_char((unsigned char)*p)) p++;
    char *name = malloc((size_t)(p - st) + 1);
    memcpy(name, st, (size_t)(p - st));
    name[p - st] = '\0';
    return name;
}

static void emit_blank_lines(FILE *out, int n) {
    while (n-- > 0) fputc('\n', out);
}

/* Command-line -D/-U, applied in order at the start of the run. */
typedef struct CmdlineMacro { char *spec; int is_undef; } CmdlineMacro;
static CmdlineMacro *g_cmdline_macros = NULL;
static int g_cmdline_macro_count = 0;

void prescan_add_cmdline_macro(const char *spec, int is_undef) {
    g_cmdline_macros = realloc(g_cmdline_macros,
                               sizeof(CmdlineMacro) * (size_t)(g_cmdline_macro_count + 1));
    g_cmdline_macros[g_cmdline_macro_count].spec = strdup(spec);
    g_cmdline_macros[g_cmdline_macro_count].is_undef = is_undef;
    g_cmdline_macro_count++;
}

/* ---- brace depth --------------------------------------------------------
 * How many `{` are open at the point the pre-scan is reading, across file
 * boundaries (an included file is spliced into the stream, so its braces
 * belong to the same count). An `#include` met while this is above zero
 * sits inside a function body (an `asm { }` block included) -- or a class
 * or namespace body -- where hoisting the line to the top of the output
 * would move it out of its place; see the include handling below.
 * Braces in comments, strings and character literals do not count (an
 * asm line such as "mov R0, {x}" is a string). Only active, non-
 * directive lines are counted. */
static int g_brace_depth = 0;

static int brace_delta(const char *line, int in_comment) {
    int delta = 0, in_str = 0, in_chr = 0;
    for (const char *p = line; *p; p++) {
        if (in_comment) {
            if (p[0] == '*' && p[1] == '/') { in_comment = 0; p++; }
            continue;
        }
        if (in_str) {
            if (p[0] == '\\' && p[1]) p++;
            else if (*p == '"') in_str = 0;
            continue;
        }
        if (in_chr) {
            if (p[0] == '\\' && p[1]) p++;
            else if (*p == '\'') in_chr = 0;
            continue;
        }
        if (p[0] == '/' && p[1] == '/') break;
        if (p[0] == '/' && p[1] == '*') { in_comment = 1; p++; continue; }
        if (*p == '"') in_str = 1;
        else if (*p == '\'') in_chr = 1;
        else if (*p == '{') delta++;
        else if (*p == '}') delta--;
    }
    return delta;
}

/* ---- `extern` declarations ---------------------------------------------------
 * lexer.l drops `extern` in C++ input (a single translation unit has no use
 * for it), but two things still need to know that a variable was declared
 * `extern`: a namespace-scope variable gets its namespace in its C name
 * (`a::x` -> `a__x`) except one declared `extern`, which names something
 * defined elsewhere (the SDK, a C file) and keeps its own name; and an
 * `extern` declaration yields to the definition of the same variable
 * (ast.c merge_extern_names). The lexer cannot be changed to keep the
 * token, so the declaration is read here, from the text, before it is
 * lexed: after the word `extern`, up to the `;` that ends the statement,
 * every DECLARATOR NAME is noted with the line it stands on (and the line
 * `extern` stood on, for a declaration split over lines):
 *
 *     extern int a, *b[3], (*fp)(int);  int c;     -> a, b, fp, not c
 *
 * `extern int a; int b;` on one line is therefore two different things.
 * The text read is the line after macro expansion as well as before it, so
 * `#define EXT extern` / `EXT int a;` counts. `extern "C"` is not a
 * declaration of anything and is skipped. A name is "declarator" when, at
 * parenthesis depth 0, it is followed by `,` `;` `=` `[` `(`, or when it is
 * the `*name` / `&name` of a parenthesized declarator (a function pointer).
 * Comments and string/char literals are skipped. Sema (via ast.c's
 * mark_extern_decls) asks prescan_decl_is_extern(file, line, name). */
typedef struct ExternName {
    const char *file;
    int line;
    char *name;
    struct ExternName *next;
} ExternName;
static ExternName *g_extern_names = NULL;

static void extern_name_add(const char *file, int line, const char *name) {
    for (const ExternName *e = g_extern_names; e != NULL; e = e->next)
        if (e->line == line && strcmp(e->name, name) == 0 && strcmp(e->file, file) == 0) return;
    ExternName *e = malloc(sizeof(ExternName));
    e->file = file;
    e->line = line;
    e->name = strdup(name);
    e->next = g_extern_names;
    g_extern_names = e;
}

/* what is read so far of the `extern` statement being scanned (it can
 * continue on the next line) */
static struct {
    int active;
    const char *file;
    int start_line;
    int depth;              /* ( [ { nesting inside the statement */
    int seen_eq;            /* an `=` at depth 0: a `{` is an initializer */
    int have_pending;       /* an identifier waits for the token after it */
    char pending[96];
    int pending_line;
    int pending_depth;
    int pending_after_ptr;  /* the token before it was `*` or `&` */
    int prev_ptr;           /* the previous token was `*` or `&` */
} g_ex;

static void extern_flush_pending(int next_ch) {
    if (!g_ex.have_pending) return;
    g_ex.have_pending = 0;
    int is_name = 0;
    if (g_ex.pending_depth == 0 && next_ch != 0 && strchr(",;=[(", next_ch) != NULL) is_name = 1;
    else if (g_ex.pending_depth == 1 && g_ex.pending_after_ptr && next_ch != 0 && strchr(")[", next_ch) != NULL) is_name = 1;
    if (!is_name) return;
    extern_name_add(g_ex.file, g_ex.pending_line, g_ex.pending);
    if (g_ex.start_line != g_ex.pending_line) extern_name_add(g_ex.file, g_ex.start_line, g_ex.pending);
}

static void scan_extern_text(const char *path, int first, const char *text, int in_comment) {
    const char *file = prescan_intern_filename(path);
    if (g_ex.active && strcmp(g_ex.file, file) != 0) memset(&g_ex, 0, sizeof g_ex);
    int line = first;
    for (const char *p = text; *p; ) {
        if (in_comment) {
            if (p[0] == '*' && p[1] == '/') { in_comment = 0; p += 2; }
            else { if (*p == '\n') line++; p++; }
            continue;
        }
        if (*p == '\n') { line++; p++; continue; }
        if (p[0] == '/' && p[1] == '/') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if (p[0] == '/' && p[1] == '*') { in_comment = 1; p += 2; continue; }
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (*p && *p != q && *p != '\n') { if (*p == '\\' && p[1]) p++; p++; }
            if (*p == q) p++;
            if (g_ex.active) { extern_flush_pending('"'); g_ex.prev_ptr = 0; }
            continue;
        }
        if (isspace((unsigned char)*p)) { p++; continue; }
        if (isalpha((unsigned char)*p) || *p == '_') {
            const char *w = p;
            while (isalnum((unsigned char)*p) || *p == '_') p++;
            size_t n = (size_t)(p - w);
            if (n == 6 && strncmp(w, "extern", 6) == 0 && !g_ex.active) {
                const char *q = p;
                while (*q == ' ' || *q == '\t') q++;
                if (*q == '"') continue;                       /* extern "C" */
                memset(&g_ex, 0, sizeof g_ex);
                g_ex.active = 1;
                g_ex.file = file;
                g_ex.start_line = line;
                continue;
            }
            if (!g_ex.active) continue;
            extern_flush_pending('a');
            if (n < sizeof g_ex.pending) {
                memcpy(g_ex.pending, w, n);
                g_ex.pending[n] = '\0';
                g_ex.have_pending = 1;
                g_ex.pending_line = line;
                g_ex.pending_depth = g_ex.depth;
                g_ex.pending_after_ptr = g_ex.prev_ptr;
            }
            g_ex.prev_ptr = 0;
            continue;
        }
        if (isdigit((unsigned char)*p)) {                       /* a number: skip it whole */
            while (isalnum((unsigned char)*p) || *p == '.' || *p == '_') p++;
            if (g_ex.active) { extern_flush_pending('0'); g_ex.prev_ptr = 0; }
            continue;
        }
        char c = *p++;
        if (!g_ex.active) continue;
        extern_flush_pending(c);
        g_ex.prev_ptr = (c == '*' || c == '&');
        if (c == '(' || c == '[') g_ex.depth++;
        else if (c == ')' || c == ']') { if (g_ex.depth > 0) g_ex.depth--; }
        else if (c == '{') g_ex.depth++;
        else if (c == '}') {
            if (g_ex.depth > 0) g_ex.depth--;
            /* `extern int f() { ... }`, or the `}` of the namespace the
             * declaration was the last thing in */
            if (g_ex.depth == 0 && !g_ex.seen_eq) g_ex.active = 0;
            else if (g_ex.depth < 0) g_ex.active = 0;
        }
        else if (c == '=' && g_ex.depth == 0) g_ex.seen_eq = 1;
        else if (c == ';' && g_ex.depth == 0) g_ex.active = 0;
    }
}

static void note_extern_line(const char *path, int line, const char *text, int in_comment) {
    if (!g_ex.active && strstr(text, "extern") == NULL) return;
    scan_extern_text(path, line, text, in_comment);
}

int prescan_decl_is_extern(const char *file, int line, const char *name) {
    if (file == NULL || name == NULL) return 0;
    for (const ExternName *e = g_extern_names; e != NULL; e = e->next)
        if (e->line == line && strcmp(e->name, name) == 0 && strcmp(e->file, file) == 0) return 1;
    return 0;
}

/* Expands one code line (plus however many following lines a multi-line
 * function-like invocation needs) and writes it out. Returns 0 or -1. */
static int emit_code_line(FILE *out, LineReader *r, char *line, int first, int nphys,
                          int state_before, int *in_block_comment, const char *path) {
    if (macro_count() == 0 && strstr(line, "__") == NULL) {
        note_extern_line(path, first, line, state_before);
        fprintf(out, "%s\n", line);
        free(line);
        return 0;
    }
    char *buf = line;
    int total_phys = nphys;
    char *expanded = NULL;
    for (;;) {
        int rc = macro_expand_text(buf, state_before, 1, path, first, &expanded);
        if (rc == MACRO_OK) break;
        if (rc == MACRO_ERROR) { free(buf); return -1; }
        /* MACRO_NEED_MORE: pull in the next line unless it's a directive
         * (or EOF), in which case the invocation simply isn't one. */
        int nfirst, nn;
        char *next = read_logical(r, &nfirst, &nn);
        int saved = *in_block_comment;
        if (next != NULL && find_directive(next, in_block_comment) != NULL) {
            *in_block_comment = saved;
            unread_logical(r, next, nfirst, nn);
            next = NULL;
        }
        if (next == NULL) {
            rc = macro_expand_text(buf, state_before, 0, path, first, &expanded);
            if (rc != MACRO_OK) { free(buf); return -1; }
            break;
        }
        size_t a = strlen(buf), b = strlen(next);
        buf = realloc(buf, a + b + 2);
        buf[a] = '\n';
        memcpy(buf + a + 1, next, b + 1);
        free(next);
        total_phys += nn;
    }
    note_extern_line(path, first, expanded, state_before);     /* after expansion: `EXT int a;` */
    fprintf(out, "%s\n", expanded);
    free(expanded);
    free(buf);
    if (total_phys > 1) emit_marker(out, first + total_phys, path);
    return 0;
}

/* ---- pass-through header harvesting ---------------------------------------
 * A .h header passes through to the generated C (the Vircon32 C compiler
 * includes it), but v32c++ ALSO reads it when it can find it -- in
 * "harvest" mode -- so the C++ side sees what it defines:
 *   - its #define'd macros (screen_width, color_red, pi, ...) become
 *     ordinary macros here: usable in array sizes and #if, typed for
 *     overload resolution, and named constants keep their names in the
 *     output. They are NOT re-emitted -- the header itself still defines
 *     them downstream;
 *   - its struct and typedef names (date_info, game_signature, ...) are
 *     declared `native` automatically, right after the #include line, so
 *     source can use them by pointer without writing `native` itself.
 * Only directives are processed; code is skipped, so nothing in the header
 * has to be C++ v32c++ can parse. Lookup: the normal include search, then
 * the SDK include directories (see config.h). An unfound header is
 * skipped silently, exactly as before. */
static char *const *g_sdk_dirs = NULL;
static int g_sdk_dir_count = 0;

void prescan_set_sdk_dirs(char *const *dirs, int count) {
    g_sdk_dirs = dirs;
    g_sdk_dir_count = count;
}

static PathSet g_harvest_types;     /* struct/typedef names found this harvest */
/* Parallel to g_harvest_types: the `struct NAME { ... };` text to declare
 * in place of the opaque `native NAME;` when the header's struct body was
 * simple enough to read (see build_struct_text), else NULL. */
static char **g_harvest_text = NULL;
static int g_harvest_text_cap = 0;
/* Names declared with their layout this run: codegen leaves these out of
 * the generated C (the header still defines them downstream). */
static PathSet g_layout_structs;

int prescan_is_header_struct(const char *name) {
    return name != NULL && path_set_contains(&g_layout_structs, name);
}

/* ---- variables defined by a header -----------------------------------------
 * `malloc_block* malloc_first_block = NULL;` in misc.h defines a variable in the generated C
 * (the header is included there). A program that declares it `extern` to reach it would
 * define it a second time; v32c++ keeps the declaration for its own use (the type) and leaves
 * it out of the output (codegen, prescan_is_header_var). Only the NAMES of definitions at
 * brace depth 0 are noted: `type [*] name [array] [= value] [, ...];`. */
static PathSet g_header_vars;
static int g_hv_depth = 0;          /* brace depth inside the header being harvested */

int prescan_is_header_var(const char *name) {
    return name != NULL && path_set_contains(&g_header_vars, name);
}

static void harvest_var_names(const char *line, int state_before) {
    int depth_before = g_hv_depth;
    g_hv_depth += brace_delta(line, state_before);
    if (g_hv_depth < 0) g_hv_depth = 0;
    if (depth_before != 0) return;
    /* the declaration up to its `=` or `;`, comments dropped */
    char buf[512];
    size_t n = 0;
    for (const char *r = line; *r != '\0' && n < sizeof buf - 1; r++) {
        if (r[0] == '/' && (r[1] == '/' || r[1] == '*')) break;
        if (*r == '=' || *r == ';') { buf[n] = '\0'; goto have; }
        if (*r == '(' || *r == '{' || *r == '}' || *r == '"' || *r == '\'') return;   /* function, body, string */
        buf[n++] = *r;
    }
    return;                                   /* no `;` / `=` on this line: not read */
have:
    {
        int nw = 0;
        char *save = NULL;
        for (char *d = strtok_r(buf, ",", &save); d != NULL; d = strtok_r(NULL, ",", &save)) {
            /* the declarator's name: the last identifier before an optional [..] */
            char *e = d + strlen(d);
            char *br = strchr(d, '[');
            if (br != NULL) e = br;
            while (e > d && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) e--;
            char *st = e;
            while (st > d && macro_is_ident_char((unsigned char)st[-1])) st--;
            if (st == e || !macro_is_ident_start((unsigned char)*st)) return;
            if (nw == 0) {
                /* the first declarator carries the type: `int`, `malloc_block *`... needs a word before */
                char *t = st;
                while (t > d && (t[-1] == ' ' || t[-1] == '\t' || t[-1] == '*')) t--;
                if (t == d) return;
                char first[64];
                const char *f = d;
                while (*f == ' ' || *f == '\t') f++;
                size_t k = 0;
                while (macro_is_ident_char((unsigned char)f[k]) && k < sizeof first - 1) { first[k] = f[k]; k++; }
                first[k] = '\0';
                if (strcmp(first, "typedef") == 0 || strcmp(first, "extern") == 0 || strcmp(first, "return") == 0 ||
                    strcmp(first, "struct") == 0 || strcmp(first, "union") == 0 || strcmp(first, "enum") == 0 ||
                    first[0] == '\0') {
                    /* `struct Foo foo;` is a variable, `struct Foo;` is not: needs two names after the keyword */
                    if (strcmp(first, "struct") != 0 && strcmp(first, "union") != 0 && strcmp(first, "enum") != 0) return;
                    const char *after = f + strlen(first);
                    while (*after == ' ' || *after == '\t') after++;
                    while (macro_is_ident_char((unsigned char)*after)) after++;
                    while (*after == ' ' || *after == '\t' || *after == '*') after++;
                    if (*after == '\0') return;
                }
            }
            nw++;
            char name[128];
            size_t len = (size_t)(e - st) < sizeof name - 1 ? (size_t)(e - st) : sizeof name - 1;
            memcpy(name, st, len);
            name[len] = '\0';
            path_set_add(&g_header_vars, name);
        }
    }
}

static void harvest_add(const char *name) {
    if (path_set_contains(&g_harvest_types, name)) return;
    path_set_add(&g_harvest_types, name);
    if (g_harvest_types.count > g_harvest_text_cap) {
        g_harvest_text_cap = g_harvest_text_cap ? g_harvest_text_cap * 2 : 16;
        g_harvest_text = realloc(g_harvest_text, sizeof(char *) * (size_t)g_harvest_text_cap);
    }
    g_harvest_text[g_harvest_types.count - 1] = NULL;
}

static int harvest_index(const char *name) {
    for (int i = 0; i < g_harvest_types.count; i++)
        if (strcmp(g_harvest_types.items[i], name) == 0) return i;
    return -1;
}

/* ---- struct bodies ---------------------------------------------------------
 * A plain C struct in a header (`struct malloc_block { malloc_block* next;
 * int size; ... };`) is read, not just named, so `b->size`, `b->next` and
 * `sizeof(malloc_block)` work like on any other struct. Only the simple
 * shapes are understood: members of a primitive type, or a pointer to a
 * struct/typedef the header names, each optionally an array of a literal
 * length. Anything else (nested braces, bit-fields, function pointers, a
 * struct member by value, unions) leaves the struct opaque, `native NAME;`,
 * exactly as before. */
static int is_primitive_word(const char *w) {
    static const char *const names[] = {
        "int", "float", "bool", "char", "short", "long", "double", "unsigned", "signed", NULL
    };
    for (int i = 0; names[i] != NULL; i++)
        if (strcmp(w, names[i]) == 0) return 1;
    return 0;
}

/* One declaration (`int a, *b, c[4]`) appended to `out` in normal form;
 * returns 0 when its shape is not one of the understood ones. */
static int append_member_decl(const char *name, char *decl, char **out, size_t *len, size_t *cap) {
    char base[192] = "";
    int have_prim = 0, is_tag = 0, is_ident_type = 0, nprim = 0;
    const char *p = decl;
    for (;;) {                                   /* the base type */
        while (*p == ' ' || *p == '\t') p++;
        const char *st = p;
        while (macro_is_ident_char((unsigned char)*p)) p++;
        if (p == st) return 0;
        char w[96];
        size_t n = (size_t)(p - st);
        if (n >= sizeof(w)) return 0;
        memcpy(w, st, n);
        w[n] = '\0';
        if (strcmp(w, "const") == 0) continue;
        if (strcmp(w, "struct") == 0) {
            if (have_prim || is_ident_type) return 0;
            is_tag = 1;
            continue;
        }
        if (is_primitive_word(w)) {
            if (is_tag || is_ident_type) return 0;
            if (nprim++) strcat(base, " ");
            strcat(base, w);
            have_prim = 1;
            if (!(strcmp(w, "unsigned") == 0 || strcmp(w, "signed") == 0 ||
                  strcmp(w, "long") == 0 || strcmp(w, "short") == 0)) break;
            continue;
        }
        if (have_prim) { p = st; break; }       /* `unsigned x`: x is the declarator */
        if (!is_tag && strcmp(w, name) != 0 && harvest_index(w) < 0) return 0;
        snprintf(base, sizeof(base), "struct %s", w);
        is_ident_type = 1;
        break;
    }
    if (base[0] == '\0') return 0;
    int pointer_only = is_ident_type;            /* layout of a named type is unknown here */
    for (;;) {                                   /* declarators */
        while (*p == ' ' || *p == '\t') p++;
        int stars = 0;
        while (*p == '*') { stars++; p++; while (*p == ' ' || *p == '\t') p++; }
        const char *st = p;
        while (macro_is_ident_char((unsigned char)*p)) p++;
        if (p == st || !macro_is_ident_start((unsigned char)*st)) return 0;
        char mname[96];
        size_t n = (size_t)(p - st);
        if (n >= sizeof(mname)) return 0;
        memcpy(mname, st, n);
        mname[n] = '\0';
        if (pointer_only && stars == 0) return 0;
        char dim[32] = "";
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '[') {
            const char *q = ++p;
            while (*p >= '0' && *p <= '9') p++;
            if (p == q || *p != ']' || (size_t)(p - q) > 8) return 0;
            snprintf(dim, sizeof(dim), "[%.*s]", (int)(p - q), q);
            p++;
            while (*p == ' ' || *p == '\t') p++;
        }
        char item[400];
        int m = snprintf(item, sizeof(item), " %s %.*s%s%s;", base, stars, "***********", mname, dim);
        if (m < 0 || (size_t)m >= sizeof(item)) return 0;
        if (*len + (size_t)m + 1 > *cap) {
            *cap = (*len + (size_t)m + 1) * 2;
            *out = realloc(*out, *cap);
        }
        memcpy(*out + *len, item, (size_t)m + 1);
        *len += (size_t)m;
        if (*p == ',') { p++; continue; }
        return *p == '\0';
    }
}

/* `struct NAME { members };` on one line, or NULL when the body is not
 * simple enough (the struct then stays opaque). Consumes `body`. */
static char *build_struct_text(const char *name, char *body) {
    size_t cap = 256, len = 0;
    char *out = malloc(cap);
    int ok = 1, any = 0;
    len = (size_t)snprintf(out, cap, "struct %s {", name);
    char *save = NULL;
    for (char *d = strtok_r(body, ";", &save); d != NULL && ok; d = strtok_r(NULL, ";", &save)) {
        char *e = d + strlen(d);
        while (e > d && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = '\0';
        while (*d == ' ' || *d == '\t' || *d == '\r' || *d == '\n') d++;
        if (*d == '\0') continue;
        any = 1;
        ok = append_member_decl(name, d, &out, &len, &cap);
    }
    if (!ok || !any) { free(out); return NULL; }
    if (len + 4 > cap) out = realloc(out, len + 4);
    strcpy(out + len, " };");
    return out;
}

/* State of a struct body being read across lines. */
static int g_cap_state = 0;            /* 0 none, 1 saw `struct NAME`, waiting for `{`, 2 in the body */
static char g_cap_name[128];
static char *g_cap_buf = NULL;
static size_t g_cap_len = 0, g_cap_cap = 0;
static int g_cap_bad = 0;              /* a nested `{`, or something after the `}` */

static void cap_append(const char *s, size_t n) {
    if (g_cap_len + n + 2 > g_cap_cap) {
        g_cap_cap = (g_cap_len + n + 2) * 2;
        g_cap_buf = realloc(g_cap_buf, g_cap_cap);
    }
    memcpy(g_cap_buf + g_cap_len, s, n);
    g_cap_len += n;
    g_cap_buf[g_cap_len++] = ' ';
    g_cap_buf[g_cap_len] = '\0';
}

/* Feeds one line of the body (text after the `{` on the first). */
static void cap_feed(const char *line) {
    char *copy = strdup(line);
    char *w = copy;
    for (const char *r = line; *r; ) {          /* drop comments */
        if (r[0] == '/' && r[1] == '/') break;
        if (r[0] == '/' && r[1] == '*') {
            const char *e = strstr(r + 2, "*/");
            if (e == NULL) break;
            r = e + 2;
            *w++ = ' ';
            continue;
        }
        *w++ = *r++;
    }
    *w = '\0';
    char *brace = NULL;
    for (char *c = copy; *c; c++) {
        if (*c == '{') { g_cap_bad = 1; }
        if (*c == '}') { brace = c; break; }
    }
    if (brace == NULL) {
        cap_append(copy, strlen(copy));
    } else {
        cap_append(copy, (size_t)(brace - copy));
        const char *after = brace + 1;
        while (*after == ' ' || *after == '\t' || *after == '\r') after++;
        if (*after != ';') g_cap_bad = 1;       /* `} var;` / `} __attribute__`... */
        char *text = g_cap_bad ? NULL : build_struct_text(g_cap_name, g_cap_buf);
        int idx = harvest_index(g_cap_name);
        if (idx >= 0) g_harvest_text[idx] = text; else free(text);
        g_cap_state = 0;
        g_cap_len = 0;
    }
    free(copy);
}

/* Records `struct NAME` (a definition: `{` follows, or nothing more on the
 * line) and `typedef ... NAME;` found on a header's code line, reading the
 * struct's body when it is simple. Comment- and string-free enough for SDK
 * headers; anything odder is just missed. */
static void harvest_type_names(const char *line) {
    const char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (g_cap_state == 2) { cap_feed(line); return; }
    if (g_cap_state == 1) {
        if (*p == '{') { g_cap_state = 2; g_cap_len = 0; g_cap_bad = 0; cap_feed(p + 1); return; }
        if (*p == '\0' || *p == '\r' || strncmp(p, "//", 2) == 0) return;
        g_cap_state = 0;                        /* it was a use after all */
    }
    if (strncmp(p, "struct", 6) == 0 && (p[6] == ' ' || p[6] == '\t')) {
        p += 6;
        while (*p == ' ' || *p == '\t') p++;
        const char *st = p;
        while (macro_is_ident_char((unsigned char)*p)) p++;
        if (p == st) return;
        const char *q = p;
        while (*q == ' ' || *q == '\t' || *q == '\r') q++;
        if (*q != '{' && *q != '\0' && strncmp(q, "//", 2) != 0) return;   /* a use, not a definition */
        char name[128];
        size_t n = (size_t)(p - st) < sizeof(name) - 1 ? (size_t)(p - st) : sizeof(name) - 1;
        memcpy(name, st, n);
        name[n] = '\0';
        harvest_add(name);
        strcpy(g_cap_name, name);
        g_cap_len = 0;
        g_cap_bad = 0;
        if (*q == '{') { g_cap_state = 2; cap_feed(q + 1); }
        else g_cap_state = 1;
        return;
    }
    if (strncmp(p, "typedef", 7) == 0 && (p[7] == ' ' || p[7] == '\t')) {
        const char *semi = strchr(p, ';');
        if (semi == NULL) return;
        const char *e = semi;
        while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
        const char *st = e;
        while (st > p && macro_is_ident_char((unsigned char)st[-1])) st--;
        if (st == e || !macro_is_ident_start((unsigned char)*st)) return;
        char name[128];
        size_t n = (size_t)(e - st) < sizeof(name) - 1 ? (size_t)(e - st) : sizeof(name) - 1;
        memcpy(name, st, n);
        name[n] = '\0';
        harvest_add(name);
    }
}

/* Does the SDK header `header` (misc.h, video.h...) DEFINE a function called `name`? Those headers define
 * (not just declare) their functions, so a program defining one of the same name cannot be linked with the
 * header's text. Found in the SDK include directories; a header that is not found defines nothing here.
 * The scan reads the text the way the headers are written: a line at brace depth 0 that starts a
 * declaration, holds `name(` and does not end in `;` is a definition. Comments and preprocessor lines are
 * skipped. */
int prescan_sdk_header_defines(const char *header, const char *name) {
    char *path = search_dirs(header, g_sdk_dirs, g_sdk_dir_count);
    FILE *f;
    char line[1024];
    int depth = 0, in_comment = 0, found = 0;
    size_t nlen = name != NULL ? strlen(name) : 0;
    if (path == NULL || nlen == 0) { free(path); return 0; }
    f = fopen(path, "r");
    free(path);
    if (f == NULL) return 0;
    while (!found && fgets(line, sizeof line, f) != NULL) {
        char code[1024];
        size_t k = 0;
        for (const char *c = line; *c != '\0'; c++) {          /* the line without comments */
            if (in_comment) { if (c[0] == '*' && c[1] == '/') { in_comment = 0; c++; } continue; }
            if (c[0] == '/' && c[1] == '*') { in_comment = 1; c++; continue; }
            if (c[0] == '/' && c[1] == '/') break;
            code[k++] = *c;
        }
        code[k] = '\0';
        while (k > 0 && isspace((unsigned char)code[k - 1])) code[--k] = '\0';
        if (depth == 0 && (isalpha((unsigned char)code[0]) || code[0] == '_') && k > 0 && code[k - 1] != ';') {
            for (const char *p = strchr(code, '('); p != NULL && !found; p = NULL) {
                const char *e = p;
                while (e > code && isspace((unsigned char)e[-1])) e--;
                const char *b = e;
                while (b > code && (isalnum((unsigned char)b[-1]) || b[-1] == '_')) b--;
                if ((size_t)(e - b) == nlen && strncmp(b, name, nlen) == 0) found = 1;
            }
        }
        for (const char *c = code; *c != '\0'; c++) {
            if (*c == '{') depth++;
            else if (*c == '}' && depth > 0) depth--;
        }
    }
    fclose(f);
    return found;
}

/* resolve_include, then the SDK directories (pass-through .h only). */
static char *resolve_header(const char *target, int angle, const char *including_file,
                            char *const *dirs, int ndirs) {
    char *found = resolve_include(target, angle, including_file, dirs, ndirs);
    if (found == NULL) found = search_dirs(target, g_sdk_dirs, g_sdk_dir_count);
    return found;
}

/* Expands one file into `out`. Returns 0 on success, -1 on any error
 * (message already printed, mentioning file and line). With `harvest`
 * set, only reads it for macros and type names (see above): `out` is
 * NULL and nothing is written. */
static int expand_file_mode(const char *path, FILE *out,
                            char *const *dirs, int ndirs, int is_top, int harvest);

static int expand_file(const char *path, FILE *out,
                       char *const *dirs, int ndirs, int is_top) {
    return expand_file_mode(path, out, dirs, ndirs, is_top, 0);
}

/* The name the built-in <string> header goes by: in diagnostics, in line
 * markers, and as its #pragma once key. Not a real path. */
#define BUILTIN_STRING_PATH "<string>"

/* C input only: GCC's atomic builtins (xv6's spinlock, `__atomic_store_n`).
 * Vircon32 has one CPU and no interrupts to race with, so each is the
 * plain operation; the ones that return the old value are small functions.
 * Read ahead of the program when a named input file uses one. */
#define BUILTIN_ATOMIC_PATH "<atomic>"
static const char *const g_atomic_lines[] = {
    "#pragma once",
    "#define __ATOMIC_RELAXED 0",
    "#define __ATOMIC_CONSUME 1",
    "#define __ATOMIC_ACQUIRE 2",
    "#define __ATOMIC_RELEASE 3",
    "#define __ATOMIC_ACQ_REL 4",
    "#define __ATOMIC_SEQ_CST 5",
    "int __v32_atomic_xchg(int *p, int v) { int o = *p; *p = v; return o; }",
    "int __v32_atomic_fetch_add(int *p, int v) { int o = *p; *p = o + v; return o; }",
    "int __v32_atomic_fetch_sub(int *p, int v) { int o = *p; *p = o - v; return o; }",
    "#define __atomic_load_n(p, o) (*(p))",
    "#define __atomic_store_n(p, v, o) ((void)(*(p) = (v)))",
    "#define __atomic_exchange_n(p, v, o) __v32_atomic_xchg((p), (v))",
    "#define __atomic_fetch_add(p, v, o) __v32_atomic_fetch_add((p), (v))",
    "#define __atomic_fetch_sub(p, v, o) __v32_atomic_fetch_sub((p), (v))",
    "#define __atomic_thread_fence(o) ((void)0)",
    "#define __sync_synchronize() ((void)0)",
    "#define __sync_lock_test_and_set(p, v) __v32_atomic_xchg((p), (v))",
    "#define __sync_lock_release(p) ((void)(*(p) = 0))",
    NULL
};

/* __builtin_frame_address(n) / __builtin_return_address(n), C and C++.
 * The Vircon32 compiler gives every function the same frame: `push BP;
 * mov BP, SP`, so [BP] is the caller's BP and [BP+1] the return address.
 * Both are helper functions that read BP and walk the chain; the extra two
 * links are the helper's own frame and the one of the function that
 * reads BP. (Past the outermost frame the chain is whatever the stack
 * holds: a program that walks it ends it itself.) */
#define BUILTIN_FRAMES_PATH "<frames>"
static const char *const g_frames_lines[] = {
    "#pragma once",
    "int __v32_get_bp(void) { asm { \"mov R0, BP\" } }",
    "int __v32_frame_address(int n)",
    "{ int bp = __v32_get_bp(); int i; for (i = 0; i < n + 2; i++) bp = *(int *)bp; return bp; }",
    "int __v32_return_address(int n)",
    "{ int bp = __v32_get_bp(); int i; for (i = 0; i < n + 2; i++) bp = *(int *)bp; return *(int *)(bp + 1); }",
    "#define __builtin_frame_address(n) ((void *)__v32_frame_address(n))",
    "#define __builtin_return_address(n) ((void *)__v32_return_address(n))",
    NULL
};

/* The built-in header's text in a temporary file, ready to read. */
static FILE *open_builtin_text(const char *const *lines) {
    FILE *f = compat_tmpfile();
    if (f == NULL) return NULL;
    for (int i = 0; lines[i] != NULL; i++) {
        fputs(lines[i], f);
        fputc('\n', f);
    }
    rewind(f);
    return f;
}

static FILE *open_builtin_string(void) { return open_builtin_text((const char *const *)g_stdstring_lines); }

/* `#tone NAME "file.tone"` (V32SYNTH): the text it stands for is read as if
 * it were the .tone file itself (so line markers and -MD name the .tone),
 * from g_tone_text; tone_directive() sets the two and expands the path. */
static const char *g_tone_path = NULL;
static char *g_tone_text = NULL;

static FILE *open_tone_text(void) {
    FILE *f = compat_tmpfile();
    g_tone_path = NULL;              /* this one expansion only */
    if (f == NULL) return NULL;
    fputs(g_tone_text, f);
    rewind(f);
    return f;
}

/* True when the file mentions `a` or `b` (either may be NULL). */
static int file_mentions(const char *path, const char *a, const char *b) {
    FILE *f = fopen(path, "r");
    if (f == NULL) return 0;
    char line[1024];
    int found = 0;
    while (!found && fgets(line, sizeof line, f) != NULL)
        found = (a != NULL && strstr(line, a) != NULL) || (b != NULL && strstr(line, b) != NULL);
    fclose(f);
    return found;
}

/* Linking several files (prescan_expand_many): a `.h` that one file has
 * already read is not read again by another, guarded or not, as if it said
 * `#pragma once` -- the declarations it holds are in the program once, as
 * the linker sees them. (A second #include in the SAME file is left to the
 * header's own guard, as in C.) */
static int g_link_tu = -1;                  /* the file being expanded; -1 when not linking */
typedef struct HeaderTu { char *path; int tu; } HeaderTu;
static HeaderTu *g_header_tus = NULL;
static int g_header_tu_count = 0;

static int header_seen_by_other_tu(const char *canonical, const char *path) {
    const char *dot = strrchr(path, '.');
    if (g_link_tu < 0 || dot == NULL ||
        (strcmp(dot, ".h") != 0 && strcmp(dot, ".hpp") != 0 &&
         strcmp(dot, ".hh") != 0 && strcmp(dot, ".hxx") != 0)) return 0;
    for (int i = 0; i < g_header_tu_count; i++)
        if (strcmp(g_header_tus[i].path, canonical) == 0) return g_header_tus[i].tu != g_link_tu;
    g_header_tus = realloc(g_header_tus, (size_t)(g_header_tu_count + 1) * sizeof *g_header_tus);
    g_header_tus[g_header_tu_count].path = strdup(canonical);
    g_header_tus[g_header_tu_count].tu = g_link_tu;
    g_header_tu_count++;
    return 0;
}

/* ---- cart hints: one name, one resource ------------------------------------
 *
 * `#texture NAME "file.png"` / `#sound NAME "file.wav"` (recognized by the
 * lexer, which numbers them in the order they come) each become
 * `#define NAME id` in the generated C and an entry of the XML. Two hints with
 * the same name -- two textures, two sounds, or a texture and a sound -- would
 * define the name twice, and the later one would silently win. The lexer keeps
 * no line numbers for them, so this is checked here, where the directive and
 * its position are at hand: the same lines the lexer will accept (`#texture`
 * written without a space, name, quoted file), in the active regions only. */
typedef struct { char *name; const char *kind; const char *file; int line; } SeenHint;
static SeenHint *g_seen_hints = NULL;
static int g_seen_hint_count = 0, g_seen_hint_cap = 0;
/* the `#sound` hints seen so far: the lexer numbers sounds in this order, so
 * the next one is sound g_sound_hints (the waves #tone adds need their ids) */
static int g_sound_hints = 0;

/* A hint's name is taken: reported (as `kind` here), -1.  Else it is taken from now on, 0. */
static int take_hint_name(const char *start, size_t len, const char *kind, const char *path, int lineno);

static int check_cart_hint_name(const char *line, const char *path, int lineno) {
    const char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    const char *kind = NULL;
    if (strncmp(p, "#texture", 8) == 0) { kind = "texture"; p += 8; }
    else if (strncmp(p, "#sound", 6) == 0) { kind = "sound"; p += 6; }
    else return 0;
    if (*p != ' ' && *p != '\t') return 0;
    while (*p == ' ' || *p == '\t') p++;
    const char *start = p;
    if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || *p == '_')) return 0;
    while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_') p++;
    size_t len = (size_t)(p - start);
    if (*p != ' ' && *p != '\t') return 0;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return 0;               /* not a hint the lexer takes: it passes through */
    if (take_hint_name(start, len, kind, path, lineno) != 0) return -1;
    if (kind[0] == 's') g_sound_hints++;
    return 0;
}

static int take_hint_name(const char *start, size_t len, const char *kind, const char *path, int lineno) {
    for (int i = 0; i < g_seen_hint_count; i++) {
        SeenHint *h = &g_seen_hints[i];
        if (strlen(h->name) != len || strncmp(h->name, start, len) != 0) continue;
        fprintf(stderr, "%s:%d: error: the cart hint name '%.*s' is already used: #%s here, and #%s at %s:%d "
                        "(each name becomes a `#define`, so the later one would silently replace the "
                        "earlier one -- give them different names)\n",
                path, lineno, (int)len, start, kind, h->kind, h->file, h->line);
        return -1;
    }
    if (g_seen_hint_count == g_seen_hint_cap) {
        g_seen_hint_cap = g_seen_hint_cap ? g_seen_hint_cap * 2 : 16;
        g_seen_hints = realloc(g_seen_hints, sizeof(SeenHint) * (size_t)g_seen_hint_cap);
    }
    g_seen_hints[g_seen_hint_count].name = compat_strndup(start, len);
    g_seen_hints[g_seen_hint_count].kind = kind;
    g_seen_hints[g_seen_hint_count].file = path;
    g_seen_hints[g_seen_hint_count].line = lineno;
    g_seen_hint_count++;
    return 0;
}

/* the files read, for -MD */
static char **g_deps;
static int g_ndeps;

static void dep_add(const char *path) {
    for (int i = 0; i < g_ndeps; i++)
        if (strcmp(g_deps[i], path) == 0) return;
    g_deps = realloc(g_deps, (size_t)(g_ndeps + 1) * sizeof *g_deps);
    g_deps[g_ndeps++] = strdup(path);
}

static void dep_put(FILE *f, const char *s) {
    for (; *s; s++) {
        if (*s == ' ' || *s == '#') fputc('\\', f);
        else if (*s == '$') fputc('$', f);
        fputc(*s == '\\' ? '/' : *s, f);
    }
}

/* ---- `#tone NAME "file.tone"`: V32SYNTH -------------------------------------
 *
 * Reads the .tone file (inc/v32synth.h, the core shared with v32lua and v32cc)
 * and stands for this text, read as if it were the .tone file:
 *   #include "v32/synth.hpp"                       the player
 *   #sound v32synth_<wave> "<dir>/v32synth_<wave>.wav"   one per wave not added yet
 *   const int v32synth_bank_NAME[N] __attribute__((rom)) = { ... };
 *   #define NAME_<song|sfx|instrument> (v32synth_bank_NAME + offset)
 * The WAVs are written next to the .tone (rewritten only when their bytes
 * change). The bank is defined once per program; a later `#tone` of the same
 * NAME and file (another file of a linked program, a header read twice) gets
 * the #defines only. Each wave is one #sound for the whole program. */
typedef struct { char *name; char *canon; } ToneBank;
static ToneBank *g_tone_banks = NULL;
static int g_tone_bank_count = 0;
static int g_tone_wave_sound[V32S_WAVES];
static int g_tone_waves_ready = 0;

typedef struct { char *s; size_t len, cap; } ToneBuf;
static void tone_put(ToneBuf *b, const char *t) {
    size_t n = strlen(t);
    if (b->len + n + 1 > b->cap) {
        b->cap = (b->len + n + 1) * 2;
        b->s = realloc(b->s, b->cap);
    }
    memcpy(b->s + b->len, t, n + 1);
    b->len += n;
}

static int tone_directive(const char *rest, const char *path, int lineno, FILE *out,
                          char *const *dirs, int ndirs) {
    const char *p = rest;
    while (*p == ' ' || *p == '\t') p++;
    const char *n0 = p;
    while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_') p++;
    size_t nlen = (size_t)(p - n0);
    while (*p == ' ' || *p == '\t') p++;
    if (nlen == 0 || *p != '"' || strchr(p + 1, '"') == NULL) {
        fprintf(stderr, "%s:%d: error: #tone expects a name and a quoted file: #tone NAME \"file.tone\"\n", path, lineno);
        return -1;
    }
    char *name = compat_strndup(n0, nlen);
    const char *f0 = p + 1;
    char *file = compat_strndup(f0, (size_t)(strchr(f0, '"') - f0));
    int rc = 0;
    char *found = NULL, *canon = NULL;
    V32SDoc *doc = NULL;
    char err[512];
    ToneBuf text = { NULL, 0, 0 };

    if (!v32s_valid_name(name)) {
        fprintf(stderr, "%s:%d: error: #tone %s: the name is letters, digits and _, not starting with a digit\n",
                path, lineno, name);
        rc = -1; goto done;
    }
    found = resolve_include(file, 0, path, dirs, ndirs);
    if (found == NULL) {
        fprintf(stderr, "%s:%d: error: #tone %s: cannot find \"%s\"\n", path, lineno, name, file);
        rc = -1; goto done;
    }
    doc = v32s_load(found, err, sizeof err);
    if (doc == NULL) {
        fprintf(stderr, "%s:%d: error: #tone %s: %s\n", path, lineno, name, err);
        rc = -1; goto done;
    }
    canon = canonical_path(found);
    int first = 1;
    for (int i = 0; i < g_tone_bank_count; i++) {
        if (strcmp(g_tone_banks[i].name, name) != 0) continue;
        if (strcmp(g_tone_banks[i].canon, canon) != 0) {
            fprintf(stderr, "%s:%d: error: #tone %s names another file than before (%s): one name, one .tone file\n",
                    path, lineno, name, g_tone_banks[i].canon);
            rc = -1; goto done;
        }
        first = 0;
    }
    if (!g_tone_waves_ready) {
        for (int w = 0; w < V32S_WAVES; w++) g_tone_wave_sound[w] = -1;
        g_tone_waves_ready = 1;
    }
    tone_put(&text, "#include \"v32/synth.hpp\"\n");
    if (first) {
        unsigned used = v32s_waves_used(doc);
        char *tone_dir = path_dirname(found);
        char *hint_dir = path_dirname(file);
        int added = 0;
        for (int w = 0; w < V32S_WAVES; w++) {
            if (!(used & (1u << w)) || g_tone_wave_sound[w] >= 0) continue;
            char wav[64];
            snprintf(wav, sizeof wav, "v32synth_%s.wav", v32s_wave_name(w));
            char *out_path = join_path(tone_dir, wav);
            if (!v32s_write_wave_wav(w, out_path)) {
                fprintf(stderr, "%s:%d: error: #tone %s: cannot write %s\n", path, lineno, name, out_path);
                free(out_path);
                rc = -1;
                break;
            }
            free(out_path);
            char *hint = join_path(hint_dir, wav);
            char line[512];
            snprintf(line, sizeof line, "#sound v32synth_%s \"%s\"\n", v32s_wave_name(w), hint);
            free(hint);
            tone_put(&text, line);
            g_tone_wave_sound[w] = g_sound_hints + added++;   /* the lexer's number for it */
        }
        free(tone_dir);
        free(hint_dir);
        if (rc != 0) goto done;
        g_tone_banks = realloc(g_tone_banks, sizeof *g_tone_banks * (size_t)(g_tone_bank_count + 1));
        g_tone_banks[g_tone_bank_count].name = strdup(name);
        g_tone_banks[g_tone_bank_count].canon = strdup(canon);
        g_tone_bank_count++;
    }
    char *bank = v32s_c_bank(doc, name, g_tone_wave_sound, "__attribute__((rom))");
    if (first) tone_put(&text, bank);
    else {
        /* the names again (macros are per file); the bank is already defined */
        for (char *l = bank; *l; ) {
            char *e = strchr(l, '\n');
            size_t len = e ? (size_t)(e - l) + 1 : strlen(l);
            if (strncmp(l, "#define", 7) == 0) {
                char *one = compat_strndup(l, len);
                tone_put(&text, one);
                if (e == NULL) tone_put(&text, "\n");
                free(one);
            }
            l += len;
        }
    }
    free(bank);
    g_tone_text = text.s;
    g_tone_path = prescan_intern_filename(found);
    rc = expand_file(g_tone_path, out, dirs, ndirs, 0);
    g_tone_path = NULL;
    free(g_tone_text);
    g_tone_text = NULL;
done:
    if (doc) v32s_free(doc);
    free(canon);
    free(found);
    free(file);
    free(name);
    return rc;
}

/* ---- `#tilemap NAME "level.tmx" ["Layer"]`, `#tilemap NAME "ground.vmap" WIDTH [HEIGHT]` ----
 *
 * v32cc's directive.  The map is read at its line (errors are reported there); at the end of the
 * pre-scan the declarations of every map go AHEAD of the program's text, so that NAME is a global name
 * wherever the hint was written, as a #texture's is:
 *   #define NAME_WIDTH w              (and _HEIGHT, _TILE_WIDTH, _TILE_HEIGHT; not the last two for a .vmap)
 *   const int NAME[h][w] = {{...}, ...};
 * The same line again (another file of the program) is one map.  For v32cc the array is not printed
 * (codegen.c writes a #tilemap line); for the stock compiler lower.c puts it in ROM. */
typedef struct {
    TilemapHint pub;
    TmxLayer map;
    const char *file;           /* the hint's place */
    int line;
} Tilemap;
static Tilemap *g_tilemaps = NULL;
static int g_tilemap_count = 0;

int prescan_tilemap_count(void) { return g_tilemap_count; }
const TilemapHint *prescan_tilemap(int i) { return &g_tilemaps[i].pub; }

const TilemapHint *prescan_find_tilemap(const char *name) {
    for (int i = 0; name != NULL && i < g_tilemap_count; i++)
        if (strcmp(g_tilemaps[i].pub.name, name) == 0) return &g_tilemaps[i].pub;
    return NULL;
}

void prescan_tilemap_refs(const char *output) {
    char *dir = path_dirname(output);
    for (int i = 0; i < g_tilemap_count; i++)
        g_tilemaps[i].pub.ref = path_relative_to(dir, g_tilemaps[i].pub.found);
    free(dir);
}

static const char *const g_tilemap_suffix[] = { "WIDTH", "HEIGHT", "TILE_WIDTH", "TILE_HEIGHT" };
static int tilemap_size(const TmxLayer *m, int k) {
    return k == 0 ? m->width : k == 1 ? m->height : k == 2 ? m->tile_width : m->tile_height;
}

static int tilemap_sizes(const Tilemap *t) { return t->pub.vmap ? 2 : 4; }    /* a .vmap does not say a tile's */

/* the sizes, for this file's own #if */
static int tilemap_macros(const Tilemap *t) {
    for (int k = 0; k < tilemap_sizes(t); k++) {
        char spec[300];
        snprintf(spec, sizeof spec, "%s_%s=%d", t->pub.name, g_tilemap_suffix[k], tilemap_size(&t->map, k));
        if (macro_define_cmdline(spec) == NULL) return -1;
    }
    return 0;
}

static int tilemap_directive(const char *rest, const char *path, int lineno, char *const *dirs, int ndirs) {
    const char *p = rest;
    while (*p == ' ' || *p == '\t') p++;
    const char *n0 = p;
    while (isalnum((unsigned char)*p) || *p == '_') p++;
    size_t nlen = (size_t)(p - n0);
    while (*p == ' ' || *p == '\t') p++;
    const char *f0 = p + 1, *f1 = *p == '"' ? strchr(f0, '"') : NULL;
    const char *l0 = NULL, *l1 = NULL;
    int vmap = 0, width = 0, height = 0;
    if (f1 != NULL) {
        char *f = compat_strndup(f0, (size_t)(f1 - f0));
        vmap = vmap_named(f);
        free(f);
    }
    if (vmap) {
        const char *e = vmap_size(f1 + 1, &width, &height);
        if (e == NULL || !(*e == '\0' || *e == '\n' || (*e == '/' && (e[1] == '/' || e[1] == '*')))) {
            fprintf(stderr, "%s:%d: error: #tilemap: after a .vmap goes the size of the map in tiles, as one or two whole "
                            "numbers above 0: #tilemap NAME \"ground.vmap\" WIDTH [HEIGHT]\n", path, lineno);
            return -1;
        }
        p = e;
    } else if (f1 != NULL) {
        p = f1 + 1;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '"' && (l1 = strchr(p + 1, '"')) != NULL) {
            l0 = p + 1;
            p = l1 + 1;
        }
        while (*p == ' ' || *p == '\t' || *p == '\r') p++;
    }
    if (nlen == 0 || nlen > 200 || isdigit((unsigned char)*n0) || f1 == NULL ||
        !(*p == '\0' || *p == '\n' || (*p == '/' && (p[1] == '/' || p[1] == '*')))) {
        fprintf(stderr, "%s:%d: error: #tilemap expects a name, a quoted file and a quoted layer: "
                        "#tilemap NAME \"level.tmx\" [\"Layer\"]\n", path, lineno);
        return -1;
    }
    char *name = compat_strndup(n0, nlen);
    char *file = compat_strndup(f0, (size_t)(f1 - f0));
    char *layer = l0 != NULL ? compat_strndup(l0, (size_t)(l1 - l0)) : NULL;
    char *found = resolve_include(file, 0, path, dirs, ndirs);
    char *canon = NULL;
    char err[512];
    int rc = -1;
    if (found == NULL) {
        fprintf(stderr, "%s:%d: error: #tilemap %s: cannot find \"%s\"\n", path, lineno, name, file);
        goto done;
    }
    canon = canonical_path(found);
    for (int i = 0; i < g_tilemap_count; i++) {
        const TilemapHint *h = &g_tilemaps[i].pub;
        if (strcmp(h->name, name) != 0) continue;
        if (strcmp(h->canon, canon) != 0 || (h->layer == NULL) != (layer == NULL) ||
            (layer != NULL && strcmp(h->layer, layer) != 0) ||
            (vmap && (h->width != width || (height != 0 && h->height != height)))) {
            fprintf(stderr, "%s:%d: error: #tilemap %s is already another file or %s (at %s:%d)\n",
                    path, lineno, name, vmap ? "size" : "layer", g_tilemaps[i].file, g_tilemaps[i].line);
            goto done;
        }
        rc = tilemap_macros(&g_tilemaps[i]);
        goto done;
    }
    if (take_hint_name(name, nlen, "tilemap", path, lineno) != 0) goto done;
    {
        Tilemap t;
        memset(&t, 0, sizeof t);
        dep_add(found);
        if ((vmap ? vmap_read(found, width, height, &t.map, err, sizeof err)
                  : tmx_read(found, layer, &t.map, err, sizeof err)) != 0) {
            fprintf(stderr, "%s:%d: error: #tilemap %s: %s\n", path, lineno, name, err);
            goto done;
        }
        if (t.map.flipped > 0)
            v32_warnf("tilemap", "%s:%d: warning: #tilemap \"%s\": flip marks dropped; %d tiles\n",
                      path, lineno, file, t.map.flipped);
        t.pub.name = strdup(name);
        t.pub.found = strdup(found);
        t.pub.canon = strdup(canon);
        t.pub.layer = layer != NULL ? strdup(layer) : NULL;
        t.pub.vmap = vmap;
        t.pub.width = t.map.width;
        t.pub.height = t.map.height;
        t.file = prescan_intern_filename(path);
        t.line = lineno;
        g_tilemaps = realloc(g_tilemaps, sizeof *g_tilemaps * (size_t)(g_tilemap_count + 1));
        g_tilemaps[g_tilemap_count++] = t;
        rc = tilemap_macros(&t);
    }
done:
    free(canon);
    free(found);
    free(layer);
    free(file);
    free(name);
    return rc;
}

/* the maps' declarations, then the program's text `body` (which is closed) */
static FILE *tilemap_prelude(FILE *body) {
    FILE *out = compat_tmpfile();
    if (out == NULL) {
        perror("tmpfile");
        fclose(body);
        return NULL;
    }
    for (int i = 0; i < g_tilemap_count; i++) {
        const Tilemap *t = &g_tilemaps[i];
        for (int k = 0; k < tilemap_sizes(t); k++) {
            emit_marker(out, t->line, t->file);
            fprintf(out, "#define %s_%s %d\n", t->pub.name, g_tilemap_suffix[k], tilemap_size(&t->map, k));
        }
        emit_marker(out, t->line, t->file);
        fprintf(out, "%sconst int %s[%d][%d] = {", g_separate_unit ? "static " : "", t->pub.name,
                t->map.height, t->map.width);
        for (int y = 0; y < t->map.height; y++) {
            fputs(y ? ",{" : "{", out);
            for (int x = 0; x < t->map.width; x++) {
                int tile = (int)t->map.tiles[(size_t)y * t->map.width + x];
                if (x) fputc(',', out);
                if (tile == INT_MIN) fputs("-2147483647-1", out);
                else fprintf(out, "%d", tile);
            }
            fputc('}', out);
        }
        fputs("};\n", out);
    }
    rewind(body);
    for (int c; (c = fgetc(body)) != EOF; ) fputc(c, out);
    fclose(body);
    return out;
}

int prescan_write_deps(const char *file, const char *target, const char *const *inputs, int ninputs,
                       const char *const *libs, int nlibs) {
    FILE *f = v32_fopen_out(file, "w");
    if (f == NULL) return -1;
    for (int i = 0; i < ninputs; i++) dep_add(inputs[i]);
    for (int i = 0; i < nlibs; i++) dep_add(libs[i]);
    dep_put(f, target);
    fputc(':', f);
    for (int i = 0; i < g_ndeps; i++) { fputc(' ', f); dep_put(f, g_deps[i]); }
    fputc('\n', f);
    for (int i = 0; i < g_ndeps; i++) {
        int is_input = 0;
        for (int k = 0; k < ninputs; k++) if (strcmp(g_deps[i], inputs[k]) == 0) is_input = 1;
        if (is_input) continue;
        fputc('\n', f); dep_put(f, g_deps[i]); fputs(":\n", f);
    }
    return fclose(f) == 0 ? 0 : -1;
}

static int expand_file_mode_impl(const char *path, FILE *out,
                                 char *const *dirs, int ndirs, int is_top, int harvest);

static int expand_file_mode(const char *path, FILE *out,
                            char *const *dirs, int ndirs, int is_top, int harvest) {
    int saved_depth = g_hv_depth;
    g_hv_depth = 0;                   /* brace depth is per header (harvest_var_names) */
    int rc = expand_file_mode_impl(path, out, dirs, ndirs, is_top, harvest);
    g_hv_depth = saved_depth;
    return rc;
}

static int expand_file_mode_impl(const char *path, FILE *out,
                                 char *const *dirs, int ndirs, int is_top, int harvest) {
    FILE *in = (strcmp(path, BUILTIN_STRING_PATH) == 0) ? open_builtin_string()
             : (strcmp(path, BUILTIN_ATOMIC_PATH) == 0) ? open_builtin_text(g_atomic_lines)
             : (strcmp(path, BUILTIN_FRAMES_PATH) == 0) ? open_builtin_text(g_frames_lines)
             : (g_tone_path != NULL && path == g_tone_path) ? open_tone_text()
             : fopen(path, "r");
    if (in == NULL) {
        if (is_top)
            fprintf(stderr, "---- error: cannot open input file '%s': %s ----\n",
                    path, strerror(errno));
        return -1;
    }

    if (strcmp(path, BUILTIN_STRING_PATH) != 0 && strcmp(path, BUILTIN_ATOMIC_PATH) != 0 &&
        strcmp(path, BUILTIN_FRAMES_PATH) != 0)
        dep_add(path);

    char *canonical = canonical_path(path);
    if (path_set_contains(&g_once_set, canonical)) {
        /* #pragma once already satisfied by an earlier inclusion of
         * this same file -- emit nothing, exactly like an #ifndef
         * guard that already fired. */
        free(canonical);
        fclose(in);
        return 0;
    }
    if (!is_top && header_seen_by_other_tu(canonical, path)) {
        free(canonical);
        fclose(in);
        return 0;
    }
    if (path_set_contains(&g_stack, canonical)) {
        fprintf(stderr, "---- error: #include cycle detected: '%s' is already being expanded ----\n",
                path);
        fprintf(stderr, "  (add #pragma once to the header, or break the cycle)\n");
        free(canonical);
        fclose(in);
        return -1;
    }
    path_set_add(&g_stack, canonical);
    free(canonical);

    /* Interned: macros defined in this file keep pointing at the name. */
    path = prescan_intern_filename(path);
    if (!harvest) emit_marker(out, 1, path);

    LineReader reader = { in, 0, NULL, 0, 0 };
    CondStack conds = { NULL, 0, 0 };
    char *line;
    int first, nphys;
    int in_block_comment = 0;
    int saw_directive = 0;
    int rc = 0;

    while (rc == 0 && (line = read_logical(&reader, &first, &nphys)) != NULL) {
        int lineno = first;
        int state_before = in_block_comment;
        const char *hash = find_directive(line, &in_block_comment);
        int active = cond_active(&conds);

        if (hash == NULL) {
            if (harvest) {
                if (active && !state_before) { harvest_type_names(line); harvest_var_names(line, state_before); }
                free(line);
                continue;
            }
            if (!active) {
                emit_blank_lines(out, nphys);
                free(line);
                continue;
            }
            g_brace_depth += brace_delta(line, state_before);
            if (g_brace_depth < 0) g_brace_depth = 0;
            rc = emit_code_line(out, &reader, line, first, nphys, state_before,
                                &in_block_comment, path);
            continue;
        }

        const char *rest;
        char *word = directive_word(hash, &rest);
        int first_directive = !saw_directive;
        saw_directive = 1;
        int consumed = 1;       /* default: the line does not reach the output */
        char *emit_text = NULL; /* what reaches it otherwise (NULL: `line`) */
        int extra_lines = 0;    /* lines emit_text adds beyond the one it replaces */

        /* ---- conditionals: processed even inside inactive regions ---- */
        char *resolved_c = NULL;
        if (strcmp(word, "ifdef") == 0 || strcmp(word, "ifndef") == 0) {
            int value = 0;
            if (cond_active(&conds)) {
                char *name = directive_ident(rest);
                if (name == NULL) {
                    fprintf(stderr, "%s:%d: error: #%s expects a macro name\n", path, lineno, word);
                    rc = -1;
                } else {
                    int defined = macro_lookup(name) != NULL ||
                                  strcmp(name, "__FILE__") == 0 || strcmp(name, "__LINE__") == 0;
                    value = (word[2] == 'd') ? defined : !defined;
                    /* A pass-through header whose very first directive is
                     * `#ifndef GUARD` and whose guard is already defined:
                     * the header is skipped here, and -- because a -D or
                     * #define reaches the generated C ahead of the
                     * #include -- by the Vircon32 C compiler too, so
                     * nothing in it gets declared. Say so. */
                    if (harvest && first_directive && conds.count == 0 &&
                        word[2] == 'n' && !value)
                        v32_warnf("include-guard", "%s:%d: warning: include guard %s is already defined, so "
                                "this header is skipped -- by the Vircon32 C compiler too, because "
                                "a -D or #define of it reaches the generated C ahead of the "
                                "#include. Remove that definition.\n", path, lineno, name);
                    free(name);
                }
            }
            cond_push(&conds, value, lineno);
        }
        else if (strcmp(word, "if") == 0) {
            long long value = 0;
            if (cond_active(&conds) && macro_eval_condition(rest, path, lineno, &value) != 0)
                rc = -1;
            cond_push(&conds, value != 0, lineno);
        }
        else if (strcmp(word, "elif") == 0 || strcmp(word, "else") == 0) {
            if (conds.count == 0) {
                fprintf(stderr, "%s:%d: error: #%s without #if\n", path, lineno, word);
                rc = -1;
            } else {
                Cond *c = &conds.items[conds.count - 1];
                if (c->seen_else) {
                    fprintf(stderr, "%s:%d: error: #%s after #else\n", path, lineno, word);
                    rc = -1;
                } else if (word[1] == 'l' && word[2] == 's') {        /* else */
                    c->seen_else = 1;
                    c->active = c->parent_active && !c->taken;
                    c->taken = c->taken || c->active;
                } else {                                              /* elif */
                    long long value = 0;
                    if (c->parent_active && !c->taken &&
                        macro_eval_condition(rest, path, lineno, &value) != 0)
                        rc = -1;
                    c->active = c->parent_active && !c->taken && value != 0;
                    c->taken = c->taken || c->active;
                }
            }
        }
        else if (strcmp(word, "endif") == 0) {
            if (conds.count == 0) {
                fprintf(stderr, "%s:%d: error: #endif without #if\n", path, lineno);
                rc = -1;
            } else {
                conds.count--;
            }
        }
        /* ---- everything else only matters in an active region ---- */
        else if (!active) {
            /* dropped */
        }
        else if (strcmp(word, "define") == 0) {
            Macro *m = macro_define(rest, path, lineno);
            if (m == NULL) {
                rc = -1;
            } else if (harvest) {
                /* the header defines it downstream itself */
            } else if (macro_passthrough_ok(m)) {
                /* Pass the definition through to the generated C too, so
                 * the name still exists downstream (for pass-through .h
                 * headers, and for whoever reads the output). Verbatim
                 * when it was one physical line; rebuilt, comments
                 * stripped, when it was continued with backslashes. */
                if (nphys > 1) emit_text = macro_format_define(m);
                consumed = 0;
            }
            /* else: # / ## / variadic / self-referencing bodies are hard
             * errors for the Vircon32 C preprocessor -- every use has
             * already been expanded here, so the line is just dropped. */
        }
        else if (strcmp(word, "undef") == 0) {
            char *name = directive_ident(rest);
            if (name == NULL) {
                fprintf(stderr, "%s:%d: error: #undef expects a macro name\n", path, lineno);
                rc = -1;
            } else {
                macro_undef(name);
                free(name);
                consumed = 0;   /* harmless downstream either way */
            }
        }
        else if (strcmp(word, "error") == 0 || strcmp(word, "warning") == 0) {
            const char *msg = rest;
            while (*msg == ' ' || *msg == '\t') msg++;
            fprintf(stderr, "%s:%d: %s: #%s %s\n", path, lineno,
                    word[0] == 'e' ? "error" : "warning", word, msg);
            if (word[0] == 'e') rc = -1;
        }
        else if (strcmp(word, "include") == 0) {
            int angle;
            char *target = include_target(rest, &angle);
            if (target != NULL && angle && strcmp(target, "array") == 0) {
                /* `#include <array>`: there is no such file. It switches
                 * on the transpiler's own std::array (see generic.h) and
                 * must never reach the generated C. */
                g_generic_array_enabled = 1;
                emit_marker(out, lineno + nphys, path);
                free(target);
                free(word);
                free(line);
                continue;
            }
            else if (target != NULL && angle && strcmp(target, "vector") == 0) {
                /* `#include <vector>`: the same, for std::vector. */
                g_generic_vector_enabled = 1;
                emit_marker(out, lineno + nphys, path);
                free(target);
                free(word);
                free(line);
                continue;
            }
            else if (target != NULL && angle && !harvest && !g_c_mode &&
                     (strcmp(target, "map") == 0 || strcmp(target, "unordered_map") == 0 ||
                      strcmp(target, "set") == 0 || strcmp(target, "unordered_set") == 0 ||
                      strcmp(target, "list") == 0 || strcmp(target, "forward_list") == 0 ||
                      strcmp(target, "deque") == 0 || strcmp(target, "queue") == 0 ||
                      strcmp(target, "stack") == 0)) {
                /* the containers v32c++ does not have: say so here, not as a syntax error at the first use */
                fprintf(stderr, "%s:%d: error: #include <%s>: std::%s is not supported -- the library has only "
                        "std::string, std::array<T, N> and std::vector<T> (see docs/GENERICS.md); "
                        "use a plain array or a class of your own\n", path, lineno, target, target);
                rc = -1;
                free(target);
                free(word);
                free(line);
                continue;
            }
            else if (target != NULL && !angle && !harvest && !g_c_mode && g_brace_depth == 0 &&
                     ends_with(target, ".c")) {
                /* C source included from C++: it would reach the output as a bare #include, its
                 * definitions unknown to v32c++ (no mangling, no types) and the file not found from
                 * the output's folder */
                fprintf(stderr, "%s:%d: error: #include \"%s\": a .c file cannot be included from C++ input "
                        "(v32c++ would not see its definitions); rename it .cpp or .hpp (C++ input takes C code as it is)"
                        "\n", path, lineno, target);
                rc = -1;
                free(target);
                free(word);
                free(line);
                continue;
            }
            else if (target != NULL && angle && strcmp(target, "string") == 0) {
                /* `#include <string>`: std::string, from the header built
                 * into the transpiler (stdstring.h). Nothing reaches the
                 * generated C but the class itself. */
                if (!harvest) {
                    rc = expand_file(BUILTIN_STRING_PATH, out, dirs, ndirs, 0);
                    emit_marker(out, lineno + nphys, path);
                }
                free(target);
                free(word);
                free(line);
                continue;
            }
            else if (target != NULL && angle && (strcmp(target, "stdarg.h") == 0 ||
                                                 (!g_c_mode && strcmp(target, "cstdarg") == 0))) {
                /* <stdarg.h> / <cstdarg>: there is no such file. The
                 * transpiler does variadic functions itself (see cmode.c);
                 * all the header has to provide is the type name. */
                static int stdarg_done = 0;
                if (!harvest && !stdarg_done) {
                    stdarg_done = 1;
                    emit_text = strdup("typedef int *va_list;");
                    consumed = 0;
                }
                free(target);
            }
            else if (target != NULL && angle && g_c_mode && strcmp(target, "stdnoreturn.h") == 0) {
                /* <stdnoreturn.h>: `noreturn` is dropped by the lexer, as
                 * `_Noreturn` is; there is nothing for the header to say. */
                free(target);
            }
            else if (target != NULL && is_expanded_extension(target) && harvest) {
                /* a .hpp included from a pass-through .h: not ours to read */
                free(target);
            }
            else if (target != NULL && (is_expanded_extension(target) ||
                                        (!harvest && is_c_header_candidate(target) &&
                                         (resolved_c = resolve_include(target, angle, path, dirs, ndirs)) != NULL))) {
                char *resolved = resolved_c ? resolved_c : resolve_include(target, angle, path, dirs, ndirs);
                resolved_c = NULL;
                if (resolved == NULL) {
                    fprintf(stderr, "---- error: cannot find #include %s%s%s (from %s:%d) ----\n",
                            angle ? "<" : "\"", target, angle ? ">" : "\"", path, lineno);
                    rc = -1;
                } else {
                    rc = expand_file(resolved, out, dirs, ndirs, 0);
                    /* Re-sync to THIS file's next line before continuing. */
                    emit_marker(out, lineno + nphys, path);
                    free(resolved);
                }
                free(target);
                free(word);
                free(line);
                continue;
            }
            else if (target != NULL && !harvest && g_brace_depth > 0 && !is_sdk_header_name(target) &&
                     (resolved_c = resolve_include(target, angle, path, dirs, ndirs)) != NULL) {
                /* An #include inside a body -- a function, an `asm { }`
                 * block -- is text inclusion at that spot, whatever the
                 * file's extension: generated tables ("integer 1, 2,"
                 * lines for an asm block) and statement lists live in
                 * their own files. The pass-through below would hoist the
                 * line out of the body to the top of the output. */
                rc = expand_file(resolved_c, out, dirs, ndirs, 0);
                emit_marker(out, lineno + nphys, path);
                free(resolved_c);
                resolved_c = NULL;
                free(target);
                free(word);
                free(line);
                continue;
            }
            else if (target != NULL) {
                if (!harvest && g_brace_depth > 0)
                    v32_warnf("include-in-body", "%s:%d: warning: #include %s%s%s inside a { } body is not expanded "
                            "in place (%s): the line is moved to the top of the generated file\n",
                            path, lineno, angle ? "<" : "\"", target, angle ? ">" : "\"",
                            is_sdk_header_name(target) ? "an SDK header" : "file not found");
                /* A non-expanding include (the SDK's .h headers, or anything
                 * the prescan doesn't own): resolve it the same way the
                 * expanding branch does, so dedupe keys on the CANONICAL
                 * path -- never on the raw spelling, which two headers can
                 * write differently while naming the same file. When the
                 * same file was already emitted once (verbatim) this run,
                 * drop the line entirely: lexer.l's pass-through would
                 * otherwise re-emit it at the top of the generated C.
                 * An unresolvable one is NOT an error -- the downstream
                 * Vircon32 C compiler owns those paths (SDK headers in its
                 * own include dir) -- and passes through verbatim. */
                char *resolved = resolve_header(target, angle, path, dirs, ndirs);
                int duplicate = 0;
                if (resolved == NULL && !harvest && is_sdk_header_name(target))
                    v32_warnf("sdk-header-missing", "%s:%d: warning: SDK header \"%s\" not found: v32c++ cannot see its types "
                            "and macros, so a declaration like `malloc_block *b;` may be read as an "
                            "expression. Put the SDK's include/ directory beside `compile` on $PATH or "
                            "set $V32CXX_SDK_INCLUDE\n", path, lineno, target);
                if (resolved != NULL) {
                    char *canon = canonical_path(resolved);
                    if (path_set_contains(&g_verbatim_set, canon)) duplicate = 1;
                    else path_set_add(&g_verbatim_set, canon);
                    free(canon);
                    if (!duplicate) {
                        /* read it for its macros and type names */
                        int before = g_harvest_types.count;
                        rc = expand_file_mode(resolved, NULL, dirs, ndirs, 0, 1);
                        if (!harvest && g_harvest_types.count > before) {
                            /* `native NAME;` for each new struct/typedef,
                             * on lines right after the #include itself --
                             * or, for a struct whose body was read, the
                             * struct itself (codegen leaves it out: the
                             * header defines it downstream) */
                            size_t len = strlen(line) + 1;
                            for (int t = before; t < g_harvest_types.count; t++)
                                len += strlen(g_harvest_types.items[t]) + 10 +
                                       (g_harvest_text[t] ? strlen(g_harvest_text[t]) : 0);
                            emit_text = malloc(len);
                            strcpy(emit_text, line);
                            for (int t = before; t < g_harvest_types.count; t++) {
                                if (g_harvest_text[t] != NULL) {
                                    strcat(emit_text, "\n");
                                    strcat(emit_text, g_harvest_text[t]);
                                    path_set_add(&g_layout_structs, g_harvest_types.items[t]);
                                } else {
                                    strcat(emit_text, "\nnative ");
                                    strcat(emit_text, g_harvest_types.items[t]);
                                    strcat(emit_text, ";");
                                }
                                extra_lines++;
                            }
                        }
                    }
                    free(resolved);
                }
                free(target);
                if (!duplicate) consumed = 0;
            }
            else {
                consumed = 0;   /* unrecognized shape: verbatim, as always */
            }
        }
        else if (strcmp(word, "pragma") == 0) {
            const char *p = rest;
            while (*p == ' ' || *p == '\t') p++;
            if (strncmp(p, "once", 4) == 0 &&
                (p[4] == '\0' || p[4] == ' ' || p[4] == '\t' || p[4] == '\r')) {
                canonical = canonical_path(path);
                path_set_add(&g_once_set, canonical);
                free(canonical);
            } else if (!harvest) {
                /* The Vircon32 C preprocessor rejects every #pragma as an
                 * unsupported directive, so passing one through could only
                 * break the downstream compile. */
                v32_warnf("pragma", "%s:%d: warning: ignoring '#pragma %s' (not supported by Vircon32 C)\n",
                        path, lineno, p);
            }
        }
        else if (word[0] == '\0') {
            /* the null directive: a lone '#' */
        }
        else if (strcmp(word, "tilemap") == 0) {
            /* (see tilemap_directive); like #tone, not read in a pass-through .h */
            if (!harvest) {
                if (tilemap_directive(rest, path, lineno, dirs, ndirs) != 0) rc = -1;
                emit_blank_lines(out, nphys);
            }
            free(word);
            free(line);
            continue;
        }
        else if (strcmp(word, "tone") == 0) {
            /* V32SYNTH (see tone_directive); a pass-through .h is not ours to read */
            if (!harvest) {
                if (tone_directive(rest, path, lineno, out, dirs, ndirs) != 0) rc = -1;
                emit_marker(out, lineno + nphys, path);
            }
            free(word);
            free(line);
            continue;
        }
        else {
            /* #texture / #sound / #title / #titleopt / #version cart hints (lexer.l
             * recognizes those), and anything else: verbatim, as always. */
            consumed = 0;
            if (!harvest && check_cart_hint_name(line, path, lineno) != 0) rc = -1;
        }

        if (harvest) {
            /* nothing reaches the stream */
        } else if (consumed) {
            emit_blank_lines(out, nphys);
        } else {
            fprintf(out, "%s\n", emit_text ? emit_text : line);
            if (nphys > 1 || extra_lines > 0) emit_marker(out, lineno + nphys, path);
        }
        free(emit_text);
        free(word);
        free(line);
    }

    if (rc == 0 && conds.count > 0) {
        fprintf(stderr, "%s:%d: error: unterminated #%s (opened here, never closed by #endif)\n",
                path, conds.items[conds.count - 1].line, "if");
        rc = -1;
    }
    free(conds.items);
    free(reader.pushed);
    fclose(in);
    path_set_pop(&g_stack);
    return rc;
}

FILE *prescan_expand_many(const char *const *input_filenames, int nfiles, char *const *include_dirs, int include_dir_count,
                          char *const *system_dirs, int system_dir_count) {
    g_system_dirs = system_dirs;
    g_system_dir_count = system_dir_count;
    FILE *out = compat_tmpfile();
    if (out == NULL) {
        perror("tmpfile");
        return NULL;
    }
    /* -D / -U, in command-line order. A -D definition reaches the
     * generated C like any other #define (written ahead of the first
     * line marker, so it costs no source line). */
    for (int i = 0; i < g_cmdline_macro_count; i++) {
        if (g_cmdline_macros[i].is_undef) {
            macro_undef(g_cmdline_macros[i].spec);
            continue;
        }
        Macro *m = macro_define_cmdline(g_cmdline_macros[i].spec);
        if (m == NULL) { fclose(out); return NULL; }
        if (macro_passthrough_ok(m)) {
            char *def = macro_format_define(m);
            fprintf(out, "%s\n", def);
            free(def);
        }
    }
    /* Several inputs are one stream, expanded in order with the macro and
     * #pragma once state carried across (a header both files include is
     * expanded once, as in a unity build). Each file after a marker
     * declaration `int __v32_tu_begin_N;` that link.c uses to tell which
     * file a declaration came from, and then removes. */
    if (g_c_mode) {
        for (int i = 0; i < nfiles; i++) {
            if (!file_mentions(input_filenames[i], "__atomic_", "__sync_")) continue;
            if (expand_file(BUILTIN_ATOMIC_PATH, out, include_dirs, include_dir_count, 0) != 0) {
                fclose(out);
                return NULL;
            }
            break;
        }
    }
    for (int i = 0; i < nfiles; i++) {
        if (!file_mentions(input_filenames[i], "__builtin_frame_address", "__builtin_return_address")) continue;
        if (expand_file(BUILTIN_FRAMES_PATH, out, include_dirs, include_dir_count, 0) != 0) {
            fclose(out);
            return NULL;
        }
        break;
    }
    for (int i = 0; i < nfiles; i++) {
        if (nfiles > 1) fprintf(out, "int %s%d;\n", LINK_TU_MARKER, i);
        g_link_tu = nfiles > 1 ? i : -1;
        if (i > 0) {
            /* each file of a linked program has macros of its own: the
             * command-line ones, and nothing another file defined */
            macro_forget_all();
            for (int k = 0; k < g_cmdline_macro_count; k++) {
                if (g_cmdline_macros[k].is_undef) macro_undef(g_cmdline_macros[k].spec);
                else if (macro_define_cmdline(g_cmdline_macros[k].spec) == NULL) { fclose(out); return NULL; }
            }
        }
        if (expand_file(input_filenames[i], out, include_dirs, include_dir_count, 1) != 0) {
            fclose(out);
            return NULL;
        }
    }
    g_link_tu = -1;
    if (g_tilemap_count > 0 && (out = tilemap_prelude(out)) == NULL)
        return NULL;
    rewind(out);
    return out;
}

FILE *prescan_expand(const char *input_filename, char *const *include_dirs, int include_dir_count,
                     char *const *system_dirs, int system_dir_count) {
    return prescan_expand_many(&input_filename, 1, include_dirs, include_dir_count,
                               system_dirs, system_dir_count);
}
