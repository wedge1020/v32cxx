#include "warn.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <getopt.h>
#include <unistd.h> /* access() */
#ifdef _WIN32
/* Not <windows.h>: it #defines DELETE, CONST, THIS and many more names that
 * are tokens in parser.h (so each build failed on the next one). The one
 * call made here is declared by hand; kernel32 is always linked. */
__declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void *, char *, unsigned long);
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <stdint.h>
#endif
#include <sys/stat.h>
#include "driver.h"
#include "parser.h"
#include "sema.h"
#include "lower.h"
#include "codegen.h"
#include "v32cxx.h"
#include "config.h"
#include "pathutil.h"
#include "cartxml.h"
#include "buildscript.h"
#include "v32build.h"
#include "debugmap.h"
#include "prescan.h"
#include "cmode.h"
#include "link.h"
#include "archive.h"
#include "compat.h"
#include "generic.h"

#define  MAX_INCLUDE_DIRS V32CXX_MAX_INCLUDE_DIRS

/* Definitions for the globals declared extern in driver.h. */
SymTab *g_symtab = NULL;
AstNode *g_program = NULL;
Symbol *g_current_class_sym = NULL;
int g_lex_lineno = 1;
int g_parse_errors = 0;
const char *g_current_filename = "<stdin>";
PreprocessorLines g_preprocessor_lines = {NULL, 0, 0};
int g_uses_new_or_delete = 0;
int g_uses_list_new = 0;
int g_uses_ptr_array_new = 0;
int g_uses_scalar_new = 0;
CodegenTarget g_target = TARGET_VIRCON32;
int g_reject_bit_fields = 0;   /* --reject-bit-fields */
int g_signed_shift = 1;        /* cleared by --no-signed-shift */
extern const char *g_rename_from[32], *g_rename_to[32];
extern int g_rename_count;
extern const char *g_assembler, *g_assembler_style, *g_compiler, *g_compiler_style;
extern int add_tool_opt(int compiler, const char *opt);
extern int g_build_debug;
extern int g_yield_quantum;
extern const char *g_yield_func, *g_yield_counter;
int g_unsigned_ops = 1;        /* cleared by --no-unsigned-ops */
int g_separate_unit = 0;
int g_v32cc_ops = 0;          /* --target=v32cc, or implied by a v32cc --compiler (driver.h) */
static int g_target_given = 0; /* --target was on the command line */
int g_silence_unused = 0;      /* set by --silence-unused-args */
int g_alloc_arena = 0;         /* --alloc=arena: new/new[]/vector buffers come from an arena */
int g_heap_words = 262144;     /* --heap-words=N: the arena's size, in words */
int g_alloc_gc = 0;            /* --alloc=gc: the same hook, over a conservative mark-sweep heap */
int g_new_check = 1;           /* --alloc=malloc: `new` checks malloc's result (--no-new-check: plain malloc) */
int g_gc_threshold = 0;        /* --gc-threshold=N: words allocated between collections (0: a quarter of the heap) */
CartResourceList g_cart_textures = {NULL, 0, 0};
CartResourceList g_cart_sounds = {NULL, 0, 0};
char *g_cart_title = NULL;
char *g_cart_version = NULL;
char *g_cart_title_opt = NULL;
int   g_cart_no_diff_opt_title = 0;

extern FILE *yyin;

/* Do `a` and `b` name the same file? (Compared lexically, with "." and ".."
 * folded, and -- when both exist -- by device/inode, which also catches
 * links and a differently spelled path.) */
static int same_file(const char *a, const char *b) {
    char *na = path_relative_to(".", a);
    char *nb = path_relative_to(".", b);
    int same = (strcmp(na, nb) == 0);
    free(na);
    free(nb);
    if (!same) {
        struct stat sa, sb;
        if (stat(a, &sa) == 0 && stat(b, &sb) == 0 &&
            sa.st_ino != 0 && sa.st_ino == sb.st_ino && sa.st_dev == sb.st_dev)
            same = 1;
    }
    return same;
}

/* The name this program was invoked as ("v32c++" or "v32c"), without
 * directory or .exe; the build scripts call it by that same name. */
static char *invoked_name(const char *argv0) {
    const char *base = path_basename(argv0);
    size_t len = strlen(base);
    if (len > 4 && strcmp(base + len - 4, ".exe") == 0) len -= 4;
    char *name = malloc(len + 1);
    memcpy(name, base, len);
    name[len] = '\0';
    return name;
}

