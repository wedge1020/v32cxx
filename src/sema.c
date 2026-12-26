#include "warn.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "sema.h"
#include "cmode.h"
#include "driver.h"
#include "prescan.h" /* prescan_is_header_struct */

static int g_error_count = 0;

/* The file of the node check_node is visiting, so an error in a multi-file
 * project says WHICH file its line number is in. NULL (line only) for
 * errors raised outside that walk. */
static const char *g_sema_file = NULL;

static void sema_error(int line, const char *fmt, ...) {
    if (g_sema_file != NULL) fprintf(stderr, "semantic error at %s:%d: ", g_sema_file, line);
    else fprintf(stderr, "semantic error at line %d: ", line);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    g_error_count++;
}

/* A "note:" line that follows a semantic error and points at a second
 * place in the source (e.g. where a name was first defined). Not counted
 * as an error. FILE may be NULL (line only). */
static void sema_note(const char *file, int line, const char *fmt, ...) {
    if (file != NULL) fprintf(stderr, "  note: at %s:%d: ", file, line);
    else fprintf(stderr, "  note: at line %d: ", line);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
}

/* Native types have no known layout (defined in a C header this
 * transpiler does not parse). By-value use would silently produce
 * wrong-size stack slots/fields, so reject it loudly; pointer/reference
 * use is always one word and always safe. Deliberately stricter than C.
 *
 * `const` is peeled first -- `const date_info d;` is every bit as much a
 * by-value use as `date_info d;` -- but pointer/reference wrappers stop
 * the check immediately (that's the allowed shape). The typedef registry
 * lookup lives further down this file (typedef_registry_is_native,
 * declared in sema.h). */

static void check_native_pointer_only(const AstNode *type, int line)
{
    while (type != NULL && type->kind == AST_CONST_TYPE) type = type->a;
    if (type == NULL || type->kind != AST_IDENT || type->str1 == NULL) return;
    if (!typedef_registry_is_native(type->str1)) return;
    sema_error(line,
        "native type '%s' may only be used by pointer or reference "
        "(its layout is defined in a C header this transpiler does not parse)",
        type->str1);
}

/* `T * b;` with an unknown T is read as the multiplication of two
 * variables, not as a declaration, and prints as a harmless-looking
 * expression statement; the Vircon32 compiler then fails somewhere
 * else. Whenever a statement is a plain arithmetic or comparison of two
 * names (no overloaded operator, no call, no side effect), say so, and
 * for `A * B;` name the likely cause. */
static void warn_no_effect(const AstNode *stmt, const AstNode *current_class, LocalVarType *locals);

/* Return type + every parameter of one function/method, prototype or
 * definition alike. Called exactly once per function (see
 * access_check_methods / access_check_free_functions), so a by-value
 * native in a signature is reported once, at the declaration that
 * spelled it -- never re-reported by the body walk or by lower.c. */
static void check_native_signature(const AstNode *func)
{
    check_native_pointer_only(func->type, func->line);        /* return */
    for (int i = 0; i < func->list.count; i++) {
        const AstNode *param = func->list.items[i];
        if (param != NULL && param->kind == AST_PARAM)
            check_native_pointer_only(param->type, param->line);
    }
}

/* Same shape as sema_error above, deliberately -- same line-number-
 * prefixed stderr message, same varargs signature -- but for something
 * that should NOT stop the transpile: g_warning_count is tracked
 * entirely separately from g_error_count, and nothing in this project
 * ever checks it to decide pass/fail (main.c surfaces it purely for the
 * user's own visibility, via sema_get_warning_count() below, the same
 * "print a one-line summary if the count is nonzero" treatment
 * sema_error's own count already gets, just never treated as a reason
 * to report failure). First use: a user-written `dynamic_cast` (see
 * the AST_CAST case below) -- accepted and transpiled (as a bare
 * syntactic alias for a plain cast, per AST_CAST's own doc comment in
 * ast.h), but without the runtime type check real dynamic_cast's own
 * contract promises, since that requires RTTI, which this project has
 * never supported, by design. Silently accepting that gap would risk
 * someone relying on a safety guarantee that was never actually
 * implemented; a hard error would refuse to transpile code real C++
 * accepts, for a construct this project CAN still do something
 * reasonable with. A warning is the honest middle ground. */
static int g_warning_count = 0;
/* Non-fatal: reports something worth flagging without refusing to
 * transpile code real C++ (or, per the Vircon32 word-size check in
 * lower.c, real Vircon32 C) accepts. Exposed (not static) so lower.c
 * can reuse the same counting/formatting machinery for its own
 * warnings rather than duplicating it -- sema.c's own pass and
 * lower.c's own passes are both "diagnostics about accepted code",
 * conceptually the same kind of finding, just surfaced at different
 * points in the pipeline (sema.c before lowering runs at all; the
 * word-size check only after compute_struct_layouts has computed the
 * field counts it needs). */
void sema_warning(const char *kind, int line, const char *fmt, ...) {
    char msg[3000];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    v32_warnf(kind, "warning at line %d: %s\n", line, msg);
    g_warning_count++;
}

/* Read-only accessor for main.c -- same "call only after sema_run()"
 * convention as sema_program_has_main/sema_program_has_function, and
 * the same reason: this doesn't recompute or validate anything, it
 * just reports what sema_run()'s own walk already found. */
int sema_get_warning_count(void) {
    return g_warning_count;
}

/* ---- flat class registry, keyed by bare (unqualified) name -----------
 *
 * SIMPLIFICATION: keyed by bare name only, ignoring namespace nesting.
 * Fine for this skeleton's test programs (class names don't collide
 * across namespaces yet), but means a namespaced class's out-of-line
 * definitions resolve against *any* same-named class anywhere, not
 * specifically the one in the right namespace. Flagged again at the
 * out_of_line_def grammar rules in parser.y and in attach_out_of_line()
 * below, at the point it actually matters.
 */

typedef struct ClassRegEntry {
    const char *name;
    AstNode *decl;
    struct ClassRegEntry *next;
} ClassRegEntry;

static ClassRegEntry *g_class_registry = NULL;

static void register_class(AstNode *class_decl) {
    ClassRegEntry *e = malloc(sizeof(ClassRegEntry));
    e->name = class_decl->str1;
    e->decl = class_decl;
    e->next = g_class_registry;
    g_class_registry = e;
}

static AstNode *find_class(const char *name) {
    for (ClassRegEntry *e = g_class_registry; e != NULL; e = e->next) {
        if (strcmp(e->name, name) == 0) return e->decl;
    }
    return NULL;
}

static void free_registry(void) {
    ClassRegEntry *e = g_class_registry;
    while (e != NULL) {
        ClassRegEntry *next = e->next;
        free(e);
        e = next;
    }
    g_class_registry = NULL;
}

/* ---- flat typedef registry, keyed by bare (unqualified) name ----------
 *
 * NOTE: this is a SEPARATE mechanism from symtab.c's SYM_TYPEDEF entries,
 * not a duplicate of it. symtab's registry exists so the LEXER can decide
 * TYPE_NAME vs IDENTIFIER while parsing is still in progress; it doesn't
 * record what a typedef's underlying type actually IS, just that the name
 * is one. This registry exists later, after parsing, specifically to
 * answer "what does this typedef resolve to" for type comparison -- a
 * different question, needed by a different pass, which is why it's a
 * different, sema-owned structure rather than an extension of symtab's.
 *
 * Same flat/bare-name simplification as the class registry above, and for
 * the same reason: no attempt to scope typedefs by namespace. Only
 * top-level and namespace-nested typedefs are collected (see
 * collect_declarations below) -- typedefs local to a function body are
 * intentionally NOT registered here, since they're correctly invisible
 * outside that function in real C++ anyway (nothing outside it could
 * reference them in a parameter type), so there's nothing useful to
 * resolve them against for the purposes this registry exists for
 * (comparing PARAMETER types across declarations).
 */

typedef struct TypedefRegEntry {
    const char *name;
    AstNode *underlying_type;   /* the AST_TYPEDEF_DECL's own `type` field */
    int is_native;              /* registered by `native X;` (AST_NATIVE_DECL):
                                 * an opaque, layout-unknown C type -- see
                                 * docs/NATIVE_PASSTHROUGH.md */
    struct TypedefRegEntry *next;
} TypedefRegEntry;

static TypedefRegEntry *g_typedef_registry = NULL;

static void register_typedef(AstNode *typedef_decl) {
    TypedefRegEntry *e = malloc(sizeof(TypedefRegEntry));
    e->name = typedef_decl->str1;
    e->underlying_type = typedef_decl->type;
    e->is_native = (typedef_decl->kind == AST_NATIVE_DECL);
    e->next = g_typedef_registry;
    g_typedef_registry = e;
}

/* A native entry deliberately reports NO target: its synthetic
 * self-named underlying type (see collect_declarations) exists only so
 * code reading the AST_NATIVE_DECL node's own `type` never sees NULL.
 * Returning it here would make resolve_typedef_chain spin X -> X -> X
 * until its 64-step guard tripped; returning NULL instead stops the
 * chain at the native name itself on the first step -- exactly the
 * "non-typedef AST_IDENT" terminal that function is documented to stop
 * at, which is what a native name semantically is. */
static AstNode *find_typedef_target(const char *name) {
    for (TypedefRegEntry *e = g_typedef_registry; e != NULL; e = e->next) {
        if (strcmp(e->name, name) == 0) return e->is_native ? NULL : e->underlying_type;
    }
    return NULL;
}

/* True iff `name` was registered by a `native name;` declaration. Exposed
 * (sema.h) so lower.c/codegen.c can ask the same question; valid from
 * collect_declarations (early in sema_run) until sema_cleanup(). Same
 * flat, bare-name keying as the rest of this registry. */
int typedef_registry_is_native(const char *name) {
    if (name == NULL) return 0;
    for (TypedefRegEntry *e = g_typedef_registry; e != NULL; e = e->next) {
        if (strcmp(e->name, name) == 0) return e->is_native;
    }
    return 0;
}

static void free_typedef_registry(void) {
    TypedefRegEntry *e = g_typedef_registry;
    while (e != NULL) {
        TypedefRegEntry *next = e->next;
        free(e);
        e = next;
    }
    g_typedef_registry = NULL;
}

/* Flat enum registry -- enum NAME -> EnumDecl node, and enum CONSTANT name
 * -> owning EnumDecl node. Namespace-blind on purpose, like the typedef
 * and class registries: they key off the bare final name, and no v32::
 * header re-uses an enum name in two namespaces. (The free-function
 * registry USED to be namespace-blind too; it no longer is -- see
 * "namespace-aware free-function lookup". Enum constants are emitted
 * as bare C enumerators either way, so namespacing them here would not
 * prevent a C-level clash.) Nested/class-member enums don't parse at all, so
 * top-level + namespace-level is the complete universe. */
//static AstNode **g_enum_decls  = NULL;  /* by enum name, e.g. "Button" */
//static char    **g_enum_names  = NULL;
//static AstNode **g_enum_const_owner = NULL;  /* by constant name, e.g. "ButtonY" */
//static char    **g_enum_const_names = NULL;
//static int g_enum_count = 0, g_enum_cap = 0;
//static int g_enum_const_count = 0, g_enum_const_cap = 0;

/* ---- flat free-function registry, grouping ALL top-level (and
 * namespace-nested) functions -- entries share a name whenever two
 * functions are genuinely overloaded (different signatures), but
 * register_free_function (below) does dedupe an EXACT name+signature
 * match against an existing entry -- see that function's own doc
 * comment for why (an ordinary prototype-then-definition free function
 * would otherwise register as two candidates and misreport as an
 * ambiguous call). Used by call-site overload resolution (resolve_call,
 * further down) to collect every genuine candidate a free-function call
 * could mean. */

static int param_lists_match(const AstList *a, const AstList *b);

typedef struct FreeFuncRegEntry {
    AstNode *func;
    char *ns;       /* enclosing namespace path, "" at file scope,
                     * "v32" or "outer::inner" otherwise -- see
                     * "namespace-aware free-function lookup" below */
    struct FreeFuncRegEntry *next;
} FreeFuncRegEntry;

static FreeFuncRegEntry *g_free_func_registry = NULL;

/* ---- namespace-aware free-function lookup ------------------------------
 *
 * The registry above used to be completely namespace-blind: a function
 * was keyed by its bare name, and mangling dropped the namespace too. So
 * `namespace v32 { void draw(int,int,int); }` and a user's own file-scope
 * `void draw(int,int,int)` were registered as ONE function (the
 * prototype/definition dedupe below matched them), both mangled to
 * `draw__int_int_int`, and the generated C defined that symbol twice --
 * with every call, qualified or not, bound to whichever body was seen
 * first. Exactly the v32-veneer hazard the header plan called out.
 *
 * Now every entry records its namespace path, namespaced free functions
 * mangle with it (`v32__draw__int_int_int`, see mangle_free_functions),
 * and lookup follows C++'s own scoping:
 *
 *   - QUALIFIED (`v32::draw`): only functions whose namespace is the
 *     qualifier, tried relative to the calling namespace first
 *     (`inner::f` from inside `outer` means `outer::inner::f`), then as
 *     written. No bare-name fallback -- a qualifier that names the wrong
 *     namespace is a real "no matching overload", not a silent match.
 *   - UNQUALIFIED (`draw`): the calling code's own namespace, then each
 *     enclosing one out to file scope; the first scope that declares the
 *     name at all wins (C++ name hiding). If NO scope on that chain has
 *     it, fall back to every same-named function anywhere -- the old
 *     namespace-blind behavior, kept so an unqualified call to a v32::
 *     function from outside the namespace (not valid C++, but accepted
 *     until now, and roughly what argument-dependent lookup would find
 *     for a free operator) keeps working.
 *
 * "The calling code's own namespace" is g_lookup_ns: set by every walker
 * that descends into a namespace body before it resolves anything inside
 * (sema's check walkers here, lower.c's call-finalization walkers via
 * sema_set_lookup_namespace), restored on the way back out. */

static const char *g_lookup_ns = "";
static char *ns_mangle_prefix(const char *ns);   /* defined with mangling */

const char *sema_get_lookup_namespace(void) {
    return g_lookup_ns;
}

void sema_set_lookup_namespace(const char *ns) {
    g_lookup_ns = (ns != NULL) ? ns : "";
}

/* "outer" + "inner" -> "outer::inner"; "" + "v32" -> "v32". malloc'd. */
char *sema_ns_join(const char *outer, const char *name) {
    if (outer == NULL || outer[0] == '\0') return strdup(name);
    size_t len = strlen(outer) + 2 + strlen(name) + 1;
    char *out = malloc(len);
    snprintf(out, len, "%s::%s", outer, name);
    return out;
}

/* If an existing registered entry has the SAME name AND the SAME
 * parameter signature, this is the "other half" of an entirely ordinary
 * C++ pattern -- a free function's prototype, declared separately from
 * its own later definition -- not a genuine second candidate. Without
 * this check, resolve_call would see two identically-shaped candidates
 * for every call to that function and report it as ambiguous, which is
 * exactly the bug a near-miss while fixing tests/sample14.cpp surfaced
 * (see docs/DESIGN_NOTES.md) -- caught before it shipped as a workaround
 * in that one test file rather than fixed here, until now.
 *
 * Prefers keeping whichever entry HAS a body (AST_FUNC_DEF) if the two
 * disagree on that -- a prototype's own registration gets replaced by
 * its later definition, since the definition is what every later pass
 * (mangling already ran by the time this matters, but lowering and
 * codegen both need an actual body) needs to see. If the SAME kind
 * shows up twice (two prototypes, or -- a genuine redefinition error
 * this project doesn't otherwise diagnose -- two definitions), the
 * first one registered wins; not this pass's job to flag a duplicate
 * body as an error, only to avoid the ambiguous-overload
 * misdiagnosis. */
/* `int a::f(float) {...}` defines a function the namespace has to declare (C++ [namespace.memdef]): no
 * declaration of that name AND signature in `a` (an earlier one: prototype or definition) is an error, also
 * when `a` has `f` with other parameters. The definition was wrapped in `namespace a` by ast.c, so it
 * would otherwise register as a new function. */
static void check_qualified_definition(const AstNode *func, const char *ns) {
    if (g_c_mode || !(func->attr_flags & ATTR_QUALIFIED_DEF) || func->str1 == NULL) return;
    for (FreeFuncRegEntry *e = g_free_func_registry; e != NULL; e = e->next)
        if (strcmp(e->ns, ns) == 0 && strcmp(e->func->str1, func->str1) == 0 &&
            param_lists_match(&e->func->list, &func->list)) return;
    const char *saved_file = g_sema_file;
    if (func->file != NULL) g_sema_file = func->file;
    sema_error(func->line, "no declaration of '%s' in namespace '%s' matches this definition", func->str1, ns);
    g_sema_file = saved_file;
}

static void register_free_function(AstNode *func, const char *ns) {
    for (FreeFuncRegEntry *e = g_free_func_registry; e != NULL; e = e->next) {
        if (strcmp(e->ns, ns) == 0 &&   /* same name+signature in a DIFFERENT
                                           namespace is a different function */
            strcmp(e->func->str1, func->str1) == 0 &&
            (g_c_mode ||    /* C: one name, one function */
             param_lists_match(&e->func->list, &func->list))) {
            /* default arguments are written once, on the declaration (`int f(int a, int b = 7);`
             * then `int f(int a, int b) {...}`): whichever of the pair lacks one gets a copy */
            for (int k = 0; k < e->func->list.count && k < func->list.count; k++) {
                AstNode *p1 = e->func->list.items[k], *p2 = func->list.items[k];
                if (p1->kind != AST_PARAM || p2->kind != AST_PARAM) continue;
                if (p1->a != NULL && p2->a == NULL) p2->a = ast_clone_expr(p1->a);
                else if (p2->a != NULL && p1->a == NULL) p1->a = ast_clone_expr(p2->a);
            }
            if (func->kind == AST_FUNC_DEF && e->func->kind != AST_FUNC_DEF) {
                e->func = func;
            }
            return;
        }
    }
    FreeFuncRegEntry *e = malloc(sizeof(FreeFuncRegEntry));
    e->func = func;
    e->ns = strdup(ns);
    e->next = g_free_func_registry;
    g_free_func_registry = e;
}

static void free_free_func_registry(void) {
    FreeFuncRegEntry *e = g_free_func_registry;
    while (e != NULL) {
        FreeFuncRegEntry *next = e->next;
        free(e->ns);
        free(e);
        e = next;
    }
    g_free_func_registry = NULL;
}

/* ---- flat global-variable registry: name -> declared type -------------
 *
 * A REAL, previously-undiscovered gap, found by actually running a real-
 * world program (a global `Random g_rng;`, called as `g_rng.next(300)`
 * from inside several methods) through this compiler and reading the
 * generated C rather than just the AST dump: `infer_expr_type`'s own
 * AST_IDENT case (further down this file) only ever consulted `locals`
 * (the current function's own local variables) and `current_class`'s own
 * members -- a global (file-scope or namespace-scope) variable was never
 * tracked ANYWHERE, so `infer_expr_type("g_rng")` always returned NULL,
 * "unknown type." For a plain field read that's genuinely harmless (see
 * check_globals's own doc comment on this file, which documents exactly
 * that, correctly, for the case it was written about) -- codegen prints a
 * bare identifier regardless of whether sema ever resolved its type. But
 * a METHOD CALL on that identifier (`g_rng.next(300)`) needs its
 * receiver's class known to do anything at all: resolve_call's own
 * AST_MEMBER handling silently fails to find a candidate method to
 * resolve against, attaches no CallResolution, and lower.c's
 * finalize_call then sees `cr == NULL` and leaves the call completely
 * unlowered (by its own documented, deliberate "best-effort" design) --
 * producing exactly the broken output this bug produced: `g_rng.next(300)`
 * printed verbatim in the generated C, which real Vircon32 C (having no
 * member-call syntax at all) then rejects as a `.`-qualified STRUCT FIELD
 * access to a field literally named "next" that doesn't exist.
 *
 * Mirrors g_free_func_registry's own flat-list shape (deliberately not a
 * hash table -- this project's own global count is always small) --
 * populated in collect_declarations (same pass, same namespace-recursion,
 * as the free-function and class registries), consulted from
 * infer_expr_type's AST_IDENT case as a fallback AFTER locals and
 * current_class members (a global can be shadowed by either, matching
 * real C++'s own name-lookup order), and freed on the same lifecycle as
 * every other registry this file builds (see sema_cleanup's own doc
 * comment on why that's deliberately NOT torn down at the end of
 * sema_run() itself). */
typedef struct GlobalVarRegEntry {
    const char *name;   /* not owned -- points into the AST_VAR_DECL's own str1 */
    AstNode *type;       /* not owned either -- the AST_VAR_DECL's own type node */
    char *ns;            /* the namespace it was declared in ("" = file scope, "a::b") */
    char *cname;         /* the name it has in the generated C: `a__x` for a
                          * namespace-scope variable, `x` at file scope or for an
                          * `extern` declaration (a name defined elsewhere) */
    AstNode *decl;       /* the AST_VAR_DECL */
    AstNode *enum_decl;  /* an enumerator's AST_ENUM_DECL (else NULL) */
    struct GlobalVarRegEntry *next;
} GlobalVarRegEntry;

static GlobalVarRegEntry *g_global_var_registry = NULL;

static void register_global_var(AstNode *var_decl, const char *ns) {
    GlobalVarRegEntry *e = calloc(1, sizeof(GlobalVarRegEntry));
    e->name = var_decl->str1;
    e->type = var_decl->type;
    e->ns = strdup(ns);
    e->decl = var_decl;
    /* A namespace-scope variable gets its namespace in its C name, the way a
     * namespace function does (`a::x` -> `a__x`); an `extern` declaration
     * names something defined elsewhere (the SDK, another file) and keeps
     * its own name. */
    if (ns[0] != '\0' && !var_decl->is_extern && !var_decl->extern_decl) {
        char *prefix = ns_mangle_prefix(ns);
        size_t len = strlen(prefix) + 2 + strlen(var_decl->str1) + 1;
        e->cname = malloc(len);
        snprintf(e->cname, len, "%s__%s", prefix, var_decl->str1);
        free(prefix);
    } else {
        e->cname = strdup(var_decl->str1);
    }
    e->next = g_global_var_registry;
    g_global_var_registry = e;
}

/* The enumerators of a namespace's enum are variables as far as naming goes:
 * `namespace a { enum E { RED }; } namespace b { enum F { RED }; }` must not
 * be two `RED`s in the C output, so each is registered with its namespace
 * and gets the C name `a__RED` like a namespace variable (lower.c phase 0c
 * renames the declaration and every reference, the way it does for those).
 * The registry entry's declaration is the AST_ENUM_VALUE and its type the
 * enum's name. File-scope enumerators are not registered: they keep their
 * names. */
static void register_enumerators(AstNode *enum_decl, const char *ns_in) {
    /* `enum class Color`: its enumerators live in a scope named Color, C name `Color__Red` / `a__Color__Red` */
    char *scoped_ns = enum_decl->ival == 1
        ? sema_ns_join(ns_in, enum_decl->str2 != NULL ? enum_decl->str2 : enum_decl->str1) : NULL;
    const char *ns = scoped_ns != NULL ? scoped_ns : ns_in;
    if (ns[0] == '\0') return;
    char *prefix = ns_mangle_prefix(ns);
    for (int i = 0; i < enum_decl->list.count; i++) {
        AstNode *ev = enum_decl->list.items[i];
        if (ev->kind != AST_ENUM_VALUE || ev->str1 == NULL) continue;
        GlobalVarRegEntry *e = calloc(1, sizeof(GlobalVarRegEntry));
        e->name = ev->str1;
        e->type = ast_ident(enum_decl->str1, ev->line);
        e->ns = strdup(ns);
        size_t len = strlen(prefix) + 2 + strlen(ev->str1) + 1;
        e->cname = malloc(len);
        snprintf(e->cname, len, "%s__%s", prefix, ev->str1);
        e->decl = ev;
        e->enum_decl = enum_decl;
        e->next = g_global_var_registry;
        g_global_var_registry = e;
    }
    free(prefix);
    free(scoped_ns);
}

/* The legacy, namespace-blind lookup (the last declaration of a bare name
 * wins), plus the generated C name, so a variable renamed by
 * sema_rename_namespace_vars is still found under its new name. The
 * scoped resolve_global_var below is tried first by the callers that know
 * the lookup scope. */
static AstNode *find_global_var_type(const char *name) {
    for (GlobalVarRegEntry *e = g_global_var_registry; e != NULL; e = e->next) {
        if (strcmp(e->name, name) == 0 || strcmp(e->cname, name) == 0) return e->type;
    }
    return NULL;
}

static void free_global_var_registry(void) {
    GlobalVarRegEntry *e = g_global_var_registry;
    while (e != NULL) {
        GlobalVarRegEntry *next = e->next;
        free(e->ns);
        free(e->cname);
        free(e);
        e = next;
    }
    g_global_var_registry = NULL;
}

/* ---- flat enum registries ------------------------------------------------
 * Enum NAME -> its AST_ENUM_DECL, and enum CONSTANT name -> the owning
 * AST_ENUM_DECL. Namespace-blind on purpose, exactly like the free-function,
 * global-var, and typedef registries: this project's registries all key off
 * the bare final name, and nested/class-member enums don't parse at all, so
 * top-level + namespace-level is the complete universe. Populated in
 * collect_declarations, consulted from infer_expr_type's AST_IDENT and
 * AST_QUALIFIED_ID cases (see those cases for why the constant's type is
 * its owning enum's name). Freed in sema_cleanup alongside every other
 * registry this file builds. */
typedef struct EnumRegEntry {
    const char *name;   /* not owned -- points into the ENUM_DECL's str1 */
    AstNode *decl;       /* not owned -- the AST_ENUM_DECL itself */
    char *ns;            /* the namespace it was declared in ("" = file scope); enums only */
    struct EnumRegEntry *next;
} EnumRegEntry;

typedef struct EnumConstRegEntry {
    const char *name;   /* not owned -- the ENUM_VALUE's own str1 */
    AstNode *owner;      /* not owned -- the owning AST_ENUM_DECL */
    struct EnumConstRegEntry *next;
} EnumConstRegEntry;

static EnumRegEntry *g_enum_registry = NULL;
/* Unions, by name: what `u.member` has for a type (infer_expr_type). */
static EnumRegEntry *g_union_registry = NULL;
static EnumConstRegEntry *g_enum_const_registry = NULL;

static void enum_registry_add(const char *name, AstNode *decl) {
    EnumRegEntry *e = calloc(1, sizeof(EnumRegEntry));
    e->name = name;
    e->decl = decl;
    e->next = g_enum_registry;
    g_enum_registry = e;
}

static void enum_const_registry_add(const char *name, AstNode *owner) {
    EnumConstRegEntry *e = malloc(sizeof(EnumConstRegEntry));
    e->name = name;
    e->owner = owner;
    e->next = g_enum_const_registry;
    g_enum_const_registry = e;
}

/* The one lookup that matters semantically: an enum constant's TYPE is
 * its owning enum. Returns the owning AST_ENUM_DECL, or NULL if `name`
 * is not a registered enum constant. */
static AstNode *enum_const_owner_lookup(const char *name) {
    for (EnumConstRegEntry *e = g_enum_const_registry; e != NULL; e = e->next) {
        if (strcmp(e->name, name) == 0) return e->owner;
    }
    return NULL;
}

/* Enum TYPE name -> its AST_ENUM_DECL, or NULL. The first consumer of
 * g_enum_registry: unary-minus type inference, which promotes an enum
 * operand to int. */
static AstNode *find_enum_decl_by_name(const char *name) {
    for (EnumRegEntry *e = g_enum_registry; e != NULL; e = e->next) {
        if (e->name != NULL && strcmp(e->name, name) == 0) return e->decl;
        /* an enum of a namespace is `a__E` in C; `E::RED` names it as written */
        if (e->decl != NULL && e->decl->str2 != NULL && strcmp(e->decl->str2, name) == 0) return e->decl;
    }
    return NULL;
}

int sema_is_enum_type(const AstNode *type) {
    if (type == NULL) return 0;
    const char *name = NULL;
    if (type->kind == AST_IDENT) name = type->str1;
    else if (type->kind == AST_QUALIFIED_ID && type->list.count > 0)
        name = type->list.items[type->list.count - 1]->str1;
    return name != NULL && find_enum_decl_by_name(name) != NULL;
}

static void free_enum_registries(void) {
    EnumRegEntry *e = g_enum_registry;
    while (e != NULL) { EnumRegEntry *next = e->next; free(e->ns); free(e); e = next; }
    g_enum_registry = NULL;
    e = g_union_registry;
    while (e != NULL) { EnumRegEntry *next = e->next; free(e); e = next; }
    g_union_registry = NULL;
    EnumConstRegEntry *c = g_enum_const_registry;
    while (c != NULL) { EnumConstRegEntry *next = c->next; free(c); c = next; }
    g_enum_const_registry = NULL;
}

/* ---- pass 1: collect every class, typedef, AND free function, recursing
 * into namespace bodies (was collect_classes; renamed since it now does
 * all three) ------------------------------------------------------------ */