static void print_usage(const char *prog_name) {
    fprintf(stderr, "usage: %s [-o output.c] [-c] [-v[v[v]]] [-I dir] [-D name[=value]] [-U name] [-x] [--xml-preserve-paths] [--no-build-scripts] [--build-scripts[=sh,bat,make]] [--build-script-dir=DIR] [-MD] [-MF file] [--title-opt=TEXT] [--no-diff-opt-title] [-b] [-g] [--target=vircon32|v32cc|standard] [--reject-bit-fields] [--no-signed-shift] [--no-unsigned-ops] [--yield-points[=N]] [--rename old=new] [--assembler=CMD] [--assembler-style=stock|v32as] [--compiler=CMD] [--compiler-style=stock|v32cc] [--compiler-opt=OPT] [--assembler-opt=OPT] [--yield-func=NAME] [--yield-counter=NAME] [--silence-unused-args] [--alloc=malloc|arena|gc] [--no-new-check] [--heap-words=N] [--gc-threshold=N] [--allow-undefined] [--warn-error[=kind,...]] [--list-warnings] [-L dir] [-lname] [--mklib lib.v32a] [--no-inline-containers] [--version] <input.cpp> [more inputs] [lib.v32a ...]\n", prog_name);
    fprintf(stderr, "  -o output.c   write generated Vircon32 C to this file (default:\n"
                     "                <input> with its extension replaced by .c)\n");
    fprintf(stderr,  "  --no-signed-shift\n"
                     "                leave `>>` and `>>=` as written. Vircon32's shift\n"
                     "                is logical, so by default a shift of a SIGNED\n"
                     "                value is rewritten to shift arithmetically, as in\n"
                     "                C (-8 >> 1 is -4); `unsigned` values are left\n"
                     "                alone. Use this when every shifted value is known\n"
                     "                to be non-negative and the extra code costs too much\n");
    fprintf(stderr,  "  --assembler=CMD      assembler named in the generated build scripts (default $V32CXX_ASSEMBLER, else assemble; v32as with --compiler=v32cc)\n"
                     "  --assembler-style=stock|v32as   flag dialect (guessed from a name starting with v32as)\n"
                     "  --compiler=CMD       C compiler named in the generated build scripts (default $V32CXX_COMPILER, else compile);\n"
                     "                       v32cc gets -S --target-compat=v32cxx, and with -g also -g (and v32as -g): v32sim then debugs by the C++ lines\n"
                     "  --compiler-style=stock|v32cc    flag dialect (guessed from a name starting with v32cc)\n"
                     "  --compiler-opt=OPT   one more option for the C compiler in the build scripts (repeatable; e.g. -O1 for v32cc's v32opt hints)\n"
                     "  --assembler-opt=OPT  one more option for the assembler in the build scripts (repeatable)\n"
                     "  --rename old=new     give a function/variable another name program-wide (SDK name clashes)\n"
                     "  --yield-points[=N]   insert `if (COUNTER() > N) YIELD();` at function entry, loop bodies and labels\n"
                     "                       (default N 100000; --yield-func=NAME, --yield-counter=NAME, source names; skip with __attribute__((no_yield)))\n"
                     "  --no-unsigned-ops\n"
                     "                leave `<`, `>`, `<=`, `>=`, `/`, `%%` as written on\n"
                     "                `unsigned` values. By default they are done as\n"
                     "                unsigned operations (Vircon32's are signed, so a\n"
                     "                value above 2^31 would read as negative); use this\n"
                     "                when no such value occurs and the code costs too much\n");
    fprintf(stderr,  "  --alloc=malloc|arena|gc\n"
                     "                where new, new[] and std::vector buffers come from:\n"
                     "                the SDK's malloc/free (default; a new that finds no\n"
                     "                memory stops with OUT OF MEMORY, see --no-new-check),\n"
                     "                an arena (<v32/memory.hpp>: arena_mark/arena_release/\n"
                     "                arena_reset/arena_used/arena_free; delete runs the\n"
                     "                destructor only, releasing an arena runs the\n"
                     "                destructors of what is left, newest first), or a\n"
                     "                conservative mark-sweep garbage collector (gc_collect/\n"
                     "                gc_used/gc_free/gc_collections; delete frees at once,\n"
                     "                collected objects get no destructor)\n"
                     "  --no-new-check\n"
                     "                with --alloc=malloc, call malloc directly from new\n"
                     "                (as before 20261213): a failed new gives NULL, unchecked\n"
                     "  --heap-words=N\n"
                     "                size of the arena or gc heap, taken from the SDK's\n"
                     "                malloc at the start of main (default 262144 words)\n"
                     "  --gc-threshold=N\n"
                     "                --alloc=gc: collect after N words allocated since the\n"
                     "                last collection (default: a quarter of the heap)\n"
                     "  --silence-unused-args\n"
                     "                start every function that ignores one of its\n"
                     "                parameters (`this` of a method that touches no\n"
                     "                member, a callback's unused argument) with a\n"
                     "                `name;` statement, which the Vircon32 compiler\n"
                     "                counts as a use: no \"argument is not used\"\n"
                     "                warning (it stops after 10), at the cost of a\n"
                     "                little code per parameter\n");
    fprintf(stderr,  "  more inputs   several source files are linked into one program:\n"
                     "                clashing file-scope statics are renamed, a function\n"
                     "                defined twice or used and never defined is an\n"
                     "                error (all inputs C, or all C++)\n"
                     "  --allow-undefined\n"
                     "                with several inputs, report a used-but-undefined\n"
                     "                function or extern variable as a warning (the SDK\n"
                     "                declares its own functions)\n");
    fprintf(stderr,  "  --warn-error[=kind,...]\n"
                     "                make v32c++'s own warnings (all, or just the kinds\n"
                     "                named) errors: exit 1 and no output is kept\n"
                     "  --list-warnings\n"
                     "                print the warning kinds and exit\n");
    fprintf(stderr,  "  --no-inline-containers\n"
                     "                keep std::array/std::vector accessors (v[i],\n"
                     "                v.size(), ...) as function calls instead of\n"
                     "                writing them in place\n");
    fprintf(stderr,  "  -c            transpile without requiring a `main` to exist --\n"
                     "                like a real compiler's -c (\"compile only\"), for a\n"
                     "                library/module fragment rather than a complete,\n"
                     "                standalone-compilable program\n");
    fprintf(stderr,  "  -v            verbose: print progress as each stage runs.\n"
                     "                Stackable -- -vv also sprinkles explanatory\n"
                     "                comments into the generated .c itself, at\n"
                     "                vtables/this/new/delete/destructor-at-scope-exit\n"
                     "                and other non-obvious points; -vvv additionally\n"
                     "                prints the AST/semantic-analysis/lowering dumps.\n"
                     "                Silent by default (no -v at all).\n");
    fprintf(stderr,  "  -I <dir>, --include=<dir>\n                add <dir> to the #include search path. Only\n"
                     "                .hpp/.cpp includes are resolved by v32c++\n"
                     "                (.h and system includes pass through to the\n"
                     "                generated C unchanged). May be repeated.\n"
                     "                Searched after -I: $" V32CXX_INCLUDE_ENV_VAR " (colon-\n"
                     "                separated), then " V32CXX_INCLUDE_PATH ", then the\n"
                     "                include/v32c++ directories next to the program\n");
    fprintf(stderr,  "  -D name[=value]\n"
                     "                define a macro, as if `#define name value` (value\n"
                     "                defaults to 1) began the source. May be repeated.\n"
                     "  -U name       undefine a macro (one from an earlier -D)\n");
    fprintf(stderr,  "  -x, --no-xml  don't generate the Vircon32 cart-packing XML file\n"
                     "                alongside the generated C (generated by default\n"
                     "                whenever a .c file is actually written; never\n"
                     "                generated at all for --target=standard, with or\n"
                     "                without this flag)\n");
    fprintf(stderr,  "  --xml-preserve-paths\n"
                     "                keep #texture/#sound paths in the XML as written,\n"
                     "                and write the XML beside the source file\n"
                     "  --build-scripts[=sh,bat,make]\n"
                     "                which build scripts to write beside the XML: Make.sh,\n"
                     "                Make.bat and/or a GNU Makefile (default sh,bat). Textures\n"
                     "                and sounds that are not .png/.wav are converted with\n"
                     "                MEDIAtoVIRCON\n"
                     "  --build-script-dir=DIR\n"
                     "                write the build scripts into DIR\n"
                     "  -MD, -MF FILE write a make dependency file (default: the output with\n"
                     "                .d) listing the sources and every file they include\n"
                     "  --no-build-scripts\n"
                     "                don't write Make.sh / Make.bat (generated beside\n"
                     "                the source, or in its parent when the source is in\n"
                     "                a src/ directory next to obj/, whenever the XML is)\n"
                     "  --title-opt=TEXT\n"
                     "                title of the optimized cart (<name>Opt.xml); same as\n"
                     "                a #titleopt hint, and overrides it\n"
                     "  --no-diff-opt-title\n"
                     "                give the optimized cart the same title as the\n"
                     "                regular one (default: \"<title> [optimized]\")\n");
    fprintf(stderr,  "  -b            transpile a Vircon32 BIOS, not an ordinary cartridge:\n"
                     "                the generated XML's <rom> gets type=\"bios\"; requires\n"
                     "                exactly one #texture, at most one #sound, and a\n"
                     "                `void error_handler()` function in addition to `main`\n");
    fprintf(stderr,  "  -g            also write <output>.debug (game.c -> game.c.debug), a\n"
                     "                C-line <-> C++-line mapping alongside the generated C\n");
    fprintf(stderr,  "  --line-markers\n"
                     "                write `#line N \"file.cpp\"` before each function and\n"
                     "                statement of the generated C, so v32cc (which honours\n"
                     "                #line) reports and, with -g, debugs by the C++ file and\n"
                     "                line: v32c++ --line-markers game.cpp -o game.c &&\n"
                     "                v32cc -g --target-compat=v32cxx game.c. The stock Vircon32\n"
                     "                compiler rejects #line, so this is off by default\n");
    fprintf(stderr,  "  --reject-bit-fields\n"
                     "                make a bit-field an error instead of a warning (by\n"
                     "                default it becomes a full-word member)\n");
    fprintf(stderr,  "  --target=X    output C dialect: \"vircon32\" (or \"v32\", the default)\n"
                     "                for the real Vircon32 compiler's own quirks,\n"
                     "                \"v32cc\" for v32cc (the default with a v32cc\n"
                     "                --compiler: its `>>` and unsigned operations\n"
                     "                are C's, no helper functions), or\n"
                     "                \"standard\" (or \"std\") for plain, portable C --\n"
                     "                no cart-packing XML or debug map either way for\n"
                     "                --target=standard, since both are Vircon32-\n"
                     "                platform concerns with no meaning outside it. See\n"
                     "                docs/VIRCON32_QUIRKS.md for the itemized list of\n"
                     "                what this actually changes.\n");
    fprintf(stderr,  "  --version     print version information and exit\n");
}

/* The running executable's directory (malloc'd), computed once; NULL when
 * unknown. Asks the OS where it can (Windows, macOS, Linux), else uses
 * argv[0]: as a path when it has a separator, otherwise looked up on $PATH.
 * Mirrors v32lua, so a release unpacked anywhere, or an install under a
 * prefix other than the compiled-in one, finds its own headers. */
static const char *g_program_argv0 = NULL;