static void collect_declarations_in(AstList *decls, const char *ns) {
    for (int i = 0; i < decls->count; i++) {
        AstNode *n = decls->items[i];
        if (n->kind == AST_CLASS_DECL) {
            register_class(n);
        } else if (n->kind == AST_TYPEDEF_DECL) {
            register_typedef(n);
        } else if ((n->kind == AST_FUNC_DECL || n->kind == AST_FUNC_DEF) && n->b == NULL) {
            /* n->b == NULL excludes an out-of-line method definition's
             * own top-level duplicate (see attach_out_of_line) -- that's
             * not a free function, it's a parse-time artifact of a
             * class's method being defined outside the class body, and
             * its real, callable identity lives on the class's member
             * list, found via the class registry instead. */
            if (n->kind == AST_FUNC_DEF) check_qualified_definition(n, ns);
            register_free_function(n, ns);
        } else if (n->kind == AST_VAR_DECL) {
            /* A file-scope or namespace-scope global -- see
             * find_global_var_type's own doc comment for exactly why this
             * needs tracking at all (a method call on one, not a plain
             * field read, is what actually breaks without it). */
            register_global_var(n, ns);
        } else if (n->kind == AST_NAMESPACE_DECL) {
            char *inner = sema_ns_join(ns, n->str1);
            collect_declarations_in(&n->list, inner);
            free(inner);
        }
        else if (n->kind == AST_UNION_DECL) {
            /* shares the enum registry's list type: name -> declaration */
            EnumRegEntry *e = calloc(1, sizeof(EnumRegEntry));
            e->name = n->str1;
            e->decl = n;
            e->next = g_union_registry;
            g_union_registry = e;
        }
        else if (n->kind == AST_ENUM_DECL) {
            /* enum TYPE names are not qualified by namespace in the C output
             * (a type is written `E` there, as a class is), so two enums of
             * one name in different scopes would be one C type, redefined */
            for (EnumRegEntry *o = g_enum_registry; o != NULL; o = o->next)
                if (o->name != NULL && strcmp(o->name, n->str1) == 0 && o->decl != n && o->ns != NULL &&
                    strcmp(o->ns, ns) != 0) {
                    sema_error(n->line, "enum '%s' is also declared in %s%s%s (line %d): the names of enum "
                               "types are not qualified by their namespace in the generated C, so two enums "
                               "of one name in different namespaces clash; rename one",
                               n->str1, o->ns[0] ? "namespace '" : "file scope", o->ns,
                               o->ns[0] ? "'" : "", o->decl->line);
                    break;
                }
            enum_registry_add(n->str1, n);                 /* the type name */
            g_enum_registry->ns = strdup(ns);
            for (int i = 0; i < n->list.count; i++)        /* every constant (not a scoped enum's: Color::Red only) */
                if (n->list.items[i]->kind == AST_ENUM_VALUE && n->ival != 1)
                    enum_const_registry_add(n->list.items[i]->str1, n);
            register_enumerators(n, ns);                   /* a namespace's: `a__RED` */
            /* do NOT fall through to other handling -- nothing else should
             * touch enum decls here; continue the walk as before */
        }
        else if (n->kind == AST_NATIVE_DECL) {
            /* register_typedef reads n->type, but a native has no underlying
             * type -- the layout lives in a C header this transpiler never
             * parses. A synthetic self-named underlying keeps anything that
             * reads n->type (the dump, register_typedef itself) off NULL;
             * find_typedef_target deliberately never returns it, so typedef
             * chasing (resolve_typedef_chain, type_to_class) stops at the
             * native name itself rather than looping X -> X. */
            if (n->type == NULL) n->type = ast_ident(n->str1, n->line);
            if (typedef_registry_is_native(n->str1)) {
                /* Repeat `native X;` (the same name declared by two
                 * v32/ headers, say) -- idempotent, nothing to add. */
            } else if (find_class(n->str1) != NULL && prescan_is_header_struct(n->str1)) {
                /* The struct was harvested from a pass-through SDK header
                 * (prescan.c): when the real headers are found, `native X;`
                 * names a type v32c++ already knows. Redundant, not a
                 * conflict: keep the known layout, add nothing. */
            } else if (find_class(n->str1) != NULL ||
                       find_typedef_target(n->str1) != NULL) {
                /* Only reachable via parser.y's `NATIVE TYPE_NAME`
                 * alternative: the name was ALREADY a class/struct or an
                 * ordinary typedef in this translation unit. Marking it
                 * native now would silently retroactively forbid every
                 * by-value use of a type whose layout v32c++ actually
                 * does know. */
                sema_error(n->line,
                    "'native %s;' conflicts with an earlier declaration of "
                    "'%s' as a class, struct, or typedef in this program",
                    n->str1, n->str1);
            } else {
                register_typedef(n);
            }
        }
    }
}

static void collect_declarations(AstList *decls) {
    collect_declarations_in(decls, "");
}

/* ---- type-signature comparison and mangling ---------------------------
 *
 * Typedef-transparent as of this pass (previously purely syntactic -- see
 * resolve_typedef_chain below for the fix and its own remaining limits).
 */

/* Follows an AST_IDENT that names a registered typedef through to its
 * underlying type, repeatedly (a typedef may alias another typedef),
 * stopping at whichever comes first: a non-typedef AST_IDENT (a built-in
 * keyword type or an actual class name), or any non-AST_IDENT node
 * (pointer/reference/qualified-id) -- resolution doesn't need to chase
 * further at THIS level in that case, because types_equal's and
 * type_signature_str's own recursion into pointer/reference contents
 * (via ->a) re-invokes this same resolution one level down, so e.g.
 * `typedef int *IntPtr;` used against a literal `int *` still compares
 * correctly: resolving "IntPtr" yields the AST_POINTER_TYPE node itself,
 * whose ->a ("int") gets re-resolved (a no-op here, but would chase
 * further if int itself were, hypothetically, ALSO a typedef name) when
 * the pointee is compared.
 *
 * Defensively bounded against a typedef chain that resolves back to
 * itself, though that shouldn't be constructible in the first place given
 * this project's single-pass parsing model: a typedef can only name a
 * type that's already been declared, so `typedef A B; typedef B A;` can't
 * happen -- A would have to already exist, as something other than B,
 * before the second line could even parse.
 */
const AstNode *resolve_typedef_chain(const AstNode *type) {
    int guard = 0;
    while (type != NULL && type->kind == AST_IDENT && guard < 64) {
        AstNode *target = find_typedef_target(type->str1);
        if (target == NULL) break;
        type = target;
        guard++;
    }
    return type;
}

/* The one spelling of a type that signatures are compared and mangled by: typedefs looked through, and a
 * namespace-qualified name (`a::D`, `::a::D`, `a::in::D`, `a::DT` a typedef there) reduced to its last
 * component. Classes, unions and typedefs keep their bare names in the C output and every registry here is
 * flat, so that component IS the type; an enum of a namespace is already the one mangled identifier
 * (parser.y). Without this `void f(D d)` declared in `a` and `void a::f(a::D d)` defined outside it were one
 * function to the registry but `f__D` and `f__a_D` to the C output. */
static const AstNode *canonical_type(const AstNode *type) {
    for (int guard = 0; guard < 64; guard++) {
        type = resolve_typedef_chain(type);
        if (type != NULL && type->kind == AST_QUALIFIED_ID && type->list.count > 0)
            type = type->list.items[type->list.count - 1];
        else
            break;
    }
    return type;
}

static int types_equal(const AstNode *t1, const AstNode *t2) {
    if (t1 == NULL || t2 == NULL) {
        return t1 == t2;
    }
    /* const is stripped from both sides before anything else -- BEFORE
     * resolve_typedef_chain too, since that function only recognizes a
     * bare AST_IDENT as a possible typedef name, and "const
     * SomeTypedefName" wrapped in AST_CONST_TYPE would never reach that
     * check otherwise. Deliberately made transparent for type-equality
     * purposes across the board here, not modeling real C++'s own
     * genuinely nuanced rules for when a const mismatch does or doesn't
     * matter for overload purposes (significant on a reference/pointer
     * parameter, ignored on a by-value one) -- this project's own
     * overload resolution is already best-effort, and treating a
     * const/non-const mismatch as a hard "not equal" would be a worse,
     * more surprising failure to match an otherwise-obvious overload
     * than simply ignoring the distinction. */
    while (t1->kind == AST_CONST_TYPE) t1 = t1->a;
    while (t2->kind == AST_CONST_TYPE) t2 = t2->a;
    t1 = canonical_type(t1);
    t2 = canonical_type(t2);
    if (t1 == NULL || t2 == NULL) {
        return t1 == t2;
    }
    if (t1->kind != t2->kind) {
        return 0;
    }
    switch (t1->kind) {
        case AST_IDENT:
            return strcmp(t1->str1, t2->str1) == 0;
        case AST_QUALIFIED_ID: {
            if (t1->list.count != t2->list.count) return 0;
            for (int i = 0; i < t1->list.count; i++) {
                if (strcmp(t1->list.items[i]->str1, t2->list.items[i]->str1) != 0) {
                    return 0;
                }
            }
            return 1;
        }
        case AST_POINTER_TYPE:
        case AST_REFERENCE_TYPE:
            return types_equal(t1->a, t2->a);
        default:
            /* Not a type-position AST kind -- shouldn't happen given what
             * the parser puts in a `type` slot, but fail closed (treat as
             * "not equal") rather than crash or silently match. */
            return 0;
    }
}

static int param_lists_match(const AstList *a, const AstList *b) {
    if (a->count != b->count) {
        return 0;
    }
    for (int i = 0; i < a->count; i++) {
        if (!types_equal(a->items[i]->type, b->items[i]->type)) {
            return 0;
        }
    }
    return 1;
}

/* Renders a type as a short, C-identifier-safe fragment for use inside a
 * mangled name -- e.g. Timer -> "Timer", `Timer *` -> "Timer_ptr",
 * `v32::Timer &` -> "v32_Timer_ref". "::" and "*"/"&" aren't legal in a C
 * identifier, hence the "_"-joining and "_ptr"/"_ref" suffixes instead of
 * just splicing the written syntax in verbatim.
 *
 * Typedef-transparent, same as types_equal (and via the same
 * resolve_typedef_chain): `typedef int MyInt; void f(MyInt);` mangles
 * using "int", not "MyInt". That's deliberate, not a missed rename -- it
 * keeps this consistent with types_equal considering the two signatures
 * identical; mangling one of them by its typedef spelling and the other
 * by its underlying spelling would produce two DIFFERENT C names for
 * what's supposed to be recognized as the same signature. */
static char *type_signature_str(const AstNode *type) {
    type = canonical_type(type);
    if (type == NULL) {
        return strdup("void");
    }
    switch (type->kind) {
        case AST_IDENT:
            return strdup(type->str1);
        case AST_QUALIFIED_ID: {
            size_t len = 1;
            for (int i = 0; i < type->list.count; i++) {
                len += strlen(type->list.items[i]->str1) + 1;
            }
            char *out = malloc(len);
            out[0] = '\0';
            for (int i = 0; i < type->list.count; i++) {
                if (i > 0) strcat(out, "_");
                strcat(out, type->list.items[i]->str1);
            }
            return out;
        }
        case AST_POINTER_TYPE:
        case AST_REFERENCE_TYPE: {
            char *inner = type_signature_str(type->a);
            const char *suffix = (type->kind == AST_POINTER_TYPE) ? "ptr" : "ref";
            size_t len = strlen(inner) + strlen(suffix) + 2;
            char *out = malloc(len);
            snprintf(out, len, "%s_%s", inner, suffix);
            free(inner);
            return out;
        }
        case AST_CONST_TYPE:
            /* const is transparent for mangling purposes too, matching
             * types_equal's own identical decision just above in this
             * file -- "const int" and "int" mangle identically
             * (`_int`, not `_unknown` -- the default: case's own
             * fallback, which this would otherwise have fallen into,
             * silently and unhelpfully). Keeping this consistent with
             * types_equal matters: if overload resolution already
             * treats the two as the same parameter type, the mangled
             * name scheme should agree, not produce two different
             * answers to the same question. */
            return type_signature_str(type->a);
        default:
            return strdup("unknown");
    }
}

/* Joins every parameter's type_signature_str with "_", or "void" for an
 * empty parameter list -- matching the C convention of writing `f(void)`
 * for "takes nothing," which reads better in a mangled name than a bare
 * trailing "__". */
static char *param_signature_str(const AstList *params) {
    if (params->count == 0) {
        return strdup("void");
    }
    char *acc = strdup("");
    for (int i = 0; i < params->count; i++) {
        const AstNode *prm = params->items[i];
        char *part = (prm->str2 != NULL && strcmp(prm->str2, "...") == 0)
                         ? strdup("va") : type_signature_str(prm->type);
        size_t len = strlen(acc) + strlen(part) + 2;
        char *joined = malloc(len);
        if (i == 0) {
            snprintf(joined, len, "%s", part);
        } else {
            snprintf(joined, len, "%s_%s", acc, part);
        }
        free(acc);
        free(part);
        acc = joined;
    }
    return acc;
}

/*
 * "Class__method__paramSig" for a member, "method__paramSig" for a free
 * function. Destructors get special-cased: the AST stores a destructor's
 * name as e.g. "~Counter" (see func_header in parser.y), and '~' is not a
 * legal C identifier character -- splicing it in unmodified would have
 * produced a mangled name codegen could never actually emit. "dtor" is
 * used in its place; the class name already disambiguates which class's
 * destructor it is, so the (redundant) original class name isn't repeated
 * inside the dtor's own name component.
 */
/* Maps an "operator+"-shaped name (always exactly this spelling -- see
 * operator_symbol in parser.y, which is the only place these strings get
 * constructed) to a C-identifier-safe fragment. Exact-string match, so
 * declaration order doesn't matter (e.g. checking "<=" before "<" isn't
 * required the way a prefix-based scheme would need). Falls back to
 * "op_unknown" for anything unrecognized, which shouldn't be reachable
 * given the grammar only ever builds names from this fixed list -- fails
 * safe (a working but oddly-named mangled name) rather than crashing if
 * that assumption is ever wrong. */
static int g_mangling_free = 0; /* set while mangling a free function (a namespace prefix also arrives as class_name) */

static const char *mangle_operator_symbol(const char *name, const AstList *params) {
    const char *sym = name + 8; /* skip past the literal "operator" prefix */
    /* the unary forms of `*` and `+` (a member with no parameter, a free
     * function with one) get their own names; unary `-` keeps op_sub */
    if (params != NULL && params->count == (g_mangling_free ? 1 : 0)) {
        if (strcmp(sym, "*") == 0) return "op_deref";
        if (strcmp(sym, "+") == 0) return "op_pos";
    }
    if (strcmp(sym, "+") == 0) return "op_add";
    if (strcmp(sym, "-") == 0) return "op_sub";
    if (strcmp(sym, "*") == 0) return "op_mul";
    if (strcmp(sym, "/") == 0) return "op_div";
    if (strcmp(sym, "=") == 0) return "op_assign";
    if (strcmp(sym, "!") == 0) return "op_not";
    if (strcmp(sym, "==") == 0) return "op_eq";
    if (strcmp(sym, "!=") == 0) return "op_ne";
    if (strcmp(sym, "<") == 0) return "op_lt";
    if (strcmp(sym, ">") == 0) return "op_gt";
    if (strcmp(sym, "<=") == 0) return "op_le";
    if (strcmp(sym, ">=") == 0) return "op_ge";
    if (strcmp(sym, "+=") == 0) return "op_addeq";
    if (strcmp(sym, "-=") == 0) return "op_subeq";
    if (strcmp(sym, "*=") == 0) return "op_muleq";
    if (strcmp(sym, "/=") == 0) return "op_diveq";
    if (strcmp(sym, "[]") == 0) return "op_index";
    if (strcmp(sym, "()") == 0) return "op_call";
    if (strcmp(sym, "++") == 0) return "op_inc";
    if (strcmp(sym, "--") == 0) return "op_dec";
    if (strcmp(sym, "%") == 0) return "op_mod";
    if (strcmp(sym, "&") == 0) return "op_band";
    if (strcmp(sym, "|") == 0) return "op_bor";
    if (strcmp(sym, "^") == 0) return "op_bxor";
    if (strcmp(sym, "~") == 0) return "op_bnot";
    if (strcmp(sym, "<<") == 0) return "op_shl";
    if (strcmp(sym, ">>") == 0) return "op_shr";
    if (strcmp(sym, "%=") == 0) return "op_modeq";
    if (strcmp(sym, "&=") == 0) return "op_andeq";
    if (strcmp(sym, "|=") == 0) return "op_oreq";
    if (strcmp(sym, "^=") == 0) return "op_xoreq";
    if (strcmp(sym, "<<=") == 0) return "op_shleq";
    if (strcmp(sym, ">>=") == 0) return "op_shreq";
    if (strcmp(sym, "&&") == 0) return "op_land";
    if (strcmp(sym, "||") == 0) return "op_lor";
    if (strcmp(sym, "->") == 0) return "op_arrow";
    if (strcmp(sym, ",") == 0) return "op_comma";
    return "op_unknown";
}

char *sema_param_signature(const AstList *params) { return param_signature_str(params); }

static char *mangle(const char *class_name, const char *method_name, const AstList *params) {
    if (class_name == NULL && strcmp(method_name, "main") == 0) {
        /* Vircon32 requires an actual, unmangled `main` to exist (a
         * whole-cartridge entry point, not a library function -- there's
         * no OS to hand a mangled name to). Only ever special-cased for
         * a top-level free function (class_name == NULL); a METHOD
         * happening to be named "main" is an ordinary method, mangled
         * normally like anything else. See codegen.c's
         * emit_function_header/print_stmt for the matching special
         * cases this alone doesn't finish -- forcing `void` as the
         * printed return type, and stripping any `return expr;`'s value
         * (Vircon32 rejects returning a value from `void main()`, and
         * requiring the C++ source to already declare `void main()`
         * itself, rather than accepting `int main()` and quietly
         * changing its meaning, was ruled out precisely because it's
         * quietly changing behavior -- keeping the C++ source able to
         * read like ordinary C++ was judged more valuable here). */
        return strdup("main");
    }
    if (class_name == NULL && strcmp(method_name, "error_handler") == 0 &&
        (params == NULL || params->count == 0)) {
        /* A BIOS (`-b`) must define `void error_handler()`: the Vircon32
         * compiler looks the function up BY NAME ("function
         * \"error_handler\" is not declared" otherwise; it also emits
         * `call __function_error_handler` at the BIOS entry point). So,
         * like `main`, the parameterless free function keeps its bare
         * name instead of becoming `error_handler__void`. Overloads
         * taking parameters, and methods, are mangled as usual. */
        return strdup("error_handler");
    }
    if (class_name == NULL && g_c_mode) {
        /* C has no overloading: a function's name is its name. */
        return strdup(method_name);
    }
    const char *name_part = method_name;
    if (method_name[0] == '~') {
        name_part = "dtor";
    } else if (strncmp(method_name, "operator ", 9) == 0) {
        /* a conversion operator, "operator Vec2*": op_to_Vec2_ptr */
        static char conv[300];
        size_t k = 0;
        k += (size_t)snprintf(conv, sizeof conv, "op_to");
        for (const char *p = method_name + 8; *p && k + 5 < sizeof conv; p++) {
            if (*p == ' ' || *p == ':') { if (conv[k - 1] != '_') conv[k++] = '_'; }
            else if (*p == '*') { k += (size_t)snprintf(conv + k, sizeof conv - k, "%sptr", conv[k - 1] == '_' ? "" : "_"); }
            else if (*p == '&') { k += (size_t)snprintf(conv + k, sizeof conv - k, "%sref", conv[k - 1] == '_' ? "" : "_"); }
            else conv[k++] = *p;
        }
        conv[k] = '\0';
        name_part = conv;
    } else if (strncmp(method_name, "operator", 8) == 0) {
        name_part = mangle_operator_symbol(method_name, params);
    }

    char *param_sig = param_signature_str(params);
    char *out;
    if (class_name == NULL) {
        size_t len = strlen(name_part) + 2 + strlen(param_sig) + 1;
        out = malloc(len);
        snprintf(out, len, "%s__%s", name_part, param_sig);
    } else {
        size_t len = strlen(class_name) + 2 + strlen(name_part) + 2 + strlen(param_sig) + 1;
        out = malloc(len);
        snprintf(out, len, "%s__%s__%s", class_name, name_part, param_sig);
    }
    free(param_sig);
    return out;
}

/* Declarations of operators this project cannot overload. */
static void check_operator_decl(const AstNode *f, int is_free) {
    if (f == NULL || f->str1 == NULL || strncmp(f->str1, "operator", 8) != 0) return;
    const char *sym = f->str1 + 8;
    if (strcmp(sym, "&") == 0 && f->list.count == (is_free ? 1 : 0))
        sema_error(f->line, "overloading unary operator& is not supported "
                            "(`&x` always takes the address; the binary operator& is fine)");
    if (strcmp(sym, "->") == 0 && (is_free || f->list.count != 0))
        sema_error(f->line, "operator-> must be a member function taking no parameters");
}

static FuncSemaInfo *make_func_info(const char *class_name, const char *method_name,
                                     const AstList *params, int is_out_of_line) {
    FuncSemaInfo *info = calloc(1, sizeof(FuncSemaInfo));
    info->mangled_name = mangle(class_name, method_name, params);
    info->is_out_of_line = is_out_of_line;
    return info;
}

/* a free function (class_name is NULL or a namespace prefix) */
static FuncSemaInfo *make_free_func_info(const char *prefix, const char *name,
                                          const AstList *params, int is_out_of_line) {
    g_mangling_free = 1;
    FuncSemaInfo *info = make_func_info(prefix, name, params, is_out_of_line);
    g_mangling_free = 0;
    return info;
}

/* ---- pass 2: attach out-of-line definitions onto their prototype ------ */

static void attach_out_of_line(AstList *decls) {
    for (int i = 0; i < decls->count; i++) {
        AstNode *n = decls->items[i];

        if (n->kind == AST_NAMESPACE_DECL) {
            attach_out_of_line(&n->list);
            continue;
        }
        if (n->kind != AST_FUNC_DEF || n->b == NULL) {
            continue; /* an ordinary function/method def, not out-of-line */
        }

        /* n->b is an AST_QUALIFIED_ID: the qualifier chain the definition
         * was written against (e.g. [Player] for `Player::update`, or
         * [v32, Timer] for `v32::Timer::method`). We resolve using only
         * the LAST component's name -- see the registry's doc comment
         * above for why that's a real gap for namespaced classes. */
        AstList *qual_parts = &n->b->list;
        const char *class_name = qual_parts->items[qual_parts->count - 1]->str1;

        AstNode *class_decl = find_class(class_name);
        /* Report errors against the file the definition is in, not whichever
         * file the previous check_node left in g_sema_file: a definition in
         * src/game.cpp pulled in by main.cpp was being reported as
         * "line 3" with no file at all. */
        const char *saved_file = g_sema_file;
        if (n->file != NULL) g_sema_file = n->file;

        if (class_decl == NULL) {
            sema_error(n->line, "out-of-line definition of '%s' names unknown class '%s'",
                       n->str1, class_name);
            g_sema_file = saved_file;
            continue;
        }

        AstNode *target = NULL;
        for (int j = 0; j < class_decl->list.count; j++) {
            AstNode *member = class_decl->list.items[j];
            if (member->kind == AST_FUNC_DECL &&
                member->str1 != NULL && strcmp(member->str1, n->str1) == 0 &&
                param_lists_match(&member->list, &n->list)) {
                /* Full name-AND-signature match: this is what makes
                 * `Vector::Vector(int)` attach to the right constructor
                 * when Vector() and Vector(int) both exist, instead of
                 * both out-of-line ctor definitions colliding onto
                 * whichever same-named prototype happened to come first
                 * in the class body. */
                target = member;
                break;
            }
        }

        if (target == NULL) {
            /* No declaration is left to attach to. Before blaming the
             * signature, check whether a member with this exact name and
             * signature is ALREADY defined (inline in the class, or by an
             * earlier out-of-line definition that consumed the prototype):
             * that is a redefinition, and "no matching declaration" would
             * send the user hunting for a signature mismatch that is not
             * there. A typical cause is the same method body living in two
             * files that one translation unit pulls in (a .cpp pasted into
             * its own header, say). */
            AstNode *prev = NULL;
            for (int j = 0; j < class_decl->list.count; j++) {
                AstNode *member = class_decl->list.items[j];
                if (member->kind == AST_FUNC_DEF &&
                    member->str1 != NULL && strcmp(member->str1, n->str1) == 0 &&
                    param_lists_match(&member->list, &n->list)) {
                    prev = member;
                    break;
                }
            }
            if (prev != NULL) {
                sema_error(n->line, "redefinition of '%s::%s'", class_name, n->str1);
                if (prev->a != NULL) {
                    sema_note(prev->a->file, prev->a->line, "'%s::%s' was previously defined here",
                              class_name, n->str1);
                }
            } else {
                sema_error(n->line, "no matching declaration for out-of-line definition of '%s' in class '%s'",
                           n->str1, class_name);
            }
            g_sema_file = saved_file;
            continue;
        }
        g_sema_file = saved_file;

        target->kind = AST_FUNC_DEF;
        target->a = n->a;
        target->is_out_of_line = 1;
        /* The body names its parameters as the DEFINITION spells them, which
         * C++ lets differ from the in-class declaration's (`int f(int dir)`
         * declared, `int A::f(int direction)` defined). The emitted function
         * takes its parameter names from this node, so give it the
         * definition's -- otherwise the body refers to names that do not
         * exist. (Default values stay on the declaration's parameters.) */
        for (int k = 0; k < target->list.count && k < n->list.count; k++) {
            AstNode *tp = target->list.items[k];
            AstNode *dp = n->list.items[k];
            if (tp->kind == AST_PARAM && dp->kind == AST_PARAM && dp->str1 != NULL) {
                free(tp->str1);
                tp->str1 = strdup(dp->str1);
            }
        }
        target->c = n->c;    /* the member-initializer list, if any -- a real
            bug, found and fixed the same round this field was added: only
            ->a (the body) used to be copied here, since ->c didn't exist
            yet when this function was first written. Missing this meant
            resolve_member_init_list (and later, lower.c's own phase 8b)
            always saw c == NULL on the AUTHORITATIVE node this function
            produces (the one actually stored in ClassLayout.methods,
            per the comment below) for every out-of-line constructor
            definition -- exactly this project's own established
            constructor-definition style, so the bug wasn't a rare edge
            case, it silently broke the feature for its own primary,
            intended use. Caught by generating real output and reading
            it, not by inspection alone -- see docs/DESIGN_NOTES.md. */
        target->sema_info = make_func_info(class_name, n->str1, &target->list, 0);

        /* Leave the top-level duplicate in the AST (codegen needs
         * *something* stable to skip over rather than silently vanishing
         * nodes mid-pass) but flag it so codegen knows not to re-emit it
         * -- the authoritative copy is now reachable via the class's
         * member list / ClassLayout.methods. */
        n->sema_info = make_func_info(class_name, n->str1, &n->list, 1);
    }
}

/* ---- pass 3: per-class layout ----------------------------------------- */

/* ---- vtable slot assignment --------------------------------------------
 *
 * Single inheritance only (matches this project's whole scope), which is
 * what keeps this tractable: a derived class has exactly one base, so
 * "this class's vtable" is unambiguously "the base's vtable, with some
 * slots overridden and maybe some new ones appended" -- no diamond
 * inheritance, no virtual-base-class slot-sharing puzzles to solve.
 */

/* Two virtual methods occupy the SAME slot if they have the same name and
 * parameter signature -- EXCEPT destructors, which all share one
 * conceptual slot per class hierarchy regardless of their (necessarily
 * class-specific) literal spelling ("~Base" vs "~Derived" are different
 * strings but the same override relationship in real C++). */
static const char *vtable_slot_key(const AstNode *method) {
    return (method->str1[0] == '~') ? "~" : method->str1;
}

static int vtable_find_slot(const Vtable *vt, const AstNode *candidate) {
    const char *key = vtable_slot_key(candidate);
    for (int i = 0; i < vt->count; i++) {
        AstNode *existing = vt->entries[i].method;
        if (strcmp(vtable_slot_key(existing), key) == 0 &&
            param_lists_match(&existing->list, &candidate->list)) {
            return i;
        }
    }
    return -1;
}

static void vtable_append_slot(Vtable *vt, AstNode *method, AstNode *canonical_method) {
    if (vt->count == vt->capacity) {
        vt->capacity = vt->capacity ? vt->capacity * 2 : 4;
        vt->entries = realloc(vt->entries, sizeof(VtableEntry) * (size_t)vt->capacity);
    }
    vt->entries[vt->count].method = method;
    vt->entries[vt->count].canonical_method = canonical_method;
    vt->entries[vt->count].slot_index = vt->count;
    vt->count++;
}

/* Builds `layout->vtable` for the class `layout` belongs to. Must be
 * called only after layout->base_class_decl (if any) has ALREADY had its
 * own layout -- and therefore its own vtable -- computed; see the call
 * site in compute_layout() for how that's guaranteed regardless of
 * top-to-bottom visitation order. */
static void build_vtable(ClassLayout *layout) {
    Vtable *base_vtable = NULL;
    if (layout->base_class_decl != NULL) {
        ClassLayout *base_layout = (ClassLayout *)layout->base_class_decl->sema_info;
        base_vtable = (base_layout != NULL) ? base_layout->vtable : NULL;
    }

    Vtable *vt = calloc(1, sizeof(Vtable));

    /* Inherit every slot from the base's vtable first, pointing at
     * whichever AstNode currently implements it there -- overwritten
     * below wherever this class actually overrides it. canonical_method
     * is propagated unchanged, since it identifies WHICH slot this is
     * (fixed at whichever class first introduced it), not who currently
     * implements it. */
    if (base_vtable != NULL) {
        for (int i = 0; i < base_vtable->count; i++) {
            vtable_append_slot(vt, base_vtable->entries[i].method, base_vtable->entries[i].canonical_method);
        }
    }

    for (int i = 0; i < layout->methods.count; i++) {
        AstNode *m = layout->methods.items[i];
        int slot = vtable_find_slot(vt, m);
        if (slot >= 0 && (vt->entries[slot].method->virt_spec & VIRT_SPEC_FINAL) &&
            vt->entries[slot].method != m) {
            sema_error(m->line, "'%s' overrides a function declared 'final' in a base class",
                       m->str1);
        }
        if (slot < 0 && (m->virt_spec & VIRT_SPEC_OVERRIDE)) {
            sema_error(m->line, "'%s' is marked 'override', but does not override "
                       "any virtual function of a base class", m->str1);
        }
        if (slot < 0 && m->ival != 1 && (m->virt_spec & VIRT_SPEC_FINAL)) {
            sema_error(m->line, "'%s' is marked 'final', but is not virtual", m->str1);
        }
        if (slot >= 0) {
            /* Overriding an inherited slot. Real C++ treats this as
             * virtual even if 'virtual' isn't repeated on the override --
             * match that here rather than requiring the keyword again at
             * every level of the hierarchy. canonical_method is left
             * untouched here -- it stays pointing at whichever class
             * first introduced this slot, not this override. */
            vt->entries[slot].method = m;
            m->ival = 1;
        } else if (m->ival == 1) {
            /* A genuinely new virtual method (or a virtual destructor
             * introduced at this level, if the base had none) -- this
             * class IS the canonical declarer for this brand-new slot. */
            vtable_append_slot(vt, m, m);
        }
        /* else: an ordinary, non-virtual, non-overriding method -- not
         * part of any vtable at all. */
    }

    if (vt->count == 0) {
        free(vt);
        layout->vtable = NULL;
    } else {
        layout->vtable = vt;
    }
}