static const char *program_dir(void) {
    static int looked = 0;
    static char *dir = NULL;
    if (looked) return dir;
    looked = 1;
    char *exe = NULL;
#if defined(_WIN32)
    char buf[4096];
    unsigned long wn = GetModuleFileNameA(NULL, buf, (unsigned long)sizeof buf);
    if (wn > 0 && wn < sizeof buf) exe = strdup(buf);
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t sz = (uint32_t)sizeof buf;
    if (_NSGetExecutablePath(buf, &sz) == 0) exe = compat_realpath(buf);
#elif defined(__linux__)
    char buf[4096];
    ssize_t k = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (k > 0) { buf[k] = '\0'; exe = strdup(buf); }
#endif
    if (exe == NULL && g_program_argv0 != NULL && g_program_argv0[0]) {
        if (compat_last_separator(g_program_argv0) != NULL) {
            exe = compat_realpath(g_program_argv0);
        } else {
            const char *path = getenv("PATH");
            for (const char *p = path; p != NULL && *p && exe == NULL; ) {
                const char *colon = strchr(p, COMPAT_PATH_LIST_SEP);
                size_t len = colon ? (size_t)(colon - p) : strlen(p);
                if (len > 0) {
                    char *cand = malloc(len + strlen(g_program_argv0) + 2);
                    sprintf(cand, "%.*s/%s", (int)len, p, g_program_argv0);
                    if (compat_is_executable(cand)) exe = compat_realpath(cand);
                    free(cand);
                }
                if (colon == NULL) break;
                p = colon + 1;
            }
        }
    }
    if (exe != NULL) {
        const char *sep = compat_last_separator(exe);
        if (sep != NULL) {
            dir = malloc((size_t)(sep - exe) + 1);
            memcpy(dir, exe, (size_t)(sep - exe));
            dir[sep - exe] = '\0';
        }
        free(exe);
    }
    return dir;
}

/* Header directories searched last: next to the compiler. Layouts: a
 * release folder (bin/v32c++ with include/v32c++ beside it) and the
 * Vircon32 prefix layout (<prefix>/bin/v32c++ with
 * <prefix>/Vircon32/v32tools/include/v32c++). Only directories that exist
 * are added. */
static const char *const program_relative_include_dirs[] = {
    "include/v32c++",
    "../include/v32c++",
    "../Vircon32/v32tools/include/v32c++",
};

/* Builds the system include list searched after every -I dir (and, for
 * quote form, the current directory): each non-empty entry of the
 * colon-separated $V32CXX_INCLUDE in order, then V32CXX_INCLUDE_PATH.
 * See config.h. Entries are strdup'd and live for the whole run (freed
 * by the OS at exit, the same single-shot trade made elsewhere). Returns
 * the count stored in `dirs`, or -1 when `max` is exceeded. */
static int build_system_include_dirs(char **dirs, int max) {
    int n = 0;
    const char *env = getenv(V32CXX_INCLUDE_ENV_VAR);
    if (env != NULL) {
        const char *p = env;
        while (*p) {
            const char *colon = strchr(p, COMPAT_PATH_LIST_SEP);
            size_t len = colon ? (size_t)(colon - p) : strlen(p);
            if (len > 0) {
                if (n >= max) return -1;
                char *dir = malloc(len + 1);
                memcpy(dir, p, len);
                dir[len] = '\0';
                dirs[n++] = dir;
            }
            if (colon == NULL) break;
            p = colon + 1;
        }
    }
    if (V32CXX_INCLUDE_PATH[0] != '\0') {
        if (n >= max) return -1;
        dirs[n++] = strdup(V32CXX_INCLUDE_PATH);
        /* C input: the installed C library (libc/, installed inside the
         * header directory) is searched too, so an installed v32c++
         * finds <v32libc.c>, <curses.h>, ... with no -I. */
        if (g_c_mode) {
            if (n >= max) return -1;
            size_t len = strlen(V32CXX_INCLUDE_PATH) + sizeof("/libc");
            char *libc_dir = malloc(len);
            snprintf(libc_dir, len, "%s/libc", V32CXX_INCLUDE_PATH);
            dirs[n++] = libc_dir;
        }
    }
    /* Last resort: the header directories next to the compiler */
    const char *exe_dir = program_dir();
    if (exe_dir != NULL) {
        for (size_t i = 0; i < sizeof program_relative_include_dirs / sizeof *program_relative_include_dirs; i++) {
            size_t len = strlen(exe_dir) + strlen(program_relative_include_dirs[i]) + 8;
            char *dir = malloc(len);
            snprintf(dir, len, "%s/%s", exe_dir, program_relative_include_dirs[i]);
            if (access(dir, R_OK) != 0) { free(dir); continue; }
            if (n >= max) { free(dir); return -1; }
            dirs[n++] = dir;
            if (g_c_mode) {
                char *libc_dir = malloc(len + 8);
                snprintf(libc_dir, len + 8, "%s/libc", dir);
                if (access(libc_dir, R_OK) != 0) { free(libc_dir); continue; }
                if (n >= max) { free(libc_dir); return -1; }
                dirs[n++] = libc_dir;
            }
        }
        /* A build tree (or an unpacked source tree): bin/v32c++ with v32/ (the <v32/...> veneer headers) and
         * libc/ in the folder above bin/. */
        char *tree = malloc(strlen(exe_dir) + 16);
        snprintf(tree, strlen(exe_dir) + 16, "%s/../v32", exe_dir);
        if (access(tree, R_OK) == 0) {
            snprintf(tree, strlen(exe_dir) + 16, "%s/..", exe_dir);
            if (n >= max) { free(tree); return -1; }
            dirs[n++] = tree;
            if (g_c_mode) {
                char *libc_dir = malloc(strlen(exe_dir) + 16);
                snprintf(libc_dir, strlen(exe_dir) + 16, "%s/../libc", exe_dir);
                if (access(libc_dir, R_OK) == 0 && n < max) dirs[n++] = libc_dir; else free(libc_dir);
            }
        } else {
            free(tree);
        }
    }
    return n;
}

/* Appends each non-empty entry of a colon-separated list. Returns the new
 * count, or -1 past `max`. */
static int add_path_list(char **dirs, int n, int max, const char *list) {
    const char *p = list;
    while (p != NULL && *p) {
        const char *colon = strchr(p, COMPAT_PATH_LIST_SEP);
        size_t len = colon ? (size_t)(colon - p) : strlen(p);
        if (len > 0) {
            if (n >= max) return -1;
            char *dir = malloc(len + 1);
            memcpy(dir, p, len);
            dir[len] = '\0';
            dirs[n++] = dir;
        }
        if (colon == NULL) break;
        p = colon + 1;
    }
    return n;
}

/* The SDK include directories (see config.h): $V32CXX_SDK_INCLUDE, then the
 * include/ folder beside the Vircon32 `compile` on $PATH (recognized by
 * holding video.h, so an unrelated `compile` is ignored), then
 * V32CXX_SDK_INCLUDE_PATH. Returns the count, or -1 past `max`. */
static int build_sdk_include_dirs(char **dirs, int max) {
    /* Set but empty (`V32CXX_SDK_INCLUDE= v32c++ ...`): no SDK headers at all,
     * not even the ones beside `compile` or in V32CXX_SDK_INCLUDE_PATH. That is
     * how to transpile as if the SDK were not installed (sample 154). Unset
     * keeps the full search below. */
    const char *env = getenv(V32CXX_SDK_INCLUDE_ENV_VAR);
    if (env != NULL && env[0] == '\0') return 0;
    int n = add_path_list(dirs, 0, max, env);
    if (n < 0) return -1;
    const char *path = getenv("PATH");
    for (const char *p = path; p != NULL && *p; ) {
        const char *colon = strchr(p, COMPAT_PATH_LIST_SEP);
        size_t len = colon ? (size_t)(colon - p) : strlen(p);
        if (len > 0) {
            char *exe = malloc(len + strlen(V32CXX_SDK_COMPILER_NAME) + 2);
            char *inc = malloc(len + 32);
            sprintf(exe, "%.*s/%s", (int)len, p, V32CXX_SDK_COMPILER_NAME);
            sprintf(inc, "%.*s/include", (int)len, p);
            char *probe = malloc(strlen(inc) + 16);
            sprintf(probe, "%s/video.h", inc);
            int is_exe = compat_is_executable(exe);
            int ok = is_exe && access(probe, R_OK) == 0;
            if (is_exe && !ok) {
                /* `compile` may be a symlink into the SDK build (~/bin/compile
                 * -> ~/sdk/bin/compile): look beside the real file too */
                char *real = compat_realpath(exe);
                const char *slash = real ? compat_last_separator(real) : NULL;
                if (slash != NULL) {
                    free(inc);
                    inc = malloc(strlen(real) + 16);
                    sprintf(inc, "%.*s/include", (int)(slash - real), real);
                    probe = realloc(probe, strlen(inc) + 16);
                    sprintf(probe, "%s/video.h", inc);
                    ok = access(probe, R_OK) == 0;
                }
                free(real);
            }
            free(exe);
            free(probe);
            if (ok) {
                if (n >= max) { free(inc); return -1; }
                dirs[n++] = inc;
                break;                 /* the first one on $PATH, as the shell would run */
            }
            free(inc);
        }
        if (colon == NULL) break;
        p = colon + 1;
    }
    if (V32CXX_SDK_INCLUDE_PATH[0] != '\0') {
        if (n >= max) return -1;
        dirs[n++] = strdup(V32CXX_SDK_INCLUDE_PATH);
    }
    return n;
}