static void compute_layout(AstNode *class_decl) {
    if (class_decl->sema_info != NULL) {
        return; /* already computed -- this happens when a class is
                  * visited here as another class's base before
                  * compute_layouts()'s own top-level loop reaches it
                  * directly; see the recursive call below. */
    }

    ClassLayout *layout = calloc(1, sizeof(ClassLayout));
    layout->data_members = ast_list_new();
    layout->methods = ast_list_new();
    layout->friend_classes = ast_list_new();
    layout->friend_function_names = ast_list_new();

    /* C++'s default access before any explicit public:/private:/
     * protected: label: private for `class`, public for `struct` --
     * the ONLY real difference between the two keywords, read directly
     * from class_decl->ival (set by class_or_struct_kw in parser.y; see
     * AST_CLASS_DECL's own doc comment in ast.h for the full picture).
     * Every other piece of this project's own class machinery (vtables,
     * constructors, inheritance, access control) applies identically to
     * both -- this one line is the entire implementation of `struct`
     * support beyond parsing the keyword itself. */
    AccessSpec current_access = class_decl->ival ? ACC_PUBLIC : ACC_PRIVATE;

    for (int i = 0; i < class_decl->list.count; i++) {
        AstNode *member = class_decl->list.items[i];
        if (member->kind == AST_ACCESS_SPEC) {
            current_access = member->access;
            continue;
        }
        if (member->kind == AST_VAR_DECL) {
            member->access = current_access;
            check_native_pointer_only(member->type, member->line);
            ast_list_append(&layout->data_members, member);
        } else if (member->kind == AST_FUNC_DECL || member->kind == AST_FUNC_DEF) {
            member->access = current_access;
            ast_list_append(&layout->methods, member);
            check_operator_decl(member, 0);
            if (member->sema_info == NULL) {
                /* Wasn't touched by attach_out_of_line (either it's an
                 * in-class-only method, or it never got a body at all --
                 * still fine to mangle a bodyless prototype). */
                member->sema_info = make_func_info(class_decl->str1, member->str1, &member->list, 0);
            }
        } else if (member->kind == AST_FRIEND_CLASS) {
            /* `friend class X;` -- deliberately NOT gated on
             * current_access at all (unlike every other member kind
             * handled above): real C++ friendship doesn't have an
             * access level of its own, so this doesn't read OR update
             * current_access the way AST_ACCESS_SPEC does just above --
             * see AST_FRIEND_CLASS's own doc comment (ast.h). Resolved
             * by NAME, now, since the whole program's class registry
             * (collect_declarations, pass 1) is already complete by the
             * time compute_layouts (pass 2) runs -- this is exactly why
             * the grammar accepted a bare, unresolved IDENTIFIER rather
             * than requiring a TYPE_NAME (see that grammar rule's own
             * comment): a class can friend another class defined later
             * in the same file, and by THIS point "later in the file"
             * no longer matters. An unknown name is reported here, at
             * the friend declaration's own line, rather than silently
             * granting no one anything. */
            AstNode *friended = find_class(member->str1);
            if (friended == NULL) {
                sema_error(member->line, "friend declaration names unknown class '%s'", member->str1);
            } else {
                ast_list_append(&layout->friend_classes, friended);
            }
        } else if (member->kind == AST_FRIEND_FUNC_DECL) {
            /* `friend ReturnType f(params);` -- registered as an
             * ordinary global free-function candidate (exactly what
             * mangle_free_functions/register_free_function already do
             * for every OTHER free-function declaration in this
             * project, just reached here instead of there because this
             * one lives inside a class body's own member list, which
             * mangle_free_functions never walks into at all -- see
             * AST_FRIEND_FUNC_DECL's own doc comment for why it's kept
             * out of `layout->methods` entirely). Mangled with
             * class_name=NULL, same as every other free function
             * (mangle()'s own class_name==NULL convention) -- a friend
             * function is emphatically not this class's OWN function,
             * it's an ordinary free function that merely has extra
             * access. Also recorded by name in friend_function_names
             * for check_member_access's own lookup -- see that field's
             * doc comment (sema.h) for the name-only-matching scope
             * limit this implies. */
            /* A friend function belongs to the namespace ENCLOSING the
             * class (C++'s rule), so it registers and mangles there --
             * matching the namespace-scope definition it befriends.
             * compute_layouts keeps g_lookup_ns pointed at that
             * namespace while it walks. */
            check_operator_decl(member, 1);
            if (member->sema_info == NULL) {
                if (g_lookup_ns[0] == '\0') {
                    member->sema_info = make_free_func_info(NULL, member->str1, &member->list, 0);
                } else {
                    char *prefix = ns_mangle_prefix(g_lookup_ns);
                    member->sema_info = make_free_func_info(prefix, member->str1, &member->list, 0);
                    free(prefix);
                }
            }
            register_free_function(member, g_lookup_ns);
            ast_list_append(&layout->friend_function_names, ast_ident(member->str1, member->line));
        }
    }

    if (class_decl->str2 != NULL) {
        layout->base_class_decl = find_class(class_decl->str2);
        if (layout->base_class_decl == NULL) {
            sema_error(class_decl->line, "class '%s' inherits from unknown base '%s'",
                       class_decl->str1, class_decl->str2);
        } else {
            /* Ensure the base's layout (and vtable) exists BEFORE this
             * class's own vtable is built, regardless of which order
             * compute_layouts()'s top-level walk happens to visit
             * classes in. Can't cycle: the parser requires a base class
             * to already be a registered TYPE_NAME before it can be
             * named in `opt_base`, so a class can never (even
             * transitively) end up inheriting from itself. */
            compute_layout(layout->base_class_decl);
            if (layout->base_class_decl->virt_spec & VIRT_SPEC_FINAL)
                sema_error(class_decl->line, "class '%s' cannot derive from '%s', "
                           "which is declared 'final'", class_decl->str1, class_decl->str2);
        }
        /* Deliberately not merging the base's DATA members into
         * data_members/methods here -- see the ClassLayout doc comment
         * in sema.h. Virtual METHODS are handled differently, by
         * build_vtable() below, since a vtable specifically needs
         * inherited slots carried forward. */
    }

    build_vtable(layout);

    class_decl->sema_info = layout;
}

static void compute_layouts(AstList *decls) {
    for (int i = 0; i < decls->count; i++) {
        AstNode *n = decls->items[i];
        if (n->kind == AST_CLASS_DECL) {
            compute_layout(n);
        } else if (n->kind == AST_NAMESPACE_DECL) {
            const char *saved = g_lookup_ns;
            char *inner = sema_ns_join(saved, n->str1);
            g_lookup_ns = inner;
            compute_layouts(&n->list);
            g_lookup_ns = saved;
            free(inner);
        }
    }
}

/* ---- pass 4: mangle free functions (anything not already handled by a
 * class's layout pass above) --------------------------------------------- */

/* A namespaced free function mangles with its namespace path in the
 * class-name slot ("::" -> "__"): `v32::draw(int,int,int)` becomes
 * `v32__draw__int_int_int`, distinct from a file-scope
 * `draw__int_int_int`. Using the class slot also means a function named
 * `main` inside a namespace is mangled like anything else -- only the
 * file-scope `main` is the cartridge entry point. A class and a
 * namespace can't share a name in one scope, so `v32__draw__...` can
 * never collide with a method of some class `v32`. */
static char *ns_mangle_prefix(const char *ns) {
    size_t len = strlen(ns);
    char *out = malloc(len + 1);
    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        if (ns[i] == ':' && ns[i + 1] == ':') { out[j++] = '_'; out[j++] = '_'; i++; }
        else out[j++] = ns[i];
    }
    out[j] = '\0';
    return out;
}

static void mangle_free_functions_in(AstList *decls, const char *ns) {
    for (int i = 0; i < decls->count; i++) {
        AstNode *n = decls->items[i];
        if (n->kind == AST_NAMESPACE_DECL) {
            char *inner = sema_ns_join(ns, n->str1);
            mangle_free_functions_in(&n->list, inner);
            free(inner);
        } else if ((n->kind == AST_FUNC_DECL || n->kind == AST_FUNC_DEF) && n->sema_info == NULL) {
            check_operator_decl(n, 1);
            if (ns[0] == '\0') {
                n->sema_info = make_free_func_info(NULL, n->str1, &n->list, 0);
            } else {
                char *prefix = ns_mangle_prefix(ns);
                n->sema_info = make_free_func_info(prefix, n->str1, &n->list, 0);
                free(prefix);
            }
        }
    }
}

static void mangle_free_functions(AstList *decls) {
    mangle_free_functions_in(decls, "");
}

/* ---- pass 5: access-control enforcement --------------------------------
 *
 * Builds on the access TRACKING already stamped by compute_layout() above
 * (member->access) to actually check whether a given reference to a
 * member is legal from where it occurs -- the "calling context" this
 * project didn't have any notion of before this pass.
 *
 * SCOPE, deliberately bounded: this resolves the STATIC CLASS TYPE of a
 * limited set of expression shapes -- `this`, a function's own
 * parameters, local variables declared via `var_decl` (flat tracking,
 * not properly block-scoped -- see LocalVarType below), member-access
 * chains through any of those, and method-call return types. Anything
 * outside that (arithmetic results, free-function call results, anything
 * whose type this can't pin down) resolves to NULL and is silently
 * SKIPPED, never flagged as either legal or illegal. This is a best-
 * effort diagnostic, not a soundness guarantee: it catches real
 * violations it can definitely see, and says nothing about ones it
 * can't -- which is the honest, appropriately conservative choice here,
 * since a false "this access is fine" is worse than staying silent.
 *
 * Access legality, matching real C++'s common-case rules (a
 * simplification -- see the note on protected access below):
 *   - public:    always legal.
 *   - private:   legal only from the EXACT class that declared it (never
 *                a derived class, even though the member is inherited).
 *   - protected: legal from the declaring class OR any (transitive)
 *                derived class.
 *
 * NOT implemented: the C++ standard's more restrictive rule that a
 * derived class can only access an INHERITED protected member through an
 * object of ITS OWN (or further-derived) type, not through a
 * base-typed reference/pointer even from within a derived class's own
 * method. This project allows the simpler "derived class can touch any
 * protected member of any base" rule instead.
 */

LocalVarType *find_local(LocalVarType *locals, const char *name) {
    for (LocalVarType *lv = locals; lv != NULL; lv = lv->next) {
        if (strcmp(lv->name, name) == 0) return lv;
    }
    return NULL;
}

/* Resolves a type AST node (AST_IDENT/AST_QUALIFIED_ID, possibly wrapped
 * in AST_POINTER_TYPE/AST_REFERENCE_TYPE, possibly a typedef) down to the
 * AST_CLASS_DECL it names, or NULL if it doesn't name a registered class
 * at all (a builtin type, an unregistered/unknown name, ...). Pointers
 * and references are treated as resolving to the SAME class as their
 * pointee/referent -- accessing a member through `Foo*`/`Foo&` follows
 * the same rules as through a plain `Foo`, matching real C++. */
AstNode *type_to_class(const AstNode *type) {
    type = resolve_typedef_chain(type);
    if (type == NULL) return NULL;
    switch (type->kind) {
        case AST_POINTER_TYPE:
        case AST_REFERENCE_TYPE:
        case AST_CONST_TYPE:
            return type_to_class(type->a);
        case AST_IDENT:
            return find_class(type->str1);
        case AST_QUALIFIED_ID:
            if (type->list.count == 0) return NULL;
            return find_class(type->list.items[type->list.count - 1]->str1);
        default:
            return NULL;
    }
}

AstNode *type_to_value_class(const AstNode *type) {
    const AstNode *t = resolve_typedef_chain(type);
    while (t != NULL && t->kind == AST_CONST_TYPE) t = resolve_typedef_chain(t->a);
    if (t == NULL || t->kind == AST_POINTER_TYPE || t->kind == AST_REFERENCE_TYPE) return NULL;
    return type_to_class(t);
}

/* Searches `class_decl`'s own members first, then walks up base_class_decl
 * (single inheritance, so this is a simple chain, not a search tree),
 * looking for a member named `name`. Name-only match -- see the TODO
 * elsewhere in this file about overload-aware lookup; if a name has
 * multiple overloads with DIFFERING access levels (unusual, but legal
 * C++), this returns whichever one compute_layout() happened to list
 * first, not necessarily the one actually being called. Sets *owner_out
 * to the class that ACTUALLY declared the returned member (which may be
 * an ancestor of `class_decl`, not class_decl itself) -- callers need
 * this to distinguish "same class" from "derived class" for the private-
 * vs-protected legality check. */
AstNode *find_member_in_hierarchy(AstNode *class_decl, const char *name, AstNode **owner_out) {
    while (class_decl != NULL) {
        ClassLayout *layout = (ClassLayout *)class_decl->sema_info;
        if (layout != NULL) {
            for (int i = 0; i < layout->data_members.count; i++) {
                if (strcmp(layout->data_members.items[i]->str1, name) == 0) {
                    if (owner_out != NULL) *owner_out = class_decl;
                    return layout->data_members.items[i];
                }
            }
            for (int i = 0; i < layout->methods.count; i++) {
                if (strcmp(layout->methods.items[i]->str1, name) == 0) {
                    if (owner_out != NULL) *owner_out = class_decl;
                    return layout->methods.items[i];
                }
            }
        }
        class_decl = (layout != NULL) ? layout->base_class_decl : NULL;
    }
    return NULL;
}

/* Is `class_decl` the same as `ancestor`, or (transitively) derived from
 * it? Used for the protected-access rule. */
static int is_same_or_descendant(AstNode *class_decl, AstNode *ancestor) {
    while (class_decl != NULL) {
        if (class_decl == ancestor) return 1;
        ClassLayout *layout = (ClassLayout *)class_decl->sema_info;
        class_decl = (layout != NULL) ? layout->base_class_decl : NULL;
    }
    return 0;
}

/* Set by check_function_body (below) for exactly the duration of
 * walking one function's own body -- the only way this pass has of
 * answering "which free function's body is currently being checked",
 * needed by is_friend_of below for a `friend` FUNCTION grant (a
 * friend CLASS grant needs no such thing; current_class already
 * answers the analogous question for that case). Not threaded through
 * check_node as an ordinary parameter -- that would mean touching
 * every one of its ~20 recursive call sites for a value only ONE of
 * them (the AST_MEMBER/AST_CALL access-check sites) actually reads --
 * a single global is safe here because this project's own sema pass
 * is single-threaded and never checks one function's body while
 * already in the middle of checking another (C++ has no nested
 * function definitions), matching the same "narrow, deliberate global"
 * shape g_symtab/g_class_registry already use elsewhere in this
 * file. */
static AstNode *g_current_function_being_checked = NULL;

/* True if `accessor_class` (the class whose method body access is
 * happening from, or NULL for a free function) OR the free function
 * currently recorded in g_current_function_being_checked has been
 * granted friendship by `owner`'s own `friend` declarations. See
 * ClassLayout's own friend_classes/friend_function_names doc comments
 * (sema.h) for exactly what's checked (identity for a friend class,
 * name only for a friend function) and their deliberate scope limits.
 * `owner` having no ClassLayout yet (shouldn't happen -- compute_layout
 * always runs before this) is treated as "no friends", not a crash. */
static int is_friend_of(const AstNode *owner, AstNode *accessor_class) {
    ClassLayout *owner_layout = (ClassLayout *)owner->sema_info;
    if (owner_layout == NULL) return 0;
    if (accessor_class != NULL) {
        for (int i = 0; i < owner_layout->friend_classes.count; i++) {
            if (owner_layout->friend_classes.items[i] == accessor_class) return 1;
        }
    }
    if (g_current_function_being_checked != NULL) {
        for (int i = 0; i < owner_layout->friend_function_names.count; i++) {
            if (strcmp(owner_layout->friend_function_names.items[i]->str1,
                       g_current_function_being_checked->str1) == 0) {
                return 1;
            }
        }
    }
    return 0;
}

static void check_member_access(int line, const char *member_name, const AstNode *member,
                                 AstNode *owner, AstNode *current_class) {
    if (member->access == ACC_PUBLIC) {
        return;
    }
    if (is_friend_of(owner, current_class)) return; /* checked once, ahead
        of both the private and protected cases below -- real C++'s own
        `friend` grants the SAME full access regardless of which of the
        two the member actually is, so there's nothing case-specific
        left for either branch below to add on top of this. */
    if (member->access == ACC_PRIVATE) {
        if (current_class == owner) return;
        sema_error(line, "'%s' is a private member of class '%s' and cannot be accessed here",
                   member_name, owner->str1);
        return;
    }
    /* ACC_PROTECTED */
    if (current_class != NULL && is_same_or_descendant(current_class, owner)) return;
    sema_error(line, "'%s' is a protected member of class '%s' and cannot be accessed here",
               member_name, owner->str1);
}

/* The core of this pass's expression handling: infers which class (if
 * any) an expression's static type resolves to. Returns NULL for
 * anything outside the deliberately-bounded scope described above --
 * NULL means "unknown", not "not a class", so callers must treat it as
 * "nothing to check" rather than an error. */
/* The general form: infers an expression's static TYPE (not just "which
 * class", though that remains the most common case that matters
 * elsewhere in this file) -- literals get a synthesized builtin-keyword
 * type node, `this` gets the enclosing class's name, and everything else
 * follows the same identifier/member/call resolution the access-control
 * pass already relied on (originally written directly inside what's now
 * just a thin wrapper, resolve_expr_class, kept for the call sites that
 * only ever wanted a class and predate this generalization).
 *
 * Note on AST_CALL here specifically: this does NOT consult a call's own
 * already-computed CallResolution (if any) -- it re-derives a return type
 * via first-found-by-name lookup, the same approximation access control
 * always used. That means a nested call used as an argument to an outer,
 * overloaded call (`outer(inner())`) has its type inferred from
 * whichever overload of `inner` happens to be found first, not
 * necessarily the one `inner`'s own call actually resolved to. Narrow,
 * rare case (return-type-based evidence feeding an overload decision on
 * an enclosing call) -- worth knowing about, not worth the pass-ordering
 * dependency avoiding it would require (resolve_call, further down, is
 * itself what populates a call's CallResolution, so relying on it here
 * would mean this function's correctness depends on being called AFTER
 * resolution has already happened for every nested call, which the
 * single-pass tree walk doesn't guarantee in general). */
/* The shared name-lookup infer_expr_type's own AST_IDENT and
 * AST_QUALIFIED_ID cases both need: a local, then a member of
 * `current_class` (if any), then a global variable, in that order --
 * matching real C++'s own name-lookup precedence (either of the first
 * two can shadow a global of the same name). Factored out once
 * AST_QUALIFIED_ID needed the identical lookup for its own last
 * component's name (see that case's own doc comment for why a
 * namespace-qualified name resolves the same way as a bare one here). */
static GlobalVarRegEntry *resolve_global_var(const char *name, const char *qual);
static char *sema_qualifier_of(const AstNode *qid);

static AstNode *lookup_ident_expr_type(const char *name, AstNode *current_class, LocalVarType *locals,
                                       const AstNode *qid) {
    int rooted = qid != NULL && qid->kind == AST_QUALIFIED_ID && qid->ival == 1;   /* `::x`: neither a local nor a member */
    LocalVarType *lv = rooted ? NULL : find_local(locals, name);
    if (lv != NULL) return lv->type;
    if (current_class != NULL && !rooted) {
        AstNode *owner = NULL;
        AstNode *member = find_member_in_hierarchy(current_class, name, &owner);
        if (member != NULL && member->kind == AST_VAR_DECL) return member->type;
    }
    /* a variable of a namespace: scoped lookup first, so `a::x` and `b::x`
     * (or a file-scope `x`) are told apart; the flat, last-wins lookup is
     * the fallback it always was */
    char *qual = (qid != NULL) ? sema_qualifier_of(qid) : NULL;
    GlobalVarRegEntry *g = resolve_global_var(name, qual);
    free(qual);
    if (g != NULL) return g->type;
    if (rooted) return NULL;       /* not in the registry: an SDK or C name, no type to give */
    return find_global_var_type(name);
}

AstNode *infer_expr_type(const AstNode *expr, AstNode *current_class, LocalVarType *locals) {
    if (expr == NULL) return NULL;
    switch (expr->kind) {
        case AST_INT_LIT: return ast_ident("int", expr->line);
        case AST_FLOAT_LIT: return ast_ident("float", expr->line);
        case AST_BOOL_LIT: return ast_ident("bool", expr->line);
        case AST_NULL_LIT:
            /* `nullptr` has no static type of its own -- same as real
             * C++'s own std::nullptr_t, which converts to any pointer
             * type but isn't itself one. Returning NULL here (meaning
             * "unknown/no opinion", this function's own established
             * convention for "can't say" everywhere else) rather than
             * guessing some specific pointer type is deliberate: every
             * caller of infer_expr_type already treats a NULL result as
             * "no information available, don't act on a guess" (see,
             * e.g., address_of_if_needed's and type_matches_param's own
             * doc comments), which is exactly the right behavior for a
             * literal that's equally at home assigned to a `Shape *`, an
             * `int *`, or any other pointer type whatsoever. */
            return NULL;
        case AST_CHAR_LIT: return ast_ident("char", expr->line);
        case AST_THIS:
            return (current_class != NULL) ? ast_ident(current_class->str1, expr->line) : NULL;
        case AST_IDENT: {
            AstNode *t = lookup_ident_expr_type(expr->str1, current_class, locals, NULL);
            if (t != NULL) return t;
            /* Not a local/member/global: an enum constant's type is its
             * owning enum -- a bare AST_IDENT spelling of the enum's name,
             * the exact shape a parameter's type node already has, so
             * type_matches_param's exact-name check binds it to the
             * enum-typed overload and nothing else. */
            AstNode *owner = enum_const_owner_lookup(expr->str1);
            if (owner != NULL) {
                AstNode *et = ast_new(AST_IDENT, expr->line);
                et->str1 = owner->str1;
                return et;
            }
            return NULL;
        }
        case AST_QUALIFIED_ID: {
            if (expr->list.count == 0) return NULL;
            const char *last = expr->list.items[expr->list.count - 1]->str1;
            AstNode *t = lookup_ident_expr_type(last, current_class, locals, expr);
            if (t != NULL) return t;
            /* Same enum-constant fallback as AST_IDENT above, keyed off the
             * qualified name's last component -- the same "take the last
             * segment" precedent this case's global lookup already set. */
            AstNode *owner = enum_const_owner_lookup(last);
            if (owner != NULL) {
                AstNode *et = ast_new(AST_IDENT, expr->line);
                et->str1 = owner->str1;
                return et;
            }
            return NULL;
        }
        case AST_MEMBER: {
            AstNode *obj_type = infer_expr_type(expr->a, current_class, locals);
            AstNode *obj_class = type_to_class(obj_type);
            if (obj_class == NULL) {
                /* a union's member: `thing._o._o_count` */
                const AstNode *t = resolve_typedef_chain(obj_type);
                while (t != NULL && (t->kind == AST_POINTER_TYPE || t->kind == AST_REFERENCE_TYPE ||
                                     t->kind == AST_CONST_TYPE))
                    t = resolve_typedef_chain(t->a);
                if (t == NULL || t->kind != AST_IDENT || expr->str2 == NULL) return NULL;
                for (EnumRegEntry *e = g_union_registry; e != NULL; e = e->next) {
                    if (strcmp(e->name, t->str1) != 0) continue;
                    for (int i = 0; i < e->decl->list.count; i++) {
                        AstNode *m = e->decl->list.items[i];
                        if (m->kind == AST_VAR_DECL && strcmp(m->str1, expr->str2) == 0) return m->type;
                    }
                }
                return NULL;
            }
            AstNode *owner = NULL;
            AstNode *member = find_member_in_hierarchy(obj_class, expr->str2, &owner);
            if (member == NULL || member->kind != AST_VAR_DECL) return NULL;
            return member->type;
        }
        case AST_STRING_LIT: {
            /* A string literal used as a VALUE has type `int *` in this
             * dialect -- the same model the parser already documents
             * ("string literals are int-array initializers"), and the
             * reason a literal binds to any `int *` parameter (String's
             * own operator+= et al). Without this case, a ternary with
             * string-literal branches fell through to "unknown", and
             * hoist_ternaries_in_expr's best-effort default typed its
             * temp `int` -- producing an int temp assigned an int* and
             * then passed to an int* parameter, both rejected by real
             * Vircon32 C. First noticed via tests/88sample.cpp's
             * `line += v32::left() ? "1" : "0";`. */
            AstNode *ptr = ast_new(AST_POINTER_TYPE, expr->line);
            ptr->a = ast_ident("int", expr->line);
            return ptr;
        }
        case AST_NEW: {
            /* `new T(...)`'s type is "pointer to T" -- reuses expr->type
             * (the type node the parser already built) as the pointee,
             * the same way every other case here reuses an existing type
             * node by reference rather than deep-copying it. */
            AstNode *ptr = ast_new(AST_POINTER_TYPE, expr->line);
            ptr->a = expr->type;
            return ptr;
        }
        case AST_CALL: {
            /* Checked FIRST, before any by-NAME lookup of the callee
             * below: `expr->sema_info` may already hold a CallResolution
             * resolve_call (or resolve_overload_generic more generally)
             * attached back at sema time -- and once it does, that's the
             * only reliable source left, because THIS SAME infer_expr_type
             * function is also called from lower.c, well after
             * finalize_calls_expr/finalize_call have already rewritten
             * `expr->a` (the callee) into its own final, mangled-name
             * form (a plain AST_IDENT holding something like
             * "BombList__op_index__int", or a "->vtable->slot" member
             * chain for a virtual call) -- neither of which the by-name
             * lookup below can ever match back to the ORIGINAL method it
             * once named. A real, previously-undiscovered gap: found by
             * a real-world program calling a VIRTUAL method through an
             * operator[] overload's own result (`mBombs[i]->draw(video)`)
             * -- finalize_call (lower.c) needs this call's own class
             * (via resolve_expr_class, this same function) to look up
             * its vtable slot, but by the time it asks, `mBombs[i]`
             * itself has ALREADY been rewritten (by this exact
             * expression's own earlier AST_SUBSCRIPT handling, in the
             * same top-down finalize_calls_expr walk) into a
             * BombList__op_index__int(...) call -- exactly the AST_CALL
             * shape this case exists to type, but with a callee name
             * that no longer means anything to the by-name lookup below.
             * Using the attached CallResolution instead sidesteps the
             * problem entirely: it was recorded back when the callee's
             * name still meant something, and never changes afterward. */
            CallResolution *cr = (CallResolution *)expr->sema_info;
            if (cr != NULL && cr->resolved_target != NULL) {
                return cr->resolved_target->type;
            }
            const AstNode *callee = expr->a;
            AstNode *owner = NULL;
            AstNode *method = NULL;
            if (callee != NULL && callee->kind == AST_MEMBER) {
                AstNode *obj_class = type_to_class(infer_expr_type(callee->a, current_class, locals));
                if (obj_class == NULL) return NULL;
                method = find_member_in_hierarchy(obj_class, callee->str2, &owner);
            } else if (callee != NULL && callee->kind == AST_IDENT && current_class != NULL) {
                /* Unqualified call inside a method -- could be an
                 * implicit this->method(). Free-function calls (when
                 * current_class is NULL, or the name isn't a member)
                 * aren't resolved here at all; that's what
                 * resolve_call()'s free-function registry is for, kept
                 * deliberately separate from this type-inference helper. */
                method = find_member_in_hierarchy(current_class, callee->str1, &owner);
            }
            if (method == NULL && callee != NULL && callee->kind == AST_IDENT && g_c_mode) {
                /* a C function declared but never defined in this file: its
                 * prototype was dropped from the output, its type is known */
                return cmode_dropped_prototype_type(callee->str1);
            }
            if (method == NULL || (method->kind != AST_FUNC_DECL && method->kind != AST_FUNC_DEF)) {
                /* a call through a function pointer (`fp()`, `tbl[i]()`, `o.cb()`):
                 * its return type is the pointer type's own */
                const AstNode *ft = (callee != NULL)
                    ? resolve_typedef_chain(infer_expr_type(callee, current_class, locals)) : NULL;
                while (ft != NULL && (ft->kind == AST_CONST_TYPE || ft->kind == AST_POINTER_TYPE)) ft = resolve_typedef_chain(ft->a);
                if (ft != NULL && ft->kind == AST_FUNC_PTR_TYPE) return ft->type;
                return NULL;
            }
            return method->type;
        }
        case AST_COMPOUND_LIT:
            return expr->type;
        case AST_SUBSCRIPT: {
            /* `arr[i]`'s type is arr's ELEMENT type, whether `arr`
             * itself is an actual array (AST_ARRAY_TYPE -- unwrap to
             * a->a) or a pointer being indexed pointer-arithmetic-style
             * (AST_POINTER_TYPE -- same unwrap, ordinary C). Added
             * alongside AST_ARRAY_TYPE itself, since without it every
             * subscript expression's type silently fell through to the
             * default "unknown" case below -- harmless today (this
             * project doesn't yet support arrays of class objects, so
             * nothing currently exercises this), but a real correctness
             * gap waiting to matter the moment it does.
             *
             * Checked FIRST, before any of that raw array/pointer
             * unwrapping: `expr` itself may be an `operator[]` OVERLOAD
             * use instead of a real subscript at all (`mBombs[i]` on a
             * class object, not a plain array or pointer) --
             * resolve_operator_use already attaches a CallResolution
             * directly to this same AST_SUBSCRIPT node when that
             * happens (see its own doc comment), and when it has, the
             * expression's real type is that resolved operator
             * function's own RETURN type, not "the element type of
             * whatever `expr->a`'s type is" -- `expr->a` here is a
             * whole class object (`BombList`, say), which isn't an
             * array or pointer type at all, so the fallback logic below
             * would (and, before this check existed, silently did)
             * return NULL for it, exactly the same failure mode
             * find_global_var_type's own doc comment describes: harmless
             * for the cases this project had already tested, a real,
             * previously-undiscovered gap for the untested one (an
             * operator[] overload's own RESULT immediately used for a
             * further method call or dereference, `mBombs[i]->draw()`,
             * `*mBombs[i]`) that a real-world program's own test run
             * surfaced. */
            CallResolution *cr = (CallResolution *)expr->sema_info;
            if (cr != NULL && cr->resolved_target != NULL) {
                return cr->resolved_target->type;
            }
            const AstNode *base_type = resolve_typedef_chain(infer_expr_type(expr->a, current_class, locals));
            if (base_type != NULL && (base_type->kind == AST_ARRAY_TYPE || base_type->kind == AST_POINTER_TYPE)) {
                return base_type->a;
            }
            return NULL;
        }
        case AST_UNOP: {
            /* An overloaded unary operator (`-v`, `++it`, `it++`): its
             * declared return type is the answer. */
            {
                CallResolution *ucr = (CallResolution *)expr->sema_info;
                if (ucr != NULL && ucr->resolved_target != NULL) return ucr->resolved_target->type;
            }
            /* Same reasoning as AST_SUBSCRIPT just above -- without
             * this, `*p` and `&x` both silently fell through to
             * "unknown" here, discovered when a dereferenced pointer
             * passed as a reference-parameter argument
             * (`getArea(*shape)`) went unwrapped by
             * address_of_if_needed (lower.c) because THIS function
             * told it "unknown type, don't guess" for `*shape` --
             * exactly the same failure mode AST_SUBSCRIPT's own
             * comment already describes, just a different expression
             * kind hitting it. `deref` (`*p`) unwraps one level of
             * AST_POINTER_TYPE (the pointee type) -- NULL if the
             * operand's own type wasn't a pointer (best-effort: don't
             * guess a type for what's already invalid code). `addr`
             * (`&x`) does the reverse: wraps the operand's own type in
             * a fresh AST_POINTER_TYPE. Every other AST_UNOP kind this
             * project produces (`neg`, `not`, `bitnot`, `preinc`, ...)
             * falls through to the default "unknown" case below,
             * unchanged -- none of them change an expression's own
             * static type from its operand's. */
            if (expr->str1 != NULL && strcmp(expr->str1, "deref") == 0) {
                const AstNode *operand_type = infer_expr_type(expr->a, current_class, locals);
                /* A reference-returning call wrapped in the dereference
                 * lower.c inserts for it (`*op_index(...)`): the result
                 * is the referent. Without this the type was "unknown",
                 * and a virtual call through it (`shapes[i]->area()`
                 * with `Shape *&operator[]`) could not find its vtable. */
                if (operand_type != NULL && operand_type->kind == AST_REFERENCE_TYPE &&
                    expr->a != NULL && expr->a->kind == AST_CALL) {
                    return operand_type->a;
                }
                if (operand_type != NULL && operand_type->kind == AST_REFERENCE_TYPE) operand_type = operand_type->a;
                operand_type = resolve_typedef_chain(operand_type); /* `ShapeP p; *p` */
                return (operand_type != NULL && operand_type->kind == AST_POINTER_TYPE)
                       ? operand_type->a : NULL;
            }
            if (expr->str1 != NULL && strcmp(expr->str1, "addr") == 0) {
                AstNode *operand_type = infer_expr_type(expr->a, current_class, locals);
                if (operand_type == NULL) return NULL;
                AstNode *ptr = ast_new(AST_POINTER_TYPE, expr->line);
                ptr->a = operand_type;
                return ptr;
            }
            /* `!x` is always bool. */
            if (expr->str1 != NULL && strcmp(expr->str1, "!") == 0) {
                return ast_ident("bool", expr->line);
            }
            /* `-x` and `~x`: float stays float; every integral operand
             * (int, char, bool, an enum constant) is promoted to int, as
             * in C++. Previously these were "unknown", which made a plain
             * negative literal argument (`v32::absolute(-7)`) unresolvable
             * against an int/float overload pair. `++x`/`--x` keep their
             * operand's type exactly. */
            if (expr->str1 != NULL &&
                (strcmp(expr->str1, "neg") == 0 || strcmp(expr->str1, "~") == 0 ||
                 strcmp(expr->str1, "+") == 0)) {
                const AstNode *operand_type = resolve_typedef_chain(
                    infer_expr_type(expr->a, current_class, locals));
                while (operand_type != NULL && operand_type->kind == AST_CONST_TYPE)
                    operand_type = operand_type->a;
                if (operand_type == NULL || operand_type->kind != AST_IDENT ||
                    operand_type->str1 == NULL) return NULL;
                if (strcmp(operand_type->str1, "float") == 0)
                    return strcmp(expr->str1, "~") != 0 ? ast_ident("float", expr->line) : NULL;
                if (strcmp(operand_type->str1, "int") == 0 ||
                    strcmp(operand_type->str1, "char") == 0 ||
                    strcmp(operand_type->str1, "bool") == 0 ||
                    find_enum_decl_by_name(operand_type->str1) != NULL)
                    return ast_ident("int", expr->line);
                return NULL;
            }
            if (expr->str1 != NULL &&
                (strcmp(expr->str1, "pre++") == 0 || strcmp(expr->str1, "pre--") == 0)) {
                return infer_expr_type(expr->a, current_class, locals);
            }
            return NULL;
        }
        case AST_BINOP: {
            /* comma operator: `a, b` is b */
            if (expr->str1 != NULL && strcmp(expr->str1, ",") == 0)
                return infer_expr_type(expr->b, current_class, locals);
            /* Without this, every arithmetic/logical expression's type
             * silently fell through to "unknown" -- harmless until it
             * reached resolve_overload_generic's genuinely-overloaded
             * path, which gives up silently whenever ANY argument type
             * is unknown. That dropped a real constructor call on the
             * floor with no diagnostic: `Vec2 r(x() + o.x(), ...)` in a
             * class with two constructors transpiled to a bare,
             * uninitialized `Vec2 r;` (caught only by "argument not
             * used" warnings on the generated operator+ body).
             * Overload-use first (an operatorX CallResolution may
             * already be attached by resolve_operator_use -- its return
             * type is the answer); otherwise, when BOTH operand types
             * are known and identical non-class types, the result is
             * that type (int + int is int; real C++'s full promotion
             * rules are deliberately not modeled -- same "never guess"
             * discipline as the rest of this function). */
            CallResolution *cr = (CallResolution *)expr->sema_info;
            if (cr != NULL && cr->resolved_target != NULL) {
                return cr->resolved_target->type;
            }
            const AstNode *lt = infer_expr_type(expr->a, current_class, locals);
            const AstNode *rt = infer_expr_type(expr->b, current_class, locals);
            /* pointer arithmetic (`p + n`, `n + p`, `p - n`): the pointer's type */
            if (expr->str1 != NULL && (strcmp(expr->str1, "+") == 0 || strcmp(expr->str1, "-") == 0)) {
                for (int side = 0; side < 2; side++) {
                    const AstNode *pt = resolve_typedef_chain(side == 0 ? lt : rt);
                    const AstNode *ot = resolve_typedef_chain(side == 0 ? rt : lt);
                    if (side == 1 && strcmp(expr->str1, "-") == 0) break;
                    if (pt == NULL || ot == NULL) continue;
                    while (pt->kind == AST_CONST_TYPE && pt->a != NULL) pt = resolve_typedef_chain(pt->a);
                    if (pt->kind != AST_POINTER_TYPE && pt->kind != AST_ARRAY_TYPE) continue;
                    if (ot->kind == AST_POINTER_TYPE || ot->kind == AST_ARRAY_TYPE) continue;
                    if (pt->kind == AST_POINTER_TYPE) return (AstNode *)pt;
                    AstNode *ptr = ast_new(AST_POINTER_TYPE, expr->line);
                    ptr->a = pt->a;
                    return ptr;
                }
            }
            if (lt == NULL || rt == NULL) return NULL;
            const AstNode *l = resolve_typedef_chain(lt);
            const AstNode *r = resolve_typedef_chain(rt);
            if (l->kind == AST_IDENT && r->kind == AST_IDENT &&
                l->str1 != NULL && r->str1 != NULL &&
                strcmp(l->str1, r->str1) == 0 &&
                type_to_class(l) == NULL) {
                return (AstNode *)lt; /* shared reference, not copied --
                    same convention as every other return in this function */
            }
            return NULL;
        }
        case AST_TERNARY: {
            /* A ternary's own static type is whichever of its two
             * branches actually resolves -- real C++ requires both
             * branches to have a common type and would pick the more
             * general of the two, but this project's own best-effort
             * philosophy (matching every other case here) is simpler:
             * try the then-branch first, fall back to the else-branch
             * only if the then-branch's own type couldn't be
             * determined at all. Added specifically so lower.c's
             * ternary-hoisting phase (10) can declare a correctly-typed
             * temporary for a ternary nested somewhere a direct if/else
             * rewrite can't reach (a call argument, an arbitrary
             * subexpression) -- without this, EVERY such ternary fell
             * through to the default "unknown" case below. */
            AstNode *t = infer_expr_type(expr->b, current_class, locals);
            if (t != NULL) return t;
            return infer_expr_type(expr->c, current_class, locals);
        }
        /* `(p = f()) == 0` / `((char *)q) != 0`: an assignment has its
         * left side's type, a cast its written type. Without these the
         * zero->NULL rewrite had nothing to key on and Vircon32 C
         * rejected the comparison. */
        case AST_ASSIGN:
            return infer_expr_type(expr->a, current_class, locals);
        case AST_CAST:
            return expr->type;
        default:
            return NULL;
    }
}