static void print_version(const char *argv0) {
    /* Same layout as v32lua's own --version, for consistency between
     * the two sibling projects -- see v32cxx.h for VERSION/AUTHOR/URL
     * themselves. The first line names the binary actually run (v32c++
     * or v32c); the second names the project (v32cxx). */
    char *prog = invoked_name(argv0);
    printf("%s %s\n", prog, VERSION);
    free(prog);
    printf("C/C++ Transpiler for Vircon32 (v32cxx) by %s\n", AUTHOR);
    printf("  github: %s\n", URL);
}

/* Checks the three constraints -b (BIOS transpilation) imposes, none of
 * which sema_run() itself knows or cares about -- same "CLI-level
 * default, not a language rule" framing as require_main above. Reports
 * EVERY violation found, not just the first -- these are three
 * independent constraints, so stopping at the first one just means the
 * person re-runs to discover the second, then the third, one at a time
 * for no real reason. Returns 1 if all three hold, 0 otherwise. Call
 * only after sema_run() has completed with zero errors, same rule as
 * sema_program_has_main/sema_program_has_function -- and after
 * g_cart_textures/g_cart_sounds are fully populated, which lexing
 * already guarantees by the time this runs. */
static int validate_bios_constraints(const AstNode *program, const char *filename) {
    int ok = 1;
    if (g_cart_textures.count != 1) {
        fprintf(stderr, "---- error: -b requires exactly one #texture in %s (found %d) ----\n",
                filename, g_cart_textures.count);
        ok = 0;
    }
    if (g_cart_sounds.count > 1) {
        fprintf(stderr, "---- error: -b allows at most one #sound in %s (found %d) ----\n",
                filename, g_cart_sounds.count);
        ok = 0;
    }
    if (!sema_program_has_function(program, "error_handler")) {
        fprintf(stderr, "---- error: -b requires a 'void error_handler()' function in %s ----\n",
                filename);
        ok = 0;
    }
    return ok;
}