/* Thin wrapper kept for the (access-control) call sites that only ever
 * wanted "is this expression's type a class, and if so which one" --
 * everything they relied on now lives in the more general
 * infer_expr_type above. */
AstNode *resolve_expr_class(const AstNode *expr, AstNode *current_class, LocalVarType *locals) {
    return type_to_class(infer_expr_type(expr, current_class, locals));
}

const AstNode *find_declaring_class(const AstNode *class_decl, const AstNode *target_method) {
    const AstNode *cur = class_decl;
    while (cur != NULL) {
        ClassLayout *layout = (ClassLayout *)cur->sema_info;
        if (layout == NULL) break;
        for (int i = 0; i < layout->methods.count; i++) {
            if (layout->methods.items[i] == target_method) return cur;
        }
        cur = layout->base_class_decl;
    }
    return class_decl;
}

/* Walks every statement/expression reachable from `n`, performing the
 * access check wherever a member is actually referenced (explicitly via
 * `.`/`->`, or implicitly via a bare identifier that resolves to an
 * INHERITED member -- e.g. a derived class's method naming a base
 * class's private data member directly). Also accumulates local variable
 * declarations into `*locals` as they're encountered, so later
 * statements can resolve references to them -- see LocalVarType's doc
 * comment for the block-scoping caveat. */
/* ---- call-site overload resolution --------------------------------------
 *
 * Picks which specific FUNC_DECL/FUNC_DEF a call expression refers to,
 * among however many same-named candidates exist, by matching argument
 * COUNT always and argument TYPES (via infer_expr_type + types_equal)
 * whenever every argument's type can be confidently determined.
 *
 * Deliberately best-effort, same philosophy as access control: if even
 * one argument's type can't be pinned down and there's more than one
 * candidate, this makes NO attempt to guess -- it silently leaves the
 * call unresolved rather than risk a wrong pick. The single-candidate
 * case is the one exception that doesn't need argument types at all
 * (see resolve_call's comment on why that matters in practice).
 *
 * NOT implemented: any notion of implicit conversions (int-to-float
 * promotion, a class-to-base-class pointer conversion, ...) -- argument
 * types must match a candidate's parameter types EXACTLY (typedef-
 * transparent, via the same types_equal used elsewhere in this file, but
 * nothing more permissive than that). A call that real C++ would resolve
 * via an implicit conversion may report "no matching overload" here
 * instead.
 */

/* Collects every same-named FUNC_DECL/FUNC_DEF member candidate for a
 * call, matching real C++ name-hiding: if `class_decl` itself declares
 * ANY overload of `name` at all, only THOSE are candidates -- a derived
 * class's own declarations hide a base's same-named ones entirely
 * (no `using`-declaration support to bring them back). Only falls
 * through to search the base class when `class_decl` has NONE. */
static void collect_method_candidates(AstNode *class_decl, const char *name,
                                       AstNode ***out, int *out_count, int *out_cap) {
    while (class_decl != NULL) {
        ClassLayout *layout = (ClassLayout *)class_decl->sema_info;
        int found_here = 0;
        if (layout != NULL) {
            for (int i = 0; i < layout->methods.count; i++) {
                AstNode *m = layout->methods.items[i];
                if (strcmp(m->str1, name) == 0) {
                    if (*out_count == *out_cap) {
                        *out_cap = *out_cap ? *out_cap * 2 : 4;
                        *out = realloc(*out, sizeof(AstNode *) * (size_t)(*out_cap));
                    }
                    (*out)[(*out_count)++] = m;
                    found_here = 1;
                }
            }
        }
        if (found_here) break; /* name hiding: stop at the first class that declares this name at all */
        class_decl = (layout != NULL) ? layout->base_class_decl : NULL;
    }
}

/* Appends every registered free function called `name` whose namespace
 * is exactly `ns` (or ANY namespace, when ns == NULL). Returns how many
 * it appended. */
static int collect_free_in_ns(const char *name, const char *ns,
                              AstNode ***out, int *out_count, int *out_cap) {
    int added = 0;
    for (FreeFuncRegEntry *e = g_free_func_registry; e != NULL; e = e->next) {
        if (strcmp(e->func->str1, name) != 0) continue;
        if (ns != NULL && strcmp(e->ns, ns) != 0) continue;
        if (*out_count == *out_cap) {
            *out_cap = *out_cap ? *out_cap * 2 : 4;
            *out = realloc(*out, sizeof(AstNode *) * (size_t)(*out_cap));
        }
        (*out)[(*out_count)++] = e->func;
        added++;
    }
    return added;
}

/* Drops the innermost component: "a::b" -> "a", "a" -> "". In place. */
static void ns_pop(char *scope) {
    char *cut = NULL;
    for (char *p = scope; *p != '\0'; p++)
        if (p[0] == ':' && p[1] == ':') cut = p;
    if (cut != NULL) *cut = '\0';
    else scope[0] = '\0';
}

/* ---- using-directives and using-declarations ------------------------------
 *
 * `using namespace v32;` and `using v32::draw;`, recorded by the parser as
 * it reads them (sema_note_using). For an unqualified call, C++ treats the
 * names a using-directive brings in as if declared in the nearest
 * namespace enclosing both -- in practice the file scope -- so when the
 * search reaches the global level, the used namespaces' functions (all of
 * them for a directive, the one name for a declaration) join the global
 * candidates: `using namespace v32;` plus a global `minimum(int, int)` of
 * your own makes `minimum(1, 2)` ambiguous, as in C++. A scope nearer the
 * call that declares the name still hides them all. (The lexer side -- a
 * used namespace's TYPES -- is properly block-scoped by the symbol table;
 * here a directive anywhere counts for the whole file after parsing.) */
typedef struct UsingEntry {
    char *ns;                /* "v32", "outer::inner" */
    char *name;              /* a using-declaration's one name; NULL: all */
    struct UsingEntry *next;
} UsingEntry;
static UsingEntry *g_usings = NULL;

void sema_note_using(const char *ns, const char *name) {
    for (UsingEntry *e = g_usings; e != NULL; e = e->next)
        if (strcmp(e->ns, ns) == 0 &&
            ((e->name == NULL && name == NULL) ||
             (e->name != NULL && name != NULL && strcmp(e->name, name) == 0))) return;
    UsingEntry *e = calloc(1, sizeof(UsingEntry));
    e->ns = strdup(ns);
    e->name = name ? strdup(name) : NULL;
    e->next = g_usings;
    g_usings = e;
}

/* The used namespaces' functions called `name`, not already in *out. */
static int collect_free_through_usings(const char *name, AstNode ***out, int *out_count, int *out_cap) {
    int added = 0;
    for (UsingEntry *u = g_usings; u != NULL; u = u->next) {
        if (u->name != NULL && strcmp(u->name, name) != 0) continue;
        for (FreeFuncRegEntry *e = g_free_func_registry; e != NULL; e = e->next) {
            if (strcmp(e->func->str1, name) != 0 || strcmp(e->ns, u->ns) != 0) continue;
            int dup = 0;
            for (int i = 0; i < *out_count; i++) if ((*out)[i] == e->func) dup = 1;
            if (dup) continue;
            if (*out_count == *out_cap) {
                *out_cap = *out_cap ? *out_cap * 2 : 4;
                *out = realloc(*out, sizeof(AstNode *) * (size_t)(*out_cap));
            }
            (*out)[(*out_count)++] = e->func;
            added++;
        }
    }
    return added;
}

/* UNQUALIFIED lookup -- see "namespace-aware free-function lookup" above. */
void collect_free_function_candidates(const char *name, AstNode ***out, int *out_count, int *out_cap) {
    char *scope = strdup(g_lookup_ns);
    for (;;) {
        int added = collect_free_in_ns(name, scope, out, out_count, out_cap);
        if (scope[0] == '\0')
            added += collect_free_through_usings(name, out, out_count, out_cap);
        if (added > 0) {
            free(scope);
            return;
        }
        if (scope[0] == '\0') break;
        ns_pop(scope);
    }
    free(scope);
    collect_free_in_ns(name, NULL, out, out_count, out_cap);  /* legacy fallback */
}

/* QUALIFIED lookup for an AST_QUALIFIED_ID callee/value (`v32::draw`,
 * `outer::inner::f`) -- see "namespace-aware free-function lookup". */
void collect_qualified_free_function_candidates(const AstNode *qid, AstNode ***out, int *out_count, int *out_cap) {
    if (qid == NULL || qid->list.count == 0) return;
    const char *name = qid->list.items[qid->list.count - 1]->str1;
    if (name == NULL) return;

    /* qualifier = every component but the last, joined with "::" */
    char *qual = strdup("");
    for (int i = 0; i < qid->list.count - 1; i++) {
        const char *part = qid->list.items[i]->str1;
        if (part == NULL) continue;
        char *next = sema_ns_join(qual, part);
        free(qual);
        qual = next;
    }

    char *scope = strdup(qid->ival == 1 ? "" : g_lookup_ns);     /* rooted (`::f`, `::a::f`): from the file scope only */
    for (;;) {
        char *full = sema_ns_join(scope, qual);
        int added = collect_free_in_ns(name, full, out, out_count, out_cap);
        free(full);
        if (added > 0 || scope[0] == '\0') break;
        ns_pop(scope);
    }
    free(scope);
    free(qual);
}

/* Does the free function `func` have the signature a pointer of type
 * `fp_type` (an AST_FUNC_PTR_TYPE) points to: the same return type and the
 * same parameter types (typedef- and const-transparent, like overload
 * resolution)? Picks the overload `int (*p)(float) = over;` means. */
int sema_function_matches_pointer_type(const AstNode *func, const AstNode *fp_type) {
    if (func == NULL || fp_type == NULL || fp_type->kind != AST_FUNC_PTR_TYPE) return 0;
    int fp_count = fp_type->list.count;
    if (fp_count == 1 && fp_type->list.items[0] != NULL && fp_type->list.items[0]->kind == AST_IDENT &&
        strcmp(fp_type->list.items[0]->str1, "void") == 0) fp_count = 0;      /* (void) */
    if (func->list.count != fp_count) return 0;
    if (!types_equal(func->type, fp_type->type)) return 0;
    for (int i = 0; i < fp_count; i++)
        if (!types_equal(func->list.items[i]->type, fp_type->list.items[i])) return 0;
    return 1;
}

/* "a::b" for the qualified id `a::b::x` (every component but the last);
 * malloc'd, "" for a one-part id. */
static char *sema_qualifier_of(const AstNode *qid) {
    char *qual = strdup("");
    for (int i = 0; i < qid->list.count - 1; i++) {
        const char *part = qid->list.items[i]->str1;
        if (part == NULL) continue;
        char *next = sema_ns_join(qual, part);
        free(qual);
        qual = next;
    }
    if (qid->kind == AST_QUALIFIED_ID && qid->ival == 1) {
        /* ROOTED (`::x`, `::a::x`: a leading `::`, parser.y): written "::" + the namespaces, "::" for the file
         * scope itself; looked up from the file scope only, never relative to the namespace around the use */
        char *rooted = malloc(strlen(qual) + 3);
        sprintf(rooted, "::%s", qual);
        free(qual);
        qual = rooted;
    }
    return qual;
}

/* ---- namespace-aware variable lookup -------------------------------------
 *
 * The same scoping the function lookup above follows, for the variables
 * the registry holds (file scope and namespaces):
 *   - QUALIFIED (`qual` = "a::b"): `a::b` tried relative to the lookup
 *     namespace first, then as written. No fallback to other scopes.
 *   - UNQUALIFIED (`qual` NULL): the lookup namespace, each enclosing one
 *     out to file scope (the first scope that declares the name wins),
 *     then what the using-directives / using-declarations bring in.
 * NULL when nothing is found; the caller decides about fallbacks. */
static GlobalVarRegEntry *find_var_in_ns(const char *name, const char *ns) {
    GlobalVarRegEntry *found = NULL;
    for (GlobalVarRegEntry *e = g_global_var_registry; e != NULL; e = e->next)
        if (strcmp(e->name, name) == 0 && strcmp(e->ns, ns) == 0) found = e;  /* first declared */
    return found;
}

static GlobalVarRegEntry *resolve_global_var(const char *name, const char *qual) {
    if (qual != NULL && qual[0] == ':' && qual[1] == ':')       /* rooted: `::x` is the file scope's, `::a::x` a's */
        return find_var_in_ns(name, qual + 2);
    char *scope = strdup(g_lookup_ns);
    GlobalVarRegEntry *found = NULL;
    for (;;) {
        if (qual != NULL && qual[0] != '\0') {
            char *full = sema_ns_join(scope, qual);
            found = find_var_in_ns(name, full);
            free(full);
        } else if (qual == NULL) {
            found = find_var_in_ns(name, scope);
        }
        if (found != NULL || scope[0] == '\0') break;
        ns_pop(scope);
    }
    free(scope);
    if (found != NULL || qual != NULL) return found;
    for (UsingEntry *u = g_usings; u != NULL && found == NULL; u = u->next) {
        if (u->name != NULL && strcmp(u->name, name) != 0) continue;
        found = find_var_in_ns(name, u->ns);
    }
    return found;
}

/* The name a variable reference has in the generated C, when it differs
 * from what was written: `x` inside `namespace a` or `a::x` -> `a__x`.
 * `expr` is an AST_IDENT or AST_QUALIFIED_ID; the caller has checked it is
 * not shadowed by a local, and has set the lookup namespace. NULL: not a
 * namespace-scope variable (a file-scope one, an `extern` one, a function,
 * an enumerator ...), leave the reference alone. */
const char *sema_namespace_var_cname(const AstNode *expr) {
    if (expr == NULL) return NULL;
    GlobalVarRegEntry *e = NULL;
    if (expr->kind == AST_IDENT && expr->str1 != NULL) {
        e = resolve_global_var(expr->str1, NULL);
    } else if (expr->kind == AST_QUALIFIED_ID && expr->list.count > 0 &&
               expr->list.items[expr->list.count - 1]->str1 != NULL) {
        char *qual = sema_qualifier_of(expr);
        const char *last = expr->list.items[expr->list.count - 1]->str1;
        e = resolve_global_var(last, qual);
        if (e == NULL && expr->list.count >= 2) {
            /* `a::E::RED`, `E::RED`: the qualifier ends in an enum's name,
             * the enumerator lives in the namespace around it */
            const char *enum_part = expr->list.items[expr->list.count - 2]->str1;
            if (enum_part != NULL && find_enum_decl_by_name(enum_part) != NULL) {
                char *outer = strdup("");
                for (int i = 0; i < expr->list.count - 2; i++) {
                    char *next = sema_ns_join(outer, expr->list.items[i]->str1);
                    free(outer);
                    outer = next;
                }
                if (expr->ival == 1) {                    /* `::E::RED`, `::a::E::RED` */
                    char *rooted = malloc(strlen(outer) + 3);
                    sprintf(rooted, "::%s", outer);
                    free(outer);
                    outer = rooted;
                    e = resolve_global_var(last, outer);
                } else
                e = resolve_global_var(last, outer[0] != '\0' ? outer : NULL);
                if (e != NULL && e->decl != NULL && e->decl->kind != AST_ENUM_VALUE) e = NULL;
                free(outer);
            }
        }
        free(qual);
    }
    if (e == NULL || strcmp(e->cname, e->name) == 0) return NULL;
    return e->cname;
}

/* A bare name that is an enumerator of an `enum class` and nothing else: returns the qualified spelling
 * to suggest (`Color::Red`, `a::Color::Red`; two enums with one enumerator name are joined with " or "),
 * malloc'd, or NULL. "Nothing else" is every other thing the name can mean here: a variable or enumerator
 * visible from the current namespace, a function, a class, a union, an enum, a typedef (a local or a
 * parameter is the caller's business). lower.c phase 0c asks, per identifier. */
char *sema_scoped_enumerator_hint(const char *name) {
    if (name == NULL) return NULL;
    if (resolve_global_var(name, NULL) != NULL) return NULL;
    for (FreeFuncRegEntry *f = g_free_func_registry; f != NULL; f = f->next)
        if (f->func != NULL && f->func->str1 != NULL && strcmp(f->func->str1, name) == 0) return NULL;
    if (find_class(name) != NULL || find_typedef_target(name) != NULL || typedef_registry_is_native(name)) return NULL;
    if (find_enum_decl_by_name(name) != NULL || enum_const_owner_lookup(name) != NULL) return NULL;
    for (EnumRegEntry *u = g_union_registry; u != NULL; u = u->next)
        if (u->name != NULL && strcmp(u->name, name) == 0) return NULL;
    char *out = NULL;
    for (GlobalVarRegEntry *e = g_global_var_registry; e != NULL; e = e->next) {
        if (e->decl == NULL || e->decl->kind != AST_ENUM_VALUE || e->enum_decl == NULL || e->enum_decl->ival != 1) continue;
        if (strcmp(e->name, name) != 0) continue;
        size_t len = strlen(e->ns) + strlen(name) + 8 + (out ? strlen(out) + 6 : 0);
        char *next = malloc(len);
        snprintf(next, len, "%s%s%s::%s", out ? out : "", out ? "' or '" : "", e->ns, name);
        free(out);
        out = next;
    }
    return out;
}

/* Renames every namespace-scope variable declaration to its C name
 * (`int x` in `namespace a` becomes `a__x`). Run once, before the
 * references are rewritten. */
void sema_rename_namespace_vars(void) {
    for (GlobalVarRegEntry *e = g_global_var_registry; e != NULL; e = e->next) {
        if (e->decl != NULL && strcmp(e->cname, e->decl->str1) != 0 && strcmp(e->decl->str1, e->name) == 0)
            e->decl->str1 = strdup(e->cname);
    }
}

/* Real, previously-undiscovered bug found while auditing common intro-
 * course OOP patterns, not by a failing existing test: a COPY
 * CONSTRUCTOR (`Shape(const Shape &other)`) -- or any reference
 * parameter, const or not -- never actually got called through
 * overload resolution the moment its class had more than one
 * constructor. `Shape b(a);`/`new Shape(a)` (a plain, by-value `Shape`
 * passed where the only matching declared constructor takes
 * `const Shape &`) reported "no matching overload", flatly wrong --
 * real C++ freely binds a plain value to a const-reference parameter
 * (that's the entire mechanism a copy constructor relies on to receive
 * its own argument at all). The root cause: resolve_overload_generic's
 * matching loop used plain types_equal, which requires the exact same
 * AST_KIND on both sides -- a `const Shape &` parameter type is
 * AST_REFERENCE_TYPE wrapping AST_IDENT("Shape"), while a plain `Shape`
 * argument's inferred type is bare AST_IDENT("Shape"); different kinds,
 * so types_equal correctly (for what IT is meant to check -- literal
 * type identity) said no. Overload matching needs a DIFFERENT, looser
 * question than type identity: "can this argument be passed to this
 * parameter", not "are these the same type" -- exactly real C++'s own
 * reference-binding rule for the one-argument-away case this project
 * actually needs to support. This went unnoticed until now because the
 * ONLY prior code path that ever compared full argument types at all is
 * the "genuinely overloaded" branch just below (more than one candidate
 * by that name) -- an unambiguous, non-overloaded constructor never hits
 * this check (arity alone suffices, see the `count == 1` branch above),
 * and no existing test in this project's suite had ever declared BOTH a
 * copy constructor AND another overload of the same class before this
 * round's own audit specifically went looking for one. */
/* The fewest arguments a call to `func` can supply and still be valid
 * -- the count of LEADING parameters with no default value (`a ==
 * NULL`). Real C++ requires every parameter after the first defaulted
 * one to also be defaulted, so in a well-formed declaration this is
 * simply the index of the first defaulted parameter; this doesn't
 * itself enforce that ordering (see the grammar's own comment on
 * `param`'s default-value alternative for why), it just counts
 * forward from the start and stops at the first one that has a
 * default -- for a malformed declaration that defaults an earlier
 * parameter but not a later one, this undercounts the true minimum
 * rather than rejecting the declaration, matching this project's own
 * "miss a case rather than guess wrong" philosophy. */
static int min_required_args(const AstNode *func) {
    int n = 0;
    for (; n < func->list.count; n++) {
        if (func->list.items[n]->a != NULL) break;
        if (func->list.items[n]->str2 != NULL && strcmp(func->list.items[n]->str2, "...") == 0) break;
    }
    return n;
}

/* A variadic function (`...`): the parser gives it a last parameter
 * `int *__v32_va` marked "..." (see parser.y), which the extra arguments
 * travel in (see rewrite_variadic_calls in cmode.c). sema_va_fixed: the
 * number of parameters before the `...`, or -1 if `func` is not variadic. */
int sema_va_fixed(const AstNode *func) {
    if (func == NULL || func->list.count == 0) return -1;
    const AstNode *last = func->list.items[func->list.count - 1];
    return (last->str2 != NULL && strcmp(last->str2, "...") == 0) ? func->list.count - 1 : -1;
}

/* How many arguments a call may pass, and how many of them are matched
 * against declared parameter types. */
static int max_args(const AstNode *func) {
    return sema_va_fixed(func) >= 0 ? 1 << 20 : func->list.count;
}
static int typed_params(const AstNode *func) {
    int fixed = sema_va_fixed(func);
    return fixed >= 0 ? fixed : func->list.count;
}

static int g_enum_promotes = 0; /* see type_matches_param */

static int type_matches_param(const AstNode *param_type, const AstNode *arg_type);
static int min_required_args(const AstNode *func);

/* The class a type names BY VALUE (through const and, if `through_ref`,
 * through a reference) -- not through a pointer -- or NULL. */
static AstNode *value_class_of(const AstNode *type, int through_ref) {
    while (type != NULL && type->kind == AST_CONST_TYPE) type = type->a;
    type = resolve_typedef_chain(type);
    if (through_ref && type != NULL && type->kind == AST_REFERENCE_TYPE) {
        type = type->a;
        while (type != NULL && type->kind == AST_CONST_TYPE) type = type->a;
        type = resolve_typedef_chain(type);
    }
    if (type == NULL || (type->kind != AST_IDENT && type->kind != AST_QUALIFIED_ID)) return NULL;
    return type_to_class(type);
}

/* ---- implicit conversion through a constructor ---------------------------
 *
 * C++ converts a value to a class when the class has a constructor that
 * can be called with just that value: `std::string name = "abc";`,
 * `greet("abc")` where greet takes a `const std::string &`,
 * `return "abc";` from a function returning std::string. This finds that
 * constructor: one that takes a single argument (any further parameters
 * defaulted) of a type the value matches, taken by value or as a pointer
 * -- not by reference, and never from another object of a class type
 * (that would be a copy, which is a different thing here).
 *
 * Returns the constructor, or NULL if there is none or more than one.
 */
AstNode *sema_converting_ctor(const AstNode *class_type, const AstNode *arg_type) {
    AstNode *cls = value_class_of(class_type, 1);
    if (cls == NULL || arg_type == NULL) return NULL;
    if (value_class_of(arg_type, 1) != NULL) return NULL;
    ClassLayout *layout = (ClassLayout *)cls->sema_info;
    if (layout == NULL) return NULL;
    AstNode *found = NULL;
    int saved = g_enum_promotes;
    for (int pass = 0; pass < 3 && found == NULL; pass++) {
        g_enum_promotes = pass;
        int count = 0;
        for (int i = 0; i < layout->methods.count; i++) {
            AstNode *m = layout->methods.items[i];
            if (m->str1 == NULL || strcmp(m->str1, cls->str1) != 0) continue;
            if (m->list.count < 1 || min_required_args(m) > 1) continue;
            const AstNode *pt = m->list.items[0]->type;
            if (pt == NULL || pt->kind == AST_REFERENCE_TYPE) continue;
            if (!type_matches_param(pt, arg_type)) continue;
            found = m;
            count++;
        }
        if (count > 1) found = NULL;
        if (count > 0) break;
    }
    g_enum_promotes = saved;
    return found;
}


/* ---- conversion operators -------------------------------------------------
 *
 * `operator int() const`, `operator bool()`, `operator Vec2*()`: a class
 * converting ITSELF to another type -- the other direction from a
 * converting constructor above. Declared like any method (parser.y names
 * it "operator <type>", its type is the target), and called wherever an
 * object of the class is used as a value of that type:
 *
 *   int n = counter;            initialization (and `n = counter;`)
 *   return counter;             from a function returning int
 *   if (handle) ...             conditions: if / while / for / ?: / ! / && / ||
 *   (int)counter, static_cast<int>(counter), int(counter)
 *   set_volume(counter)         an argument for a non-class parameter (also
 *                               used to choose between overloads, after
 *                               exact matches)
 *   counter + 1, counter < 10   arithmetic and comparison with no operator
 *                               overload for the class
 *   table[counter]              an index
 *
 * The object `x` becomes `x.operator int()` in place: an ordinary method
 * call from there on. The operator is chosen by its target type: an exact
 * match (through const and references) first; otherwise, for an
 * arithmetic target (int, float, bool, char, an enum), the class's ONE
 * arithmetic conversion, if it has exactly one -- with `operator int()`
 * alone, `float f = counter;` and `if (counter)` both use it. A condition
 * also accepts a single pointer conversion. More than one candidate and no
 * exact match is an error (ambiguous). Inherited conversions count. */

static AstNode *strip_cv_ref(const AstNode *t) {
    for (;;) {
        while (t != NULL && t->kind == AST_CONST_TYPE) t = t->a;
        t = resolve_typedef_chain(t);
        if (t != NULL && t->kind == AST_REFERENCE_TYPE) { t = t->a; continue; }
        return (AstNode *)t;
    }
}

static int is_arith_type(const AstNode *t) {
    t = strip_cv_ref(t);
    if (t == NULL || t->kind != AST_IDENT || t->str1 == NULL) return 0;
    return strcmp(t->str1, "int") == 0 || strcmp(t->str1, "float") == 0 ||
           strcmp(t->str1, "bool") == 0 || strcmp(t->str1, "char") == 0 ||
           sema_is_enum_type(t);
}

static int is_conversion_op(const AstNode *m) {
    return m != NULL && m->str1 != NULL && strncmp(m->str1, "operator ", 9) == 0;
}

/* Every conversion operator of `cls` and its bases (a derived class's own
 * hides a base's of the same name). */
static int collect_conversion_ops(AstNode *cls, AstNode **out, int max) {
    int n = 0;
    for (AstNode *c = cls; c != NULL && n < max; ) {
        ClassLayout *layout = (ClassLayout *)c->sema_info;
        if (layout == NULL) break;
        for (int i = 0; i < layout->methods.count && n < max; i++) {
            AstNode *m = layout->methods.items[i];
            if (!is_conversion_op(m)) continue;
            int hidden = 0;
            for (int k = 0; k < n; k++) if (strcmp(out[k]->str1, m->str1) == 0) hidden = 1;
            if (!hidden) out[n++] = m;
        }
        c = layout->base_class_decl;
    }
    return n;
}

/* The conversion operator of `cls` that converts to `target` (see above),
 * or NULL. `as_condition`: target is a condition's bool, where a pointer
 * conversion also does. *ambiguous is set when several equally fit. */
static AstNode *find_conversion_op(AstNode *cls, const AstNode *target, int as_condition, int *ambiguous) {
    AstNode *ops[32];
    int n = collect_conversion_ops(cls, ops, 32);
    *ambiguous = 0;
    if (n == 0) return NULL;
    const AstNode *want = strip_cv_ref(target);
    for (int i = 0; i < n; i++)
        if (want != NULL && types_equal(strip_cv_ref(ops[i]->type), want)) return ops[i];
    if (!is_arith_type(want) && !as_condition) return NULL;
    AstNode *found = NULL;
    int count = 0;
    for (int i = 0; i < n; i++) {
        const AstNode *t = strip_cv_ref(ops[i]->type);
        int fits = is_arith_type(t) || (as_condition && t != NULL && t->kind == AST_POINTER_TYPE);
        if (fits) { found = ops[i]; count++; }
    }
    if (count > 1) { *ambiguous = 1; return NULL; }
    return found;
}

static void resolve_call(AstNode *call, AstNode *current_class, LocalVarType *locals);

/* If *slot is an object (not a pointer) of a class with a conversion to
 * `target`, rewrites it into the call `obj.operator T()`. Returns 1 if it
 * did. A class-typed target of the object's own class (a copy) is left. */
static int apply_conversion_op(AstNode **slot, const AstNode *target, int as_condition,
                               AstNode *current_class, LocalVarType *locals) {
    AstNode *e = *slot;
    if (e == NULL || target == NULL) return 0;
    const AstNode *et = infer_expr_type(e, current_class, locals);
    if (et == NULL) return 0;
    AstNode *cls = value_class_of(et, 1);
    if (cls == NULL) return 0;
    AstNode *target_cls = value_class_of(target, 1);
    if (target_cls == cls) return 0;
    int ambiguous = 0;
    AstNode *op = find_conversion_op(cls, target, as_condition, &ambiguous);
    if (ambiguous) {
        sema_error(e->line, "ambiguous conversion: '%s' has more than one conversion "
                   "operator that could be used here", cls->str1);
        return 0;
    }
    if (op == NULL) return 0;
    AstNode *mem = ast_new(AST_MEMBER, e->line);
    mem->file = e->file;
    mem->str1 = strdup(".");
    mem->str2 = strdup(op->str1);
    mem->a = e;
    AstNode *call = ast_new(AST_CALL, e->line);
    call->file = e->file;
    call->a = mem;
    call->list = ast_list_new();
    resolve_call(call, current_class, locals);
    *slot = call;
    return 1;
}

/* A condition (if / while / for / ?: / ! / && / ||): to bool. */
static void convert_condition(AstNode **slot, AstNode *current_class, LocalVarType *locals) {
    static AstNode *bool_type = NULL;
    if (bool_type == NULL) bool_type = ast_ident("bool", 0);
    apply_conversion_op(slot, bool_type, 1, current_class, locals);
}

/* Does an object of type `arg_type` convert to `param_type` through a
 * conversion operator? (Overload resolution's later pass.) */
static int converts_by_operator(const AstNode *param_type, const AstNode *arg_type) {
    AstNode *cls = value_class_of(arg_type, 1);
    if (cls == NULL || value_class_of(param_type, 1) == cls) return 0;
    const AstNode *pt = param_type;
    while (pt != NULL && pt->kind == AST_CONST_TYPE) pt = pt->a;
    if (pt != NULL && pt->kind == AST_REFERENCE_TYPE) return 0; /* needs an lvalue */
    int ambiguous = 0;
    return find_conversion_op(cls, param_type, 0, &ambiguous) != NULL;
}

static int type_matches_param_core(const AstNode *param_type, const AstNode *arg_type);

/* Is `t` (const/typedef-stripped) one of the one-word arithmetic scalars? */
static const char *scalar_name(const AstNode *t) {
    while (t != NULL && t->kind == AST_CONST_TYPE) t = t->a;
    t = resolve_typedef_chain(t);
    while (t != NULL && t->kind == AST_CONST_TYPE) t = t->a;
    if (t == NULL || t->kind != AST_IDENT || t->str1 == NULL) return NULL;
    if (strcmp(t->str1, "int") == 0 || strcmp(t->str1, "float") == 0 ||
        strcmp(t->str1, "bool") == 0 || strcmp(t->str1, "char") == 0) return t->str1;
    return NULL;
}

/* Does an argument of type `arg_type` match a parameter of type `param_type` at the current rank
 * (g_enum_promotes)? 0 exact, 1 + promotions (bool/char/enum -> int, char <-> int, as before),
 * 2 + arithmetic conversions (int/bool/char/enum <-> float, int -> bool, bool/enum -> char...),
 * 3 + a converting constructor or conversion operator. A reference ARGUMENT (`a[1]` of a
 * std::array, a call to `int &at(int)`) is the object it names: the reference is looked through. */
static int type_matches_param(const AstNode *param_type, const AstNode *arg_type) {
    const AstNode *a = arg_type;
    while (a != NULL && a->kind == AST_CONST_TYPE) a = a->a;
    if (a != NULL && a->kind == AST_REFERENCE_TYPE && a->a != NULL) arg_type = a->a;
    if (type_matches_param_core(param_type, arg_type)) return 1;
    if (g_enum_promotes >= 2) {
        const AstNode *p = param_type;
        while (p != NULL && p->kind == AST_CONST_TYPE) p = p->a;
        if (p != NULL && p->kind == AST_REFERENCE_TYPE) {
            /* only a const reference binds a converted temporary */
            return 0;
        }
        const AstNode *ae = arg_type;
        while (ae != NULL && ae->kind == AST_CONST_TYPE) ae = ae->a;
        int p_ok = scalar_name(p) != NULL;
        int a_ok = scalar_name(ae) != NULL || sema_is_enum_type(ae);
        if (p_ok && a_ok) return 1;
    }
    return 0;
}

static int type_matches_param_core(const AstNode *param_type, const AstNode *arg_type) {
    if (types_equal(param_type, arg_type)) return 1;
    const AstNode *p = param_type;
    while (p != NULL && p->kind == AST_CONST_TYPE) p = p->a;
    p = resolve_typedef_chain(p);
    /* An array decays to a pointer to its first element: `find(name)`
     * with `char name[16]`, or a `char m_data[N]` member, against a
     * `const char *` parameter. The argument's type is the array, so
     * nothing matched when the callee was overloaded. */
    if (p != NULL && p->kind == AST_POINTER_TYPE && arg_type != NULL) {
        const AstNode *a = arg_type;
        while (a != NULL && a->kind == AST_CONST_TYPE) a = a->a;
        if (a != NULL && a->kind == AST_ARRAY_TYPE && types_equal(p->a, a->a)) return 1;
    }
    /* An enum value converts to int (C++'s integral promotion): a named
     * constant passed where an int is wanted -- `Vec2(SHOT_SPREAD, 0)`
     * against `Vec2(int, int)` -- matched nothing, because the
     * argument's type is the enum, not int. Only bit when the callee
     * was overloaded: a single candidate is accepted on argument count
     * alone. Applied only on overload resolution's SECOND pass
     * (g_enum_promotes), once nothing matched exactly: with f(Button)
     * and f(int) both declared, an enum argument must pick the first,
     * not be ambiguous between the two. */
    if (g_enum_promotes && p != NULL && p->kind == AST_IDENT && strcmp(p->str1, "int") == 0 &&
        (sema_is_enum_type(arg_type) || (scalar_name(arg_type) != NULL && strcmp(scalar_name(arg_type), "bool") == 0))) {
        return 1;
    }
    /* Third pass, once nothing matched more closely: a value the
     * parameter's class can be constructed from (sema_converting_ctor).
     * convert_call_arguments then builds the object. */
    if (g_enum_promotes >= 3 && sema_converting_ctor(param_type, arg_type) != NULL) return 1;
    /* ...or an object whose class converts itself to the parameter's type
     * (a conversion operator, see above); convert_call_arguments calls it. */
    if (g_enum_promotes >= 3 && converts_by_operator(param_type, arg_type)) return 1;
    /* Also second-pass only: `char` and `int` stand in for each other,
     * directly and as what a pointer points to. On Vircon32 they are the
     * same one-word type, and a string literal is typed `int *` here
     * (see infer_expr_type) while C++ source says `const char *` -- so
     * `s.find("abc")` against find(const char *) and find(const string &)
     * matched neither. Exact matches still win: with f(char) and f(int)
     * both declared, each argument picks its own. */
    if (g_enum_promotes && p != NULL && arg_type != NULL) {
        const AstNode *pp = p, *aa = arg_type;
        while (aa != NULL && aa->kind == AST_CONST_TYPE) aa = aa->a;
        if (pp->kind == AST_POINTER_TYPE && aa != NULL &&
            (aa->kind == AST_POINTER_TYPE || aa->kind == AST_ARRAY_TYPE)) {
            pp = pp->a;
            aa = aa->a;
            while (pp != NULL && pp->kind == AST_CONST_TYPE) pp = pp->a;
            while (aa != NULL && aa->kind == AST_CONST_TYPE) aa = aa->a;
        }
        if (pp != NULL && aa != NULL && pp->kind == AST_IDENT && aa->kind == AST_IDENT) {
            int p_word = strcmp(pp->str1, "int") == 0 || strcmp(pp->str1, "char") == 0;
            int a_word = strcmp(aa->str1, "int") == 0 || strcmp(aa->str1, "char") == 0;
            if (p_word && a_word) return 1;
        }
    }
    if (p != NULL && p->kind == AST_REFERENCE_TYPE) {
        /* A plain value (or another reference to the same thing) binds
         * to a (const) reference parameter -- check the referent's type,
         * not the reference wrapper itself. Deliberately one-directional:
         * a REFERENCE-typed argument isn't accepted for a plain VALUE
         * parameter here (real C++ would still need to actually copy it,
         * which is exactly the overload-resolution question a value
         * parameter, not this reference-binding shortcut, should
         * settle) -- best-effort, matching this project's own
         * established "miss a case rather than guess wrong" philosophy,
         * scoped to the one real, confirmed gap (a copy constructor
         * failing to resolve at all) rather than modeling every nuance
         * of real C++ overload resolution's reference-binding rules. */
        if (types_equal(p->a, arg_type)) return 1;
        /* A DERIVED-class object also binds to a BASE-class reference
         * parameter (`collidesWith(const Entity& e)` called with a
         * `Bullet`, `Alien`, `Player`, ...) -- real C++'s ordinary
         * polymorphic upcast-on-binding rule, and this project's own
         * single-inheritance struct layout genuinely supports it at
         * runtime (a derived struct's fields are always a valid prefix
         * of its base's, the same guarantee cast_receiver_if_needed's
         * own doc comment in lower.c already relies on elsewhere) --
         * `types_equal` alone can never see this, since it checks
         * literal type-name identity, not the class HIERARCHY between
         * two different names. A real, previously-undiscovered gap:
         * found by a real-world program passing a `Bullet` (an Entity
         * subclass) to `bool collidesWith(const Entity&) const`, which
         * flatly failed to resolve at all ("no matching overload")
         * despite being exactly the kind of call this project's own
         * struct-layout design was already built to support. Reference-
         * only, matching the exact-match case just above and this
         * function's own established one-directional scope -- a BY-
         * VALUE base parameter accepting a derived argument would slice
         * it, a real but separate feature (copying only the base's own
         * prefix of fields) this project doesn't implement anywhere
         * yet, so that case is deliberately left unmatched here rather
         * than guessed at. */
        AstNode *arg_class = type_to_class(arg_type);
        AstNode *param_class = type_to_class(p->a);
        if (arg_class != NULL && param_class != NULL && is_same_or_descendant(arg_class, param_class)) {
            return 1;
        }
        return 0;
    }
    return 0;
}

/* The name-matching/arity/type-matching/diagnostic core shared by every
 * kind of "which overload does this refer to" resolution in this
 * project: an explicit call (resolve_call), a constructor invoked via
 * `new T(args)` (resolve_new_expr), and -- as of this round, moved here
 * from lower.c specifically so it gets the same diagnostics and access-
 * control treatment a regular call gets -- an operator used via natural
 * syntax like `a + b` (resolve_operator_use). `site` is whichever node
 * the resulting CallResolution should be attached to (an AST_CALL, an
 * AST_NEW, or the BinOp/Assign/Unop/Subscript node itself for an
 * operator); `args`/`arg_count` are the actual argument EXPRESSIONS,
 * kept as an explicit array rather than assumed to live in `site->list`
 * because an operator's operands live in `->a`/`->b`, not a list. `name`
 * is used only for diagnostic text. */
/* ---- implicit conversion of call arguments -------------------------------
 *
 * `greet("abc")`, where greet takes a std::string (by value or by const
 * reference): the argument is not an object of the parameter's class but
 * the class can be constructed from it. The object is built in a local
 * declared just before the statement the call is in, and the local is
 * passed instead:
 *
 *     greet("abc");   -->   std::string __v32_conv0("abc");
 *                           greet(__v32_conv0);
 *
 * The call site only queues the declaration (g_conv_pending); the
 * enclosing block (or check_body, for an unbraced `if`/loop body) puts it
 * in place and checks it. A loop's condition or step is evaluated many
 * times and has no "just before" inside the loop, so a conversion there
 * is an error naming the fix.
 */
/* ---- copy construction of objects whose class declares a copy constructor ---------------------------------
 * `T c = a;`, passing `a` to a by-value `T` parameter and `return a;` from a function returning `T` copy the
 * object: in C++ through the copy constructor, here too when the class declares one with a body, or one
 * only declared when the files are linked as objects (a class without one is copied word by word, as before). Only an lvalue is copied (`a`, `s.m`, `v[i]`, `*p`):
 * a temporary (a call's result, `T(1)`) is built in place, as C++17 does. */
static AstNode *user_copy_ctor(AstNode *cls) {
    if (cls == NULL) return NULL;
    AstNode **cands = NULL;
    int count = 0, cap = 0;
    collect_method_candidates(cls, cls->str1, &cands, &count, &cap);
    AstNode *found = NULL;
    for (int i = 0; i < count && found == NULL; i++) {
        AstNode *m = cands[i];
        /* only declared here: when the files are linked as objects its body is in another file */
        int declared = m->kind == AST_FUNC_DECL && !g_c_mode && (g_v32cc_ops || g_target == TARGET_STANDARD);
        if ((m->kind != AST_FUNC_DEF && !declared) || m->list.count < 1 || min_required_args(m) > 1) continue;
        const AstNode *pt = m->list.items[0]->type;
        while (pt != NULL && pt->kind == AST_CONST_TYPE) pt = pt->a;
        if (pt != NULL && pt->kind == AST_REFERENCE_TYPE && type_to_value_class(pt->a) == cls) found = m;
    }
    free(cands);
    return found;
}

static int is_lvalue_object_expr(const AstNode *e) {
    if (e == NULL) return 0;
    switch (e->kind) {
        case AST_IDENT:
            return e->str1 != NULL && strncmp(e->str1, "__v32_", 6) != 0;
        case AST_MEMBER:
        case AST_SUBSCRIPT:
            return 1;
        case AST_UNOP:
            return e->str1 != NULL && strcmp(e->str1, "deref") == 0;
        default:
            return 0;
    }
}

/* The class of `e` when it is an lvalue OBJECT (not a pointer or an array) of a class with a copy constructor
 * of its own, else NULL. */
static AstNode *copyable_object_class(AstNode *e, AstNode *current_class, LocalVarType *locals) {
    if (!is_lvalue_object_expr(e)) return NULL;
    const AstNode *t = infer_expr_type(e, current_class, locals);
    while (t != NULL && (t->kind == AST_CONST_TYPE || t->kind == AST_REFERENCE_TYPE)) t = t->a;
    t = resolve_typedef_chain(t);
    if (t == NULL || t->kind == AST_POINTER_TYPE || t->kind == AST_ARRAY_TYPE) return NULL;
    AstNode *cls = type_to_value_class(t);
    return user_copy_ctor(cls) != NULL ? cls : NULL;
}

static AstList g_conv_pending;
static int g_conv_counter = 0;
static int g_conv_block_depth = 0;   /* inside a function body's block? */
static int g_conv_in_loop_header = 0;

static void convert_call_arguments(AstNode *site, AstNode **args, int arg_count,
                                   AstNode *current_class, LocalVarType *locals) {
    CallResolution *cr = (CallResolution *)site->sema_info;
    if (cr == NULL || cr->resolved_target == NULL || args == NULL) return;
    if (args != site->list.items) return; /* operator operands: matched exactly or not at all */
    AstNode *target = cr->resolved_target;
    for (int i = 0; i < arg_count && i < typed_params(target); i++) {
        AstNode *ptype = target->list.items[i]->type;
        /* an object passed where its class converts itself to the
         * parameter's (non-reference) type: `set_volume(counter)` */
        if (strip_cv_ref(ptype) != NULL &&
            !(ptype->kind == AST_REFERENCE_TYPE || (ptype->kind == AST_CONST_TYPE && ptype->a != NULL &&
                                                   ptype->a->kind == AST_REFERENCE_TYPE)) &&
            apply_conversion_op(&args[i], ptype, 0, current_class, locals))
            continue;
        if (value_class_of(ptype, 1) == NULL) continue;
        AstNode *atype = infer_expr_type(args[i], current_class, locals);
        if (ptype->kind != AST_REFERENCE_TYPE && !(ptype->kind == AST_CONST_TYPE && ptype->a != NULL &&
                                                    ptype->a->kind == AST_REFERENCE_TYPE) &&
            g_conv_block_depth > 0 && !g_conv_in_loop_header) {
            /* a by-value parameter of a class with a copy constructor: the argument is copied through it,
             * into a temporary declared just before the statement (the callee does not destroy its parameter) */
            AstNode *ccls = copyable_object_class(args[i], current_class, locals);
            if (ccls != NULL && ccls == value_class_of(ptype, 1)) {
                char cname[64];
                snprintf(cname, sizeof cname, "__v32_conv%d", g_conv_counter++);
                AstNode *cinit = ast_new(AST_DIRECT_INIT, args[i]->line);
                ast_list_append(&cinit->list, args[i]);
                AstNode *cdecl = ast_new(AST_VAR_DECL, args[i]->line);
                cdecl->str1 = strdup(cname);
                const AstNode *cvt = ptype;
                while (cvt != NULL && cvt->kind == AST_CONST_TYPE) cvt = cvt->a;
                cdecl->type = (AstNode *)cvt;
                cdecl->a = cinit;
                AstNode *cuse = ast_ident(cname, args[i]->line);
                cdecl->file = cinit->file = cuse->file = args[i]->file;
                ast_list_append(&g_conv_pending, cdecl);
                args[i] = cuse;
                continue;
            }
        }
        if (atype == NULL || sema_converting_ctor(ptype, atype) == NULL) continue;
        if (g_conv_block_depth == 0 || g_conv_in_loop_header) {
            sema_error(args[i]->line,
                "this argument needs converting to '%s', which is not supported %s -- "
                "construct the object in a variable first and pass that",
                value_class_of(ptype, 1)->str1,
                g_conv_in_loop_header ? "in a loop's condition or step" : "outside a function body");
            continue;
        }
        const AstNode *vt = ptype;
        while (vt != NULL && (vt->kind == AST_CONST_TYPE || vt->kind == AST_REFERENCE_TYPE)) vt = vt->a;
        char name[64];
        snprintf(name, sizeof name, "__v32_conv%d", g_conv_counter++);
        AstNode *init = ast_new(AST_DIRECT_INIT, args[i]->line);
        ast_list_append(&init->list, args[i]);
        AstNode *decl = ast_new(AST_VAR_DECL, args[i]->line);
        decl->str1 = strdup(name);
        decl->type = (AstNode *)vt;
        decl->a = init;
        AstNode *use = ast_ident(name, args[i]->line);
        decl->file = init->file = use->file = args[i]->file;
        ast_list_append(&g_conv_pending, decl);
        args[i] = use;
    }
}

static void resolve_overload_generic_impl(AstNode *site, const char *name, AstNode **candidates, int count,
                                      AstNode **args, int arg_count,
                                      AstNode *current_class, LocalVarType *locals);

/* The extra arguments of a call through `...` each travel as one word
 * (see rewrite_variadic_calls in cmode.c): an int, char, bool, enum,
 * pointer or float. A float's bits are stored as they are (va_arg(ap,
 * float) reads them back), so the call records which ones are floats. An
 * object cannot be passed this way -- by value it is several words, and
 * C++ leaves passing one through `...` to the implementation. */
static void check_variadic_arguments(AstNode *site, const char *name, AstNode **args, int arg_count,
                                     AstNode *current_class, LocalVarType *locals) {
    CallResolution *cr = (CallResolution *)site->sema_info;
    if (cr == NULL || cr->resolved_target == NULL) return;
    int fixed = sema_va_fixed(cr->resolved_target);
    if (fixed < 0 || site->kind != AST_CALL) return;
    cr->va_fixed = fixed + 1;
    int extra = arg_count - fixed;
    if (extra <= 0) return;
    cr->va_float = calloc((size_t)extra, 1);
    for (int i = 0; i < extra; i++) {
        const AstNode *t = infer_expr_type(args[fixed + i], current_class, locals);
        while (t != NULL && t->kind == AST_CONST_TYPE) t = t->a;
        t = resolve_typedef_chain(t);
        if (t != NULL && t->kind == AST_REFERENCE_TYPE) {
            t = t->a;
            while (t != NULL && t->kind == AST_CONST_TYPE) t = t->a;
            t = resolve_typedef_chain(t);
        }
        if (t == NULL) continue;
        if (t->kind == AST_IDENT && t->str1 != NULL && strcmp(t->str1, "float") == 0)
            cr->va_float[i] = 1;
        else if (value_class_of(t, 1) != NULL)
            sema_error(args[fixed + i]->line,
                       "argument %d of '%s' is an object of class '%s', which cannot be passed "
                       "through `...` -- pass a pointer to it (or, for a std::string, its "
                       "c_str())", fixed + i + 1, name, value_class_of(t, 1)->str1);
    }
}

static void resolve_overload_generic(AstNode *site, const char *name, AstNode **candidates, int count,
                                      AstNode **args, int arg_count,
                                      AstNode *current_class, LocalVarType *locals) {
    resolve_overload_generic_impl(site, name, candidates, count, args, arg_count, current_class, locals);
    convert_call_arguments(site, args, arg_count, current_class, locals);
    check_variadic_arguments(site, name, args, arg_count, current_class, locals);
}

static void resolve_overload_generic_impl(AstNode *site, const char *name, AstNode **candidates, int count,
                                      AstNode **args, int arg_count,
                                      AstNode *current_class, LocalVarType *locals) {
    if (count == 0) {
        free(candidates);
        return; /* nothing named this at all -- not this pass's job to
                    diagnose "no such function", only to resolve overloads
                    among candidates that DO exist by that name */
    }

    if (count == 1) {
        /* Only one candidate exists at all -- no real overload ambiguity
         * to resolve, so this doesn't need every argument's type known.
         * That matters: most calls in an ordinary program aren't
         * overloaded at all, and requiring full argument-type resolution
         * even for those would make this pass far less useful than it
         * should be. Still worth checking arity even here, though --
         * real C++ would reject a call with the wrong number of
         * arguments even when there's only one candidate to consider. */
        /* Default parameter values (AST_PARAM's own `a` slot) widen this
         * from a single exact arity to a RANGE -- anywhere from
         * min_required_args(candidates[0]) (every non-defaulted leading
         * parameter, minimum) up to the full declared parameter count
         * (maximum, every parameter supplied explicitly). A call falling
         * in that range still resolves to this candidate; lower.c's own
         * fill_default_args splices in the missing trailing arguments'
         * default-value expressions later, once this CallResolution
         * exists for it to consult. */
        if (arg_count <= max_args(candidates[0]) && arg_count >= min_required_args(candidates[0])) {
            CallResolution *cr = calloc(1, sizeof(CallResolution));
            cr->resolved_target = candidates[0];
            site->sema_info = cr;
        } else if (sema_va_fixed(candidates[0]) >= 0) {
            sema_error(site->line, "'%s' expects at least %d argument(s), but %d were given",
                       name, min_required_args(candidates[0]), arg_count);
        } else if (min_required_args(candidates[0]) == candidates[0]->list.count) {
            /* No default parameters at all on this candidate -- keep the
             * exact, pre-existing error message unchanged rather than
             * introducing "at least N" phrasing for the overwhelmingly
             * common case that never involves a default value. */
            sema_error(site->line, "'%s' expects %d argument(s), but %d were given",
                       name, candidates[0]->list.count, arg_count);
        } else {
            sema_error(site->line, "'%s' expects between %d and %d argument(s), but %d were given",
                       name, min_required_args(candidates[0]), candidates[0]->list.count, arg_count);
        }

/*
        if (arity_match_count == 1) {
            CallResolution *cr = calloc(1, sizeof(CallResolution));
            cr->resolved_target = arity_match;
            site->sema_info = cr;
        } else if (arity_match_count == 0) {
            sema_error(site->line, "no matching overload of '%s' for this call", name);
        } else {
            sema_error(site->line,
                "cannot resolve overloaded call to '%s': %d candidates match by "
                "arity but an argument's type is unknown",
                name, arity_match_count);
        }
        */
        free(candidates);
        return;
    }

    /* Genuinely overloaded: need every argument's type resolved to
     * confidently pick among candidates. */
    AstNode **arg_types = calloc((size_t)arg_count, sizeof(AstNode *));
    int all_known = 1;
    for (int i = 0; i < arg_count; i++) {
        arg_types[i] = infer_expr_type(args[i], current_class, locals);
        if (arg_types[i] == NULL) all_known = 0;
    }

    if (!all_known) {
        /* Best-effort fallback, NEW: even without every argument's type,
         * ARITY alone may leave exactly one viable candidate (a 2-arg
         * call against Vec2() and Vec2(int, int) has only one possible
         * match). Resolving on unique arity is not a guess -- it's the
         * same certainty the single-candidate branch above already
         * accepts. */
        AstNode *arity_match = NULL;
        int arity_match_count = 0;
        for (int i = 0; i < count; i++) {
            if (arg_count <= max_args(candidates[i]) &&
                arg_count >= min_required_args(candidates[i])) {
                arity_match = candidates[i];
                arity_match_count++;
            }
        }
        if (arity_match_count > 1) {
            /* Second narrowing step: the arguments whose types ARE known
             * still rule candidates out. `v32::minimum(rand(), 10)` has
             * an unknown first argument (rand() is a pass-through C call
             * sema has no prototype for) but a known `int` second one,
             * which only minimum(int, int) accepts. A candidate survives
             * only if every KNOWN argument matches its parameter; an
             * unknown argument rules nothing out. Exactly one survivor is
             * as certain as the unique-arity case above -- every other
             * candidate was excluded by a type sema actually knows. This
             * is what makes overloaded v32:: wrappers usable with SDK
             * #define constants and C API call results as arguments. */
            AstNode *typed_match = NULL;
            int typed_match_count = 0;
            for (int pass = 0; pass < 5 && typed_match_count == 0; pass++) {
            g_enum_promotes = pass < 4 ? pass : 3; /* exact types, promotions, conversions, user conversions */
            for (int i = 0; i < count; i++) {
                if (!(arg_count <= max_args(candidates[i]) &&
                      arg_count >= min_required_args(candidates[i]))) continue;
                if ((sema_va_fixed(candidates[i]) >= 0) != (pass == 4)) continue; /* `...` last */
                int viable = 1;
                for (int j = 0; j < arg_count && j < typed_params(candidates[i]) && viable; j++) {
                    if (arg_types[j] == NULL) continue;
                    if (!type_matches_param(candidates[i]->list.items[j]->type, arg_types[j]))
                        viable = 0;
                }
                if (viable) {
                    typed_match = candidates[i];
                    typed_match_count++;
                }
            }
            }
            g_enum_promotes = 0;
            if (typed_match_count == 1) {
                arity_match = typed_match;
                arity_match_count = 1;
            }
        }
        if (arity_match_count > 1) {
            /* Third narrowing step (20261222): an argument of unknown type comes
             * from C (a pass-through header's constant, enumerator or call), and C
             * cannot make an object of a v32c++ class, so a candidate that takes a
             * class there (by value or by reference) is ruled out. `a.move( D_UP )`
             * beside move(int) and move(const Vec2 &) is then move(int); int beside
             * float stays ambiguous, as before. */
            AstNode *scalar_match = NULL;
            int scalar_match_count = 0;
            g_enum_promotes = 3;
            for (int i = 0; i < count; i++) {
                if (!(arg_count <= max_args(candidates[i]) &&
                      arg_count >= min_required_args(candidates[i]))) continue;
                int viable = 1;
                for (int j = 0; j < arg_count && j < typed_params(candidates[i]) && viable; j++) {
                    const AstNode *pt = candidates[i]->list.items[j]->type;
                    if (arg_types[j] != NULL) {
                        if (!type_matches_param(pt, arg_types[j])) viable = 0;
                        continue;
                    }
                    while (pt != NULL && (pt->kind == AST_CONST_TYPE || pt->kind == AST_REFERENCE_TYPE))
                        pt = pt->a;
                    pt = resolve_typedef_chain(pt);
                    if (pt != NULL && value_class_of(pt, 1) != NULL) viable = 0;
                }
                if (viable) {
                    scalar_match = candidates[i];
                    scalar_match_count++;
                }
            }
            g_enum_promotes = 0;
            if (scalar_match_count == 1) {
                arity_match = scalar_match;
                arity_match_count = 1;
            }
        }
        if (arity_match_count == 1) {
            CallResolution *cr = calloc(1, sizeof(CallResolution));
            cr->resolved_target = arity_match;
            site->sema_info = cr;
        } else if (arity_match_count == 0) {
            sema_error(site->line, "no matching overload of '%s' for this call", name);
        } else {
            sema_error(site->line,
                "cannot resolve overloaded call to '%s': %d candidates match by "
                "arity but an argument's type is unknown (a pass-through C "
                "call or #define constant?) -- store it in a typed local "
                "first, e.g. `int v = rand();`",
                name, arity_match_count);
        }
        free(arg_types);
        free(candidates);
        return;
    }

    AstNode *match = NULL;
    int match_count = 0;
    /* Pass 3 is for variadic candidates alone: as in C++, matching
     * through `...` ranks below every other conversion. */
    for (int pass = 0; pass < 5 && match_count == 0; pass++) {
    g_enum_promotes = pass < 4 ? pass : 3;   /* exact types, promotions, conversions, user conversions */
    for (int i = 0; i < count; i++) {
        AstNode *cand = candidates[i];
        if ((sema_va_fixed(cand) >= 0) != (pass == 4)) continue;
        /* Same widened-arity-range check as the single-candidate branch
         * above (see min_required_args's own doc comment) -- a
         * candidate with trailing default parameters can match a call
         * supplying FEWER arguments than it declares. Only the first
         * `arg_count` parameters are actually type-checked below
         * (`arg_types` itself only has `arg_count` entries -- a
         * defaulted, omitted trailing parameter has no supplied
         * argument to compare against, or a type to even need
         * comparing: its own default expression is what will fill it
         * in later, unconditionally, not something overload resolution
         * needs to weigh in on). */
        if (arg_count > max_args(cand) || arg_count < min_required_args(cand)) continue;
        int ok = 1;
        for (int j = 0; j < arg_count && j < typed_params(cand); j++) {
            if (!type_matches_param(cand->list.items[j]->type, arg_types[j])) { ok = 0; break; }
        }
        if (ok) { match = cand; match_count++; }
    }
    }
    g_enum_promotes = 0;

    if (match_count == 1) {
        CallResolution *cr = calloc(1, sizeof(CallResolution));
        cr->resolved_target = match;
        site->sema_info = cr;
    } else if (match_count == 0) {
        if (0) for (int i = 0; i < arg_count; i++) { const AstNode *t = arg_types[i]; fprintf(stderr, "argexpr kind=%d s1=%s s2=%s\n", (int)args[i]->kind, args[i]->str1 ? args[i]->str1 : "?", args[i]->str2 ? args[i]->str2 : "?"); fprintf(stderr, "arg %d kind=%d name=%s; a=%d %s line %d\n", i, t ? (int)t->kind : -1, t && t->str1 ? t->str1 : "?", t && t->a ? (int)t->a->kind : -1, t && t->a && t->a->str1 ? t->a->str1 : "?", args[i]->line); }
        sema_error(site->line, "no matching overload of '%s' for this call", name);
    } else {
        sema_error(site->line, "call to '%s' is ambiguous between %d matching overloads", name, match_count);
    }

    free(arg_types);
    free(candidates);
}