int  main (int  argc, char **argv)
{
    g_program_argv0 = argv[0];
    char       *include_dirs[MAX_INCLUDE_DIRS];
    const char *output_filename    = NULL;
    int         require_main       = 1;
    int         allow_undefined    = 0;
    int         list_symbols       = 0;
    const char *mklib_path         = NULL;
    const char *lib_dirs[MAX_INCLUDE_DIRS], *lib_names[MAX_INCLUDE_DIRS];
    int         lib_dir_count = 0, lib_name_count = 0;
    int         verbosity          = 0;
    int         emit_xml           = 1;
    int         xml_preserve_paths = 0;
    int         script_formats = V32_SCRIPT_SH | V32_SCRIPT_BAT;
    const char *script_dir_option = NULL, *dep_filename = NULL;
    int         want_deps = 0;
    int         emit_scripts       = 1;
    const char *cli_title_opt      = NULL;
    int         is_bios            = 0;
    int         emit_debug         = 0;
    int         line_markers       = 0;
    int         opt                = 0;
    int         include_dir_count  = 0;

    static struct option long_options[] = {
        { "version", no_argument,       0, 'V' },
        { "help",    no_argument,       0, 0x1f0 },
        { "no-xml",  no_argument,       0, 'x' },
        { "xml-preserve-paths", no_argument, 0, 'P' },
        { "no-build-scripts", no_argument, 0, 'K' },
        { "title-opt", required_argument, 0, 'O' },
        { "titleopt", required_argument, 0, 'O' },     /* the hint's spelling, and v32lua's */
        { "build-scripts", optional_argument, 0, 0x114 },
        { "build-script-dir", required_argument, 0, 0x115 },
        { "no-diff-opt-title", no_argument, 0, 'Q' },
        { "include", required_argument, 0, 'I' },
        { "target",  required_argument, 0, 'T' },
        { "reject-bit-fields", no_argument, 0, 'B' },
        { "no-inline-containers", no_argument, 0, 'N' },
        { "no-signed-shift", no_argument, 0, 'S' },
        { "line-markers", no_argument, 0, 0x10c },
        { "silence-unused-args", no_argument, 0, 'A' },
        { "allow-undefined", no_argument, 0, 0x100 },
        { "list-symbols", no_argument, 0, 0x101 },
        { "warn-error", optional_argument, 0, 0x103 },
        { "list-warnings", no_argument, 0, 0x104 },
        { "no-unsigned-ops", no_argument, 0, 0x105 },
        { "yield-points", optional_argument, 0, 0x106 },
        { "yield-func", required_argument, 0, 0x107 },
        { "rename", required_argument, 0, 0x109 },
        { "assembler", required_argument, 0, 0x10a },
        { "assembler-style", required_argument, 0, 0x10b },
        { "compiler", required_argument, 0, 0x10d },
        { "compiler-style", required_argument, 0, 0x10e },
        { "compiler-opt", required_argument, 0, 0x112 },
        { "assembler-opt", required_argument, 0, 0x113 },
        { "yield-counter", required_argument, 0, 0x108 },
        { "mklib", required_argument, 0, 0x102 },
        { "alloc", required_argument, 0, 0x10f },
        { "heap-words", required_argument, 0, 0x110 },
        { "no-new-check", no_argument, 0, 0x116 },
        { "gc-threshold", required_argument, 0, 0x111 },
        { 0,         0,                 0, 0   }
    };

    /* -MD and -MF FILE (compiler spellings getopt cannot read) are taken out first */
    {
        int n = 1;
        for (int i = 1; i < argc; i++) {
            if (strcmp(argv[i], "--") == 0) { while (i < argc) argv[n++] = argv[i++]; break; }
            if (strcmp(argv[i], "-MD") == 0) { want_deps = 1; continue; }
            if (strcmp(argv[i], "-MF") == 0) {
                if (i + 1 >= argc) { fprintf(stderr, "---- error: -MF needs a file name ----\n"); return 1; }
                dep_filename = argv[++i];
                want_deps = 1;
                continue;
            }
            argv[n++] = argv[i];
        }
        argc = n;
        argv[argc] = NULL;
    }

    /* getopt_long permutes argv; keep the original order for the build
     * scripts, which repeat the user's own options. */
    char **orig_argv = malloc(((size_t)argc + 1) * sizeof *orig_argv);
    memcpy(orig_argv, argv, ((size_t)argc + 1) * sizeof *orig_argv);

    while ((opt = getopt_long(argc, argv, "o:cvxbgI:D:U:L:l:", long_options, NULL)) != -1) {
        switch (opt) {
            case 'o':
                output_filename = optarg;
                break;
            case 'c':
                require_main = 0;
                break;
            case 'v':
                /* Stackable -- getopt_long's own short-option bundling
                 * already turns "-vvv" into three separate 'v' cases
                 * here, one per repetition, same as it would for
                 * "-v -v -v"; nothing extra needed to support either
                 * spelling. */
                verbosity++;
                break;
            case 'I':
                /* -I <dir> -- the include search path for angle-form
                 * .hpp includes, and the fallback order for quote-form
                 * ones; see prescan.h. Multiple -I flags keep their
                 * command-line order, matching every real compiler. */
                if (include_dir_count < MAX_INCLUDE_DIRS) {
                    include_dirs[include_dir_count++] = optarg;
                } else {
                    fprintf(stderr, "---- error: too many -I directories (max %d) ----\n",
                            MAX_INCLUDE_DIRS);
                    return 1;
                }
                break;
            case 'D':
                /* -D NAME / -D NAME=VALUE: as if `#define NAME VALUE`
                 * (VALUE defaults to 1) opened the source; it reaches the
                 * generated C like any other #define. -U NAME undoes an
                 * earlier -D. Applied in command-line order. */
                prescan_add_cmdline_macro(optarg, 0);
                break;
            case 'U':
                prescan_add_cmdline_macro(optarg, 1);
                break;
            case 'x':
                emit_xml = 0;
                break;
            case 'P':
                /* --xml-preserve-paths: keep #texture/#sound paths as
                 * written and put the XML beside the source file. */
                xml_preserve_paths = 1;
                break;
            case 'K':
                emit_scripts = 0;
                break;
            case 0x114: {
                int sh, bat, make;
                const char *bad = v32b_formats(optarg != NULL ? optarg : "sh,bat", &sh, &bat, &make);
                if (bad != NULL) {
                    fprintf(stderr, "---- error: unknown build script format '%s' (use sh, bat and/or make) ----\n", bad);
                    return 1;
                }
                script_formats = (sh ? V32_SCRIPT_SH : 0) | (bat ? V32_SCRIPT_BAT : 0) | (make ? V32_SCRIPT_MAKE : 0);
                emit_scripts = 1;
                break;
            }
            case 0x115:
                script_dir_option = optarg;
                break;
            case 'O':
                cli_title_opt = optarg;
                break;
            case 'Q':
                g_cart_no_diff_opt_title = 1;
                break;
            case 'b':
                is_bios = 1;
                break;
            case 'g':
                emit_debug = 1;
                break;
            case 'T':
                /* "vircon32"/"v32" (the default, so this flag only
                 * needs to be passed to ask for the OTHER dialect) or
                 * "standard"/"std" -- see driver.h's own CodegenTarget
                 * doc comment and docs/VIRCON32_QUIRKS.md for what
                 * this actually changes. Case-sensitive, matching
                 * every other value this CLI takes (filenames,
                 * for instance) -- no reason to special-case this one
                 * flag's own matching to be more lenient than the rest
                 * of the tool already is. */
                g_target_given = 1;
                g_v32cc_ops = 0;
                if (strcmp(optarg, "vircon32") == 0 || strcmp(optarg, "v32") == 0) {
                    g_target = TARGET_VIRCON32;
                } else if (strcmp(optarg, "v32cc") == 0) {
                    /* the Vircon32 dialect, for v32cc: its `>>` and unsigned operations are C's */
                    g_target = TARGET_VIRCON32;
                    g_v32cc_ops = 1;
                } else if (strcmp(optarg, "standard") == 0 || strcmp(optarg, "std") == 0) {
                    g_target = TARGET_STANDARD;
                } else {
                    fprintf(stderr, "---- error: unrecognized --target value '%s' "
                                     "(expected vircon32, v32, v32cc, standard, or std) ----\n", optarg);
                    return 1;
                }
                break;
            case 0x10c:
                line_markers = 1;
                break;
            case 'B':
                /* --reject-bit-fields: a bit-field is a hard error
                 * instead of a warning plus a full-word member. */
                g_reject_bit_fields = 1;
                break;
            case 'S':
                /* --no-signed-shift: print `>>`/`>>=` as written. */
                g_signed_shift = 0;
                break;
            case 'A':
                g_silence_unused = 1;
                break;
            case 0x100:
                allow_undefined = 1;
                break;
            case 0x103:
                if (warn_error_enable(optarg) != 0) return 2;
                break;
            case 0x104:
                warn_list_kinds();
                return 0;
            case 0x105:
                g_unsigned_ops = 0;
                break;
            case 0x106:
                g_yield_quantum = optarg != NULL ? atoi(optarg) : 100000;
                if (g_yield_quantum <= 0) { fprintf(stderr, "error: --yield-points needs a positive count\n"); return 2; }
                break;
            case 0x109: {
                char *eq = strchr(optarg, '=');
                if (eq == NULL || eq == optarg || eq[1] == '\0' || g_rename_count >= 32) {
                    fprintf(stderr, "error: --rename needs old=new (at most 32)\n");
                    return 2;
                }
                g_rename_from[g_rename_count] = compat_strndup(optarg, (size_t)(eq - optarg));
                g_rename_to[g_rename_count++] = strdup(eq + 1);
                break;
            }
            case 0x10d:
                g_compiler = optarg;
                break;
            case 0x10e:
                if (strcmp(optarg, "stock") != 0 && strcmp(optarg, "v32cc") != 0) {
                    fprintf(stderr, "error: --compiler-style is stock or v32cc\n");
                    return 2;
                }
                g_compiler_style = optarg;
                break;
            case 0x112:
            case 0x113:
                if (add_tool_opt(opt == 0x112, optarg) != 0) {
                    fprintf(stderr, "error: at most 32 --%s options\n", opt == 0x112 ? "compiler-opt" : "assembler-opt");
                    return 2;
                }
                break;
            case 0x10a:
                g_assembler = optarg;
                break;
            case 0x10b:
                if (strcmp(optarg, "stock") != 0 && strcmp(optarg, "v32as") != 0) {
                    fprintf(stderr, "error: --assembler-style is stock or v32as\n");
                    return 2;
                }
                g_assembler_style = optarg;
                break;
            case 0x107:
                g_yield_func = optarg;
                break;
            case 0x108:
                g_yield_counter = optarg;
                break;
            case 0x10f:
                g_alloc_arena = 0;
                g_alloc_gc = 0;
                if (strcmp(optarg, "arena") == 0) g_alloc_arena = 1;
                else if (strcmp(optarg, "gc") == 0) g_alloc_gc = 1;
                else if (strcmp(optarg, "malloc") != 0) { fprintf(stderr, "error: --alloc is malloc, arena or gc\n"); return 2; }
                break;
            case 0x116:
                g_new_check = 0;
                break;
            case 0x111:
                g_gc_threshold = atoi(optarg);
                if (g_gc_threshold <= 0) { fprintf(stderr, "error: --gc-threshold needs a positive number of words\n"); return 2; }
                break;
            case 0x110:
                g_heap_words = atoi(optarg);
                if (g_heap_words <= 0) { fprintf(stderr, "error: --heap-words needs a positive number of words\n"); return 2; }
                break;
            case 0x101:
                list_symbols = 1;       /* internal: what archive.c asks of a child run */
                break;
            case 0x102:
                mklib_path = optarg;
                break;
            case 'L':
                if (lib_dir_count < MAX_INCLUDE_DIRS) lib_dirs[lib_dir_count++] = optarg;
                break;
            case 'l':
                if (lib_name_count < MAX_INCLUDE_DIRS) lib_names[lib_name_count++] = optarg;
                break;
            case 'N':
                /* --no-inline-containers: std::array/std::vector accessors
                 * (v[i], v.size(), ...) stay real function calls instead
                 * of being written in place -- for reading the generated
                 * C next to the class it came from, or for comparing. */
                g_no_inline_containers = 1;
                break;
            case 'V':
                print_version(argv[0]);
                return 0;
            case 0x1f0:
                print_usage(argv[0]);
                return 0;
            default:
                print_usage(argv[0]);
                return 1;
        }
    }

    /* A v32cc compiler (--compiler=v32cc..., --compiler-style=v32cc or $V32CXX_COMPILER) reads C's `>>` and
     * unsigned operations as C does, not as the stock compiler does: write the C for it, unless a --target
     * said otherwise. */
    if (!g_target_given && compiler_is_v32cc()) g_v32cc_ops = 1;
    g_separate_unit = !require_main && !list_symbols && (g_v32cc_ops || g_target == TARGET_STANDARD);

    if (g_target == TARGET_STANDARD) {
        /* Cart-packing XML and the debug map are both Vircon32-
         * PLATFORM concerns (cart metadata, a mapping meant for
         * Vircon32's own debugger) with no meaning outside it at all
         * -- forced off here, a single point of truth, rather than
         * threading a second "and g_target == TARGET_VIRCON32" check
         * into each of the two call sites below and risking one of
         * them drifting out of sync with the other later. Neither
         * -x/--no-xml nor -g needs to be passed for this: asking for
         * standard-C output already implies neither Vircon32-specific
         * output exists to opt into, the same way asking for a BIOS
         * cartridge (-b) implies constraints of its own without
         * needing a person to separately configure each one by hand. */
        emit_xml = 0;
        emit_debug = 0;
    }

    if (optind >= argc) {
        print_usage(argv[0]);
        return 1;
    }

    /* the sources, and the libraries (*.v32a, -lname) among them */
    const char **inputs = calloc((size_t)(argc - optind) + 1, sizeof *inputs);
    const char **libs = calloc((size_t)(argc - optind) + (size_t)lib_name_count + 1, sizeof *libs);
    int nfiles = 0, nlibs = 0;
    for (int i = optind; i < argc; i++) {
        if (mklib_path == NULL && path_is_archive(argv[i])) libs[nlibs++] = argv[i];
        else inputs[nfiles++] = argv[i];
    }
    for (int i = 0; i < lib_name_count; i++) {
        char path[1024];
        const char *found = NULL;
        for (int d = 0; d <= lib_dir_count && found == NULL; d++) {
            snprintf(path, sizeof path, "%s%slib%s.v32a", d < lib_dir_count ? lib_dirs[d] : "",
                     d < lib_dir_count ? "/" : "", lib_names[i]);
            FILE *t = fopen(path, "r");
            if (t != NULL) { fclose(t); found = strdup(path); }
        }
        if (found == NULL) {
            fprintf(stderr, "---- error: library 'lib%s.v32a' not found (see -L) ----\n", lib_names[i]);
            return 1;
        }
        libs[nlibs++] = found;
    }
    if (nfiles == 0) {
        print_usage(argv[0]);
        return 1;
    }
    /* the options a child run needs to read the same source the same way */
    const char **fwd = calloc((size_t)argc * 2 + 2, sizeof *fwd);
    int nfwd = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = orig_argv[i];
        if (strcmp(a, "-I") == 0 || strcmp(a, "-D") == 0 || strcmp(a, "-U") == 0 ||
            strcmp(a, "--include") == 0 || strcmp(a, "--target") == 0) {
            if (i + 1 < argc) { fwd[nfwd++] = a; fwd[nfwd++] = orig_argv[++i]; }
        } else if (((a[0] == '-' && (a[1] == 'I' || a[1] == 'D' || a[1] == 'U') && a[2] != '\0')) ||
                   strncmp(a, "--include=", 10) == 0 || strncmp(a, "--target=", 9) == 0) {
            fwd[nfwd++] = a;
        }
    }
    if (mklib_path != NULL) {
        for (int i = 0; i < nfiles; i++) {
            if (path_is_archive(inputs[i])) {
                fprintf(stderr, "---- error: a library cannot be a member of a library ('%s') ----\n", inputs[i]);
                return 1;
            }
        }
        return archive_make(mklib_path, orig_argv[0], fwd, nfwd, inputs, nfiles);
    }
    int nexplicit = nfiles;
    if (nlibs > 0 && !list_symbols) {
        if (archive_select(orig_argv[0], fwd, nfwd, libs, nlibs, &inputs, &nfiles) != 0) return 1;
    }
    if (list_symbols) require_main = 0;
    const char *input_filename = inputs[0];
    /* A .c file is C, not C++: see driver.h's g_c_mode. */
    g_c_mode = prescan_is_c_source(input_filename);
    if (nfiles > 1 || list_symbols) {
        /* several files: one program, linked (link.c) */
        for (int i = 1; i < nfiles; i++) {
            if (prescan_is_c_source(inputs[i]) != g_c_mode) {
                fprintf(stderr, "---- error: cannot link C and C++ sources together (%s and %s) ----\n",
                        input_filename, inputs[i]);
                return 1;
            }
        }
        g_link_mode = 1;
    }
    /* Include pre-scan FIRST: .hpp/.cpp #includes are expanded into a
     * monolithic temp stream here (with line markers to keep the
     * lexer's file/line tracking honest), and .h/system includes are
     * left in place for lexer.l's existing verbatim pass-through.
     * tmpfile() unlinks on fclose, so `yyin`'s cleanup is just the
     * fclose(yyin) this CLI already does at exit-equivalent points.
     * See prescan.h for the full reasoning. */
    char *system_dirs[MAX_INCLUDE_DIRS];
    int system_dir_count = build_system_include_dirs(system_dirs, MAX_INCLUDE_DIRS - include_dir_count);
    if (system_dir_count < 0) {
        fprintf(stderr, "---- error: too many include directories (-I plus $%s, max %d) ----\n",
                V32CXX_INCLUDE_ENV_VAR, MAX_INCLUDE_DIRS);
        return 1;
    }
    char *sdk_dirs[MAX_INCLUDE_DIRS];
    int sdk_dir_count = build_sdk_include_dirs(sdk_dirs, MAX_INCLUDE_DIRS);
    if (sdk_dir_count < 0) {
        fprintf(stderr, "---- error: too many SDK include directories ($%s, max %d) ----\n",
                V32CXX_SDK_INCLUDE_ENV_VAR, MAX_INCLUDE_DIRS);
        return 1;
    }
    if (verbosity >= 1)
        for (int i = 0; i < sdk_dir_count; i++)
            printf("SDK header search: %s\n", sdk_dirs[i]);
    prescan_set_sdk_dirs(sdk_dirs, sdk_dir_count);
    FILE *f = prescan_expand_many(inputs, nfiles, include_dirs, include_dir_count,
                                  system_dirs, system_dir_count);
    if (f == NULL) {
        return 1; /* message already printed, with file/line context */
    }
    yyin = f;
    g_current_filename = input_filename;

    if (verbosity >= 3) {
        /* Dump the post-prescan stream EXACTLY as the lexer will see it.
         * Rewind afterwards -- yyparse() must read from the start. */
        printf("---- post-prescan expanded source (as fed to the lexer) ----\n");
        int c, dump_lineno = 1, bol = 1;
        while ((c = fgetc(yyin)) != EOF) {
            if (bol) { printf("%5d: ", dump_lineno); bol = 0; }
            putchar(c);
            if (c == '\n') { dump_lineno++; bol = 1; }
        }
        rewind(yyin);
        printf("---- end expanded source ----\n");
    }

    char *derived_output = NULL;
    if (list_symbols) output_filename = "list-symbols.out";     /* nothing is written */
    if (output_filename == NULL) {
        /* Same default the real Vircon32 C compiler and v32lua both
         * use: the input's own extension, replaced with ".c". */
        derived_output = replace_extension(input_filename, ".c");
        if (same_file(derived_output, input_filename)) {
            /* A C source (file.c) would be overwritten by its own
             * output: write file-transpiled.c instead. */
            free(derived_output);
            char *stem = replace_extension(input_filename, "");
            size_t cap = strlen(stem) + sizeof "-transpiled.c";
            derived_output = malloc(cap);
            snprintf(derived_output, cap, "%s-transpiled.c", stem);
            free(stem);
            fprintf(stderr, "note: %s would overwrite its own input; writing %s instead "
                            "(use -o to choose another name)\n",
                    input_filename, derived_output);
        }
        output_filename = derived_output;
    } else {
        for (int i = 0; i < nfiles; i++) {
            if (same_file(output_filename, inputs[i])) {
                fprintf(stderr, "---- error: the output file %s is the input file; "
                                "choose another name with -o ----\n", output_filename);
                return 1;
            }
        }
    }

    g_symtab = symtab_create();

    if (verbosity >= 1) printf("stage 1: running lexer/parser\n");
    int rc = yyparse();
    if (rc == 0 && g_parse_errors > 0) rc = 1; /* messages already printed */
    /* line markers moved it to the last file parsed; the cart XML, the
     * build scripts and the debug map are named after the first */
    if (nfiles > 1) g_current_filename = input_filename;

    /* several files: link them (rename clashing statics, report multiple
     * and undefined definitions) before anything else sees the tree */
    if (list_symbols) {
        if (rc != 0 || g_program == NULL) return 1;
        link_list_symbols(&g_program->list, nfiles, stdout);
        return 0;
    }
    if (rc == 0 && g_program != NULL && nfiles > 1 &&
        link_merge(&g_program->list, inputs, nfiles, allow_undefined) != 0)
        rc = 1;

    /* std::array<T, N> classes the program named: generated, parsed and
     * spliced in before anything else looks at the AST (generic.h). */
    if (rc == 0 && g_program != NULL && generic_instantiate_pending() != 0) rc = 1;

    /* `Enemy(1, 2, 3)` as an expression: each becomes a named local
     * before anything else looks at the AST (ast.c). */
    if (rc == 0 && g_program != NULL && desugar_unnamed_objects(&g_program->list) != 0) rc = 1;

    if (rc == 0 && g_program != NULL) qualify_namespace_definitions(&g_program->list);

    if (rc == 0 && g_program != NULL) {
        /* C storage classes, resolved before anything else looks at the
         * tree: static locals become file-scope variables, and repeated
         * file-scope declarations of one variable (extern + definition)
         * become one. */
        if (g_c_mode) {
            /* C input: where C says something C++ does not (cmode.c) */
            cmode_separate_tags(&g_program->list);
            cmode_unify_prototypes(&g_program->list);
            cmode_drop_unused_args(&g_program->list);
            cmode_lower_main_params(&g_program->list);
        }
        hoist_static_locals(&g_program->list);
        mark_extern_decls(&g_program->list);
        merge_tentative_globals(&g_program->list);
        merge_extern_names(&g_program->list);
        /* implicit default constructors / destructors, written into the
         * classes that need one -- see ast.c */
        apply_default_member_initializers(&g_program->list);
        synthesize_implicit_members(&g_program->list);

        if (verbosity >= 3) {
            printf("---- parse OK: AST for %s ----\n", g_current_filename);
            ast_dump(g_program, 0);
        }

        if (verbosity >= 1) printf("stage 2: running semantic analyzer\n");
        v32_explicit_renames(g_program);
        int sema_errors = sema_run(g_program);
        if (verbosity >= 3) sema_dump(g_program);
        int sema_warnings = sema_get_warning_count();
        if (sema_warnings > 0) {
            /* Printed unconditionally whenever nonzero -- independent of
             * the error/success branching just below, since a warning
             * (currently: a user-written `dynamic_cast`, see
             * sema_get_warning_count's own doc comment in sema.h) never
             * itself causes this transpile to fail, so it still deserves
             * visibility even on an otherwise-clean, successful run. */
            fprintf(stderr, "---- %d warning(s) in %s ----\n", sema_warnings, g_current_filename);
        }
        /* -c on the file that has main is that program's own file, not one of
         * its separately transpiled others (g_separate_unit, driver.h). */
        if (g_separate_unit && sema_program_has_main(g_program)) g_separate_unit = 0;
        if (sema_errors > 0) {
            fprintf(stderr, "---- %d semantic error(s) in %s ----\n", sema_errors, g_current_filename);
            rc = 1;
        } else if (require_main && !sema_program_has_main(g_program)) {
            /* main.c's own CLI-level default, entirely separate from
             * anything sema_run() itself checks -- this project's
             * compiler has never required a `main` to exist to
             * transpile something correctly, and still doesn't; `-c`
             * (like a real compiler's "compile only" flag) opts out of
             * this default for a library/module fragment rather than a
             * complete, standalone-compilable program. See
             * sema_program_has_main's own doc comment in sema.h. */
            fprintf(stderr, "---- error: no 'main' function found in %s ----\n", g_current_filename);
            fprintf(stderr, "  (pass -c to transpile without requiring one)\n");
            rc = 1;
        } else if (is_bios && !validate_bios_constraints(g_program, g_current_filename)) {
            rc = 1;
        } else {
            /* Lowering trusts sema's results (ClassLayout, vtables, ...)
             * to be complete and correct, so it only runs once sema has
             * come back clean -- see lower_run()'s precondition in
             * lower.h. */
            if (verbosity >= 1) printf("stage 3: running lowering\n");
            /* calls through `...`, now that sema has said which they are */
            int lower_errors = rewrite_variadic_calls(&g_program->list);
            if (lower_errors == 0) lower_errors = lower_run(g_program);
            if (lower_errors == 0) lower_errors = codegen_check_aggregates(g_program);
            if (lower_errors == 0) lower_errors = codegen_check_sdk_clash(g_program);
            if (verbosity >= 3) {
                lower_dump(g_program);
                lower_notes_print();
            }
            /* codegen_run() only ever reads PER-NODE annotations
             * (sema_info/lower_info) already attached directly to the
             * tree -- never the global class/typedef/free-function
             * registries sema_cleanup() frees below -- so its ordering
             * relative to that cleanup call doesn't actually matter. Runs
             * here anyway, before cleanup, to keep the "don't free
             * anything a later step might still need" discipline this
             * project settled on after the vtable-dispatch registry-
             * lifetime bug, rather than re-litigating it per call site. */
            if (verbosity >= 1) printf("stage 4: running code generator\n");
            FILE *out = (lower_errors > 0) ? NULL : v32_fopen_out(output_filename, "w");
            if (lower_errors > 0) {
                fprintf(stderr, "---- %d lowering error(s) in %s ----\n", lower_errors, g_current_filename);
                rc = 1;
            } else if (out == NULL) {
                perror(output_filename);
                rc = 1;
            } else {
                /* -g with v32cc as the compiler: the C++ lines have to reach it, so the markers go in without --line-markers */
                g_build_debug = emit_debug;
                codegen_set_line_markers(line_markers || (emit_debug && compiler_is_v32cc()), input_filename);
                prescan_tilemap_refs(output_filename);
                codegen_run(g_program, out, verbosity >= 2);
                fclose(out);
                if (verbosity >= 1) printf("wrote generated Vircon32 C to %s\n", output_filename);
                /* Cart-packing XML: generated automatically whenever a
                 * .c file is actually written, matching v32lua's own
                 * behavior (which has no opt-out at all) -- `-x`/
                 * `--no-xml` is this project's own addition, since
                 * there was no reason not to offer one here. Runs AFTER
                 * the .c write succeeds, deliberately -- a failed XML
                 * write shouldn't undo an otherwise-successful
                 * transpile, and emit_cart_xml's own error handling
                 * already reflects that (reports to stderr, doesn't
                 * touch `rc`). */
                if (emit_xml) {
                    /* --title-opt= wins over a #titleopt hint (read by now). */
                    if (cli_title_opt != NULL) {
                        free(g_cart_title_opt);
                        g_cart_title_opt = strdup(cli_title_opt);
                    }
                    emit_cart_xml(output_filename, g_current_filename, is_bios, xml_preserve_paths);
                    if (verbosity >= 1) {
                        char *xml_filename = cart_xml_filename(output_filename, g_current_filename, xml_preserve_paths);
                        printf("wrote cart config to %s\n", xml_filename);
                        free(xml_filename);
                    }
                    /* Make.sh / Make.bat, from the same information. The
                     * options they repeat when they run v32c++ are the
                     * user's own, minus the input, -o, -x, -v and
                     * --no-build-scripts; an -I directory is flagged as a
                     * path so it can be made relative to the script. */
                    if (emit_scripts) {
                        const char **sargs = calloc((size_t)argc + 2, sizeof *sargs);
                        int *spath = calloc((size_t)argc + 2, sizeof *spath);
                        int n = 0;
                        for (int i = 1; i < argc; i++) {
                            const char *a = orig_argv[i];
                            if (a == input_filename) continue;
                            {   /* the other source files of a linked program: paths, repeated */
                                int is_input = 0;
                                for (int k = 1; k < nexplicit; k++) if (a == inputs[k]) is_input = 1;
                                if (is_input) { sargs[n] = a; spath[n++] = 1; continue; }
                            }
                            /* A bundle of short flags such as "-bgo" (or "-vvx"): drop
                             * the -o/-x/-v parts, keep the rest; "o" takes the next
                             * argument (or the rest of the bundle) with it. */
                            if (a[0] == '-' && a[1] != '\0' && a[1] != '-' && a[2] != '\0' &&
                                strspn(a + 1, "cbgxvo") == strlen(a + 1) && strpbrk(a + 1, "xvo") != NULL &&
                                !(a[1] == 'v' && strspn(a + 1, "v") == strlen(a + 1))) {
                                char *kept = malloc(strlen(a) + 1);
                                size_t k = 0;
                                kept[k++] = '-';
                                for (const char *c = a + 1; *c; c++) {
                                    if (*c == 'o') { if (c[1] == '\0') i++; break; }
                                    if (*c == 'x' || *c == 'v') continue;
                                    kept[k++] = *c;
                                }
                                kept[k] = '\0';
                                if (k > 1) { sargs[n] = kept; spath[n++] = 0; } else free(kept);
                                continue;
                            }
                            /* --compiler stays: the script's own v32c++ run needs it to know that -g means #line markers */
                            if (strcmp(a, "--assembler") == 0 || strcmp(a, "--assembler-style") == 0) { i++; continue; }
                            if (strncmp(a, "--assembler=", 12) == 0 || strncmp(a, "--assembler-style=", 18) == 0) continue;
                            /* the tool options live on the compile and assemble lines, not this one */
                            if (strcmp(a, "--compiler-opt") == 0 || strcmp(a, "--assembler-opt") == 0) { i++; continue; }
                            if (strncmp(a, "--compiler-opt=", 15) == 0 || strncmp(a, "--assembler-opt=", 16) == 0) continue;
                            /* how the scripts are written is not repeated: the script runs v32c++ without them */
                            if (strcmp(a, "--build-script-dir") == 0) { i++; continue; }
                            if (strncmp(a, "--build-script-dir=", 19) == 0 || strcmp(a, "--build-scripts") == 0 ||
                                strncmp(a, "--build-scripts=", 16) == 0) continue;
                            if (strcmp(a, "-o") == 0) { i++; continue; }
                            if (strncmp(a, "-o", 2) == 0) continue;
                            if (strcmp(a, "-x") == 0 || strcmp(a, "--no-xml") == 0 ||
                                strcmp(a, "--no-build-scripts") == 0) continue;
                            if (a[0] == '-' && a[1] == 'v' && strspn(a + 1, "v") == strlen(a + 1)) continue;
                            if (strcmp(a, "-I") == 0 || strcmp(a, "--include") == 0) {
                                if (i + 1 < argc) { sargs[n] = "-I"; spath[n++] = 0;
                                                    sargs[n] = orig_argv[++i]; spath[n++] = 1; }
                                continue;
                            }
                            if (strncmp(a, "-I", 2) == 0 && a[2] != '\0') {
                                sargs[n] = "-I"; spath[n++] = 0;
                                sargs[n] = a + 2; spath[n++] = 1;
                                continue;
                            }
                            if (strncmp(a, "--include=", 10) == 0) {
                                sargs[n] = "-I"; spath[n++] = 0;
                                sargs[n] = a + 10; spath[n++] = 1;
                                continue;
                            }
                            if (path_is_archive(a)) { sargs[n] = a; spath[n++] = 1; continue; }
                            if (strcmp(a, "-L") == 0) {
                                if (i + 1 < argc) { sargs[n] = "-L"; spath[n++] = 0;
                                                    sargs[n] = orig_argv[++i]; spath[n++] = 1; }
                                continue;
                            }
                            if (strncmp(a, "-L", 2) == 0 && a[2] != '\0') {
                                sargs[n] = "-L"; spath[n++] = 0;
                                sargs[n] = a + 2; spath[n++] = 1;
                                continue;
                            }
                            sargs[n] = a; spath[n++] = 0;
                        }
                        char *prog = invoked_name(orig_argv[0]);
                        const char **sinputs = calloc((size_t)(nfiles + nlibs) + 1, sizeof *sinputs);
                        for (int i = 0; i < nfiles; i++) sinputs[i] = inputs[i];
                        for (int i = 0; i < nlibs; i++) sinputs[nfiles + i] = libs[i];
                        emit_build_scripts(prog, output_filename, g_current_filename, is_bios,
                                           xml_preserve_paths, sargs, spath, n, sinputs, nfiles + nlibs,
                                           script_dir_option, script_formats);
                        free(sinputs);
                        free(prog);
                        free(sargs);
                        free(spath);
                        if (verbosity >= 1) {
                            char *dir = script_dir_option != NULL ? strdup(script_dir_option)
                                      : build_script_dir(output_filename, g_current_filename);
                            printf("wrote build scripts (%s%s%s) to %s\n",
                                   (script_formats & V32_SCRIPT_SH) ? "Make.sh" : "",
                                   (script_formats & V32_SCRIPT_BAT) ? ((script_formats & V32_SCRIPT_SH) ? ", Make.bat" : "Make.bat") : "",
                                   (script_formats & V32_SCRIPT_MAKE) ? ((script_formats & 3) ? ", Makefile" : "Makefile") : "", dir);
                            free(dir);
                        }
                    }
                }
                /* -MD / -MF: every file this run read, for make */
                if (want_deps) {
                    char *def = dep_filename == NULL ? replace_extension(output_filename, ".d") : NULL;
                    if (prescan_write_deps(def != NULL ? def : dep_filename, output_filename,
                                           inputs, nfiles, libs, nlibs) != 0) {
                        perror(def != NULL ? def : dep_filename);
                        rc = 1;
                    }
                    free(def);
                }
                /* -g: <output>.c.debug (APPENDED, not extension-swapped
                 * -- Matthew's own spec names "filename.c.debug"
                 * specifically, not "filename.debug") alongside the
                 * generated C, mapping each C line back to the C++
                 * source line that produced it. cpp_path is always
                 * input_filename (the ORIGINAL .cpp, never anything
                 * post-processed) -- deliberately, per Matthew's own
                 * note about a possible future, separate preprocessor
                 * tool: that tool would be what hands v32c++ an
                 * already-#include-resolved .cpp to transpile, and
                 * THAT filename is what belongs here once/if that
                 * exists -- not a distinction this round needs to
                 * anticipate further than recording the plain fact
                 * that this is a decision worth revisiting then. */
                if (emit_debug) {
                    size_t debug_len = strlen(output_filename) + strlen(".debug") + 1;
                    char *debug_filename = malloc(debug_len);
                    snprintf(debug_filename, debug_len, "%s.debug", output_filename);
                    if (debug_map_write(debug_filename, output_filename, input_filename)
                        && verbosity >= 1) {
                        printf("wrote debug map to %s\n", debug_filename);
                    }
                    free(debug_filename);
                }
            }
        }
        /* sema_cleanup() frees the class/typedef/free-function registries
         * sema_run() built -- deliberately called HERE, after lowering
         * has had its turn, not right after sema_run() returns above.
         * lower_run()'s vtable-dispatch phase depends on those same
         * registries (via resolve_expr_class); freeing them any earlier
         * silently breaks it -- see sema_cleanup()'s doc comment in
         * sema.h for the bug that shipped once already because of this. */
        sema_cleanup();
    } else {
        fprintf(stderr, "---- parse failed for %s ----\n", g_current_filename);
    }
    if (rc == 0 && warn_error_count() > 0) {
        /* --warn-error: the output is not left behind to be built */
        fprintf(stderr, "---- %d warning(s) treated as errors (--warn-error) ----\n", warn_error_count());
        if (!list_symbols && output_filename != NULL) remove(output_filename);
        rc = 1;
    }

    debug_map_free();
    free(derived_output);
    symtab_destroy(g_symtab);
    return rc;
}