/* A call whose callee is an OBJECT, not a function: `f(1)` with
 * `Adder f;`, `mFilter(x)` on a member, `table[i](x)`, `(*p)(x)`. If the
 * object's class declares operator(), the call means `f.operator()(1)`,
 * so the callee is rewritten into exactly that member access -- after
 * which the call is an ordinary method call for every later phase
 * (overload resolution below, this-injection, finalize_call, receiver
 * address-taking, virtual dispatch for a virtual operator()).
 *
 * A local, parameter, member or global of that name wins over a free
 * function of the same name, as in C++: lookup_ident_expr_type only
 * answers for variables. A pointer to an object is NOT a function
 * object (`p(1)` is ill-formed C++ too); only the object itself, a
 * reference to it, or an expression yielding one is. */
static void rewrite_functor_call(AstNode *call, AstNode *current_class, LocalVarType *locals) {
    AstNode *callee = call->a;
    if (callee == NULL) return;
    if (callee->kind == AST_MEMBER && callee->str2 != NULL) {
        /* `obj.method(...)` names a method: leave it, unless the name is
         * really a DATA member whose class has operator(). */
        AstNode *obj_class = resolve_expr_class(callee->a, current_class, locals);
        if (obj_class == NULL) return;
        AstNode **c = NULL;
        int cc = 0, ccap = 0;
        collect_method_candidates(obj_class, callee->str2, &c, &cc, &ccap);
        free(c);
        if (cc > 0) return;
    } else if (callee->kind == AST_IDENT) {
        if (lookup_ident_expr_type(callee->str1, current_class, locals, NULL) == NULL) return;
    } else if (callee->kind != AST_SUBSCRIPT && callee->kind != AST_UNOP &&
               callee->kind != AST_CALL && callee->kind != AST_QUALIFIED_ID) {
        return;
    }
    const AstNode *t = infer_expr_type(callee, current_class, locals);
    while (t != NULL && t->kind == AST_CONST_TYPE) t = t->a;
    t = resolve_typedef_chain(t);
    if (t == NULL || t->kind == AST_POINTER_TYPE || t->kind == AST_ARRAY_TYPE ||
        t->kind == AST_FUNC_PTR_TYPE) return;
    AstNode *cls = resolve_expr_class(callee, current_class, locals);
    if (cls == NULL) return;
    AstNode **cands = NULL;
    int count = 0, cap = 0;
    collect_method_candidates(cls, "operator()", &cands, &count, &cap);
    free(cands);
    if (count == 0) {
        sema_error(call->line, "an object of class '%s' is called like a function, "
                   "but '%s' has no operator()", cls->str1, cls->str1);
        return;
    }
    AstNode *mem = ast_new(AST_MEMBER, call->line);
    mem->file = call->file;
    mem->str1 = strdup(".");
    mem->str2 = strdup("operator()");
    mem->a = callee;
    call->a = mem;
}

static void resolve_call(AstNode *call, AstNode *current_class, LocalVarType *locals) {
    rewrite_functor_call(call, current_class, locals);
    const AstNode *callee = call->a;
    if (callee == NULL) return;

    const char *name;
    AstNode **candidates = NULL;
    int count = 0, cap = 0;

    if (callee->kind == AST_MEMBER) {
        AstNode *obj_class = resolve_expr_class(callee->a, current_class, locals);
        if (obj_class == NULL) return; /* can't enumerate candidates without knowing the object's class */
        name = callee->str2;
        collect_method_candidates(obj_class, name, &candidates, &count, &cap);
    } else if (callee->kind == AST_IDENT) {
        name = callee->str1;
        if (current_class != NULL) {
            collect_method_candidates(current_class, name, &candidates, &count, &cap);
        }
        if (count == 0) {
            /* Real C++ lookup order: member functions (just tried above)
             * take precedence over free functions of the same name when
             * called unqualified from inside a method. */
            collect_free_function_candidates(name, &candidates, &count, &cap);
        }
    } else if (callee->kind == AST_QUALIFIED_ID) {
        /* A namespace-qualified free-function call (v32::draw(...)).
         * Only functions declared in the qualifier's namespace are
         * candidates (resolved relative to the calling namespace first
         * -- see "namespace-aware free-function lookup"), with no
         * member-function fallback: a qualifier means the caller
         * deliberately reached past the enclosing class's scope. */
        name = callee->list.items[callee->list.count - 1]->str1;
        if (callee->list.count >= 2 && current_class != NULL && callee->ival != 1) {
            /* `Base::f(x)` inside a member of Base or of a class derived from it: the base's own f, called
             * non-virtually on `this` (the AST_MEMBER's ival 1 tells lower.c not to dispatch through the vtable) */
            AstNode *qc = find_class(callee->list.items[callee->list.count - 2]->str1);
            if (qc != NULL && is_same_or_descendant(current_class, qc)) {
                collect_method_candidates(qc, name, &candidates, &count, &cap);
                if (count > 0) {
                    AstNode *mem = ast_new(AST_MEMBER, call->line);
                    mem->file = call->file;
                    mem->str1 = strdup("->");
                    mem->str2 = strdup(name);
                    mem->a = ast_new(AST_THIS, call->line);
                    mem->ival = 1;
                    call->a = mem;
                    resolve_overload_generic(call, name, candidates, count, call->list.items, call->list.count,
                                             current_class, locals);
                    return;
                }
                free(candidates);
                candidates = NULL;
                count = cap = 0;
            }
        }
        collect_qualified_free_function_candidates(callee, &candidates, &count, &cap);
        if (count == 0) {
            /* An UNqualified call with no candidates is normal -- it's a
             * pass-through call into a C header (select_texture, ...) and
             * resolves downstream. A QUALIFIED one can never be that: C
             * functions don't live in namespaces. Emitting it anyway would
             * print just the final name, silently binding to whatever
             * file-scope function (or C API function) shares it. */
            char *qual = sema_qualifier_of(callee);
            /* `::print_at(...)`: a rooted, one-component name no program function matches is a C or SDK
             * function (or an unqualified call written with its scope), which resolves downstream as such */
            if (callee->ival == 1 && callee->list.count == 1) {
                free(qual);
                free(candidates);
                return;
            }
            /* ... unless it names a function POINTER variable of that
             * namespace (`n::handler(3)`): a call through it, which the
             * variable's C name (lower.c phase 0c) turns into a plain
             * call of a pointer. */
            if (resolve_global_var(name, qual) != NULL) {
                free(qual);
                free(candidates);
                return;
            }
            sema_error(call->line, "no function '%s' is declared in namespace '%s'",
                       name, qual[0] == ':' ? qual + 2 : qual);
            free(qual);
            free(candidates);
            return;
        }
    } else {
        return; /* other callee shapes (e.g. a call through a computed
                    function pointer) not handled */
    }

    resolve_overload_generic(call, name, candidates, count, call->list.items, call->list.count,
                              current_class, locals);
}

/* Resolves which constructor overload a `new T(args)` expression refers
 * to -- a constructor is exactly a same-named ("ClassName") member of
 * the class being allocated, so collect_method_candidates already finds
 * these correctly (constructors are stored in ClassLayout.methods like
 * any other method). Reuses the exact same matching/diagnostic core a
 * regular call uses, so an arity/type mismatch here gets the same
 * "no matching overload" treatment, not a silent fallback to whatever a
 * lowering-time placeholder might guess. If `T` has no declared
 * constructor at all (count == 0), this is silently a no-op -- not this
 * pass's job to diagnose "no such constructor"; an implicitly
 * default-constructible type is a perfectly ordinary case. */
/* `new T[n]{a, b, ...}`: what the elements and the rest of the array need. */
static void check_list_new(AstNode *n) {
    if (n->b->list.count > 0) {
        sema_error(n->line, "a list-initialized array new is not supported here (inside a class's default "
                            "member initializer?): write the `new T[n]{...}` in a function body");
        return;
    }
    /* `new T*[n]{p, q}`: the elements are pointers (type_to_class sees through them) */
    const AstNode *elem_t = resolve_typedef_chain(n->type);
    AstNode *cls = (elem_t != NULL && elem_t->kind == AST_POINTER_TYPE) ? NULL : type_to_class(n->type);
    if (cls == NULL) {
        /* a union takes a list too (`new U[2]{ {1}, {2.5f} }`: its first member) */
        const AstNode *ct = canonical_type(n->type);
        if (ct != NULL && ct->kind == AST_IDENT && ct->str1 != NULL)
            for (EnumRegEntry *u = g_union_registry; u != NULL; u = u->next)
                if (u->name != NULL && strcmp(u->name, ct->str1) == 0) return;
        for (int i = 0; i < n->list.count; i++)
            if (n->list.items[i]->kind == AST_INIT_LIST)
                sema_error(n->line, "`new %s[n]{...}`: an element of a scalar type takes a value, not a list in braces",
                           n->type != NULL && n->type->kind == AST_IDENT ? n->type->str1 : "T");
        return;
    }
    AstNode **ctors = NULL;
    int nctors = 0, cctors = 0;
    collect_method_candidates(cls, cls->str1, &ctors, &nctors, &cctors);
    if (nctors == 0) {
        /* no constructor: an aggregate takes `{1, 2}` / `T(1, 2)` for its members; a class with a base, a
         * virtual function, a destructor or default member initializers is not one (aggregate_members, lower.c) */
        int aggregate = cls->str2 == NULL;
        for (int i = 0; aggregate && i < cls->list.count; i++) {
            const AstNode *m = cls->list.items[i];
            if (m == NULL) continue;
            if (m->kind == AST_VAR_DECL && m->a != NULL) aggregate = 0;
            else if ((m->kind == AST_FUNC_DECL || m->kind == AST_FUNC_DEF) &&
                     (m->ival || (m->str1 != NULL && m->str1[0] == '~'))) aggregate = 0;
        }
        if (!aggregate)
            for (int i = 0; i < n->list.count; i++)
                if (n->list.items[i]->kind == AST_INIT_LIST)
                    sema_error(n->line, "`new %s[n]{...}`: class '%s' is not an aggregate (it has a base, a virtual "
                                        "function, a destructor or default member initializers), so an element "
                                        "cannot be built from a list in braces", cls->str1, cls->str1);
        free(ctors);
        return;
    }
    int has_default = 0;
    for (int i = 0; i < nctors; i++) {
        int all_defaulted = 1;
        for (int p = 0; p < ctors[i]->list.count; p++)
            if (ctors[i]->list.items[p]->a == NULL) { all_defaulted = 0; break; }
        if (all_defaulted) has_default = 1;
    }
    free(ctors);
    int exact = n->a != NULL && n->a->kind == AST_INT_LIT && n->a->ival <= n->list.count;   /* no element is left over */
    if (!has_default && !exact)
        sema_error(n->line, "`new %s[n]{...}`: the elements after the list are default-constructed, but class '%s' "
                            "has no default constructor", cls->str1, cls->str1);
}

static void resolve_new_expr(AstNode *new_node, AstNode *current_class, LocalVarType *locals) {
    AstNode *cls = type_to_class(new_node->type);
    if (cls == NULL) return; /* not a registered class at all */

    AstNode **candidates = NULL;
    int count = 0, cap = 0;
    collect_method_candidates(cls, cls->str1, &candidates, &count, &cap);

    resolve_overload_generic(new_node, cls->str1, candidates, count,
                              new_node->list.items, new_node->list.count, current_class, locals);
}

/* Resolves `func`'s own member-initializer list (func->c, an
 * AST_MEMBER_INIT_LIST -- NULL if none was written at all, the ordinary
 * case for every method that isn't a constructor written with one).
 *
 * A member-initializer list on anything OTHER than a constructor (an
 * ordinary method, a destructor) is itself an error -- real C++ rejects
 * this too, and the parser doesn't (see AST_MEMBER_INIT's own doc
 * comment in ast.h for why that split exists).
 *
 * Each entry's own str1 is checked against, in order:
 *   1. The class's own DIRECT base class's name -- base-class delegation.
 *      Resolved against the base's own constructor overloads through the
 *      exact same resolve_overload_generic core resolve_call/
 *      resolve_new_expr both already go through, attaching a
 *      CallResolution* to the AST_MEMBER_INIT node's own sema_info
 *      exactly like those two attach one to their own site node --
 *      lower.c's phase 8b reads this.
 *   2. An actual, declared data member's own name. If that member's own
 *      type is a BARE class type (not a pointer/reference TO one --
 *      `Foo x;`, not `Foo *x;`/`Foo &x;`, which are ordinary pointer/
 *      reference values needing no constructor call at all), this is
 *      "not yet supported" -- a class-typed member's own constructor
 *      invocation is real, separate complexity this project doesn't
 *      support anywhere yet, not something to fold into this round.
 *      Otherwise (a primitive, or a pointer/reference TO a class),
 *      requires exactly one argument (matching real C++'s own
 *      direct-initialization rule for a non-class member -- `: x(a, b)`
 *      for a plain `int x` isn't legal C++ either) and marks the entry
 *      resolved via `entry->ival = 1` -- a lighter-weight marker than a
 *      CallResolution, deliberately: there's no overload to resolve for
 *      a primitive assignment, just a name and one argument expression,
 *      both already on the node. lower.c's own new phase reads this
 *      flag directly, distinguishing a resolved member-field entry
 *      (ival == 1, sema_info == NULL) from a resolved base-class
 *      delegation (ival == 0, sema_info != NULL) from anything
 *      unresolved (neither set).
 *   3. Anything else -- "not a base class or member" error.
 * A name matching BOTH (unusual, but syntactically legal C++ -- a data
 * member that happens to share its own base class's name) is treated as
 * base-class delegation, checked first -- matching real C++'s own rule
 * that a member-initializer-list entry naming a direct base is ALWAYS
 * base-class initialization, never a member with the same name. */
static void check_node(AstNode *n, AstNode *current_class, LocalVarType **locals);

static void resolve_member_init_list(AstNode *func, AstNode *current_class, LocalVarType *locals) {
    if (func->c == NULL) return; /* no ": ..." was written -- ordinary case */

    if (current_class == NULL || strcmp(func->str1, current_class->str1) != 0) {
        sema_error(func->c->line, "a member-initializer list is only allowed on a constructor");
        return;
    }

    ClassLayout *layout = (ClassLayout *)current_class->sema_info;
    AstNode *base_class = (layout != NULL) ? layout->base_class_decl : NULL;

    /* Detect a duplicate name (the same field or base named more than
     * once in one list) BEFORE the main resolution loop below -- real
     * C++ treats this as ill-formed (a hard compile error: "multiple
     * initializations given for X"), not something to silently accept
     * and let whichever entry lower.c's own phase 8a happens to find
     * first quietly win. Reported once per duplicate OCCURRENCE (the
     * second, third, ... time a name repeats), each at its own line --
     * `: x(a), x(b), x(c)` gets two errors, one for the second x and
     * one for the third, not just one. Doesn't skip resolving a
     * duplicate entry afterward -- the diagnostic was the missing
     * piece, not the resolution itself, which was already harmless
     * (just silent) before this check existed. */
    for (int i = 0; i < func->c->list.count; i++) {
        for (int j = 0; j < i; j++) {
            if (strcmp(func->c->list.items[i]->str1, func->c->list.items[j]->str1) == 0) {
                sema_error(func->c->list.items[i]->line,
                           "'%s' is initialized more than once in this constructor's initializer list",
                           func->c->list.items[i]->str1);
                break;
            }
        }
    }

    for (int i = 0; i < func->c->list.count; i++) {
        AstNode *entry = func->c->list.items[i];

        if (base_class != NULL && strcmp(entry->str1, base_class->str1) == 0) {
            AstNode **candidates = NULL;
            int count = 0, cap = 0;
            collect_method_candidates(base_class, base_class->str1, &candidates, &count, &cap);
            resolve_overload_generic(entry, base_class->str1, candidates, count,
                                      entry->list.items, entry->list.count, current_class, locals);
            continue;
        }

        AstNode *member_field = NULL;
        if (layout != NULL) {
            for (int j = 0; j < layout->data_members.count; j++) {
                if (strcmp(layout->data_members.items[j]->str1, entry->str1) == 0) {
                    member_field = layout->data_members.items[j];
                    break;
                }
            }
        }

        if (member_field != NULL) {
            const AstNode *resolved_type = resolve_typedef_chain(member_field->type);
            while (resolved_type != NULL && resolved_type->kind == AST_CONST_TYPE) resolved_type = resolved_type->a;
            if (resolved_type != NULL && resolved_type->kind == AST_ARRAY_TYPE) {
                /* `: m{ {1}, Counter(2) }` on an array member of class type: the entry's
                 * items are the brace list of its elements, already turned into in-place
                 * constructor calls (AST_DIRECT_INIT with the element class as type) by
                 * ast.c. Each is resolved like `Counter c(1);`; lower.c builds the elements
                 * in place (ival = 3). */
                const AstNode *et = resolved_type;
                while (et != NULL && (et->kind == AST_ARRAY_TYPE || et->kind == AST_CONST_TYPE)) et = et->a;
                if (et != NULL) et = resolve_typedef_chain(et);
                AstNode *ec = (et != NULL && et->kind == AST_IDENT) ? find_class(et->str1) : NULL;
                AstNode **ctors = NULL;
                int nctors = 0, cctors = 0;
                if (ec != NULL) collect_method_candidates(ec, ec->str1, &ctors, &nctors, &cctors);
                if (ec == NULL || nctors == 0) {
                    sema_error(entry->line, "'%s' is an array: a list of values can only initialize an array "
                                            "of objects whose class has a constructor", entry->str1);
                    continue;
                }
                LocalVarType *scope = locals;
                for (int k = 0; k < entry->list.count; k++) check_node(entry->list.items[k], current_class, &scope);
                entry->ival = 3;
                continue;
            }
            /* the member's type may be namespace-qualified (`: ch(0)` on a `v::Channel ch;`) */
            AstNode *member_class_of_type =
                (resolved_type != NULL && (resolved_type->kind == AST_IDENT || resolved_type->kind == AST_QUALIFIED_ID))
                    ? type_to_class(resolved_type) : NULL;
            int is_bare_class_type = (member_class_of_type != NULL);
            if (is_bare_class_type) {
                /* `: mVel(vx, vy)` -- a member that is itself an object:
                 * its constructor is chosen from the arguments exactly as
                 * the base class's is just above, and lower.c calls it on
                 * `&this->member` in place of the default construction
                 * the member would otherwise get. ival = 2 tells this
                 * entry apart from the base-class one (both carry a
                 * CallResolution). */
                AstNode *member_class = member_class_of_type;
                AstNode **candidates = NULL;
                int count = 0, cap = 0;
                collect_method_candidates(member_class, member_class->str1, &candidates, &count, &cap);
                if (entry->list.count == 1) {
                    /* `: name(who)` with `who` an object of the member's own class and no copy constructor
                     * declared: the member is copied as a whole, as C++'s implicit copy constructor does */
                    const AstNode *at = infer_expr_type(entry->list.items[0], current_class, locals);
                    while (at != NULL && (at->kind == AST_REFERENCE_TYPE || at->kind == AST_CONST_TYPE)) at = at->a;
                    AstNode *ac = (at != NULL && at->kind != AST_POINTER_TYPE && at->kind != AST_ARRAY_TYPE)
                                  ? type_to_class(at) : NULL;
                    int has_copy = 0;
                    for (int c = 0; c < count; c++) {
                        if (candidates[c]->list.count < 1) continue;
                        const AstNode *pt = candidates[c]->list.items[0]->type;
                        while (pt != NULL && pt->kind == AST_CONST_TYPE) pt = pt->a;
                        if (pt != NULL && pt->kind == AST_REFERENCE_TYPE && type_to_class(pt->a) == member_class &&
                            min_required_args(candidates[c]) <= 1) has_copy = 1;
                    }
                    if (ac != NULL && ac == member_class && !has_copy) {
                        free(candidates);
                        entry->ival = 1;
                        continue;
                    }
                }
                if (count == 0 && entry->list.count > 0) {
                    /* `: p{1, 2}` on a class with no constructor: its members, in order (list-initialization of
                     * an aggregate; the rest is zero). lower.c builds it (ival = 4). */
                    LocalVarType *scope = locals;
                    for (int k = 0; k < entry->list.count; k++) check_node(entry->list.items[k], current_class, &scope);
                    entry->ival = 4;
                    continue;
                }
                resolve_overload_generic(entry, member_class->str1, candidates, count,
                                          entry->list.items, entry->list.count, current_class, locals);
                entry->ival = 2;
            } else if (entry->list.count > 1) {
                /* (no argument at all, `: w{}` / `: w()`, is the zero of the type) */
                sema_error(entry->line, "member initializer for '%s' takes exactly one argument",
                           entry->str1);
            } else {
                entry->ival = 1; /* resolved: a valid, single-argument primitive
                    member-field initializer -- see this function's own doc
                    comment above for what this flag means to lower.c */
            }
        } else {
            sema_error(entry->line, "'%s' is not a base class or member of '%s'",
                       entry->str1, current_class->str1);
        }
    }
}

static const char *binop_operator_name(const char *op) {
    static const char *const ops[] = { "+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>",
        "==", "!=", "<", ">", "<=", ">=", "&&", "||", ",", NULL };
    static const char *const names[] = { "operator+", "operator-", "operator*", "operator/", "operator%",
        "operator&", "operator|", "operator^", "operator<<", "operator>>",
        "operator==", "operator!=", "operator<", "operator>", "operator<=", "operator>=",
        "operator&&", "operator||", "operator,", NULL };
    for (int i = 0; ops[i] != NULL; i++)
        if (strcmp(op, ops[i]) == 0) return names[i];
    return NULL;
}

static const char *assign_operator_name(const char *op) {
    static const char *const ops[] = { "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", NULL };
    static const char *const names[] = { "operator=", "operator+=", "operator-=", "operator*=", "operator/=",
        "operator%=", "operator&=", "operator|=", "operator^=", "operator<<=", "operator>>=", NULL };
    for (int i = 0; ops[i] != NULL; i++)
        if (strcmp(op, ops[i]) == 0) return names[i];
    return NULL;
}

static const char *unop_operator_name(const char *op) {
    /* "addr" (`&x`) is never overloadable here (declaring a unary
     * operator& is an error); "arrow" is the node sema itself builds for
     * `p->m` through an operator->. */
    if (strcmp(op, "neg") == 0) return "operator-";
    if (strcmp(op, "+") == 0) return "operator+";
    if (strcmp(op, "~") == 0) return "operator~";
    if (strcmp(op, "deref") == 0) return "operator*";
    if (strcmp(op, "arrow") == 0) return "operator->";
    if (strcmp(op, "!") == 0) return "operator!";
    if (strcmp(op, "pre++") == 0 || strcmp(op, "post++") == 0) return "operator++";
    if (strcmp(op, "pre--") == 0 || strcmp(op, "post--") == 0) return "operator--";
    return NULL;
}

/* The free functions named `op_name` that the operands (1 or 2 of them) can be passed to: an
 * operator declared for some OTHER class (std::string's `operator==(const char *, const string &)`,
 * say) must not capture `a == b` on unrelated objects just because it is the only free
 * operator== in the program. Returns the count; the caller frees *out. */
static int free_operator_candidates(const char *op_name, AstNode **args, int argc, AstNode *current_class,
                                    LocalVarType *locals, AstNode ***out) {
    *out = NULL;
    int total = 0;
    /* pass 0: the ordinary lookup (this scope outwards, usings); pass 1: every namespace -- the
     * stand-in for argument-dependent lookup (`a % b` on objects of a::M finds a::operator%).
     * Classes are known by their bare names, and the parameter types must match the operands
     * anyway, so an operator of an unrelated namespace cannot capture the expression. */
    for (int pass = 0; pass < 2 && total == 0; pass++) {
        int count = 0, cap = 0;
        free(*out);
        *out = NULL;
        if (pass == 0) collect_free_function_candidates(op_name, out, &count, &cap);
        else collect_free_in_ns(op_name, NULL, out, &count, &cap);
        int kept = 0;
        g_enum_promotes = 2;
        for (int i = 0; i < count; i++) {
            AstNode *cand = (*out)[i];
            int ok = (cand->list.count == argc);
            for (int j = 0; ok && j < argc; j++) {
                AstNode *at = infer_expr_type(args[j], current_class, locals);
                if (at != NULL && !type_matches_param(cand->list.items[j]->type, at)) ok = 0;
            }
            if (ok) (*out)[kept++] = cand;
        }
        g_enum_promotes = 0;
        total = kept;
    }
    return total;
}

/* The operators v32c++ learned to overload after the first set (+ - * / == != < > <= >= = += -= *= /= ! [] () ++ --). */
/* Resolves natural operator syntax (`a + b`, `a == b`, `v[i]`) against a
 * class's declared `operatorX` overloads -- MOVED HERE from lower.c this
 * round specifically so it gets the same treatment a regular call
 * already gets: a genuine mismatch is now a real sema_error() (not
 * silently left as a plain built-in operation the way lowering-time
 * resolution had to, having no diagnostic mechanism reachable from
 * there), and a resolved MEMBER operator now goes through
 * check_member_access() exactly like an explicit member call would --
 * closing an access-control gap that existed for as long as operator
 * resolution has existed in this project.
 *
 * Member operators take precedence over a free-function operator of the
 * same name, matching how collect_method_candidates/resolve_call already
 * treat member-vs-free precedence for an ordinary unqualified call: if
 * `obj_class` declares ANY overload of `op_name` at all, resolution
 * commits to that candidate set and reports "no matching overload" on a
 * mismatch rather than silently falling through to check for a
 * free-function version too. This project doesn't implement argument-
 * dependent lookup, so that's a reasoned simplification, not an
 * oversight -- and it's the more diagnostic-friendly choice besides.
 *
 * `lhs_or_operand` is never itself counted as an explicit argument: for
 * a member match it's the implicit receiver (like `this`); only for the
 * free-function fallback does it become arg[0], since a free function
 * has no implicit receiver at all. */
static void resolve_operator_use(AstNode *node, const char *op_name, AstNode *lhs_or_operand,
                                  AstNode *rhs_or_null, AstNode *current_class, LocalVarType *locals) {
    if (op_name == NULL) return;
    /* `*this` is the built-in dereference of the `this` pointer, never the
     * class's own unary operator* (an iterator's `return *this;` in its
     * operator++ called its operator* until 20261224). */
    if (node->kind == AST_UNOP && node->str1 != NULL && strcmp(node->str1, "deref") == 0 &&
        lhs_or_operand != NULL && lhs_or_operand->kind == AST_THIS) return;

    AstNode *obj_class = resolve_expr_class(lhs_or_operand, current_class, locals);
    /* `*this == o`, `*this << x` inside a member: infer_expr_type gives `this` its class (not a
     * pointer), so a dereference of it has no type; the object is the current class. (Until
     * 20261222 only the operators added for 20261124 had this, and `*this == o` came out as a C
     * struct comparison.) */
    if (obj_class == NULL && lhs_or_operand->kind == AST_UNOP && lhs_or_operand->str1 != NULL &&
        strcmp(lhs_or_operand->str1, "deref") == 0 && lhs_or_operand->a != NULL &&
        lhs_or_operand->a->kind == AST_THIS && current_class != NULL)
        obj_class = current_class;
    /* A POINTER to an object (or an array of objects) is not an object:
     * `p[0]`, `p == q`, `p + 1` on a `std::string *` are the built-in
     * pointer operations, never the class's own operator[], ==, +.
     * resolve_expr_class answers with the class for both, so the
     * operand's type decides. */
    int rhs_is_pointer = 0;
    {
        const AstNode *lt = infer_expr_type(lhs_or_operand, current_class, locals);
        while (lt != NULL && lt->kind == AST_CONST_TYPE) lt = lt->a;
        lt = resolve_typedef_chain(lt);
        if (lt != NULL && (lt->kind == AST_POINTER_TYPE || lt->kind == AST_ARRAY_TYPE)) obj_class = NULL;
        if (rhs_or_null != NULL) {
            const AstNode *rt = infer_expr_type(rhs_or_null, current_class, locals);
            while (rt != NULL && rt->kind == AST_CONST_TYPE) rt = rt->a;
            rt = resolve_typedef_chain(rt);
            rhs_is_pointer = (rt != NULL && (rt->kind == AST_POINTER_TYPE || rt->kind == AST_ARRAY_TYPE));
            if (rhs_or_null->kind == AST_UNOP && rhs_or_null->str1 != NULL &&
                strcmp(rhs_or_null->str1, "addr") == 0) rhs_is_pointer = 1; /* `this != &other` */
        }
        if (lhs_or_operand->kind == AST_UNOP && lhs_or_operand->str1 != NULL &&
            strcmp(lhs_or_operand->str1, "addr") == 0) obj_class = NULL;
    }
    /* Not class-typed on the left. If the RIGHT operand is an object
     * (`"x" + name`, `"quit" == command`), a free operator taking the
     * class second may still apply -- only a free one: there is no
     * object on the left to have members. Otherwise this is a plain
     * built-in operation on primitives and there is nothing to resolve. */
    if (obj_class == NULL &&
        (rhs_or_null == NULL || rhs_is_pointer ||
         resolve_expr_class(rhs_or_null, current_class, locals) == NULL)) return;

    AstNode *member_args[1];
    int member_arg_count = 0;
    if (rhs_or_null != NULL) member_args[member_arg_count++] = rhs_or_null;

    AstNode **member_candidates = NULL;
    int member_count = 0, member_cap = 0;
    if (obj_class != NULL)
        collect_method_candidates(obj_class, op_name, &member_candidates, &member_count, &member_cap);
    /* The unary `+`, `~`, `*` and `->`: only a member with no parameter is a
     * unary form (`a * b`'s operator* is the binary one, and `*p` on a class
     * that has only that is the built-in dereference). */
    int strict_unary = (rhs_or_null == NULL && node->kind == AST_UNOP &&
                        (strcmp(op_name, "operator~") == 0 || strcmp(op_name, "operator*") == 0 ||
                         strcmp(op_name, "operator->") == 0 || strcmp(op_name, "operator+") == 0));
    if (strict_unary) {
        int kept = 0;
        for (int i = 0; i < member_count; i++)
            if (member_candidates[i]->list.count == 0) member_candidates[kept++] = member_candidates[i];
        member_count = kept;
    }

    /* Member operators take precedence, but when none of them can take the
     * operand and a free operator can (`out << pair` with a member
     * `operator<<(int)` and a free `operator<<(Out &, const Pair &)`), the
     * free one is the match, as in C++ where both are candidates. */
    if (member_count > 0 && member_arg_count == 1) {
        int member_ok = 0;
        const AstNode *at = infer_expr_type(member_args[0], current_class, locals);
        g_enum_promotes = 2;
        for (int i = 0; i < member_count && !member_ok; i++) {
            AstNode *cand = member_candidates[i];
            if (cand->list.count != 1 || at == NULL || type_matches_param(cand->list.items[0]->type, at))
                member_ok = 1;
        }
        g_enum_promotes = 0;
        if (!member_ok) {
            AstNode *fa[2] = { lhs_or_operand, rhs_or_null };
            AstNode **fc = NULL;
            int fcount = free_operator_candidates(op_name, fa, 2, current_class, locals, &fc);
            free(fc);
            if (fcount > 0) member_count = 0;   /* take the free path below */
        }
    }

    if (member_count > 0) {
        resolve_overload_generic(node, op_name, member_candidates, member_count,
                                  member_args, member_arg_count, current_class, locals);
        CallResolution *cr = (CallResolution *)node->sema_info;
        if (cr != NULL && cr->resolved_target != NULL) {
            cr->is_member = 1;
            AstNode *owner = NULL;
            find_member_in_hierarchy(obj_class, op_name, &owner); /* just to
                recover `owner`; name-hiding guarantees this is the same
                class collect_method_candidates already committed to */
            check_member_access(node->line, op_name, cr->resolved_target, owner, current_class);
        }
        return; /* a member overload exists by this name at all -- commit
            to that candidate set, same precedence rule resolve_call uses */
    }

    /* No member operator at all -- fall back to a free-function one. */
    AstNode *free_args[2];
    int free_arg_count = 0;
    free_args[free_arg_count++] = lhs_or_operand;
    if (rhs_or_null != NULL) free_args[free_arg_count++] = rhs_or_null;

    AstNode **free_candidates = NULL;
    int free_count = free_operator_candidates(op_name, free_args, free_arg_count, current_class, locals,
                                              &free_candidates);

    if (free_count == 0) {
        free(free_candidates);
        return; /* no operator overload declared anywhere applicable at
            all -- leave this as a plain built-in operation */
    }

    resolve_overload_generic(node, op_name, free_candidates, free_count,
                              free_args, free_arg_count, current_class, locals);
    if (node->sema_info != NULL) {
        ((CallResolution *)node->sema_info)->is_member = 0;
    }
}

/* Tracks whether check_node's own walk is currently inside a loop body,
 * for break/continue validity checking -- real C++/C both reject either
 * appearing outside a loop, and the generated C would fail to compile
 * on this exact point too if this project let one through. File-local,
 * not threaded through check_node's own parameter list or exposed via
 * driver.h -- this walk is single-threaded and strictly depth-first, so
 * a global incremented/decremented around a loop body's own recursive
 * call is sufficient and far simpler than threading a new parameter
 * through every existing call site in this function. */
static int g_sema_loop_depth = 0;
static int g_sema_switch_depth = 0; /* same "global, incremented/decremented
    around the relevant body" approach as g_sema_loop_depth, tracked
    separately since `break` is valid inside EITHER a loop or a switch
    (whichever is innermost) while `continue` is valid ONLY inside a
    loop -- a single shared counter couldn't distinguish the two. */

/* Unwraps the expression's inferred type through const/pointer/reference
 * layers; returns the AST_IDENT of the base if that base is a
 * native-registered name, NULL otherwise (including when the type is
 * unknown -- same "nothing to check" stance as everything else here). */
static AstNode *native_base_of(const AstNode *expr,
                               AstNode *current_class,
                               LocalVarType *locals)
{
    const AstNode *t = infer_expr_type(expr, current_class, locals);
    while (t != NULL &&
           (t->kind == AST_POINTER_TYPE ||
            t->kind == AST_REFERENCE_TYPE ||
            t->kind == AST_CONST_TYPE)) {
        t = t->a;
    }
    if (t == NULL || t->kind != AST_IDENT || t->str1 == NULL) return NULL;
    return typedef_registry_is_native(t->str1) ? (AstNode *)t : NULL;
}

static void warn_no_effect(const AstNode *stmt, const AstNode *current_class, LocalVarType *locals)
{
    const AstNode *e = stmt->a;
    if (e == NULL || e->kind != AST_BINOP || e->str1 == NULL || e->a == NULL || e->b == NULL) return;
    static const char *const pure[] = { "*", "/", "%", "+", "-", "==", "!=", "<", ">", "<=", ">=", "&&", "||", NULL };
    int is_pure = 0;
    for (int i = 0; pure[i] != NULL; i++)
        if (strcmp(e->str1, pure[i]) == 0) is_pure = 1;
    if (!is_pure) return;
    if (e->a->kind != AST_IDENT || e->a->str1 == NULL) return;
    if (e->b->kind != AST_IDENT && e->b->kind != AST_INT_LIT) return;
    if (resolve_expr_class(e->a, (AstNode *)current_class, locals) != NULL) return;   /* maybe an operator */
    if (strcmp(e->str1, "*") == 0 && e->b->kind == AST_IDENT && find_local(locals, e->a->str1) == NULL)
        sema_warning("no-effect", stmt->line,
            "`%s * %s;` has no effect: if '%s' was meant as a type, v32c++ does not know it "
            "(the SDK headers not found? see $V32CXX_SDK_INCLUDE, or declare it `native %s;`)",
            e->a->str1, e->b->str1, e->a->str1, e->a->str1);
    else
        sema_warning("no-effect", stmt->line, "statement `%s %s ...;` has no effect", e->a->str1, e->str1);
}

static void check_node(AstNode *n, AstNode *current_class, LocalVarType **locals);

/* ---- auto ----------------------------------------------------------------
 *
 * `auto x = expr;` declares x with the type of expr. As in C++, a plain
 * `auto` drops a reference and a top-level const (`auto e = *it;` is a
 * copy), `auto &` / `const auto &` bind a reference, and `auto *` asks
 * for a pointer. Only a local variable with an initializer can be auto.
 */
static int type_has_auto(const AstNode *t) {
    while (t != NULL && (t->kind == AST_CONST_TYPE || t->kind == AST_REFERENCE_TYPE ||
                         t->kind == AST_POINTER_TYPE)) t = t->a;
    return t != NULL && t->kind == AST_IDENT && t->str1 != NULL && strcmp(t->str1, "auto") == 0;
}

/* `declared` with its `auto` replaced by `deduced`; NULL if they don't fit. */
static AstNode *substitute_auto(const AstNode *declared, AstNode *deduced, int line) {
    if (declared->kind == AST_IDENT) return deduced;
    if (declared->kind == AST_POINTER_TYPE) {
        while (deduced != NULL && deduced->kind == AST_CONST_TYPE) deduced = deduced->a;
        if (deduced == NULL || deduced->kind != AST_POINTER_TYPE) return NULL;
        AstNode *inner = substitute_auto(declared->a, deduced->a, line);
        return inner != NULL ? ast_wrap_pointer(inner, line) : NULL;
    }
    AstNode *inner = substitute_auto(declared->a, deduced, line);
    if (inner == NULL) return NULL;
    if (declared->kind == AST_REFERENCE_TYPE) return ast_wrap_reference(inner, line);
    if (inner->kind == AST_CONST_TYPE) return inner; /* const auto, already const */
    AstNode *c = ast_new(AST_CONST_TYPE, line);
    c->a = inner;
    return c;
}

static void deduce_auto(AstNode *decl, AstNode *current_class, LocalVarType *locals) {
    AstNode *fallback = ast_ident("int", decl->line); /* after an error: keep going */
    if (decl->a == NULL || decl->a->kind == AST_DIRECT_INIT || decl->a->kind == AST_INIT_LIST) {
        sema_error(decl->line, "'auto %s' needs an initializer of the form `= expression` "
                               "to take its type from", decl->str1);
        decl->type = fallback;
        return;
    }
    AstNode *t = infer_expr_type(decl->a, current_class, locals);
    int by_reference = 0;
    for (const AstNode *d = decl->type; d != NULL && d->kind != AST_IDENT; d = d->a)
        if (d->kind == AST_REFERENCE_TYPE) by_reference = 1;
    if (t != NULL && t->kind == AST_REFERENCE_TYPE) t = t->a;
    if (t != NULL && t->kind == AST_POINTER_TYPE && t->a != NULL && t->a->kind == AST_REFERENCE_TYPE) {
        /* `&foes[0]`, where operator[] returns a reference: the address
         * of what the reference names, not of the reference. */
        t = ast_wrap_pointer(t->a->a, decl->line);
    }
    if (!by_reference)
        while (t != NULL && t->kind == AST_CONST_TYPE) t = t->a; /* a copy is not const */
    if (t != NULL && t->kind == AST_ARRAY_TYPE && !by_reference) t = ast_wrap_pointer(t->a, decl->line);
    AstNode *result = (t != NULL) ? substitute_auto(decl->type, t, decl->line) : NULL;
    if (result == NULL) {
        sema_error(decl->line, "cannot work out the type of 'auto %s' from its initializer -- "
                               "write the type out", decl->str1);
        result = fallback;
    }
    decl->type = result;
}

/* A binary operation no operator overload took: an object operand whose
 * class converts itself converts to the other operand's (non-class) type,
 * or to its one arithmetic type; `&&` / `||` convert both to bool. */
static void convert_binop_operands(AstNode *n, AstNode *current_class, LocalVarType *locals) {
    if (n->str1 == NULL) return;
    if (strcmp(n->str1, "&&") == 0 || strcmp(n->str1, "||") == 0) {
        convert_condition(&n->a, current_class, locals);
        convert_condition(&n->b, current_class, locals);
        return;
    }
    static AstNode *int_type = NULL;
    if (int_type == NULL) int_type = ast_ident("int", 0);
    const AstNode *lt = infer_expr_type(n->a, current_class, locals);
    const AstNode *rt = infer_expr_type(n->b, current_class, locals);
    int lc = (value_class_of(lt, 1) != NULL), rc = (value_class_of(rt, 1) != NULL);
    if (lc) apply_conversion_op(&n->a, (!rc && rt != NULL) ? rt : int_type, 0, current_class, locals);
    if (rc) apply_conversion_op(&n->b, (!lc && lt != NULL) ? lt : int_type, 0, current_class, locals);
}

/* `a = b;` between two objects of one class that declares operator= only
 * for OTHER right-hand types (std::string has `= const char *` and
 * `= char`): the implicit copy assignment, a plain copy of the object.
 * Without this the declared operators would be the only candidates and
 * none would match. */
static int is_plain_copy_assignment(AstNode *n, AstNode *current_class, LocalVarType *locals) {
    if (n->str1 == NULL || strcmp(n->str1, "=") != 0) return 0;
    AstNode *lc = value_class_of(infer_expr_type(n->a, current_class, locals), 1);
    if (lc == NULL || lc != value_class_of(infer_expr_type(n->b, current_class, locals), 1)) return 0;
    ClassLayout *layout = (ClassLayout *)lc->sema_info;
    if (layout == NULL) return 0;
    for (int i = 0; i < layout->methods.count; i++) {
        AstNode *m = layout->methods.items[i];
        if (m->str1 == NULL || strcmp(m->str1, "operator=") != 0 || m->list.count != 1) continue;
        if (value_class_of(m->list.items[0]->type, 1) == lc) return 0; /* its own copy assignment */
    }
    return 1;
}

/* Checks the body of an `if` or a loop. A body written without braces
 * that needs a conversion object (see convert_call_arguments) is given
 * braces, so the object is built inside the body -- each time round, and
 * only when the body runs. */
static void check_body(AstNode **slot, AstNode *current_class, LocalVarType **locals) {
    AstNode *body = *slot;
    if (body == NULL) return;
    if (body->kind == AST_BLOCK) { check_node(body, current_class, locals); return; }
    AstNode *block = ast_new(AST_BLOCK, body->line);
    block->file = body->file;
    ast_list_append(&block->list, body);
    check_node(block, current_class, locals);
    if (block->list.count > 1) *slot = block; /* otherwise leave the tree as written */
}

static void check_node(AstNode *n, AstNode *current_class, LocalVarType **locals) {
    if (n == NULL) return;
    if (n->file != NULL) g_sema_file = n->file;
    switch (n->kind) {
        case AST_BLOCK:
            g_conv_block_depth++;
            for (int i = 0; i < n->list.count; i++) {
                int mark = g_conv_pending.count;
                check_node(n->list.items[i], current_class, locals);
                int added = g_conv_pending.count - mark;
                if (added > 0) {
                    /* conversion objects this statement asked for (see
                     * convert_call_arguments): declared just before it */
                    AstList out = ast_list_new();
                    for (int k = 0; k < i; k++) ast_list_append(&out, n->list.items[k]);
                    for (int k = 0; k < added; k++) ast_list_append(&out, g_conv_pending.items[mark + k]);
                    for (int k = i; k < n->list.count; k++) ast_list_append(&out, n->list.items[k]);
                    g_conv_pending.count = mark;
                    n->list = out;
                    for (int k = 0; k < added; k++) check_node(n->list.items[i + k], current_class, locals);
                    i += added;
                }
            }
            g_conv_block_depth--;
            break;
        case AST_IF:
            check_node(n->a, current_class, locals);
            convert_condition(&n->a, current_class, *locals);
            check_body(&n->b, current_class, locals);
            check_body(&n->c, current_class, locals);
            break;
        case AST_LABEL:
            /* The labeled statement itself (n->a) needs exactly the
             * same walk any other statement in this position would --
             * a label is transparent to everything this function
             * checks (break/continue validity, loop depth, variable
             * declarations, call resolution, ...), it just marks a
             * jump target on top of an otherwise ordinary statement. */
            check_node(n->a, current_class, locals);
            break;
        case AST_WHILE:
            g_conv_in_loop_header++;
            check_node(n->a, current_class, locals);
            convert_condition(&n->a, current_class, *locals);
            g_conv_in_loop_header--;
            g_sema_loop_depth++;
            check_body(&n->b, current_class, locals);
            g_sema_loop_depth--;
            break;
        case AST_FOR:
            check_node(n->a, current_class, locals);
            g_conv_in_loop_header++;
            check_node(n->b, current_class, locals);
            convert_condition(&n->b, current_class, *locals);
            check_node(n->c, current_class, locals);
            g_conv_in_loop_header--;
            g_sema_loop_depth++;
            check_body(&n->d, current_class, locals);
            g_sema_loop_depth--;
            break;
        case AST_SWITCH:
            /* Only g_sema_switch_depth changes -- g_sema_loop_depth is
             * deliberately left untouched, so `continue` inside this
             * switch's own body still resolves against whatever loop
             * (if any) already encloses the switch, exactly real C's
             * own rule (continue always means "the nearest enclosing
             * LOOP", never a switch, even when a switch is closer). */
            check_node(n->a, current_class, locals); /* discriminant */
            g_sema_switch_depth++;
            for (int i = 0; i < n->list.count; i++) check_node(n->list.items[i], current_class, locals);
            g_sema_switch_depth--;
            break;
        case AST_CASE:
            check_node(n->a, current_class, locals); /* case value expr */
            break;
        case AST_DEFAULT:
            break; /* no fields -- a bare label */
        case AST_ASM:
            /* Nothing to do: an asm body is opaque string literals --
             * no `this`, member references, or references to rewrite.
             * Passed through to codegen.c verbatim. */
            break;
        case AST_BREAK:
            /* Valid inside EITHER a loop or a switch, whichever is
             * innermost -- real C's own rule. (Which one it actually
             * exits, for the purposes of lower.c's own destructor-
             * invocation phase, is a SEPARATE question that phase
             * answers itself via its own break_boundary/loop_boundary
             * distinction -- this check only needs to know "is break
             * legal here at all", not "which construct does it target".) */
            if (g_sema_loop_depth == 0 && g_sema_switch_depth == 0) {
                sema_error(n->line, "'break' statement not within a loop or switch");
            }
            break;
        case AST_CONTINUE:
            /* Loop-only, unlike AST_BREAK above -- a switch alone (with
             * no enclosing loop) does NOT make continue valid, matching
             * real C exactly. */
            if (g_sema_loop_depth == 0) {
                sema_error(n->line, "'continue' statement not within a loop");
            }
            break;
        case AST_RETURN: {
            check_node(n->a, current_class, locals);
            /* `return value;` in a function that returns void is an error in
             * C++ -- and would otherwise be lowered to a variable of type
             * void ("variables of type void cannot be instanced" from the
             * Vircon32 compiler, pointing into the generated C). The one
             * leniency: `main`, which Vircon32 wants as `void main()` while a
             * C++ programmer's habit is `return 0;`; the value is dropped. */
            if (n->a != NULL && g_current_function_being_checked != NULL &&
                (g_current_function_being_checked->type == NULL ||
                 (g_current_function_being_checked->type->kind == AST_IDENT &&
                  g_current_function_being_checked->type->str1 != NULL &&
                  strcmp(g_current_function_being_checked->type->str1, "void") == 0))) {
                if (current_class == NULL && g_current_function_being_checked->str1 != NULL &&
                    strcmp(g_current_function_being_checked->str1, "main") == 0) {
                    AstNode *value = n->a;
                    n->a = NULL;
                    if (value->kind != AST_INT_LIT && value->kind != AST_IDENT) {
                        /* keep its side effects: { value; return; } */
                        AstNode *stmt = ast_new(AST_EXPR_STMT, n->line);
                        stmt->a = value;
                        stmt->file = n->file;
                        AstNode *ret = ast_new(AST_RETURN, n->line);
                        ret->file = n->file;
                        n->kind = AST_BLOCK;
                        n->list = ast_list_new();
                        ast_list_append(&n->list, stmt);
                        ast_list_append(&n->list, ret);
                    }
                    break;
                }
                sema_error(n->line, "'return' with a value, in function '%s' returning void",
                           g_current_function_being_checked->str1 != NULL
                               ? g_current_function_being_checked->str1 : "?");
                break;
            }
            /* `return counter;` from a function returning int: through
             * the class's conversion operator */
            if (n->a != NULL && g_current_function_being_checked != NULL &&
                value_class_of(g_current_function_being_checked->type, 1) == NULL)
                apply_conversion_op(&n->a, g_current_function_being_checked->type, 0,
                                    current_class, *locals);
            /* `return "abc";` from a function that returns an object by
             * value: build the object from the value, then return it --
             *     { std::string __v32_conv0("abc"); return __v32_conv0; }
             * The statement becomes that block in place. */
            AstNode *func = g_current_function_being_checked;
            if (n->a != NULL && func != NULL && value_class_of(func->type, 0) != NULL &&
                sema_converting_ctor(func->type, infer_expr_type(n->a, current_class, *locals)) != NULL) {
                static int conv_counter = 0;
                char name[64];
                snprintf(name, sizeof name, "__v32_conv%d", conv_counter++);
                AstNode *init = ast_new(AST_DIRECT_INIT, n->line);
                ast_list_append(&init->list, n->a);
                AstNode *decl = ast_new(AST_VAR_DECL, n->line);
                decl->str1 = strdup(name);
                decl->type = func->type;
                decl->a = init;
                AstNode *ret = ast_new(AST_RETURN, n->line);
                ret->a = ast_ident(name, n->line);
                decl->file = init->file = ret->file = ret->a->file = n->file;
                n->kind = AST_BLOCK;
                n->a = NULL;
                n->list = ast_list_new();
                ast_list_append(&n->list, decl);
                ast_list_append(&n->list, ret);
                check_node(n, current_class, locals);
            } else if (n->a != NULL && func != NULL && value_class_of(func->type, 0) != NULL &&
                       func->type->kind != AST_REFERENCE_TYPE &&
                       copyable_object_class(n->a, current_class, *locals) == value_class_of(func->type, 0)) {
                /* `return t;` of an object whose class has a copy constructor: the returned object is a copy,
                 *     { T __v32_retcpy0(t); return __v32_retcpy0; }
                 * (the copy is the caller's object: lower.c does not destroy it here) */
                static int retcpy_counter = 0;
                char name[64];
                snprintf(name, sizeof name, "__v32_retcpy%d", retcpy_counter++);
                AstNode *init = ast_new(AST_DIRECT_INIT, n->line);
                ast_list_append(&init->list, n->a);
                AstNode *decl = ast_new(AST_VAR_DECL, n->line);
                decl->str1 = strdup(name);
                decl->type = func->type;
                decl->a = init;
                AstNode *ret = ast_new(AST_RETURN, n->line);
                ret->a = ast_ident(name, n->line);
                decl->file = init->file = ret->file = ret->a->file = n->file;
                n->kind = AST_BLOCK;
                n->a = NULL;
                n->list = ast_list_new();
                ast_list_append(&n->list, decl);
                ast_list_append(&n->list, ret);
                check_node(n, current_class, locals);
            }
            break;
        }
        case AST_EXPR_STMT:
            check_node(n->a, current_class, locals);
            warn_no_effect(n, current_class, *locals);
            break;
        case AST_DELETE:
            check_node(n->a, current_class, locals);
            break;
        case AST_CAST:
            /* Recursion into n->a added here specifically for a USER-
             * WRITTEN cast ("(int)someFunc()") -- lowering-synthesized
             * casts (an implicit upcast, a receiver cast) never reach
             * check_node at all, since they're inserted after sema.c
             * has already finished running; only a cast parsed directly
             * from source does, and its own inner expression can
             * contain anything an ordinary expression can, including a
             * call that needs its own resolution the same as it would
             * anywhere else.
             *
             * ival==1 marks a cast that was specifically written as
             * `dynamic_cast<T>(...)` (see cpp_cast_kw in parser.y) --
             * warned about here, not rejected: this project transpiles
             * it as a bare, ordinary cast (see AST_CAST's own doc
             * comment in ast.h), which is NOT what real dynamic_cast
             * actually promises (a runtime type check, requiring RTTI
             * this project has never supported, by design). One
             * warning per occurrence, not deduplicated -- matches how
             * sema_error already reports every occurrence of a real
             * error, not just the first. */
            if (n->ival == 1) {
                sema_warning("dynamic-cast", n->line,
                             "'dynamic_cast' is accepted but not truly implemented -- "
                             "no runtime type check is performed (this project has no "
                             "RTTI); it transpiles as an ordinary cast, identical to "
                             "'static_cast' here");
            }
            check_node(n->a, current_class, locals);
            /* `(int)counter`, `static_cast<bool>(handle)`, `float(counter)` */
            if (n->type != NULL && value_class_of(n->type, 1) == NULL)
                apply_conversion_op(&n->a, n->type, 0, current_class, *locals);
            break;
        case AST_SIZEOF:
            /* Only one of type/a is ever set (see AST_SIZEOF's own doc
             * comment in ast.h) -- the type-taking form (`sizeof(int)`)
             * has nothing to recurse into at all; only the expression-
             * taking form (`sizeof(someFunc())`) can contain a call or
             * other construct needing its own resolution. check_node's
             * own NULL guard (same as every other recursive walker in
             * this file) makes an explicit `if (n->a != NULL)` check
             * here unnecessary -- calling it with a NULL a is already
             * a safe no-op. */
            /* sizeof(X) for a native X has no answer this transpiler can
             * vouch for (the layout is in a header it never reads); the
             * pointer form, sizeof(X*), is always one word and passes. */
            check_native_pointer_only(n->type, n->line);
            check_node(n->a, current_class, locals);
            break;
        case AST_VAR_DECL: {
            check_native_pointer_only(n->type, n->line);
            if (n->a != NULL && n->a->kind == AST_DIRECT_INIT) {
                /* `Shape shape(7);` -- the AST_DIRECT_INIT marker doesn't
                 * carry its own type from the parser (it's built before
                 * this VarDecl's own type is in scope -- see var_decl's
                 * new production in parser.y), so this is the one place
                 * that fills it in: exactly this VarDecl's own declared
                 * type, the class whose constructor overloads the
                 * argument list needs to be resolved against. Filled in
                 * BEFORE check_node recurses into it, since
                 * resolve_new_expr (reused unchanged here -- it only
                 * ever reads node->type/node->list, never node->kind, so
                 * it doesn't care that this is an AST_DIRECT_INIT rather
                 * than the AST_NEW it was originally written for) needs
                 * this->type already set to look up the class. */
                n->a->type = n->type;
            }
            check_node(n->a, current_class, locals); /* initializer, if any */
            if (type_has_auto(n->type)) deduce_auto(n, current_class, *locals);
            /* `int n = counter;` -- through the class's conversion operator */
            if (n->a != NULL && n->a->kind != AST_DIRECT_INIT && n->a->kind != AST_INIT_LIST &&
                value_class_of(n->type, 1) == NULL) {
                const AstNode *vt = n->type;
                while (vt != NULL && vt->kind == AST_CONST_TYPE) vt = vt->a;
                if (vt == NULL || vt->kind != AST_REFERENCE_TYPE)
                    apply_conversion_op(&n->a, n->type, 0, current_class, *locals);
            }
            /* `std::string name = "abc";` -- an object initialized from a
             * value that is not an object of its class is constructed
             * FROM that value: the same as `std::string name("abc");`. */
            if (n->a != NULL && n->a->kind != AST_DIRECT_INIT && n->a->kind != AST_INIT_LIST &&
                value_class_of(n->type, 0) != NULL &&
                sema_converting_ctor(n->type, infer_expr_type(n->a, current_class, *locals)) != NULL) {
                AstNode *init = ast_new(AST_DIRECT_INIT, n->a->line);
                init->file = n->a->file;
                ast_list_append(&init->list, n->a);
                init->type = n->type;
                n->a = init;
                resolve_new_expr(init, current_class, *locals);
            }
            /* `T c = a;` with a copy constructor declared: the same as `T c(a);` */
            if (n->a != NULL && n->a->kind != AST_DIRECT_INIT && n->a->kind != AST_INIT_LIST &&
                value_class_of(n->type, 0) != NULL && n->str1 != NULL && strncmp(n->str1, "__v32_", 6) != 0) {
                AstNode *ccls = copyable_object_class(n->a, current_class, *locals);
                if (ccls != NULL && ccls == value_class_of(n->type, 0)) {
                    AstNode *init = ast_new(AST_DIRECT_INIT, n->a->line);
                    init->file = n->a->file;
                    ast_list_append(&init->list, n->a);
                    init->type = n->type;
                    n->a = init;
                    resolve_new_expr(init, current_class, *locals);
                }
            }
            LocalVarType *lv = calloc(1, sizeof(LocalVarType)); /* calloc: zero-inits was_reference too */
            lv->name = n->str1;
            lv->type = n->type;
            lv->next = *locals;
            *locals = lv;
            break;
        }
        case AST_BINOP:
            check_node(n->a, current_class, locals);
            check_node(n->b, current_class, locals);
            resolve_operator_use(n, binop_operator_name(n->str1), n->a, n->b, current_class, *locals);
            if (n->sema_info == NULL) convert_binop_operands(n, current_class, *locals);
            break;
        case AST_ASSIGN:
            check_node(n->a, current_class, locals);
            check_node(n->b, current_class, locals);
            if (is_plain_copy_assignment(n, current_class, *locals)) break;
            resolve_operator_use(n, assign_operator_name(n->str1), n->a, n->b, current_class, *locals);
            /* `n = counter;`, `total += counter;` into a non-class lvalue */
            if (n->sema_info == NULL && value_class_of(infer_expr_type(n->a, current_class, *locals), 1) == NULL) {
                const AstNode *lt = infer_expr_type(n->a, current_class, *locals);
                if (lt != NULL) apply_conversion_op(&n->b, lt, 0, current_class, *locals);
            }
            break;
        case AST_SUBSCRIPT:
            check_node(n->a, current_class, locals);
            check_node(n->b, current_class, locals);
            resolve_operator_use(n, "operator[]", n->a, n->b, current_class, *locals);
            if (n->sema_info == NULL) { /* `table[counter]` */
                static AstNode *int_type = NULL;
                if (int_type == NULL) int_type = ast_ident("int", 0);
                apply_conversion_op(&n->b, int_type, 0, current_class, *locals);
            }
            break;
        case AST_UNOP:
            check_node(n->a, current_class, locals);
            if (n->str1 != NULL && (strcmp(n->str1, "post++") == 0 || strcmp(n->str1, "post--") == 0)) {
                /* Postfix ++/-- on an object is `operator++(int)`: C++
                 * tells it from prefix by a dummy int argument, so pass
                 * one. Kept in n->b for lowering to pass along too, and
                 * dropped again if nothing resolved (a built-in x++). */
                AstNode *dummy = ast_new(AST_INT_LIT, n->line);
                dummy->file = n->file;
                dummy->ival = 0;
                n->b = dummy;
                resolve_operator_use(n, unop_operator_name(n->str1), n->a, n->b, current_class, *locals);
                CallResolution *pcr = (CallResolution *)n->sema_info;
                if (pcr == NULL || pcr->resolved_target == NULL) n->b = NULL;
            } else {
                resolve_operator_use(n, unop_operator_name(n->str1), n->a, NULL, current_class, *locals);
                if (n->sema_info == NULL && n->str1 != NULL) {
                    if (strcmp(n->str1, "!") == 0) convert_condition(&n->a, current_class, *locals);
                    else if (strcmp(n->str1, "neg") == 0 || strcmp(n->str1, "+") == 0 ||
                             strcmp(n->str1, "~") == 0) {
                        static AstNode *int_type = NULL;
                        if (int_type == NULL) int_type = ast_ident("int", 0);
                        apply_conversion_op(&n->a, int_type, 0, current_class, *locals);
                    }
                }
            }
            break;
        case AST_TERNARY:
            /* No resolve_operator_use call -- the ternary operator isn't
             * in this project's own overloadable set at all (matching
             * "&&"/"||", never in binop_operator_name's own list
             * either), so it's always a plain, built-in construct, not
             * something to check against a class's own operator
             * overloads. All three children walked, unlike AST_CAST's
             * single child -- a ternary's condition, true-branch, and
             * false-branch can each independently contain a call or
             * other construct needing its own resolution. */
            check_node(n->a, current_class, locals);
            convert_condition(&n->a, current_class, *locals);
            check_node(n->b, current_class, locals);
            check_node(n->c, current_class, locals);
            break;
        case AST_NEW:
            for (int i = 0; i < n->list.count; i++) check_node(n->list.items[i], current_class, locals);
            check_node(n->a, current_class, locals); /* array-new's own size expression, if any (NULL otherwise) */
            if (n->b != NULL) {
                /* `new T[n]{...}`: ast.c moved the elements (AST_DIRECT_INIT, resolved just
                 * above like `T x(args);`, or plain values) to the node's own list; they are
                 * not arguments of a constructor of T itself */
                check_list_new(n);
                break;
            }
            resolve_new_expr(n, current_class, *locals);
            break;
        case AST_DIRECT_INIT:
            /* `Shape shape(7);` -- see this node kind's own doc comment
             * in ast.h. `type` was already filled in by the enclosing
             * AST_VAR_DECL case just above (this node never appears
             * anywhere else, so there's no other caller to fill it in
             * for). resolve_new_expr is reused completely unchanged --
             * it resolves a constructor overload from a `type`+`list`
             * pair and attaches a CallResolution to `sema_info`,
             * exactly what's needed here too, and it never inspects
             * `node->kind` at all. */
            for (int i = 0; i < n->list.count; i++) check_node(n->list.items[i], current_class, locals);
            resolve_new_expr(n, current_class, *locals);
            break;
        case AST_INIT_LIST:
            /* `= {1, 2, 3}` -- each value needs the same checking any
             * other expression gets (a value could itself be a call, an
             * operator use, a member access, etc). No length-checking
             * against the array's own declared size happens here or
             * anywhere else yet -- see parser.y's own doc comment on
             * opt_array_initializer for that gap. */
            for (int i = 0; i < n->list.count; i++) check_node(n->list.items[i], current_class, locals);
            break;
        case AST_COMPOUND_LIT:
            check_node(n->a, current_class, locals);
            break;
        case AST_DESIG_INIT:
            /* `[i] = v` / `.f = v`: only the value is an expression (the
             * designators are an index already folded by the parser, or a
             * member name lower.c resolves against the declared type) */
            check_node(n->a, current_class, locals);
            break;
        case AST_IDENT: {
            /* A bare name that resolves to an INHERITED member (not a
             * local/param, which would shadow it) is an implicit
             * this->member access, and needs the same legality check an
             * explicit one would get -- this is what catches a derived
             * class quietly reading/writing a base class's private data
             * by name alone. */
            if (current_class != NULL && find_local(*locals, n->str1) == NULL) {
                AstNode *owner = NULL;
                AstNode *member = find_member_in_hierarchy(current_class, n->str1, &owner);
                if (member != NULL) {
                    check_member_access(n->line, n->str1, member, owner, current_class);
                }
            }
            break;
        }
        case AST_MEMBER:
            check_node(n->a, current_class, locals); /* the object -- catches chains like a.b.c */
            /* `p->m` where p is an object whose class has operator->: C++ reads it as
             * (p.operator->())->m, again for as long as the result is such an object.
             * Each step is an AST_UNOP "arrow" resolved like any unary operator. */
            while (n->str1 != NULL && strcmp(n->str1, "->") == 0) {
                AstNode *vc = value_class_of(infer_expr_type(n->a, current_class, *locals), 1);
                if (vc == NULL) break;
                AstNode *owner = NULL;
                if (find_member_in_hierarchy(vc, "operator->", &owner) == NULL) break;
                AstNode *arrow = ast_new(AST_UNOP, n->line);
                arrow->file = n->file;
                arrow->str1 = strdup("arrow");
                arrow->a = n->a;
                resolve_operator_use(arrow, "operator->", arrow->a, NULL, current_class, *locals);
                if (arrow->sema_info == NULL) break;
                n->a = arrow;
            }
            {
                AstNode *obj_class = resolve_expr_class(n->a, current_class, *locals);
                if (obj_class != NULL) {
                    AstNode *owner = NULL;
                    AstNode *member = find_member_in_hierarchy(obj_class, n->str2, &owner);
                    /* member == NULL means we resolved the object's class
                     * but not this specific member name -- not this
                     * pass's job to diagnose "no such member", only
                     * access legality for ones it DID find. */
                    if (member != NULL) {
                        check_member_access(n->line, n->str2, member, owner, current_class);
                    }
                } else {
                    /* obj_class == NULL covers BOTH a genuinely unresolvable
                     * base (unknown type -- not this pass's job, same as the
                     * "no such member" note above) AND a native-typed base,
                     * which this pass DOES own an opinion about: the base's
                     * layout lives in a C header this transpiler never parses,
                     * so the member name is uncheckable here, and emitting it
                     * silently would push any field-name error (or typo) onto
                     * the downstream C compiler, far from this line. */
                    const AstNode *core = native_base_of(n->a, current_class, *locals);
                    if (core != NULL) {
                        sema_error(n->line,
                            "member access on native type '%s' is not supported: "
                            "its layout is defined in a C header this transpiler "
                            "does not parse (pass the pointer to a C function instead)",
                            core->str1);
                    }
                }
            }
            break;
        case AST_CALL:
            check_node(n->a, current_class, locals); /* callee -- if AST_MEMBER, already checked above */
            for (int i = 0; i < n->list.count; i++) check_node(n->list.items[i], current_class, locals);
            /* Post-order: children (including any nested calls used as
             * arguments) are fully processed above before this call
             * itself attempts resolution. */
            resolve_call(n, current_class, *locals);
            break;
        default:
            /* Literals, AST_THIS, AST_QUALIFIED_ID, AST_DELETE's own
             * operand (already handled via the AST_DELETE case above,
             * which shares AST_RETURN/AST_EXPR_STMT's single-child
             * recursion), AST_TYPEDEF_DECL, AST_ACCESS_SPEC, ... --
             * nothing to check or recurse into. */
            break;
    }
}

/* Checks whether `func` (a constructor) needs an IMPLICIT base-class
 * constructor call -- real C++'s own rule: a derived class's
 * constructor that does NOT explicitly delegate to its base (no
 * ": Base(args)" written at all) still calls the base's own DEFAULT
 * (zero-argument) constructor automatically, if one exists.
 *
 * Three outcomes:
 *   - No base class at all -- nothing to check.
 *   - Already explicitly delegating (func->c has an entry naming the
 *     base) -- nothing more needed; checked directly against func->c
 *     here, not against anything resolve_member_init_list attached,
 *     so this function stays independent of that one's own ordering.
 *   - No explicit delegation: if the base has NO constructor of its
 *     own at all, nothing is required (matching real C++'s own
 *     implicitly-default-constructible rule for a class with no
 *     user-declared constructor -- and matching how this project
 *     ALREADY treats "no constructor exists" as a no-op everywhere
 *     else, e.g. lower.c's own find_zero_arg_constructor simply
 *     returning NULL). If the base DOES have a constructor, but none
 *     of its overloads is callable with zero arguments and has a body,
 *     this is a genuine, real C++ compile error ("no default
 *     constructor exists for base class") -- reported here, not
 *     silently left as an uninitialized base subobject the way it
 *     would have been before this check existed.
 *
 * Attaches nothing anywhere -- lower.c's own phase 8b independently
 * re-derives "does this constructor need an implicit base call" using
 * the identical "find a zero-arg, has-a-body base constructor" logic,
 * since by the time lowering runs, this function has already confirmed
 * (by not erroring) that either none is needed at all, or one
 * genuinely exists to insert. */
static void check_implicit_base_construction(AstNode *func, AstNode *current_class) {
    if (current_class == NULL || strcmp(func->str1, current_class->str1) != 0) {
        return; /* not a constructor at all */
    }

    ClassLayout *layout = (ClassLayout *)current_class->sema_info;
    AstNode *base_class = (layout != NULL) ? layout->base_class_decl : NULL;
    if (base_class == NULL) return; /* no base class -- nothing to check */

    if (func->c != NULL) {
        for (int i = 0; i < func->c->list.count; i++) {
            if (strcmp(func->c->list.items[i]->str1, base_class->str1) == 0) {
                return; /* explicit delegation already covers this */
            }
        }
    }

    ClassLayout *base_layout = (ClassLayout *)base_class->sema_info;
    if (base_layout == NULL) return;

    int base_has_any_ctor = 0;
    int base_has_zero_arg_ctor = 0;
    for (int i = 0; i < base_layout->methods.count; i++) {
        AstNode *m = base_layout->methods.items[i];
        if (strcmp(m->str1, base_class->str1) != 0) continue; /* not a constructor */
        base_has_any_ctor = 1;
        if (m->kind != AST_FUNC_DEF) continue; /* no body */
        /* Zero explicit params -- at sema time, before this-injection, so
         * no "this" to account for yet (unlike lower.c's own equivalent
         * check, find_zero_arg_constructor, which runs after
         * this-injection and so compares against 1, not 0) -- OR every
         * explicit param has a default value (min_required_args(m) == 0),
         * the same "callable with zero arguments" widening
         * find_zero_arg_constructor's own doc comment describes; real
         * C++ calls both shapes a "default constructor" equally, so this
         * check needs the identical widening lower.c's own copy of this
         * logic already got, or a base class whose only constructor is,
         * say, `Base(int x = 7)` would wrongly be reported as having "no
         * default constructor" here despite compiling as one via
         * lower.c's own already-widened find_zero_arg_constructor. */
        if (m->list.count == 0 || min_required_args(m) == 0) {
            base_has_zero_arg_ctor = 1;
            break;
        }
    }

    if (base_has_any_ctor && !base_has_zero_arg_ctor) {
        sema_error(func->line,
                   "'%s' has no default constructor, but '%s' doesn't explicitly "
                   "call one of its base's own constructors -- add a member "
                   "initializer (': %s(args)') to '%s'",
                   base_class->str1, func->str1, base_class->str1, func->str1);
    }
}

static void check_function_body(AstNode *func, AstNode *current_class) {
    check_native_signature(func); /* prototypes too -- before the DEF-only return */
    if (func->kind != AST_FUNC_DEF) return; /* only definitions have bodies to walk */
    LocalVarType *locals = NULL;
    for (int i = 0; i < func->list.count; i++) {
        AstNode *param = func->list.items[i];
        LocalVarType *lv = calloc(1, sizeof(LocalVarType)); /* calloc: zero-inits was_reference too */
        lv->name = param->str1;
        lv->type = param->type;
        lv->next = locals;
        locals = lv;
    }
    /* Resolved BEFORE walking the body -- func->c's own entries (a
     * base-class-delegation call's own arguments) may reference this
     * constructor's own parameters, which `locals` already has bound by
     * this point; nothing about walking the body itself depends on
     * func->c having been resolved first, so the ordering here is only
     * about `locals` being ready, not about any dependency the other
     * direction. */
    resolve_member_init_list(func, current_class, locals);
    check_implicit_base_construction(func, current_class);
    /* Save/restore rather than a bare assignment: check_function_body
     * is only ever called non-reentrantly in practice (see
     * g_current_function_being_checked's own doc comment), but
     * save/restore costs nothing and documents that non-reentrancy
     * assumption explicitly rather than leaving it merely implied. */
    AstNode *prev_function = g_current_function_being_checked;
    g_current_function_being_checked = func;
    check_node(func->a, current_class, &locals);
    g_current_function_being_checked = prev_function;
    /* `locals` is deliberately never freed -- single-shot CLI tool, same
     * memory philosophy as the rest of this project (see e.g.
     * symtab_destroy's doc comment). */
}

static void access_check_methods(AstList *decls) {
    for (int i = 0; i < decls->count; i++) {
        AstNode *n = decls->items[i];
        if (n->kind == AST_CLASS_DECL) {
            ClassLayout *layout = (ClassLayout *)n->sema_info;
            if (layout != NULL) {
                for (int j = 0; j < layout->methods.count; j++) {
                    check_function_body(layout->methods.items[j], n);
                }
            }
        } else if (n->kind == AST_NAMESPACE_DECL) {
            const char *saved = g_lookup_ns;
            char *inner = sema_ns_join(saved, n->str1);
            g_lookup_ns = inner;
            access_check_methods(&n->list);
            g_lookup_ns = saved;
            free(inner);
        }
    }
}

static void access_check_free_functions(AstList *decls) {
    for (int i = 0; i < decls->count; i++) {
        AstNode *n = decls->items[i];
        if (n->kind == AST_NAMESPACE_DECL) {
            const char *saved = g_lookup_ns;
            char *inner = sema_ns_join(saved, n->str1);
            g_lookup_ns = inner;
            access_check_free_functions(&n->list);
            g_lookup_ns = saved;
            free(inner);
        } else if (n->kind == AST_FUNC_DEF && n->b == NULL) {
            /* n->b == NULL excludes out-of-line method definitions' own
             * top-level duplicate (see attach_out_of_line) -- those get
             * checked once already, as part of their owning class's
             * methods list above, with the correct calling-context class.
             * Checking them AGAIN here with current_class = NULL would
             * incorrectly flag every private/protected access in every
             * out-of-line method body. */
            check_function_body(n, NULL);
        } else if (n->kind == AST_FUNC_DECL && n->b == NULL) {
            /* A free-function prototype has no body to walk, but its
             * signature can still name a native by value -- e.g. a
             * forward declaration of a helper whose definition lives in
             * another translation unit. */
            check_native_signature(n);
        }
    }
}

/* Walks every top-level (file-scope) AST_VAR_DECL's own initializer
 * expression, the same way check_function_body already walks a local
 * variable's own initializer within a function body -- a real,
 * previously-existing gap, not something this project ever deliberately
 * scoped out: without this, a global's own initializer (if it contains
 * a function call, say) would never get its own CallResolution
 * attached, silently differing from how the identical expression would
 * be treated as a local variable's own initializer one function down.
 * current_class is NULL (a global isn't a class member) and locals
 * starts empty each time (a global's own initializer can only ever
 * reference OTHER globals or free functions, never anything
 * function-local, which doesn't exist at file scope) -- a global
 * referencing another global by name simply isn't tracked as a `local`
 * at all (this project has no separate "globals" registry the way
 * `locals`/class members are tracked), so `infer_expr_type` returns
 * NULL for it the same graceful way it already does for any other
 * unresolved identifier (an undeclared library function name, say) --
 * not a bug, matching this project's own established "best-effort,
 * let the real C compiler catch what this one doesn't fully
 * understand" philosophy, and harmless here specifically because
 * codegen.c prints a bare identifier verbatim regardless of whether
 * sema.c ever resolved its type. */
static void check_globals(AstList *decls) {
    for (int i = 0; i < decls->count; i++) {
        AstNode *n = decls->items[i];
        if (n->kind == AST_VAR_DECL) {
            check_native_pointer_only(n->type, n->line);
            LocalVarType *locals = NULL;
            /* `Counter g_big(40);` at file scope: give the marker its
             * class (as check_node's AST_VAR_DECL case does for a local)
             * so the constructor call is resolved -- lower.c's phase 7b
             * needs that to construct the global at the top of main(). */
            if (n->a != NULL && n->a->kind == AST_DIRECT_INIT) n->a->type = n->type;
            check_node(n->a, NULL, &locals);
        } else if (n->kind == AST_NAMESPACE_DECL) {
            const char *saved = g_lookup_ns;
            char *inner = sema_ns_join(saved, n->str1);
            g_lookup_ns = inner;
            check_globals(&n->list);
            g_lookup_ns = saved;
            free(inner);
        }
    }
}

/* Checks whether the program defines an actual `main` -- specifically a
 * top-level (never a method; see mangle()'s own class_name == NULL
 * restriction on the same special-casing) AST_FUNC_DEF, not merely a
 * bare prototype declaring one. Exists for main.c's own CLI-level
 * "require a complete, standalone-compilable program by default" check
 * (the `-c` flag disables it) -- entirely separate from anything
 * sema_run() itself validates; this project's compiler has never
 * required a `main` to exist to transpile something correctly, and
 * still doesn't -- this is purely about main.c's own default behavior
 * when the person hasn't asked for anything else. */
static int decls_have_function(const AstList *decls, const char *name) {
    for (int i = 0; i < decls->count; i++) {
        AstNode *n = decls->items[i];
        if (n->kind == AST_NAMESPACE_DECL) {
            if (decls_have_function(&n->list, name)) return 1;
        } else if (n->kind == AST_FUNC_DEF && strcmp(n->str1, name) == 0) {
            return 1;
        }
    }
    return 0;
}

int sema_program_has_main(const AstNode *program) {
    return decls_have_function(&program->list, "main");
}

/* Generalizes sema_program_has_main's own "does a function with this
 * name exist anywhere, including inside a namespace" check to an
 * arbitrary name -- added for main.c's own -b (BIOS) validation, which
 * needs the same kind of check for `error_handler`, not just `main`.
 * Same CLI-level-default framing applies: this is not something sema_run()
 * itself enforces (a program missing `error_handler` still transpiles
 * correctly on its own terms), purely main.c's own default behavior when
 * `-b` was given. */
int sema_program_has_function(const AstNode *program, const char *name) {
    return decls_have_function(&program->list, name);
}

/* `auto` anywhere but a local variable (see deduce_auto): a global, a
 * member, a parameter, a return type. Said plainly here rather than left
 * to reach the generated C. */
static void reject_misplaced_auto(const AstList *decls) {
    for (int i = 0; i < decls->count; i++) {
        const AstNode *n = decls->items[i];
        if (n == NULL) continue;
        if (n->kind == AST_FUNC_DEF || n->kind == AST_FUNC_DECL) {
            if (type_has_auto(n->type))
                sema_error(n->line, "'auto' as the return type of '%s' is not supported -- "
                                    "write the type out", n->str1 != NULL ? n->str1 : "?");
            for (int j = 0; j < n->list.count; j++)
                if (n->list.items[j] != NULL && type_has_auto(n->list.items[j]->type))
                    sema_error(n->line, "an 'auto' parameter is not supported (that is a template) -- "
                                        "write the type out");
            continue; /* locals inside are deduce_auto's business */
        }
        if (type_has_auto(n->type))
            sema_error(n->line, "'auto' is only supported for a local variable -- write the type of "
                                "'%s' out", n->str1 != NULL ? n->str1 : "?");
        reject_misplaced_auto(&n->list);
    }
}

int sema_run(AstNode *program) {

    g_error_count = 0;
    g_warning_count = 0; /* defensive reset, same reasoning as g_error_count
        just above -- in case sema_run() is ever called twice in one process */
    free_registry();          /* defensive: in case sema_run() is ever called twice in one process */
    free_typedef_registry();  /* same */
    free_free_func_registry(); /* same */
    free_global_var_registry(); /* same */

    g_lookup_ns = "";
    reject_misplaced_auto(&program->list);
    collect_declarations(&program->list);
    attach_out_of_line(&program->list);
    compute_layouts(&program->list);
    mangle_free_functions(&program->list);

    /* Access-control enforcement AND call-site overload resolution (the
     * latter happens inside check_node's AST_CALL case, called from the
     * former) both need find_class()/resolve_typedef_chain() (via
     * type_to_class) and the free-function registry populated, and every
     * class's ClassLayout (access stamps, vtable, base_class_decl)
     * already computed by compute_layouts() above. */
    access_check_methods(&program->list);
    access_check_free_functions(&program->list);
    check_globals(&program->list);

    /* NOTE: the registries are deliberately NOT freed here anymore.
     * lower.c's vtable-dispatch phase also depends on find_class() (via
     * resolve_expr_class, exposed from this file specifically so
     * lowering could reuse it) -- freeing the registries at the end of
     * THIS function would tear them down before lower_run() ever gets a
     * chance to use them, which is exactly the bug that shipped in an
     * earlier round: virtual calls silently failed to lower (obj_class
     * always resolved to NULL) while non-virtual ones worked fine (that
     * path never calls resolve_expr_class at all). See sema_cleanup()
     * below -- the caller (main.c) is now responsible for calling it
     * once ALL passes that might need these registries, sema AND
     * lowering alike, have finished. */
    return g_error_count;
}

/* Frees the class/typedef/free-function registries sema_run() builds.
 * Call this ONLY after every pass that might need them has finished --
 * that's sema_run() itself, AND lower_run() (via resolve_expr_class,
 * which lower.c's vtable-dispatch phase depends on). Calling this too
 * early silently breaks class-type resolution for whoever runs after --
 * see the long comment in sema_run() above for exactly how that failure
 * mode looks (a best-effort function quietly resolving to NULL instead
 * of crashing, which is what made it easy to ship once already). */
void sema_cleanup(void) {
    free_registry();
    free_typedef_registry();
    free_free_func_registry();
    free_global_var_registry();
    free_enum_registries();
}

/* ---- dump ---------------------------------------------------------- */

static void indent_line(int indent) {
    for (int i = 0; i < indent; i++) fputs("  ", stdout);
}

static const char *access_str(AccessSpec a) {
    switch (a) {
        case ACC_PUBLIC: return "public";
        case ACC_PRIVATE: return "private";
        case ACC_PROTECTED: return "protected";
    }
    return "?";
}

static void dump_class_layout(const AstNode *class_decl, int indent) {
    ClassLayout *layout = (ClassLayout *)class_decl->sema_info;

    indent_line(indent);
    printf("class %s", class_decl->str1);
    if (class_decl->str2 != NULL) printf(" : %s %s", access_str(class_decl->access), class_decl->str2);
    printf("\n");

    if (layout == NULL) {
        indent_line(indent + 1);
        printf("(no layout computed)\n");
        return;
    }

    indent_line(indent + 1);
    printf("data members:\n");
    for (int i = 0; i < layout->data_members.count; i++) {
        AstNode *dm = layout->data_members.items[i];
        indent_line(indent + 2);
        printf("%s [%s]\n", dm->str1, access_str(dm->access));
    }

    indent_line(indent + 1);
    printf("methods:\n");
    for (int i = 0; i < layout->methods.count; i++) {
        AstNode *m = layout->methods.items[i];
        FuncSemaInfo *info = (FuncSemaInfo *)m->sema_info;
        indent_line(indent + 2);
        printf("%s -> %s%s%s [%s]\n",
               m->str1,
               info != NULL ? info->mangled_name : "(unmangled)",
               m->kind == AST_FUNC_DEF ? " [has body]" : " [prototype only]",
               m->ival == 1 ? " [virtual]" : "",
               access_str(m->access));
    }

    if (layout->base_class_decl != NULL) {
        indent_line(indent + 1);
        printf("base class resolved: yes (%s)\n", layout->base_class_decl->str1);
    } else if (class_decl->str2 != NULL) {
        indent_line(indent + 1);
        printf("base class resolved: NO (dangling reference to '%s')\n", class_decl->str2);
    }

    indent_line(indent + 1);
    if (layout->vtable == NULL) {
        printf("vtable: (none -- no virtual methods, own or inherited)\n");
    } else {
        printf("vtable:\n");
        for (int i = 0; i < layout->vtable->count; i++) {
            AstNode *m = layout->vtable->entries[i].method;
            FuncSemaInfo *info = (FuncSemaInfo *)m->sema_info;
            indent_line(indent + 2);
            printf("[%d] %s -> %s\n",
                   layout->vtable->entries[i].slot_index,
                   m->str1,
                   info != NULL ? info->mangled_name : "(unmangled)");
        }
    }
}

static void dump_decls(const AstList *decls, int indent) {
    for (int i = 0; i < decls->count; i++) {
        const AstNode *n = decls->items[i];
        if (n->kind == AST_CLASS_DECL) {
            dump_class_layout(n, indent);
        } else if (n->kind == AST_NAMESPACE_DECL) {
            indent_line(indent);
            printf("namespace %s {\n", n->str1);
            dump_decls(&n->list, indent + 1);
            indent_line(indent);
            printf("}\n");
        } else if (n->kind == AST_FUNC_DECL || n->kind == AST_FUNC_DEF) {
            FuncSemaInfo *info = (FuncSemaInfo *)n->sema_info;
            if (info != NULL && info->is_out_of_line) {
                /* Skip the top-level duplicate left behind by an
                 * out-of-line definition -- its real entry already
                 * printed under the owning class above. */
                continue;
            }
            indent_line(indent);
            printf("function %s -> %s%s\n",
                   n->str1,
                   info != NULL ? info->mangled_name : "(unmangled)",
                   n->kind == AST_FUNC_DEF ? " [has body]" : " [prototype only]");
        }
    }
}

/* ---- call resolution dump -----------------------------------------------
 *
 * A separate, display-only walk (same relationship dump_class_layout has
 * to compute_layout: it doesn't perform resolution, just reports what the
 * resolution pass already decided) -- exists specifically so a
 * SUCCESSFUL resolution is visible. Without this, "resolved correctly"
 * and "silently skipped, best-effort" look identical from the outside:
 * both produce zero output. Only calls that DID resolve are listed;
 * skipped/no-match/ambiguous calls either produce no line here (skipped)
 * or already produced a "semantic error" line elsewhere (no-match/
 * ambiguous) -- not repeated here.
 */

static void print_resolution_if_any(const AstNode *n) {
    CallResolution *cr = (CallResolution *)n->sema_info;
    if (cr != NULL && cr->resolved_target != NULL) {
        FuncSemaInfo *info = (FuncSemaInfo *)cr->resolved_target->sema_info;
        indent_line(1);
        printf("call @line%d -> %s\n", n->line, info != NULL ? info->mangled_name : "(unmangled)");
    }
}

static void dump_calls_in_node(const AstNode *n) {
    if (n == NULL) return;
    switch (n->kind) {
        case AST_BLOCK:
            for (int i = 0; i < n->list.count; i++) dump_calls_in_node(n->list.items[i]);
            break;
        case AST_IF:
            dump_calls_in_node(n->a); dump_calls_in_node(n->b); dump_calls_in_node(n->c);
            break;
        case AST_LABEL:
            dump_calls_in_node(n->a);
            break;
        case AST_SWITCH:
            dump_calls_in_node(n->a);
            for (int i = 0; i < n->list.count; i++) dump_calls_in_node(n->list.items[i]);
            break;
        case AST_WHILE:
            dump_calls_in_node(n->a); dump_calls_in_node(n->b);
            break;
        case AST_FOR:
            dump_calls_in_node(n->a); dump_calls_in_node(n->b);
            dump_calls_in_node(n->c); dump_calls_in_node(n->d);
            break;
        case AST_RETURN:
        case AST_EXPR_STMT:
        case AST_DELETE:
        case AST_VAR_DECL:
        case AST_CAST:
            dump_calls_in_node(n->a);
            break;
        case AST_SIZEOF:
            dump_calls_in_node(n->a); /* NULL-safe when the type-taking form is used, same as AST_CAST's own case just above relies on for its own single child */
            break;
        case AST_BINOP:
        case AST_ASSIGN:
        case AST_SUBSCRIPT:
            /* These can carry their OWN CallResolution now too (an
             * operator used via natural syntax -- see resolve_operator_use)
             * -- not just AST_CALL. Print it the same way AST_CALL's own
             * case does, or a successful operator resolution would be
             * just as invisible here as the "dump_this_injected_methods"
             * gap made lowered free functions invisible a couple of
             * rounds back. Same category of bug, caught before it shipped
             * this time by remembering this dump function's whole stated
             * purpose is making resolution visible. */
            dump_calls_in_node(n->a); dump_calls_in_node(n->b);
            print_resolution_if_any(n);
            break;
        case AST_UNOP:
            dump_calls_in_node(n->a);
            print_resolution_if_any(n); /* same reasoning as BINOP/ASSIGN/SUBSCRIPT above */
            break;
        case AST_TERNARY:
            dump_calls_in_node(n->a); dump_calls_in_node(n->b); dump_calls_in_node(n->c);
            break;
        case AST_MEMBER:
            dump_calls_in_node(n->a);
            break;
        case AST_NEW:
            /* A constructor call, resolved by sema.c's resolve_new_expr --
             * same treatment. */
            for (int i = 0; i < n->list.count; i++) dump_calls_in_node(n->list.items[i]);
            print_resolution_if_any(n);
            break;
        case AST_DIRECT_INIT:
            /* `Shape shape(7);` -- resolved by the exact same
             * resolve_new_expr as AST_NEW, same treatment here too. */
            for (int i = 0; i < n->list.count; i++) dump_calls_in_node(n->list.items[i]);
            print_resolution_if_any(n);
            break;
        case AST_CALL: {
            dump_calls_in_node(n->a);
            for (int i = 0; i < n->list.count; i++) dump_calls_in_node(n->list.items[i]);
            print_resolution_if_any(n);
            break;
        }
        default:
            break;
    }
}

static void dump_call_resolutions(const AstList *decls) {
    for (int i = 0; i < decls->count; i++) {
        const AstNode *n = decls->items[i];
        if (n->kind == AST_NAMESPACE_DECL) {
            dump_call_resolutions(&n->list);
        } else if (n->kind == AST_FUNC_DEF && n->b == NULL) {
            /* n->b == NULL excludes an out-of-line method definition's
             * own top-level duplicate (see attach_out_of_line). Its body
             * is the SAME shared AstNode as the real in-class target's
             * (target->a = n->a, a shared pointer, not a copy) -- walking
             * both would print every call inside it twice. The
             * AST_CLASS_DECL branch below, via layout->methods, is the
             * one true walk for every method's body, in-class or
             * out-of-line alike; this branch is only for genuine free
             * functions. */
            dump_calls_in_node(n->a);
        } else if (n->kind == AST_CLASS_DECL) {
            ClassLayout *layout = (ClassLayout *)n->sema_info;
            if (layout != NULL) {
                for (int j = 0; j < layout->methods.count; j++) {
                    dump_calls_in_node(layout->methods.items[j]->a);
                }
            }
        }
    }
}

void sema_dump(const AstNode *program) {
    printf("---- semantic analysis summary ----\n");
    dump_decls(&program->list, 0);
    printf("call resolutions:\n");
    dump_call_resolutions(&program->list);
}
