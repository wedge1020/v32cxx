/*
 * parser.y -- GLR grammar for the transpiler's C++ subset.
 *
 * Scope of this skeleton: namespaces, classes with single inheritance and
 * public/private/protected sections, constructors/destructors, virtual
 * functions (parsed but not yet lowered to vtables -- that's a later pass),
 * function/operator overloading (parsed; overload *resolution* is a later
 * semantic pass), references and pointers as declarator modifiers, new/
 * delete, and a conventional C-like statement/expression language.
 *
 * Explicitly NOT handled here: templates, exceptions, RTTI, multiple
 * inheritance, the preprocessor (run your input through `cpp` or an
 * equivalent first -- see the Makefile), operator-overload *declarator*
 * syntax (`operator+`, etc. -- straightforward to add, just not in yet).
 *
 * %glr-parser is declared so the grammar can grow into genuinely ambiguous
 * C++ declarator territory (function-pointer types, the "most vexing
 * parse") later without needing a parser-generator switch. As it happens,
 * GLR isn't even doing real forking work for anything in this grammar
 * today -- the remaining shift/reduce conflicts (see the comment where
 * %expect used to be pinned, a few lines down) are all resolved by
 * bison's default shift preference, not by parser forking. The typedef/
 * class-name-vs-value disambiguation that *does* need active resolution is
 * handled entirely by the lexer (see lexer.l and symtab.h), which is what
 * keeps `Foo * x;` unambiguous without the parser needing to do anything
 * special with it.
 */

%{
/*
 * Classic yacc-style prologue instead of %code requires/%code top: some
 * systems (notably macOS, where /usr/bin/bison is frozen at GNU bison 2.3
 * for licensing reasons) predate %code, which bison only added in 2.4.
 * This form works on every bison version, old or new.
 *
 * NOTE: unlike %code requires, this block is emitted into parser.tab.c
 * but is NOT copied into the generated parser.tab.h. That's fine here:
 * the union below only needs AstNode/AstList/Symbol/etc. to be *visible*,
 * and every other file that includes parser.tab.h (lexer.l, main.c)
 * already includes driver.h -- which pulls in ast.h and symtab.h -- first.
 * If you add a new .c file that includes parser.tab.h directly, make sure
 * it includes driver.h (or ast.h+symtab.h) immediately before it.
 */
#include "warn.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ast.h"
#include "symtab.h"
#include "driver.h"
#include "generic.h"
#include "cmode.h"

void sema_note_using(const char *ns, const char *name);   /* sema.c */

/* A leading `::` (the global scope qualifier, `::x`, `::f()`, `::a::D`) never reaches the grammar: parse_lex
 * (the epilogue) takes it out of the token stream, arms the lexer's qualifier with the file scope so the name
 * after it is looked up there, and remembers which name token followed. The few rules that build a name ask
 * parse_take_rooted() whether theirs was that token. (A production for it adds one shift/reduce conflict to
 * each of the five states where a declaration may start, and the counts are pinned.) */
static int parse_lex(void);
static int parse_take_rooted(const char *str, int line);
#define yylex parse_lex

/* Expand a string literal's stored inner text (quotes already stripped
 * by lexer.l's STRING_LITERAL rule; escape sequences still raw
 * backslash pairs -- the lexer's own comment on that rule flags
 * Vircon32's escape parity as unverified, which this sidesteps
 * entirely by emitting plain integers) into an AST_INIT_LIST of one
 * AST_INT_LIT per decoded character, plus a single trailing 0
 * terminator -- the exact C rule for `T name[N] = "...";`, where
 * the literal's own implicit terminator is part of the initializer.
 * Escape set mirrors lexer.l's CHAR_LITERAL rule exactly (n, t, r,
 * 0, backslash, both quote kinds) so nothing decodes differently
 * than the lexer itself would for a char literal; an unrecognized
 * escape falls back to the raw character, same best-effort stance
 * that rule already takes. No length-checking against the declared
 * size happens here (matching the braced alternative's own
 * documented gap): a nonterminal never sees its parent rule's
 * symbols, so padding/diagnosing belongs in the var_decl actions
 * or a post-parse pass, not this rule. */
static AstNode *string_literal_init_list(int line, const char *text)
{
    AstNode *list = ast_new(AST_INIT_LIST, line);
    list->list = ast_list_new();
    for (const char *p = text; *p != '\0'; ) {
        int ch = (unsigned char)*p++;
        if (ch == '\\' && *p != '\0')
            ch = ast_decode_escape(&p);  /* hex/octal too, not just \n etc. */
        AstNode *lit = ast_new(AST_INT_LIT, line);
        lit->ival = ch;
        ast_list_append(&list->list, lit);
    }
    /* Trailing terminator -- C's own rule: `char m[3] = "Hi"` means
     * {'H', 'i', 0}; the literal ALWAYS contributes one terminator. */
    AstNode *nul = ast_new(AST_INT_LIT, line);
    nul->ival = 0;
    ast_list_append(&list->list, nul);
    return list;
}

/* Concatenates two raw (escapes undecoded) string-literal bodies, freeing
 * both. If `a` ends in a hex escape (\x41) or an octal escape shorter
 * than three digits (\1, \12) and `b` starts with a character that would
 * extend it, that first character is written as a \xHH escape instead,
 * so the two literals keep their separate meanings (codegen then
 * normalizes every escape to the forms Vircon32 C reads). */
static char *join_string_literals(char *a, char *b) {
    size_t la = strlen(a), lb = strlen(b);
    int hex = 0, oct = 0;
    /* find the escape (if any) the left piece ends in */
    size_t i = la;
    while (i > 0 && strchr("0123456789abcdefABCDEF", a[i - 1])) i--;
    size_t digits = la - i;
    if (digits > 0 && i >= 2 && (a[i - 1] == 'x' || a[i - 1] == 'X') && a[i - 2] == '\\') {
        size_t bs = 0, k = i - 2;
        while (k > 0 && a[k - 1] == '\\') { bs++; k--; }
        hex = (bs % 2 == 0);
    } else if (digits > 0 && digits < 3 && i >= 1 && a[i - 1] == '\\') {
        size_t bs = 0, k = i - 1;
        while (k > 0 && a[k - 1] == '\\') { bs++; k--; }
        int all_octal = 1;
        for (size_t d = i; d < la; d++) if (a[d] > '7') all_octal = 0;
        oct = (bs % 2 == 0) && all_octal;
    }
    int hazard = lb > 0 && ((hex && strchr("0123456789abcdefABCDEF", b[0])) ||
                            (oct && b[0] >= '0' && b[0] <= '7'));
    char *r = malloc(la + lb + 4 + 1);
    memcpy(r, a, la);
    size_t n = la;
    size_t start = 0;
    if (hazard) {
        n += (size_t)sprintf(r + n, "\\x%02x", (unsigned char)b[0]);
        start = 1;
    }
    memcpy(r + n, b + start, lb - start + 1);
    free(a);
    free(b);
    return r;
}

/* Enum constants known so far, for folding array dimensions like
 * `int counts[COLOR_COUNT];` at parse time (array_dim). Filled by
 * enum_decl as each enum finishes parsing; enums are file/namespace
 * scope only in this project, so one flat table (latest definition of a
 * name wins) is the whole story. An enumerator whose own value isn't a
 * foldable constant -- or one implicitly following such -- is simply
 * left out, and a dimension naming it gets the ordinary "not an integer
 * constant expression" error. */
typedef struct EnumConst { char *name; int value; } EnumConst;
static EnumConst *g_enum_consts = NULL;
static int g_enum_const_count = 0;

/* An enumerator of a namespace's enum is recorded under its bare name (the
 * latest definition wins, as it always did) and, so that `a::RED`,
 * `a::E::RED` and `E::RED` fold too, under its qualified names; an
 * unqualified name is tried in the enclosing namespaces first, innermost
 * out, so two namespaces' `RED` do not get each other's value. */
static int enum_table_find(const char *name, int *value) {
    for (int i = g_enum_const_count - 1; i >= 0; i--)
        if (strcmp(g_enum_consts[i].name, name) == 0) {
            *value = g_enum_consts[i].value;
            return 1;
        }
    return 0;
}

static void enum_table_add(const char *name, int value) {
    g_enum_consts = realloc(g_enum_consts, sizeof(EnumConst) * (size_t)(g_enum_const_count + 1));
    g_enum_consts[g_enum_const_count].name = strdup(name);
    g_enum_consts[g_enum_const_count].value = value;
    g_enum_const_count++;
}

/* "a::b" for the namespaces being parsed in ("" at file scope); malloc'd. */
static char *parse_current_ns(void) {
    const char *parts[32];
    int n = 0;
    for (const Scope *sc = g_symtab->current; sc != NULL && n < 32; sc = sc->parent)
        if (sc->owner_name != NULL && !sc->is_class_scope) parts[n++] = sc->owner_name;
    size_t len = 1;
    for (int i = 0; i < n; i++) len += strlen(parts[i]) + 2;
    char *out = malloc(len);
    out[0] = '\0';
    for (int i = n - 1; i >= 0; i--) {
        if (out[0] != '\0') strcat(out, "::");
        strcat(out, parts[i]);
    }
    return out;
}

static int parse_enum_value(const char *name, int *value) {
    char *ns = parse_current_ns();
    int found = 0;
    while (!found && ns[0] != '\0') {
        char *full = malloc(strlen(ns) + strlen(name) + 3);
        sprintf(full, "%s::%s", ns, name);
        found = enum_table_find(full, value);
        free(full);
        char *cut = strrchr(ns, ':');
        if (cut != NULL && cut > ns) *(cut - 1) = '\0'; else ns[0] = '\0';
    }
    free(ns);
    return found || enum_table_find(name, value);
}

/* `const int N = 4;` (file, namespace or function scope): N is an integer constant expression, so
 * `int a[N]` and `n::N` fold like an enumerator (a `const` integer with a constant initializer). */
static void parse_note_const_int(const AstNode *type, int ptr, const char *name, const AstNode *init) {
    if (g_c_mode || ptr != 0 || type == NULL || init == NULL || type->kind != AST_CONST_TYPE) return;
    const AstNode *t = type->a;
    if (t == NULL || t->kind != AST_IDENT || t->str1 == NULL) return;
    if (strcmp(t->str1, "int") != 0 && strcmp(t->str1, "char") != 0 && strcmp(t->str1, "bool") != 0) return;
    int v;
    if (!ast_fold_int((AstNode *)init, parse_enum_value, &v)) return;
    char *ns = parse_current_ns();
    char buf[512];
    enum_table_add(name, v);
    if (ns[0] != '\0') { snprintf(buf, sizeof buf, "%s::%s", ns, name); enum_table_add(buf, v); }
    free(ns);
}

/* Is `name` (a bare enumerator) declared in namespace `ns`? For `using a::RED;` */
static int parse_enumerator_in_ns(const char *ns, const char *name) {
    char *full = malloc(strlen(ns) + strlen(name) + 3);
    sprintf(full, "%s::%s", ns, name);
    int v, found = enum_table_find(full, &v);
    free(full);
    return found;
}

/* ---- enum type names in namespaces ---------------------------------------
 * An enum declared in a namespace has the C type name `a__E` (`a::b::E` is `a__b__E`), like the
 * variables and functions there, so two namespaces may each have an `E`. The declaration is
 * named that way (the bare name stays in AST_ENUM_DECL.str2, for `E::RED`), and every use of
 * the type name that the symbol table resolves to such an enum -- `E` inside the namespace,
 * `a::E`, `using a::E` -- is the mangled identifier. Enums at file scope, in a function and in
 * C input keep their names. */
static char **g_ns_enums = NULL;        /* the qualified names ("a::E") of the mangled ones */
static int g_ns_enum_count = 0;

static int parse_in_namespace_only(void) {
    int any = 0;
    for (const Scope *sc = g_symtab->current; sc != NULL && sc != g_symtab->global; sc = sc->parent) {
        if (sc->owner_name == NULL || sc->is_class_scope) return 0;
        any = 1;
    }
    return any;
}

static char *parse_mangle_qname(const char *q) {
    char *out = malloc(strlen(q) * 2 + 1), *o = out;
    for (const char *c = q; *c != '\0'; c++) {
        if (c[0] == ':' && c[1] == ':') { *o++ = '_'; *o++ = '_'; c++; }
        else *o++ = *c;
    }
    *o = '\0';
    return out;
}

static int parse_is_ns_enum(const char *qualified) {
    for (int i = 0; i < g_ns_enum_count; i++)
        if (strcmp(g_ns_enums[i], qualified) == 0) return 1;
    return 0;
}

static AstNode *parse_enum_type_node(const Symbol *s, int line) {
    char *m = parse_mangle_qname(s->qualified_name);
    AstNode *n = ast_ident(m, line);
    free(m);
    return n;
}

/* `E` as written in a type: the mangled identifier when it names an enum of a namespace */
static AstNode *parse_type_name_node(const char *name, int line) {
    if (!g_c_mode && g_ns_enum_count > 0) {
        Symbol *s = symtab_lookup(g_symtab, name);
        if (s != NULL && s->kind == SYM_ENUM && s->qualified_name != NULL && parse_is_ns_enum(s->qualified_name))
            return parse_enum_type_node(s, line);
    }
    return ast_ident(name, line);
}

/* `int a::f(E e) {...}`: the parameter types and the body of an out-of-line definition are looked up
 * in the namespace its qualifier names, as if the definition stood inside it (the lexer then calls
 * `E` a type, `a::E` being declared). The leading namespace names of the chain move the symbol table
 * to that namespace's scope; ool_leave() puts it back. `skip_last` is for the constructor form, whose
 * chain ends in the constructor's own name. */
static Scope *g_ool_saved_scope = NULL;
static void ool_enter(const AstList *chain, int skip_last) {
    /* The lexer arms `pending_qualifier` at every `::` and only an identifier consumes it. In
     * `a::C::operator-(D d)` (and `operator a::D()`) the token after `operator` is not the name
     * that was qualified, so the class scope `C::` was still armed when `D` was looked up, in C
     * instead of the namespace: `D` came out as a plain IDENTIFIER and the parameter list was a
     * syntax error. Nothing the qualifier named can still be pending here. */
    if (g_symtab != NULL) g_symtab->pending_qualifier = NULL;
    g_ool_saved_scope = NULL;
    if (g_c_mode || chain == NULL) return;
    Scope *sc = g_symtab->global;
    int entered = 0;
    int n = chain->count - (skip_last ? 1 : 0);
    for (int i = 0; i < n; i++) {
        const char *nm = chain->items[i]->str1;
        Symbol *sym = nm ? symtab_lookup_own(sc, nm) : NULL;
        if (sym == NULL || sym->kind != SYM_NAMESPACE || sym->inner_scope == NULL) break;
        sc = sym->inner_scope;
        entered = 1;
    }
    if (entered) { g_ool_saved_scope = g_symtab->current; g_symtab->current = sc; }
}
static void ool_leave(void) {
    if (g_ool_saved_scope != NULL) { g_symtab->current = g_ool_saved_scope; g_ool_saved_scope = NULL; }
}

/* `a::b::E` as written in a type */
static AstNode *parse_qualified_type_node(const AstList *prefix, const char *name, int line, int rooted) {
    if (!g_c_mode && g_ns_enum_count > 0) {
        Scope *sc = NULL;
        Symbol *s = NULL;
        for (int i = 0; i < prefix->count; i++) {
            const char *nm = prefix->items[i]->str1;
            /* `::a::E`: the first name is looked up from the file scope, not from where it stands */
            s = (sc == NULL) ? (rooted ? symtab_lookup_in(g_symtab->global, nm) : symtab_lookup(g_symtab, nm))
                             : symtab_lookup_in(sc, nm);
            if (s == NULL || s->inner_scope == NULL) return NULL;
            sc = s->inner_scope;
        }
        if (sc != NULL) {
            s = symtab_lookup_in(sc, name);
            if (s != NULL && s->kind == SYM_ENUM && s->qualified_name != NULL && parse_is_ns_enum(s->qualified_name))
                return parse_enum_type_node(s, line);
        }
    }
    return NULL;
}

static void parse_record_enum_values(const AstList *enumerators, const char *enum_name, int scoped) {
    int next = 0, known = 1;
    char *ns = parse_current_ns();
    for (int i = 0; i < enumerators->count; i++) {
        const AstNode *ev = enumerators->items[i];
        int v;
        if (ev->a != NULL) known = ast_fold_int(ev->a, parse_enum_value, &v);
        else v = next;
        if (!known) continue;
        char buf[512];
        if (!scoped) enum_table_add(ev->str1, v);          /* `enum class`: only Color::Red */
        if (ns[0] != '\0' && !scoped) { snprintf(buf, sizeof buf, "%s::%s", ns, ev->str1); enum_table_add(buf, v); }
        if (enum_name != NULL) {
            snprintf(buf, sizeof buf, "%s::%s", enum_name, ev->str1);
            enum_table_add(buf, v);
            if (ns[0] != '\0') { snprintf(buf, sizeof buf, "%s::%s::%s", ns, enum_name, ev->str1); enum_table_add(buf, v); }
        }
        next = v + 1;
    }
    free(ns);
}

/* ---- tag typedefs (`typedef struct Actor Actor;` and friends) ----------
 *
 * C needs `typedef struct Actor Actor;` to use the bare name; C++ (and so
 * this transpiler -- the lexer already classifies every class/union/enum
 * tag as TYPE_NAME) does not. So the C idioms are accepted and desugared
 * right here in the parser, leaving sema/lower/codegen untouched:
 *
 *   typedef struct Actor Actor;        -> nothing (the tag IS the name);
 *                                         registers Actor as a type name
 *                                         if the definition comes later
 *   struct Actor;                      -> nothing (codegen already forward-
 *                                         declares every class it defines)
 *   typedef struct Tag { ... } Name;   -> struct Tag {...}; typedef Tag Name;
 *   typedef struct Tag { ... } Tag;    -> struct Tag {...};
 *   typedef struct { ... } Name;       -> struct Name {...};
 *   (same for union and enum)
 *
 * "Nothing" and "two declarations" are both expressed as an
 * AST_VAR_DECL_GROUP -- ast_list_append_flatten splices a group's entries
 * into the surrounding list, so an empty group vanishes and a two-entry
 * group lands as two ordinary top-level declarations. */
/* pointer_opt's value: 0 nothing, 1 `*`, 2 `&`, 5 `*&`, and N+1 for N >= 2 stars
 * (`char **argv` is 3). */
static AstNode *apply_ptr(AstNode *base, int ptr, int line) {
    if (ptr == 2) return ast_wrap_reference(base, line);
    if (ptr == 5) return ast_wrap_reference(ast_wrap_pointer(base, line), line);   /* `T *&` */
    int depth = (ptr == 1) ? 1 : (ptr >= 3 ? ptr - 1 : 0);
    while (depth-- > 0) base = ast_wrap_pointer(base, line);
    return base;
}

/* ---- C's tag namespace ----------------------------------------------------
 *
 * In C, `struct rdes { ... } rdes[9];` is fine: tags (struct, union and
 * enum names) live in a namespace of their own, and are only ever
 * written after their keyword. The generated Vircon32 C has ONE namespace
 * -- a struct is used by its bare name there -- so for C input:
 *   - a tag is never entered in the symbol table (the lexer must keep
 *     seeing `rdes` as an ordinary identifier);
 *   - every node that names a tag is remembered in g_tag_refs, and
 *     ast_separate_c_tags (ast.c) renames a tag that collides with an
 *     ordinary name, in its declaration and all of those nodes.
 * A struct/union/enum DEFINED inside another declaration (`struct x {..}
 * v;`, an anonymous struct member, one inside a function) is moved out to
 * file scope, ahead of the declaration that contained it. */
AstList g_tag_refs;
AstList g_tag_decls;
AstList g_struct_refs;      /* `struct X` uses (C input): to find tags never defined */
int c_tag_known(const char *name);
static AstList g_hoisted_tags;

/* Vircon32 C lets a struct be named without its keyword (`v32key *next;`
 * with no typedef), and C written for it does. Standard C does not, so
 * the tag still stays out of the symbol table; instead every tag seen so
 * far -- defined, being defined (a member pointing at its own struct) or
 * forward-declared -- is remembered here, and the lexer (yylex, lexer.l)
 * hands the grammar a TAG_NAME when such a name stands where only a type
 * can, and is not also an ordinary name in scope. `struct rdes rdes[9];`
 * and Rogue's other tag/name pairs read exactly as before. */
static char **g_known_tags = NULL;
static int g_known_tag_count = 0;

static void c_tag_note(const char *name) {
    if (!g_c_mode || c_tag_known(name)) return;
    g_known_tags = realloc(g_known_tags, (g_known_tag_count + 1) * sizeof *g_known_tags);
    g_known_tags[g_known_tag_count++] = strdup(name);
}

int c_tag_known(const char *name) {
    for (int i = 0; i < g_known_tag_count; i++)
        if (strcmp(g_known_tags[i], name) == 0) return 1;
    return 0;
}

/* A struct/union/enum declaration with a tag (C input only). */
static AstNode *tag_decl(AstNode *decl) {
    c_tag_note(decl->str1);
    if (g_c_mode) ast_list_append(&g_tag_decls, decl);
    return decl;
}

/* An enum with a name: `enum E { ... }` (scoped = 0) or `enum class E [: int] { ... }` (scoped = 1; its
 * enumerators are reached as E::Red only: sema.c registers them under the scope `E`, C name `E__Red`) */
static AstNode *make_enum_decl(const char *name, AstList enumerators, int scoped, int line) {
    AstNode *d;
    Symbol *sym = NULL;
    char *cname = NULL;
    parse_record_enum_values(&enumerators, name, scoped);
    if (!g_c_mode) sym = symtab_insert(g_symtab, g_symtab->current, name, SYM_ENUM);
    if (sym != NULL && sym->qualified_name != NULL && strstr(sym->qualified_name, "::") != NULL &&
        parse_in_namespace_only()) {
        g_ns_enums = realloc(g_ns_enums, sizeof(char *) * (size_t)(g_ns_enum_count + 1));
        g_ns_enums[g_ns_enum_count++] = strdup(sym->qualified_name);
        cname = parse_mangle_qname(sym->qualified_name);
    }
    d = ast_new(AST_ENUM_DECL, line);
    d->str1 = cname != NULL ? cname : strdup(name);
    d->str2 = strdup(name);
    d->ival = scoped;
    d->list = enumerators;
    return tag_decl(d);
}

static AstNode *tag_ref(const char *name, int line) {
    AstNode *n = ast_ident(name, line);
    c_tag_note(name);       /* `struct v32key;`, `struct v32key *p;` */
    if (g_c_mode) ast_list_append(&g_tag_refs, n);
    return n;
}

static AstNode *hoist_tag_def(AstNode *decl) {
    ast_list_append(&g_hoisted_tags, decl);
    return tag_ref(decl->str1, decl->line);
}


/* ---- enums defined inside a function body (gap report G4) --------------
 *
 * `enum { N = 250, SZ = 2000 };` as a function-local constant: C scopes
 * the enumerators to the block, the output has no local enums. The
 * definition is hoisted to file scope, like a local struct tag. Two
 * functions may each define their own `N`, which is legal C; the later
 * one's enumerator is renamed (`N__e1`) and the uses of it in the rest of
 * its block are rewritten (a block's renames are applied where it closes).
 * Folding an array size (`char buf[SZ]`) uses the original name, which
 * the flat enum table already resolves to the latest definition. */
typedef struct EnumRename { char *from; char *to; } EnumRename;
static EnumRename *g_enum_renames = NULL;
static int g_enum_rename_count = 0;
static int g_enum_rename_marks[512];
static int g_enum_rename_depth = 0;

static void rename_idents(AstNode *n, const char *from, const char *to) {
    if (n == NULL) return;
    if (n->kind == AST_IDENT && n->str1 != NULL && strcmp(n->str1, from) == 0) n->str1 = strdup(to);
    rename_idents(n->type, from, to);
    rename_idents(n->a, from, to);
    rename_idents(n->b, from, to);
    rename_idents(n->c, from, to);
    rename_idents(n->d, from, to);
    for (int i = 0; i < n->list.count; i++) rename_idents(n->list.items[i], from, to);
}

static void enum_block_open(void) {
    if (g_enum_rename_depth < 512) g_enum_rename_marks[g_enum_rename_depth] = g_enum_rename_count;
    g_enum_rename_depth++;
}

static void enum_block_close(AstNode *block) {
    g_enum_rename_depth--;
    int mark = g_enum_rename_depth < 512 ? g_enum_rename_marks[g_enum_rename_depth] : g_enum_rename_count;
    for (int i = mark; i < g_enum_rename_count; i++)
        rename_idents(block, g_enum_renames[i].from, g_enum_renames[i].to);
    g_enum_rename_count = mark;
}

static int enum_name_count(const char *name) {
    int n = 0;
    for (int i = 0; i < g_enum_const_count; i++)
        if (strcmp(g_enum_consts[i].name, name) == 0) n++;
    return n;
}

/* A struct/union/enum definition used as a statement: hoisted. Returns an
 * empty group, which the statement list flattens away. */
static AstNode *local_tag_stmt(AstNode *decl, int line) {
    static int counter = 0;
    if (decl->kind == AST_ENUM_DECL) {
        for (int i = 0; i < decl->list.count; i++) {
            AstNode *ev = decl->list.items[i];
            if (enum_name_count(ev->str1) < 2) continue;      /* first of its name */
            char to[200];
            snprintf(to, sizeof to, "%s__e%d", ev->str1, ++counter);
            for (int j = i + 1; j < decl->list.count; j++)
                rename_idents(decl->list.items[j]->a, ev->str1, to);
            g_enum_renames = realloc(g_enum_renames, (size_t)(g_enum_rename_count + 1) * sizeof *g_enum_renames);
            g_enum_renames[g_enum_rename_count].from = strdup(ev->str1);
            g_enum_renames[g_enum_rename_count].to = strdup(to);
            g_enum_rename_count++;
            ev->str1 = strdup(to);
        }
    }
    ast_list_append(&g_hoisted_tags, decl);
    return ast_new(AST_VAR_DECL_GROUP, line);
}

/* ---- _Static_assert / static_assert (gap report G5) --------------------
 *
 * Evaluated here, while parsing, with the same folder an array size uses
 * (literals, #defines, enumerators, sizeof in words, arithmetic). A zero
 * is an error carrying the message; something this cannot evaluate is a
 * warning and is ignored. Nothing is emitted. Returns an empty group. */
static AstNode *static_assert_decl(AstNode *cond, const char *msg, int line) {
    int v = 0;
    if (!ast_fold_int(cond, parse_enum_value, &v)) {
        v32_warnf("static-assert", "%s:%d: warning: static_assert: the condition is not a constant "
                "v32c++ can evaluate (a literal, a #define, an enum constant, sizeof or "
                "arithmetic on those); not checked\n", g_current_filename, line);
    } else if (v == 0) {
        fprintf(stderr, "%s:%d: error: static assertion failed%s%s\n", g_current_filename, line,
                msg != NULL ? ": " : "", msg != NULL ? msg : "");
        g_parse_errors++;
    }
    return ast_new(AST_VAR_DECL_GROUP, line);
}

/* `v.push_back({1, 2, 3})`, `f({a, b})`: a braced list as a call argument needs the parameter's type to build
 * the object, which the transpiler does not infer. */
static void braced_arg_error(int line) {
    fprintf(stderr, "%s:%d: error: a braced list `{...}` as a call argument is not supported: build the object "
            "first (`P p = {1, 2, 3}; v.push_back(p);`) or name the type (`v.push_back(P(1, 2, 3));`)\n",
            g_current_filename, line);
    g_parse_errors++;
}

/* `static` at file scope, when several files are linked (g_link_mode). */
static AstNode *mark_file_static(AstNode *d) {
    if (d == NULL) return d;
    if (d->kind == AST_VAR_DECL_GROUP) {
        for (int i = 0; i < d->list.count; i++) d->list.items[i]->is_file_static = 1;
    } else {
        d->is_file_static = 1;
    }
    return d;
}

static char *anon_tag_name(void) {
    static int g_anon_tag_counter = 0;
    char buf[40];
    snprintf(buf, sizeof buf, "__v32_anon%d", g_anon_tag_counter++);
    return strdup(buf);
}

/* A parameter nobody named (`void leave(int);`). */
static char *unnamed_param_name(void) {
    static int unnamed_counter = 0;
    char buf[40];
    snprintf(buf, sizeof buf, "__v32_unnamed%d", unnamed_counter++);
    return strdup(buf);
}

static AstNode *make_func_header(AstNode *ret, const char *name, AstList params, int is_const, int line) {
    AstNode *f = ast_new(AST_FUNC_DECL, line);
    f->str1 = strdup(name);
    f->type = ret;
    f->list = params;
    f->str2 = is_const ? strdup("const") : NULL;
    return f;
}

/* ---- sizeof in a constant expression --------------------------------------
 *
 * `bool used[sizeof rainbow / sizeof (char *)];` needs the size of things
 * while still parsing. File-scope declarations are remembered as they are
 * reduced, and sizes are counted in words (everything scalar is one word
 * on Vircon32). Anything this cannot size -- a class with a base or
 * virtual functions, a local variable -- just fails to fold. */
static AstList g_parse_decls;

static void parse_register_decl(AstNode *d) {
    if (d == NULL) return;
    if (d->kind == AST_VAR_DECL_GROUP) {
        for (int i = 0; i < d->list.count; i++) parse_register_decl(d->list.items[i]);
        return;
    }
    if (d->kind == AST_VAR_DECL || d->kind == AST_TYPEDEF_DECL || d->kind == AST_CLASS_DECL ||
        d->kind == AST_UNION_DECL || d->kind == AST_ENUM_DECL)
        ast_list_append(&g_parse_decls, d);
}

/* The latest declaration of `name`: a variable (want_type 0) or a type. */
static AstNode *parse_find_decl(const char *name, int want_type) {
    for (int i = g_parse_decls.count - 1; i >= 0; i--) {
        AstNode *d = g_parse_decls.items[i];
        if ((d->kind == AST_VAR_DECL) == want_type) continue;
        if (d->str1 != NULL && strcmp(d->str1, name) == 0) return d;
    }
    return NULL;
}

static int parse_type_words(const AstNode *t, int *out);

static int parse_members_words(const AstNode *decl, int is_union, int *out) {
    int total = 0;
    if (decl->kind == AST_CLASS_DECL && decl->str2 != NULL) return 0;
    for (int i = 0; i < decl->list.count; i++) {
        const AstNode *m = decl->list.items[i];
        int w;
        if (m->kind == AST_ACCESS_SPEC) continue;
        if (m->kind != AST_VAR_DECL || !parse_type_words(m->type, &w)) return 0;
        if (is_union) { if (w > total) total = w; }
        else total += w;
    }
    *out = total;
    return 1;
}

static int parse_type_words(const AstNode *t, int *out) {
    int inner;
    if (t == NULL) return 0;
    switch (t->kind) {
        case AST_POINTER_TYPE:
        case AST_REFERENCE_TYPE:
        case AST_FUNC_PTR_TYPE:
            *out = 1;
            return 1;
        case AST_CONST_TYPE:
            return parse_type_words(t->a, out);
        case AST_ARRAY_TYPE:
            if (t->ival < 0 || !parse_type_words(t->a, &inner)) return 0;
            *out = t->ival * inner;
            return 1;
        case AST_IDENT: {
            const char *n = t->str1;
            if (strcmp(n, "int") == 0 || strcmp(n, "char") == 0 ||
                strcmp(n, "bool") == 0 || strcmp(n, "float") == 0) { *out = 1; return 1; }
            const AstNode *d = parse_find_decl(n, 1);
            if (d == NULL) return 0;
            if (d->kind == AST_TYPEDEF_DECL) return parse_type_words(d->type, out);
            if (d->kind == AST_ENUM_DECL) { *out = 1; return 1; }
            return parse_members_words(d, d->kind == AST_UNION_DECL, out);
        }
        default:
            return 0;
    }
}

static int parse_fold_sizeof(const AstNode *e, int *out) {
    if (e->type != NULL) return parse_type_words(e->type, out);
    const AstNode *x = e->a;
    if (x == NULL) return 0;
    if (x->kind == AST_STRING_LIT) {
        int n = 1;      /* the terminator */
        for (const char *p = x->str1; *p != '\0'; n++) {
            if (*p++ == '\\' && *p != '\0') ast_decode_escape(&p);
        }
        *out = n;
        return 1;
    }
    if (x->kind == AST_IDENT) {
        const AstNode *d = parse_find_decl(x->str1, 0);
        return d != NULL && parse_type_words(d->type, out);
    }
    return 0;
}

static AstNode *decl_group_new(int line) {
    return ast_new(AST_VAR_DECL_GROUP, line);
}

/* The name a conversion operator is stored under: "operator " + its target
 * type as written (`operator int`, `operator Vec2*`, `operator const
 * char*`) -- unique per target type, which is all that out-of-line
 * matching and sema's lookup need; sema.c mangles it to C (op_to_...). */
static void conversion_type_text(const AstNode *t, char *buf, size_t size) {
    size_t used = strlen(buf);
    if (t == NULL || used + 1 >= size) return;
    switch (t->kind) {
        case AST_CONST_TYPE:
            strncat(buf, "const ", size - used - 1);
            conversion_type_text(t->a, buf, size);
            break;
        case AST_POINTER_TYPE:
            conversion_type_text(t->a, buf, size);
            strncat(buf, "*", size - strlen(buf) - 1);
            break;
        case AST_REFERENCE_TYPE:
            conversion_type_text(t->a, buf, size);
            strncat(buf, "&", size - strlen(buf) - 1);
            break;
        case AST_QUALIFIED_ID:
            /* the last component only: classes and unions keep their bare names in the output, so
             * `operator a::D` (out of line) and `operator D` (in the class, in namespace a) are one */
            if (t->list.count > 0 && t->list.items[t->list.count - 1]->str1 != NULL)
                strncat(buf, t->list.items[t->list.count - 1]->str1, size - strlen(buf) - 1);
            break;
        default:
            if (t->str1 != NULL) strncat(buf, t->str1, size - used - 1);
            break;
    }
}

static char *conversion_operator_name(const AstNode *type) {
    char buf[256] = "operator ";
    conversion_type_text(type, buf, sizeof buf);
    return strdup(buf);
}

/* The namespace a `using` names (`outer::inner`), looked up from the
 * current scope outward for its first component, then member by member.
 * NULL (after an error message) if a component isn't a namespace. */
static Symbol *using_resolve_namespace(const AstList *path, int line) {
    Symbol *ns = NULL;
    for (int i = 0; i < path->count; i++) {
        const char *part = path->items[i]->str1;
        Symbol *s = (i == 0) ? symtab_lookup(g_symtab, part)
                             : symtab_lookup_in(ns->inner_scope, part);
        if (s == NULL || s->kind != SYM_NAMESPACE || s->inner_scope == NULL) {
            fprintf(stderr, "%s:%d: error: '%s' is not a namespace\n",
                    g_current_filename, line, part);
            g_parse_errors++;
            return NULL;
        }
        ns = s;
    }
    return ns;
}

/* `using namespace a::b;` */
static int using_namespace(const AstList *path, int line) {
    Symbol *ns = using_resolve_namespace(path, line);
    if (ns == NULL) return 0;
    symtab_add_using(g_symtab->current, ns->inner_scope);
    sema_note_using(ns->qualified_name, NULL);
    return 1;
}

/* `using a::b::name;` -- a type gets an alias symbol in the current scope
 * (so it lexes as a type here); a function or variable is noted for sema. */
static int using_name(const AstList *path, const char *name, int line) {
    Symbol *ns = using_resolve_namespace(path, line);
    if (ns == NULL) return 0;
    Symbol *m = symtab_lookup_in(ns->inner_scope, name);
    if (m == NULL && parse_enumerator_in_ns(ns->qualified_name, name)) {
        sema_note_using(ns->qualified_name, name);       /* `using a::RED;`: an enumerator */
        return 1;
    }
    if (m == NULL) {
        fprintf(stderr, "%s:%d: error: no '%s' is declared in namespace '%s'\n",
                g_current_filename, line, name, ns->qualified_name);
        g_parse_errors++;
        return 0;
    }
    if (m->kind == SYM_CLASS || m->kind == SYM_TYPEDEF || m->kind == SYM_ENUM ||
        m->kind == SYM_UNION || m->kind == SYM_NAMESPACE) {
        Symbol *alias = symtab_insert(g_symtab, g_symtab->current, name, m->kind);
        free(alias->qualified_name);
        alias->qualified_name = strdup(m->qualified_name);
        alias->inner_scope = m->inner_scope;
    }
    sema_note_using(ns->qualified_name, name);
    return 1;
}

/* Make `name` lex as TYPE_NAME from here on, unless it already does. */
static void declare_type_name(const char *name, SymbolKind kind) {
    if (g_c_mode && kind != SYM_TYPEDEF) {         /* a tag: its own namespace */
        c_tag_note(name);
        return;
    }
    Symbol *s = symtab_lookup(g_symtab, name);
    if (s != NULL && (s->kind == SYM_CLASS || s->kind == SYM_UNION ||
                      s->kind == SYM_ENUM  || s->kind == SYM_TYPEDEF)) return;
    symtab_insert(g_symtab, g_symtab->current, name, kind);
}

/* `typedef <tag definition> [*|&] name` -> the definition itself, plus a
 * typedef unless `name` is just the tag again. */
static AstNode *tag_typedef_group(AstNode *decl, int ptr, const char *name, int line) {
    AstNode *g = decl_group_new(line);
    ast_list_append(&g->list, decl);
    if (ptr != 0 || strcmp(decl->str1, name) != 0) {
        AstNode *t = tag_ref(decl->str1, line);
        AstNode *td = ast_new(AST_TYPEDEF_DECL, line);
        td->str1 = strdup(name);
        td->type = apply_ptr(t, ptr, line);
        symtab_insert(g_symtab, g_symtab->current, name, SYM_TYPEDEF);
        ast_list_append(&g->list, td);
    }
    return g;
}

/* `[2 ... 5] = v` -> `[2] = v, [3] = v, [4] = v, [5] = v` (GNU). */
static AstList expand_designator_ranges(AstList items) {
    int any = 0;
    for (int i = 0; i < items.count && !any; i++) {
        const AstNode *it = items.items[i];
        any = it->kind == AST_DESIG_INIT && it->list.count > 0 && it->list.items[0]->b != NULL;
    }
    if (!any) return items;
    AstList out = ast_list_new();
    for (int i = 0; i < items.count; i++) {
        AstNode *it = items.items[i];
        if (!(it->kind == AST_DESIG_INIT && it->list.count > 0 && it->list.items[0]->b != NULL)) {
            ast_list_append(&out, it);
            continue;
        }
        int lo = it->list.items[0]->ival, hi = it->list.items[0]->b->ival;
        for (int k = lo; k <= hi; k++) {
            AstNode *copy = ast_new(AST_DESIG_INIT, it->line);
            copy->list = ast_list_new();
            AstNode *idx = ast_new(AST_INT_LIT, it->line);
            idx->ival = k;
            ast_list_append(&copy->list, idx);
            for (int d = 1; d < it->list.count; d++) ast_list_append(&copy->list, it->list.items[d]);
            copy->a = (k == lo) ? it->a : ast_clone_expr(it->a);
            ast_list_append(&out, copy);
        }
    }
    return out;
}

/* `T name[] = { ... }`: take the first dimension from the initializer. */
static void size_unsized_array(AstList dims, const AstNode *init, int line) {
    if (dims.count == 0 || dims.items[0]->ival >= 0) return;
    if (init != NULL && init->kind == AST_INIT_LIST && init->list.count > 0) {
        /* with designators the length is the highest index written + 1 */
        int next = 0, len = 0;
        for (int i = 0; i < init->list.count; i++) {
            const AstNode *it = init->list.items[i];
            if (it->kind == AST_DESIG_INIT && it->list.count > 0 &&
                it->list.items[0]->kind == AST_INT_LIT)
                next = it->list.items[0]->ival;
            next++;
            if (next > len) len = next;
        }
        dims.items[0]->ival = len;
    } else if (init == NULL && g_c_mode) {
        /* `extern char names[];` -- the definition, elsewhere in the
         * file, has the size: merge_tentative_globals (ast.c) takes it
         * from there, and reports the array nobody defines. */
    } else {
        fprintf(stderr, "%s:%d: error: an array declared with empty brackets "
                "needs an initializer to take its size from\n",
                g_current_filename, line);
        g_parse_errors++;
        dims.items[0]->ival = 1;
    }
}

/* Turns `first` plus the carriers more_plain_declarators collected into
 * the declaration(s) of one statement: `first` alone, or an
 * AST_VAR_DECL_GROUP. Each carrier holds its own pointer flag (ival),
 * array dimensions (list, empty for a plain declarator) and initializer
 * (a); the base type is shared. */
static AstNode *finish_declarators(AstNode *first, AstNode *base, AstList more, int line) {
    if (more.count == 0) return first;
    AstNode *group = ast_new(AST_VAR_DECL_GROUP, line);
    ast_list_append(&group->list, first);
    for (int i = 0; i < more.count; i++) {
        AstNode *spec = more.items[i];
        symtab_insert(g_symtab, g_symtab->current, spec->str1, SYM_VAR);
        AstNode *resolved = ast_new(AST_VAR_DECL, spec->line);
        resolved->str1 = spec->str1;
        AstNode *t = apply_ptr(base, spec->ival, line);
        if (spec->list.count > 0) {
            size_unsized_array(spec->list, spec->a, spec->line);
            t = ast_wrap_array_dims(t, spec->list, line);
        }
        resolved->type = t;
        resolved->a = spec->a;
        ast_list_append(&group->list, resolved);
    }
    return group;
}
%}

%glr-parser
%locations
%define parse.error verbose

/*
 * 22 shift/reduce conflicts -- re-verified after fixing a real bug in
 * out_of_line_def's constructor rule (see the long comment on that
 * alternative below, and docs/DESIGN_NOTES.md, for the postmortem:
 * `Counter::Counter(...)` used to fail to parse entirely, which is a
 * different and worse thing than a benign shift/reduce conflict).
 *
 * The count landing back at 22 is not assumed to be a coincidence carried
 * over from before the fix -- it was re-checked against fresh
 * `bison -Wcounterexamples` output for this exact grammar. Specifically:
 * every one of the 22 derivation trees routes through either the
 * regular out-of-line method alternative (`type_spec qname_prefix
 * IDENTIFIER '(' ...`) or the destructor alternative (`qname_prefix '~'
 * TYPE_NAME '(' ')'`), both already part of the documented family below
 * (opt_virtual's nullable prefix vs. type_spec/qname_prefix-starting
 * alternatives, across the same three contexts: global scope, a
 * namespace body, a class body). The FIXED constructor alternative
 * (`qualified_type '(' ...`) does not appear in any of the 22 -- meaning
 * that specific fork is now fully and unambiguously resolved, not merely
 * hidden behind a passing conflict count.
 *
 * This is safe in every instance: bison's default is to prefer shift,
 * i.e. defer the decision rather than commit early, and the real fork
 * only needs one more token of lookahead anyway -- `(` right after
 * IDENTIFIER/TYPE_NAME means "this was a function/constructor/destructor
 * name", anything else means "this was a return type, keep going." Plain
 * 1-token lookahead, so no input can actually be misparsed; the conflict
 * is purely an artifact of *when* the tables notice the ambiguity, not a
 * parsing hazard. See the comment on opt_virtual/func_header, and the one
 * on out_of_line_def, for the grammar-level version of this explanation.
 *
 * If a future grammar edit changes this count, bison will error (rather
 * than warn) until %expect is updated -- treat that as a prompt to
 * re-run `bison -Wcounterexamples`, read every new counterexample (not
 * just the total, and not just assuming it matches a known-benign shape
 * -- see the postmortem for why that assumption failed once already),
 * and confirm the actual concrete input you care about still parses
 * correctly before trusting the new number.
 *
 * 64 -> 68: TAG_NAME (a C tag used bare, see c_tag_known). It starts a
 * type exactly where TYPE_NAME does, so it adds the same opt_virtual
 * shift/reduce TYPE_NAME already has, in the same four states (2, 26,
 * 218, 324 of parser.output) and nowhere else.
 */
/* 83 -> 84 for `std::string("x")` / `v::Channel(0)` as an expression (primary_expr: `qualified_type '(' ...`): at a
 * statement start `qualified_type .` followed by `(` may still be a type (type_spec) or the start of that
 * unnamed object; the GLR fork settles it one token later, as for the out-of-line constructor above.
 * 68 -> 83 for file-scope `static` (G6, linking several files): `STATIC
 * plain_top_decl` begins a second copy of the parser states that decide
 * between a declaration's alternatives, and so repeats the 15 shift/reduce
 * conflicts of the plain one, each resolved by the same GLR fork as its
 * twin. No new ambiguity: without that rule the count is 68. */
%expect 84
%expect-rr 1
/* 46 -> 47: the range-based for. After `for (` and a type, an IDENTIFIER
 * either follows an empty pointer_opt (reduce: `for (int x : v)`, and
 * the ordinary `for (int i = 0; ...)`) or is shifted by a declarator
 * form that takes the name straight after the type. Same fork a
 * declaration statement already has; here it shows up as its own state
 * because for_open is now a symbol of its own. */
/* 43 -> 46: STD_VECTOR, three more of the STD_ARRAY kind (below). */
/* Bumped from 42 to 43 -- one new shift/reduce conflict, from
 * primary_expr's `TYPE_NAME '(' args ')'` (an unnamed object,
 * `Enemy(1, 2, 3)`): at the start of a statement, TYPE_NAME followed by
 * '(' is either that (shift) or the return type of a Vircon32-style
 * function-pointer declaration, `int(int)* fp;` (reduce to type_spec).
 * GLR follows both; what is inside the parentheses -- values or types --
 * decides, and one of the two always dies there. */
/* Bumped from 39 to 42 -- three new shift/reduce conflicts, all on the
 * STD_ARRAY token (std::array<T, N>, see type_spec): it is one more
 * token a type can START with, so it joins the same opt_virtual/
 * func_header-vs-out_of_line_def family described above (one conflict
 * per place a declaration can start: top level, namespace body, class
 * body). */
/* Bumped from 27 to 39 -- twelve new shift/reduce conflicts, all from
 * type_spec's three elaborated-type-specifier alternatives (`struct X`,
 * `class X`, `union X`, `enum X` usable wherever a type is: `struct
 * Actor a;`, `struct Actor* find( enum Dir d )`, `typedef struct Actor
 * Hero;`). Verified by an actual bison run and by reading the
 * counterexamples, not by the total alone. No new KIND of conflict:
 *
 *   12 = 4 tokens x 3 states. CLASS, STRUCT, ENUM and UNION can now begin
 *        a type_spec, so each joins the eight tokens (IDENTIFIER,
 *        TYPE_NAME, int/float/void/bool/char, const) that already had the
 *        opt_virtual conflict -- "reduce an empty opt_virtual (this is a
 *        func_header) or shift (this is a var_decl / out_of_line_def /
 *        class_decl ...)" -- in each of the three states where a
 *        declaration can start: top level, namespace body, class body.
 *        Those states go from 8 conflicts each to 12.
 *
 * (A thirteenth showed up with the first draft of this change -- after
 * `friend class`, shift IDENTIFIER for `friend class X;` or reduce CLASS
 * toward a friend function returning the elaborated `class X` -- and was
 * removed rather than counted: see the FRIEND rule in `member`.)
 *
 * These are settled by the GLR fork a token or two later -- the '(' of a
 * function either follows the declarator name or it doesn't -- exactly
 * as the existing eight-token family is; the whole pre-existing test
 * suite still transpiles, compiles and runs identically, and sample 99
 * exercises the new forms through the real Vircon32 compiler.
 *
 * The tag-typedef work that came with it (name_tok instead of IDENTIFIER
 * as a class/union/enum/typedef name, forward declarations, `typedef
 * struct {...} Name;` -- see the prologue note and tag_typedef_decl)
 * adds NO conflicts, but only because the anonymous-struct form shares
 * class_decl's own body states through class_body; see that rule. */
/* Bumped from 25 to 27 -- two NEW shift/reduce conflicts, for var_decl's
 * new direct-initialization-with-constructor-args alternative
 * (`type_spec IDENTIFIER '(' arg_list ')'`, added alongside
 * AST_DIRECT_INIT -- see that alternative's own long doc comment for
 * the feature itself). Re-verified with an actual before/after bison
 * run on this exact grammar (removing just that one alternative and
 * regenerating reproduces the baseline 25 exactly), not assumed from a
 * plausible-sounding count.
 *
 * Both new conflicts are the SAME shape, at two different points in the
 * grammar's state machine: right after `type_spec`, with IDENTIFIER as
 * the lookahead, bison must choose between reducing `pointer_opt` to
 * empty (continuing toward this same production's OWN plain-declarator
 * alternative, `type_spec pointer_opt IDENTIFIER opt_initializer ...`)
 * or shifting IDENTIFIER directly (continuing toward the new
 * direct-init alternative instead) -- both paths consume the exact
 * same IDENTIFIER token next, so this is genuinely just "which
 * production is this," not two different tokens being confused for
 * each other.
 *
 * This is exactly the kind of ambiguity %glr-parser was declared to let
 * this grammar grow into (see the file's own header comment) rather
 * than needing to hand-disambiguate with extra lookahead or a parser-
 * generator switch: GLR forks the parse at this exact point and
 * pursues BOTH readings simultaneously, discarding whichever one fails
 * once the actual next token (a '(' , vs anything else -- ';', '=',
 * ',', '[') settles which alternative the source actually meant.
 * Unlike the established "shift always wins, single lookahead token
 * already settles it" family this file's other %expect bumps document
 * (opt_virtual's nullable prefix, `const`'s new leading token), THIS
 * conflict genuinely needs the fork -- bison's default shift
 * preference alone would silently break every ordinary, non-direct-init
 * declaration (`Shape shape;`, `Shape shape = x;`) by always committing
 * to the direct-init reading and then failing on the very next token
 * whenever it isn't '(' -- so this is the first shift/reduce conflict
 * in this grammar that actually exercises GLR's forking machinery for
 * real, not just a benign, already-resolved-by-shift artifact. Verified
 * directly, not just reasoned through: the full existing test suite
 * (74 samples, none of them previously using direct-init) still
 * transpiles and compiles identically after this addition, and a new
 * direct-init test compiles and runs correctly alongside it. */
/* Bumped from 23 to 26 for exactly three new shift/reduce conflicts,
 * added alongside `const`: CONST is a new leading token for
 * type_spec, and every OTHER token that can start type_spec (INT_KW,
 * FLOAT_KW, VOID_KW, BOOL_KW, CHAR_KW, TYPE_NAME) already triggers the
 * identical, long-standing out_of_line_def-vs-func_def ambiguity
 * explained on out_of_line_def itself, once per context where a
 * declaration can start (top-level, inside a namespace, inside a
 * class body) -- three contexts, three new conflicts, matching this
 * bump exactly. This is not a new KIND of conflict, just an existing,
 * already-benign one now also reachable through one more starting
 * token -- confirmed by reading the actual counterexamples this time
 * too, not assumed from the total alone: each one's own shift
 * derivation and reduce derivation are structurally identical to the
 * INT_KW/FLOAT_KW/etc conflicts already accounted for in the base 22
 * (see the very first %expect bump's own comment, still below), just
 * with `CONST type_spec` in place of a bare type keyword. Bison's own
 * default resolution (prefer shift) already handles this correctly
 * for the same reason the original family does. */

/* Dropped from 26 to 25 -- one FEWER conflict, not more -- for the
 * `pointer_opt` insertion into func_header's and out_of_line_def's first
 * alternatives (VIRCON32_QUIRKS.md entry #12: function return types can
 * now be a pointer or reference to T, not just plain T). This is a real,
 * bison-verified count (`bison -d src/parser.y`, comparing state tables
 * before and after this edit), not a guess -- the earlier draft of this
 * comment (kept out of the final version) assumed the count would be
 * unchanged and was wrong, which is exactly why this project's rule is
 * to run bison and read it rather than trust a plausible-sounding
 * prediction.
 *
 * What actually happened: before this change, out_of_line_def's first
 * alternative started `type_spec qname_prefix func_name ...` (no
 * pointer_opt), while var_decl's alternatives all start `type_spec
 * pointer_opt ...`. After a bare `type_spec` followed by IDENTIFIER,
 * the parser had to choose between reducing pointer_opt to nothing (var_decl
 * path) or shifting into qname_prefix (out_of_line_def path) -- that
 * fork was the "State 27" 1-shift/reduce conflict in the old table (see
 * `bison -v`'s .output file). Giving out_of_line_def its own
 * `pointer_opt` right after `type_spec`, matching var_decl exactly,
 * means both paths now agree on shifting through pointer_opt first, so
 * that particular fork no longer exists -- it merges into the states
 * already used for var_decl's own pointer_opt handling instead of
 * creating a new one. Confirmed by diffing `bison -v` output before and
 * after: the same four other conflict states persist unchanged (8, 1, 8,
 * 8 shift/reduce, matching the documented benign families elsewhere in
 * this file), and the old state 27 fork is simply gone, not moved
 * somewhere new and hidden.
 *
 * If a future grammar edit changes this count again, the same rule
 * applies: run bison, read the actual counterexamples, don't assume. */

/* Bumped from 22 to 23 for exactly one new, deliberately-accepted
 * shift/reduce conflict, added alongside function pointers: a
 * qualified type name (`Namespace::ClassName`) immediately followed by
 * '(' -- e.g. `Namespace::ClassName (*fp)(int);`, a standard-C
 * function-pointer declarator whose own RETURN type happens to be
 * qualified -- is, at that exact point, also a valid PREFIX of an
 * out-of-line constructor definition for that same qualified class
 * (`Namespace::ClassName(int x) { ... }`), which this grammar already
 * supported. Read this specific counterexample directly (not just
 * trusted the total count) before accepting it: bison's own default
 * resolution (prefer shift) picks the out-of-line-constructor reading,
 * which is also the correct, by-far-more-common one to prefer here --
 * a function pointer whose own return type is a qualified name is a
 * rare, unusual case, while out-of-line constructor definitions are
 * completely ordinary. Confirmed the genuinely different case this
 * round also surfaced (a real reduce/reduce conflict, VOID_KW
 * reachable two ways inside a function-pointer parameter list) was a
 * true defect, not a benign default -- fixed that one outright rather
 * than accepting it (see opt_func_ptr_param_list's own comment on it)
 * -- so this file's own reduce/reduce count stays at its permanent 0,
 * unlike this one shift/reduce addition. */

%union {
    AstNode *node;
    AstList list;
    char *str;
    int ival;
    double fval;
    AccessSpec access;
    /* INT_LITERAL / FLOAT_LITERAL / CHAR_LITERAL: the value plus the
     * object-like macro it was expanded from, if any (lexer.l reads the
     * pre-scan's @NAME@ annotation; see AstNode's macro_name). Carried in
     * the token's own semantic value -- never a side global -- because a
     * GLR parse may run this token's action long after the lexer moved
     * on. */
    struct { int ival; double fval; char *macro; int uns; } lit;
}

%token <str> IDENTIFIER TYPE_NAME TAG_NAME STRING_LITERAL
%token CLASS_FINAL   /* `final` in a class head: `class D final : public B` (see yylex) */
%token <lit> INT_LITERAL CHAR_LITERAL FLOAT_LITERAL

%token CLASS STRUCT ENUM UNION PUBLIC PRIVATE PROTECTED NAMESPACE TYPEDEF USING
%token RETURN IF ELSE DO WHILE FOR BREAK CONTINUE GOTO
%token SWITCH CASE DEFAULT
%token <ival> INT_KW
%token FLOAT_KW VOID_KW BOOL_KW CHAR_KW
%token NEW DELETE THIS VIRTUAL TRUE_KW FALSE_KW NULLPTR_KW OPERATOR SIZEOF CONST FRIEND
%token STATIC_CAST DYNAMIC_CAST CONST_CAST REINTERPRET_CAST
%token COLONCOLON ARROW EQ NE LE GE ANDAND OROR
%token PLUSEQ MINUSEQ STAREQ SLASHEQ INC DEC
%token SHL SHR ANDEQ OREQ XOREQ SHLEQ SHREQ
%token ASM VOLATILE NATIVE
%token MODEQ STATIC
%token STD_ARRAY STD_VECTOR
%token STATIC_ASSERT
%token ELLIPSIS ANON_STRUCT ANON_UNION ANON_ENUM EXTERN VA_ARG

%type <node> program top_decl namespace_decl class_decl member using_decl using_alias
%type <node> braced_init init_item
%type <list> init_items designation
%type <node> static_assert_stmt plain_top_decl
%type <node> designator
%type <node> func_decl func_def func_header var_decl typedef_decl tag_typedef_decl out_of_line_def native_decl
%type <node> enum_decl enumerator union_decl func_ptr_param_type implicit_int_header anon_tag_decl
%type <node> opt_member_init_list member_init
%type <node> block stmt for_init opt_initializer opt_array_initializer
%type <node> expr unary_expr postfix_expr primary_expr
%type <node> qualified_id_expr qualified_type type_spec tag_def_type param opt_base

%type <list> top_decl_list class_body member_list stmt_list
%type <list> param_list opt_param_list arg_list opt_arg_list qname_prefix
%type <list> member_init_list
%type <node> array_dim comma_expr comma_expr_opt
%type <str> string_seq
%type <list> switch_body enumerator_list union_member_list func_ptr_param_list opt_func_ptr_param_list array_bracket_list
%type <list> more_plain_declarators
%type <list> asm_string_list

%type <str> name_tok func_name operator_symbol
%type <access> access_spec
%type <ival> new_stars pointer_opt opt_virtual opt_const class_or_struct_kw cpp_cast_kw opt_class_final

/* `new T` followed by `*`: the star belongs to the type (`new T*[n]`), not to a
 * multiplication, as in C++. The rule `NEW type_spec` has the lowest
 * precedence so the shift wins without a reported conflict. */
%nonassoc NEW_PLAIN_PREC
%right '=' PLUSEQ MINUSEQ STAREQ SLASHEQ MODEQ ANDEQ OREQ XOREQ SHLEQ SHREQ
%right '?'
%left OROR
%left ANDAND
%left '|'
%left '^'
%left '&'
%left EQ NE
%left '<' '>' LE GE
%left SHL SHR
%left '+' '-'
%left '*' '/' '%'
%nonassoc SIZEOF_TYPE_PREC

%nonassoc LOWER_THAN_ELSE
%nonassoc ELSE

%start program

%%

program:
    top_decl_list
        {
            g_program = ast_new(AST_PROGRAM, 1);
            g_program->list = $1;
            $$ = g_program;
        }
    ;

top_decl_list:
      /* empty */               { $$ = ast_list_new();
            /* sizeof must fold from the very first declaration on: a
             * `_Static_assert(sizeof(int) == 1)` or `char b[sizeof(int)]`
             * at the top of the file (G9) */
            g_ast_sizeof_hook = parse_fold_sizeof; }
    | top_decl_list top_decl
        {
            $$ = $1;
            /* struct/union/enum definitions found inside this declaration
             * (see hoist_tag_def) come out ahead of it */
            g_ast_sizeof_hook = parse_fold_sizeof;
            for (int i = 0; i < g_hoisted_tags.count; i++) {
                parse_register_decl(g_hoisted_tags.items[i]);
                ast_list_append(&$$, g_hoisted_tags.items[i]);
            }
            g_hoisted_tags.count = 0;
            parse_register_decl($2);
            ast_list_append_flatten(&$$, $2);
        }
    ;

static_assert_stmt:
      STATIC_ASSERT '(' expr ')'
        { $$ = static_assert_decl($3, NULL, @1.first_line); }
    | STATIC_ASSERT '(' expr ',' string_seq ')'
        { $$ = static_assert_decl($3, $5, @1.first_line); }
    ;

/* The three declarations `static` may start at file scope (g_link_mode).
 * A nonterminal of their own so the `static` form shares the parser states
 * (and the GLR conflicts) of the plain one instead of duplicating them. */
plain_top_decl:
      func_def           { $$ = $1; }
    | func_decl ';'      { $$ = $1; }
    | var_decl ';'       { $$ = $1; }
    ;

top_decl:
      static_assert_stmt ';'  { $$ = $1; }
    | STATIC plain_top_decl   { $$ = mark_file_static($2); }
    | namespace_decl     { $$ = $1; }
    | using_decl         { $$ = $1; }
    | using_alias        { $$ = $1; }
    | class_decl ';'     { $$ = $1; }
    | enum_decl ';'      { $$ = $1; }
    | union_decl ';'     { $$ = $1; }
    | plain_top_decl     { $$ = $1; }
    | typedef_decl ';'   { $$ = $1; }
    | tag_typedef_decl ';' { $$ = $1; }
    | anon_tag_decl ';'
        {
            /* `enum { RED, GREEN };` -- constants with no type name */
            $$ = $1;
        }
    | EXTERN var_decl ';'
        {
            /* C input only (see the lexer's "extern" rule) */
            $$ = $2;
            if ($$->kind == AST_VAR_DECL_GROUP) {
                for (int i = 0; i < $$->list.count; i++) $$->list.items[i]->is_extern = 1;
            } else {
                $$->is_extern = 1;
            }
        }
    | EXTERN func_decl ';'   { $$ = $2; }
    | implicit_int_header ';'
        {
            $$ = $1;
            symtab_pop_scope(g_symtab);
        }
    | implicit_int_header block
        {
            $$ = $1;
            $$->kind = AST_FUNC_DEF;
            $$->a = $2;
            symtab_pop_scope(g_symtab);
        }
    | class_or_struct_kw name_tok ';'
        {
            /* Forward declaration, `struct Actor;` -- only has to make
             * the name usable as a type before its definition. Emits
             * nothing: emit_forward_declarations already writes
             * `struct X;` for every class this file defines. */
            declare_type_name($2, SYM_CLASS);
            /* ... and, for a class this file only declares (its definition
             * is in another file of a separately transpiled program), the
             * name gets `struct X;` too, so a pointer to it is a type. */
            if (!g_c_mode) ast_list_append(&g_cxx_fwd_tags, ast_ident($2, @1.first_line));
            $$ = decl_group_new(@1.first_line);
        }
    | UNION name_tok ';'
        {
            declare_type_name($2, SYM_UNION);
            $$ = decl_group_new(@1.first_line);
        }
    | native_decl ';'    { $$ = $1; }
    | out_of_line_def    { $$ = $1; }
    ;

/* `native X;` -- declares X as an opaque type whose real definition
 * lives in a C header v32c++ passes through but never parses (see
 * docs/NATIVE_PASSTHROUGH.md). The terminating ';' belongs to top_decl's
 * `native_decl ';'` alternative, exactly like typedef_decl -- this rule
 * must NOT also consume one (an earlier draft did, which silently
 * demanded `native X;;` and turned a plain `native X;` into a syntax
 * error at whatever token followed).
 *
 * The TYPE_NAME alternative makes redeclaration idempotent: once `X` is
 * in the symbol table the lexer hands it back as TYPE_NAME, and the
 * same `native date_info;` legitimately appears in more than one v32/
 * header (time.hpp and anything else that touches date_info), so a
 * second inclusion must not be a syntax error. No second symtab insert
 * is needed -- the name is already there. Whether the earlier entry was
 * itself a `native` (rather than an ordinary typedef/class of the same
 * name) is sema's question, not the grammar's. */
native_decl:
      NATIVE IDENTIFIER
        {
            symtab_insert(g_symtab, g_symtab->current, $2, SYM_TYPEDEF);
            $$ = ast_new(AST_NATIVE_DECL, @1.first_line);
            $$->str1 = strdup($2);
        }
    | NATIVE TYPE_NAME
        {
            $$ = ast_new(AST_NATIVE_DECL, @1.first_line);
            $$->str1 = strdup($2);
        }
    ;

/* ---- namespaces --------------------------------------------------- */

namespace_decl:
    NAMESPACE IDENTIFIER
        {
            /* Namespaces are reopenable: `namespace v32 { ... }` appearing
             * twice in the same TU should extend the same member set, not
             * create two disjoint ones (this matters for the hardware
             * namespaces -- v32::, ioports:: -- which real programs will
             * reopen across multiple headers).
             *
             * SIMPLIFICATION: this assumes a namespace is always reopened
             * at the same lexical nesting depth as its first opening (true
             * for flat top-level hardware namespaces). A production
             * version would separate "lexical parent scope" from
             * "namespace member set" the way real compilers do, so a
             * namespace could be legally reopened at different points
             * without corrupting the scope-pop parent chain. */
            Symbol *nsym = symtab_lookup_own(g_symtab->current, $2);
            if (nsym == NULL) {
                nsym = symtab_insert(g_symtab, g_symtab->current, $2, SYM_NAMESPACE);
            }
            if (nsym->inner_scope == NULL) {
                symtab_push_scope(g_symtab, $2, 0);
                nsym->inner_scope = g_symtab->current;
            } else {
                g_symtab->current = nsym->inner_scope;
            }
        }
    '{' top_decl_list '}'
        {
            symtab_pop_scope(g_symtab);
            $$ = ast_new(AST_NAMESPACE_DECL, @1.first_line);
            $$->str1 = strdup($2);
            $$->list = $5;
        }
    ;

/* ---- using -----------------------------------------------------------
 *
 *   using namespace v32;            every name in v32 visible unqualified
 *   using namespace outer::inner;
 *   using v32::Keyboard;            one name (a type, function, variable)
 *   using Score = int;              C++11 alias: a typedef
 *
 * A directive is attached to the symbol-table scope it is written in (file,
 * namespace or block), so the lexer sees the namespace's TYPES from there
 * on; sema_note_using tells sema, for unqualified function calls (see
 * sema.c, "using-directives and using-declarations"). A using-declaration
 * of a type makes an alias symbol for it here. `std` is not a namespace in
 * this project -- `using namespace std;` / `using std::x;` are handled by
 * the lexer (they enable `array<T, N>` / `vector<T>` without `std::`) and
 * never reach these rules. Emits no C: namespace members already have
 * file-scope C names. */

using_decl:
      USING NAMESPACE name_tok ';'
        {
            AstList path = ast_list_new();
            ast_list_append(&path, ast_ident($3, @3.first_line));
            if (!using_namespace(&path, @3.first_line)) YYERROR;
            $$ = decl_group_new(@1.first_line);
        }
    | USING NAMESPACE qname_prefix name_tok ';'
        {
            AstList path = $3;   /* a copy: GLR semantic values are const here */
            ast_list_append(&path, ast_ident($4, @4.first_line));
            if (!using_namespace(&path, @3.first_line)) YYERROR;
            $$ = decl_group_new(@1.first_line);
        }
    | USING qname_prefix name_tok ';'
        {
            if (!using_name(&$2, $3, @3.first_line)) YYERROR;
            $$ = decl_group_new(@1.first_line);
        }
    ;

using_alias:
    USING name_tok '=' type_spec pointer_opt ';'
        {
            /* `using Name = Type;` is `typedef Type Name;` */
            symtab_insert(g_symtab, g_symtab->current, $2, SYM_TYPEDEF);
            $$ = ast_new(AST_TYPEDEF_DECL, @2.first_line);
            $$->str1 = strdup($2);
            $$->type = apply_ptr($4, $5, @4.first_line);
        }
    ;

/* ---- classes -------------------------------------------------------- */

class_decl:
    class_or_struct_kw name_tok opt_class_final opt_base
        {
            /* Register the class *before* the body is scanned, so that
             * self-referential members (`Node *next;`) and constructor/
             * destructor declarations -- which re-mention the class's own
             * name, now classified as TYPE_NAME by the lexer -- resolve
             * correctly. See driver.h for the single-class-at-a-time
             * caveat (no nested classes yet). */
            if (g_c_mode) {
                /* a tag: not a name the lexer may ever see as a type */
                c_tag_note($2);
                g_current_class_sym = NULL;
                symtab_push_scope(g_symtab, "__tag", 1);
            } else {
            g_current_class_sym = symtab_insert(g_symtab, g_symtab->current, $2, SYM_CLASS);
            symtab_push_scope(g_symtab, $2, 1);
            g_current_class_sym->inner_scope = g_symtab->current;

            /* Injected class name (C++ [class.pre]): within its own body,
             * a class's name is implicitly visible as if it were a member
             * of itself. Without this, a self-qualified reference like
             * `Counter::Counter` breaks: the "::" arms pending_qualifier
             * to look *inside* Counter's own scope, but the constructor
             * rule (TYPE_NAME '(' ...) never inserts "Counter" as a
             * symbol under its own name -- it doesn't need to for the
             * in-class case, since it's just reusing the already-
             * registered class name. So the lookup for the second
             * "Counter" in an out-of-line `Counter::Counter(...)` or
             * `Counter::~Counter()` fails, falls back to plain
             * IDENTIFIER, and the parser -- correctly, given that input
             * -- rejects it expecting another "::". Confirmed against a
             * real failing build and a hand-traced parser.output before
             * landing on this as the actual root cause; see
             * docs/DESIGN_NOTES.md for the full story, including why an
             * earlier, different fix (in out_of_line_def's grammar) was
             * necessary but not sufficient on its own. */
            Symbol *injected = symtab_insert(g_symtab, g_symtab->current, $2, SYM_CLASS);
            injected->inner_scope = g_symtab->current;
            }
        }
    class_body
        {
            symtab_pop_scope(g_symtab);
            $$ = ast_new(AST_CLASS_DECL, @1.first_line);
            $$->str1 = strdup($2);
            $$->str2 = $4 ? strdup($4->str1) : NULL;
            /* Inheritance access-specifier (public/private/protected),
             * carried on $4 (see opt_base) -- meaningless when $4/str2 is
             * NULL (no base at all), but ACC_PUBLIC is a harmless inert
             * default for that case rather than leaving it uninitialized. */
            $$->access = $4 ? $4->access : ACC_PUBLIC;
            $$->list = $6;
            $$->virt_spec = $3;
            $$->ival = $1; /* is_struct -- see class_or_struct_kw below and
                AST_CLASS_DECL's own doc comment in ast.h for what this
                controls (only the default member-access level; every
                other piece of this project's class machinery applies
                identically either way) */
            g_current_class_sym = NULL;
            tag_decl($$);
        }
    ;

/* One shared nonterminal for the braces-and-members part, so a named
 * class_decl and tag_typedef_decl's anonymous `typedef struct { ... } X;`
 * run through the SAME parser states -- as two separate inline
 * `'{' member_list '}'` sequences, bison builds a second copy of the
 * member-list state and with it a second copy of that state's 12
 * (benign, opt_virtual) shift/reduce conflicts. */
class_body:
    '{' member_list '}'    { $$ = $2; }
    ;

/* Distinguishes `class` from `struct` at the very first token of
 * class_decl -- real C++'s only actual difference between the two
 * (default member access before any explicit public:/private:/
 * protected: label) lives entirely in this single ival value, read by
 * sema.c's compute_layout(); nothing else in this grammar, sema.c's
 * layout computation, lower.c, or codegen.c needs to know or care which
 * keyword originally declared a given class. */
class_or_struct_kw:
      CLASS   { $$ = 0; }
    | STRUCT  { $$ = 1; }
    ;

/* `final` after a class's name: no class may derive from it. The lexer
 * turns `final` into CLASS_FINAL only in exactly this position (after
 * `class Name` / `struct Name`, before ':' or '{'), so `final` stays an
 * ordinary identifier everywhere else. */
opt_class_final:
      /* empty */   { $$ = 0; }
    | CLASS_FINAL   { $$ = VIRT_SPEC_FINAL; }
    ;

opt_base:
      /* empty */                { $$ = NULL; }
    | ':' PUBLIC TYPE_NAME
        {
            /* Represented as a plain AST_IDENT carrying the base name in
             * str1 and the inheritance access-specifier in ->access --
             * reusing ast_ident() rather than adding a new semantic-value
             * type just to pair a string with an enum. class_decl's
             * action below unpacks both fields. */
            $$ = ast_ident($3, @3.first_line);
            $$->access = ACC_PUBLIC;
        }
    | ':' PRIVATE TYPE_NAME
        {
            $$ = ast_ident($3, @3.first_line);
            $$->access = ACC_PRIVATE;
        }
    | ':' PROTECTED TYPE_NAME
        {
            $$ = ast_ident($3, @3.first_line);
            $$->access = ACC_PROTECTED;
        }
    ;

member_list:
      /* empty */          { $$ = ast_list_new(); }
    | member_list member   { $$ = $1; ast_list_append_flatten(&$$, $2); }
    ;

member:
      access_spec ':'
        {
            $$ = ast_new(AST_ACCESS_SPEC, @1.first_line);
            $$->access = $1;
        }
    | func_decl ';'   { $$ = $1; }
    | func_decl '=' INT_LITERAL ';'
        {
            /* A pure virtual function, `virtual void draw(Video &v) = 0;`.
             * The vtable needs SOMETHING in the slot, so the declaration
             * becomes a definition with a do-nothing body (returning 0 /
             * a null pointer where a value is expected) -- exactly what
             * programs written for this transpiler used to spell out by
             * hand. Not enforced: nothing stops an abstract class from
             * being instantiated, and a derived class that forgets to
             * override gets the do-nothing body. */
            if ($3.ival != 0 || $1->ival != 1) {
                yyerror("'= 0' is only valid on a virtual function (a pure virtual)");
                g_parse_errors++;
                YYERROR;
            }
            $$ = $1;
            $$->kind = AST_FUNC_DEF;
            $$->is_pure = 1;
            $$->a = ast_new(AST_BLOCK, @1.first_line);
            $$->a->list = ast_list_new();
            AstNode *rt = $$->type;
            while (rt != NULL && rt->kind == AST_CONST_TYPE) rt = rt->a;
            AstNode *value = NULL;
            if (rt != NULL && rt->kind == AST_POINTER_TYPE) {
                value = ast_new(AST_NULL_LIT, @1.first_line);
            } else if (rt != NULL && rt->kind == AST_IDENT && strcmp(rt->str1, "void") != 0) {
                Symbol *sym = symtab_lookup(g_symtab, rt->str1);
                AstNode *zero = ast_new(AST_INT_LIT, @1.first_line);
                zero->ival = 0;
                if (sym == NULL) {
                    value = zero;                 /* int, float, bool, char */
                } else if (sym->kind == SYM_ENUM) {
                    value = ast_new(AST_CAST, @1.first_line);
                    value->type = rt;
                    value->a = zero;
                }                                  /* a class: no value to make up */
            }
            if (value != NULL) {
                AstNode *ret = ast_new(AST_RETURN, @1.first_line);
                ret->a = value;
                ast_list_append(&$$->a->list, ret);
            }
        }
    | func_def        { $$ = $1; }
    | var_decl ';'     { $$ = $1; }
    | var_decl ':' expr ';'
        {
            /* A bit-field, `int level : 6;`. Vircon32 C has none. By
             * default the member is kept as an ordinary full-word one and
             * the width is dropped, with a warning; --reject-bit-fields
             * makes it an error instead, for code that depends on the
             * packing or the wrap-around. The explanation is printed once
             * per run, each further bit-field gets one line. */
            static int explained = 0;
            const char *name = ($1->kind == AST_VAR_DECL && $1->str1 != NULL) ? $1->str1 : "?";
            int width = 0;
            int have_width = ast_fold_int($3, parse_enum_value, &width);
            if (g_reject_bit_fields) {
                fprintf(stderr, "%s:%d: error: bit-field '%s' (--reject-bit-fields): "
                        "Vircon32 C has no bit-fields -- declare the member as a "
                        "plain int and mask it where it is written\n",
                        g_current_filename, @2.first_line, name);
                g_parse_errors++;
            } else {
                if (have_width)
                    v32_warnf("bit-field", "%s:%d: warning: bit-field '%s : %d' is stored as a "
                            "full 32-bit member\n", g_current_filename, @2.first_line, name, width);
                else
                    v32_warnf("bit-field", "%s:%d: warning: bit-field '%s' is stored as a "
                            "full 32-bit member\n", g_current_filename, @2.first_line, name);
                if (!explained) {
                    explained = 1;
                    fprintf(stderr,
                        "    note: Vircon32 C has no bit-fields, so each one becomes an ordinary\n"
                        "    member of its declared type and the width is ignored. What changes:\n"
                        "      - size and layout: every bit-field takes a whole word, so the struct\n"
                        "        is larger, sizeof differs, and it no longer matches a packed layout\n"
                        "        (a file format, a hardware register, a union overlay);\n"
                        "      - range: a value that does not fit the declared width is kept whole\n"
                        "        instead of being truncated -- no wrap-around on overflow, and a\n"
                        "        1-bit signed field holds 1, not -1;\n"
                        "      - a zero-width or unnamed padding bit-field is not supported.\n"
                        "    Code that only uses bit-fields as small flags and counters behaves the\n"
                        "    same. Use --reject-bit-fields to make this an error. (Shown once.)\n");
                }
            }
            $$ = $1;
        }
    | FRIEND class_or_struct_kw name_tok ';'
        {
            /* `friend class X;` / `friend struct X;`. name_tok since X
             * may or may not be a known type yet (a forward declaration
             * `class X;`, or X's own definition earlier in the file,
             * makes it a TYPE_NAME); class_or_struct_kw rather than a
             * literal CLASS so this rule and type_spec's elaborated
             * `class X` agree on the first reduction and the choice
             * between them is left to the ';' -- which removes the
             * shift/reduce conflict a literal `FRIEND CLASS IDENTIFIER`
             * has against type_spec. The original note follows.
             *
             * X is very commonly a class this file hasn't
             * DEFINED yet at this point in the source (the classic
             * mutually-friending pair, each one naming the other before
             * either body has been fully parsed), so it can't possibly
             * have been registered as a TYPE_NAME by the time this rule
             * fires -- see class_decl's own header-line action for
             * where that registration actually happens, always no
             * earlier than the friended class's own definition. Left
             * entirely unresolved here; sema.c's compute_layout does
             * the actual find_class lookup once the WHOLE program's
             * class registry is known, order-independent, exactly like
             * every other "class named before it's necessarily been
             * seen" case in this project (a base class named in
             * `opt_base` is the one existing precedent, though that one
             * DOES require a prior TYPE_NAME -- friendship is looser
             * than inheritance in real C++ specifically to allow this). */
            $$ = ast_new(AST_FRIEND_CLASS, @1.first_line);
            $$->str1 = strdup($3);
        }
    | FRIEND func_header ';'
        {
            /* `friend ReturnType f(params);` -- reuses func_header
             * completely unchanged (same AST_FUNC_DECL shape an
             * ordinary bodyless method prototype would get), then
             * relabels the node's own `kind` to AST_FRIEND_FUNC_DECL --
             * see that kind's own doc comment (ast.h) for why a
             * DIFFERENT kind, not a flag bit on AST_FUNC_DECL, is the
             * right shape here. `opt_virtual` deliberately NOT allowed
             * in front (unlike func_decl's own `opt_virtual func_header`)
             * -- a friend function isn't a member at all, so "virtual"
             * has no meaning on one; real C++ rejects this combination
             * outright, and this project matches that by simply never
             * offering the grammar shape rather than parsing it and
             * discarding the keyword silently. */
            $$ = $2;
            $$->kind = AST_FRIEND_FUNC_DECL;
            symtab_pop_scope(g_symtab); /* func_header pushed a param
                scope at '(' (see its own header comment) that only
                func_decl's/func_def's own actions normally pop --
                bypassing both of those here (this is neither: no body,
                and not itself a member), so this rule pops it directly,
                same as func_decl's own action does for an ordinary
                bodyless prototype. */
        }
    ;

access_spec:
      PUBLIC     { $$ = ACC_PUBLIC; }
    | PRIVATE    { $$ = ACC_PRIVATE; }
    | PROTECTED  { $$ = ACC_PROTECTED; }
    ;

/* ---- functions -------------------------------------------------------
 *
 * func_header pushes a fresh "function scope" right after '(' so that
 * parameters are visible for lookup while the parameter list itself is
 * being parsed, and (for func_def) remain visible while the body's block
 * is parsed -- block's own scope nests *inside* this one, so params are
 * found via the normal enclosing-scope walk. func_decl pops this scope
 * immediately (no body will ever use it); func_def pops it after the body
 * has been fully parsed.
 */

opt_virtual:
      /* empty */  { $$ = 0; }
    | VIRTUAL      { $$ = 1; }
    ;
/* opt_virtual's ε alternative is the direct cause of 21 of this grammar's
 * shift/reduce conflicts (see the %expect comment at the top of the file
 * for the full explanation). In short: because opt_virtual can match
 * nothing, func_decl/func_def (= opt_virtual func_header) and var_decl
 * (which has no such prefix) both effectively "start" at type_spec from
 * the parser's point of view, and the tables can't tell which rule they're
 * in until they see whether '(' follows the first IDENTIFIER. Bison's
 * default shift resolves this correctly by deferring that decision rather
 * than committing early -- nothing to fix here, just something to
 * remember if this area of the grammar gets restructured later. */

opt_const:
      /* empty */  { $$ = 0; }
    | CONST        { $$ = 1; }
    | opt_const IDENTIFIER
        {
            /* C++11 virt-specifiers, `override` and `final`, after the
             * parameter list (and const). Contextual keywords, not
             * reserved words -- `int final;` stays an ordinary
             * declaration everywhere else -- so they arrive as an
             * IDENTIFIER, and only these two spellings are accepted in
             * this position. The value is a bit set: 1 const,
             * VIRT_SPEC_OVERRIDE, VIRT_SPEC_FINAL (ast.h). */
            int bit = 0;
            if (!g_c_mode && strcmp($2, "override") == 0) bit = VIRT_SPEC_OVERRIDE;
            else if (!g_c_mode && strcmp($2, "final") == 0) bit = VIRT_SPEC_FINAL;
            if (bit == 0) {
                yyerror("expected 'override', 'final', ';' or a function body "
                        "after the parameter list");
                g_parse_errors++;
                YYERROR;
            }
            $$ = $1 | bit;
        }
    ;
/* Unlike opt_virtual just above, this sits AFTER a func_header's own
 * closing ')', not before type_spec -- structurally a different
 * position, not the same "can match nothing before type_spec" shape
 * that makes opt_virtual's own ε alternative so conflict-heavy. By the
 * point opt_const is reached, the parser has already fully committed
 * to "this is a function" (an entire parameter list has already been
 * shifted), so there's no equivalent var_decl-vs-func_decl ambiguity
 * left to resolve here -- whether const matched or not, what follows
 * (';' for a bare declaration, '{' or ':' for a definition) is decided
 * by ordinary lookahead independent of opt_const's own presence. This
 * reasoning hasn't been confirmed by an actual bison run, though --
 * unlike everywhere else in this file, no %expect number was bumped
 * for this addition, deliberately: if this reasoning is wrong, bison
 * will error on the next regeneration and name the actual conflict,
 * which is the honest way to find out rather than guessing a number
 * here that might not hold up. */

/* ---- operator overloading: `operator+`, `operator==`, `operator[]`, etc.
 * are just another spelling of "the function's own name" wherever
 * func_header spells one out of IDENTIFIER -- func_name below is a drop-in
 * replacement for IDENTIFIER in exactly those spots (func_header's first
 * alternative here, and out_of_line_def's regular-method alternative),
 * producing an ordinary string like "operator+" that flows through
 * everything downstream (attach_out_of_line matching, vtable slot keys)
 * exactly like any other function name. The one place that DOES need to
 * know it's an operator is sema.c's mangle(), which maps it to a
 * C-identifier-safe fragment (op_add, op_eq, ...) the same way it already
 * maps a destructor's "~Foo" to "dtor" -- see mangle_operator_symbol()
 * there.
 *
 * Supported: every C++ operator but the unary & (sema.c rejects its
 * declaration) and new/delete: + - * / % & | ^ << >> && || , the comparisons,
 * all the compound assignments, = ! ~ [] () ++ -- and ->. Unary vs. binary
 * (+ - * &) needs no special grammar handling at all -- it falls out entirely
 * from how many parameters the surrounding param list happens to have,
 * exactly the same way it would for any other overloaded method name.
 * (`++`/`--`: prefix is `operator++()`, postfix `operator++(int)` with C++'s
 * dummy int parameter -- sema.c passes a literal 0 for it; see
 * resolve_operator_use's AST_UNOP case.)
 *
 * `operator ReturnType()` (conversion operators) has its own func_header
 * alternative below: no separate return-type token is written there.
 */

func_name:
      IDENTIFIER            { $$ = $1; }
    | OPERATOR operator_symbol   { $$ = $2; }
    ;

operator_symbol:
      '+'       { $$ = strdup("operator+"); }
    | '-'       { $$ = strdup("operator-"); }
    | '*'       { $$ = strdup("operator*"); }
    | '/'       { $$ = strdup("operator/"); }
    | '='       { $$ = strdup("operator="); }
    | '!'       { $$ = strdup("operator!"); }
    | EQ        { $$ = strdup("operator=="); }
    | NE        { $$ = strdup("operator!="); }
    | '<'       { $$ = strdup("operator<"); }
    | '>'       { $$ = strdup("operator>"); }
    | LE        { $$ = strdup("operator<="); }
    | GE        { $$ = strdup("operator>="); }
    | PLUSEQ    { $$ = strdup("operator+="); }
    | MINUSEQ   { $$ = strdup("operator-="); }
    | STAREQ    { $$ = strdup("operator*="); }
    | SLASHEQ   { $$ = strdup("operator/="); }
    | '[' ']'   { $$ = strdup("operator[]"); }
    | '(' ')'   { $$ = strdup("operator()"); }
    | INC       { $$ = strdup("operator++"); }   /* prefix: (); postfix: (int) */
    | DEC       { $$ = strdup("operator--"); }
    | '%'       { $$ = strdup("operator%"); }
    | '&'       { $$ = strdup("operator&"); }    /* binary; the unary form is rejected in sema.c */
    | '|'       { $$ = strdup("operator|"); }
    | '^'       { $$ = strdup("operator^"); }
    | '~'       { $$ = strdup("operator~"); }
    | SHL       { $$ = strdup("operator<<"); }
    | SHR       { $$ = strdup("operator>>"); }
    | MODEQ     { $$ = strdup("operator%="); }
    | ANDEQ     { $$ = strdup("operator&="); }
    | OREQ      { $$ = strdup("operator|="); }
    | XOREQ     { $$ = strdup("operator^="); }
    | SHLEQ     { $$ = strdup("operator<<="); }
    | SHREQ     { $$ = strdup("operator>>="); }
    | ANDAND    { $$ = strdup("operator&&"); }
    | OROR      { $$ = strdup("operator||"); }
    | ARROW     { $$ = strdup("operator->"); }
    | ','       { $$ = strdup("operator,"); }
    ;

func_header:
      type_spec pointer_opt func_name '(' { symtab_push_scope(g_symtab, NULL, 0); } opt_param_list ')' opt_const
        {
            /* Overload note: this inserts every overload of `name` into
             * the same bucket, later ones shadowing earlier ones for
             * lookup purposes. That's harmless for this skeleton, since
             * the symbol table is only consulted for type-vs-value
             * classification here, not signature matching -- but real
             * overload *resolution* (picking the right overload at a call
             * site) needs a proper per-scope overload set, which belongs
             * in the semantic-analysis pass over the AST, not in this
             * table. */
            symtab_insert(g_symtab, g_symtab->current->parent, $3, SYM_FUNC);
            $$ = ast_new(AST_FUNC_DECL, @3.first_line);
            $$->str1 = strdup($3);
            $$->type = apply_ptr($1, $2, @1.first_line); /* pointer_opt lets a function's return type be
                              a pointer or reference to T -- see
                              docs/VIRCON32_QUIRKS.md entry #12 for why
                              this was missing and what closing it
                              required on the lowering side. */
            $$->list = $6;
            $$->virt_spec = $8 & (VIRT_SPEC_OVERRIDE | VIRT_SPEC_FINAL);
            $$->str2 = ($8 & 1) ? strdup("const") : NULL; /* see AST_FUNC_DECL's
                own doc comment in ast.h for this field's meaning here --
                str2 is otherwise completely unused across this whole
                func_decl/func_def/out_of_line_def family, confirmed
                directly before repurposing it, not assumed. */
        }
    | TYPE_NAME '(' { symtab_push_scope(g_symtab, NULL, 0); } opt_param_list ')'
        {
            /* Constructor: the name token is TYPE_NAME because it's the
             * enclosing class's own (already-registered) name -- see
             * class_decl above. No return type. */
            $$ = ast_new(AST_FUNC_DECL, @1.first_line);
            $$->str1 = strdup($1);
            $$->type = NULL;
            $$->list = $4;
        }
    | OPERATOR type_spec pointer_opt '(' { symtab_push_scope(g_symtab, NULL, 0); } ')' opt_const
        {
            /* A conversion operator, `operator int() const`: no return
             * type is written -- the target type IS the return type. Named
             * "operator <type>" (conversion_operator_name); sema.c inserts
             * the call wherever an object of the class is used as that
             * type (see "conversion operators" there). */
            $$ = ast_new(AST_FUNC_DECL, @1.first_line);
            $$->type = apply_ptr($2, $3, @2.first_line);
            $$->str1 = conversion_operator_name($$->type);
            $$->list = ast_list_new();
            $$->virt_spec = $7 & (VIRT_SPEC_OVERRIDE | VIRT_SPEC_FINAL);
            $$->str2 = ($7 & 1) ? strdup("const") : NULL;
        }
    | '~' TYPE_NAME '(' ')' opt_const
        {
            symtab_push_scope(g_symtab, NULL, 0); /* kept for symmetry with the pop in func_decl/func_def */
            $$ = ast_new(AST_FUNC_DECL, @1.first_line);
            $$->virt_spec = $5 & (VIRT_SPEC_OVERRIDE | VIRT_SPEC_FINAL);   /* `~Spark() override { }` */
            size_t len = strlen($2) + 2;
            char *dtor_name = malloc(len);
            snprintf(dtor_name, len, "~%s", $2);
            $$->str1 = dtor_name;
            $$->type = NULL;
            $$->list = ast_list_new();
        }
    ;

/* C: a function with no return type written is `int` (`main(argc, argv)`).
 * File scope only -- inside a function `f(x);` is a call. */
implicit_int_header:
    IDENTIFIER '(' { symtab_push_scope(g_symtab, NULL, 0); } opt_param_list ')'
        {
            symtab_insert(g_symtab, g_symtab->current->parent, $1, SYM_FUNC);
            $$ = make_func_header(ast_ident("int", @1.first_line), $1, $4, 0, @1.first_line);
        }
    ;

/* C: `struct { ... } name;` -- a struct or union with no tag (the lexer
 * only produces these tokens for C input, see yylex in lexer.l). */
anon_tag_decl:
      ANON_STRUCT
        {
            g_current_class_sym = NULL;
            symtab_push_scope(g_symtab, "__anonymous", 1);
        }
      class_body
        {
            symtab_pop_scope(g_symtab);
            $$ = ast_new(AST_CLASS_DECL, @1.first_line);
            $$->str1 = anon_tag_name();
            $$->str2 = NULL;
            $$->access = ACC_PUBLIC;
            $$->list = $3;
            $$->ival = 1;
        }
    | ANON_UNION '{' union_member_list '}'
        {
            $$ = ast_new(AST_UNION_DECL, @1.first_line);
            $$->str1 = anon_tag_name();
            $$->list = $3;
        }
    | ANON_ENUM '{' enumerator_list '}'
        {
            parse_record_enum_values(&$3, NULL, 0);
            $$ = ast_new(AST_ENUM_DECL, @1.first_line);
            $$->str1 = anon_tag_name();
            $$->list = $3;
        }
    ;

func_decl:
    opt_virtual func_header
        {
            $$ = $2;
            $$->ival = $1; /* virtual-ness, per parsing -- see AST_FUNC_DECL
                             * in ast.h. Note this reflects only what was
                             * literally written here; sema.c's vtable
                             * builder may ALSO set this to 1 on a class
                             * whose method silently overrides an inherited
                             * virtual slot without repeating the keyword
                             * (matching real C++), so by the time sema has
                             * run, ival means "is this virtual", not just
                             * "was 'virtual' written on this exact line". */
            symtab_pop_scope(g_symtab); /* prototype only; no body needs the param scope */
        }
    ;

func_def:
    opt_virtual func_header opt_member_init_list block
        {
            $$ = $2;
            $$->kind = AST_FUNC_DEF;
            $$->ival = $1; /* see the comment in func_decl above */
            $$->c = $3;    /* member-initializer list, or NULL -- see
                               opt_member_init_list's own doc comment.
                               Grammatically reachable after ANY func_header
                               (ordinary method, destructor, constructor
                               alike), not just a constructor's -- sema.c's
                               resolve_member_init_list is what actually
                               rejects a non-constructor writing one, the
                               same "parser accepts the shape, sema.c
                               diagnoses the misuse" split this grammar
                               already relies on elsewhere (e.g. `break`
                               outside a loop is a parse-time non-issue,
                               caught by sema.c instead). */
            $$->a = $4;
            symtab_pop_scope(g_symtab);
        }
    ;

/* ---- out-of-line member definitions: ReturnType Class::method(...) {},
 * Class::Class(...) {} (constructor), Class::~Class() {} (destructor).
 *
 * SCOPE: single-level qualifiers only, matching the rest of this skeleton
 * (no nested classes). `qname_prefix` will happily parse a longer chain
 * like `v32::Timer::method`, but the semantic-analysis pass currently
 * resolves against a *flat* class registry keyed by the class's bare
 * name, using only the *last* component of the chain -- so a namespaced
 * class's out-of-line definitions aren't correctly scoped yet. See the
 * TODO in sema.c's attach_out_of_line() before relying on that case.
 *
 * These productions don't try to verify the qualifier actually names a
 * real, previously-declared class, or that a matching prototype exists in
 * it -- that's exactly the job handed to sema_run() in sema.c. The parser
 * just records the qualifier chain (as an AST_QUALIFIED_ID) on the node's
 * `b` slot -- see the AST_FUNC_DECL/AST_FUNC_DEF comments in ast.h -- and
 * gets out of the way.
 *
 * CONFLICT NOTE, CORRECTED: an earlier version of the constructor
 * alternative below duplicated qualified_type's exact right-hand side
 * (`qname_prefix TYPE_NAME`) as an inline sequence rather than reusing
 * qualified_type itself, and that turned out to be a genuine parser bug,
 * not a benign conflict -- confirmed by an actual failing build on
 * `Counter::Counter(...)`. See the postmortem comment on the constructor
 * alternative itself, and docs/DESIGN_NOTES.md, for the full story. The
 * fix routes through `qualified_type`, which reduces this to the same
 * already-proven-safe fork the rest of the file relies on. `%expect` is
 * temporarily removed a few lines up pending a fresh, verified conflict
 * count against this corrected grammar -- don't assume any particular
 * number until `bison -Wcounterexamples` has actually been run against
 * this version.
 */

out_of_line_def:
    type_spec pointer_opt qname_prefix func_name '(' { ool_enter(&$3, 0); symtab_push_scope(g_symtab, NULL, 0); } opt_param_list ')' opt_const block
        {
            $$ = ast_new(AST_FUNC_DEF, @1.first_line);
            $$->str1 = strdup($4);
            $$->type = apply_ptr($1, $2, @1.first_line); /* see func_header's identical pointer_opt
                              handling above -- out-of-line definitions need
                              the same pointer/reference return-type
                              support */
            $$->list = $7;
            if ($9 & (VIRT_SPEC_OVERRIDE | VIRT_SPEC_FINAL)) {
                /* C++ allows virt-specifiers only on the in-class
                 * declaration, never on an out-of-line definition. */
                yyerror("'override' and 'final' belong on the declaration "
                        "inside the class, not on an out-of-line definition");
                g_parse_errors++;
            }
            $$->str2 = ($9 & 1) ? strdup("const") : NULL; /* see func_header's
                own identical assignment above, and AST_FUNC_DECL's doc
                comment in ast.h, for this field's meaning */
            $$->a = $10;
            $$->b = ast_new(AST_QUALIFIED_ID, @3.first_line);
            $$->b->list = $3;
            symtab_pop_scope(g_symtab);
            ool_leave();
        }
    | qname_prefix OPERATOR { ool_enter(&$1, 0); } type_spec pointer_opt '(' { symtab_push_scope(g_symtab, NULL, 0); } ')' opt_const block
        {
            /* An out-of-line conversion operator: `Counter::operator int() const { ... }`.
             * The namespace is entered right after `operator`: the type that follows (`operator D()`,
             * `operator a::D()`) is looked up there, as the body of the definition is. */
            $$ = ast_new(AST_FUNC_DEF, @1.first_line);
            $$->type = apply_ptr($4, $5, @4.first_line);
            $$->str1 = conversion_operator_name($$->type);
            $$->list = ast_list_new();
            if ($9 & (VIRT_SPEC_OVERRIDE | VIRT_SPEC_FINAL)) {
                yyerror("'override' and 'final' belong on the declaration "
                        "inside the class, not on an out-of-line definition");
                g_parse_errors++;
            }
            $$->str2 = ($9 & 1) ? strdup("const") : NULL;
            $$->a = $10;
            $$->b = ast_new(AST_QUALIFIED_ID, @1.first_line);
            $$->b->list = $1;
            symtab_pop_scope(g_symtab);
            ool_leave();
        }
    | qualified_type '(' { ool_enter($1->kind == AST_QUALIFIED_ID ? &$1->list : NULL, 1); symtab_push_scope(g_symtab, NULL, 0); } opt_param_list ')' opt_member_init_list block
        {
            /* Constructor: Class::Class(...) {}.
             *
             * This used to be written as an inline "qname_prefix TYPE_NAME
             * '(' ..." -- i.e. a second, separate grammar rule with the
             * exact same right-hand side as qualified_type's own
             * production (qname_prefix TYPE_NAME), just followed by more
             * symbols. That turned out to be a real bug, not a benign
             * conflict: bison's generated parser rejected '(' after
             * "Counter::Counter" and only accepted a further "::",
             * confirmed against an actual failing build (see the
             * postmortem in docs/DESIGN_NOTES.md -- this is exactly the
             * kind of thing that needs to be verified against real bison
             * output, not just pattern-matched against a known-benign
             * conflict family, which is the mistake that let this ship in
             * the first place).
             *
             * Routing through qualified_type instead means there's only
             * ONE grammar path that ever reduces "qname_prefix TYPE_NAME",
             * and the only fork left is "qualified_type used as a return
             * type" (type_spec's existing alternative) vs "qualified_type
             * followed directly by '('" (this rule) -- structurally
             * identical to the var_decl-vs-func_decl/func_def fork this
             * grammar already relies on everywhere else, and which is
             * actually confirmed working (every existing test file
             * exercises it).
             *
             * $1 (qualified_type) bundles the WHOLE dotted name as a flat
             * list -- e.g. [Counter, Counter] for `Counter::Counter`, or
             * [v32, Timer, Timer] for a hypothetical nested case -- so the
             * constructor's own name is $1's LAST component, and the
             * qualifier chain (what the other two out_of_line_def
             * alternatives store in `b`) is everything before it.
             */
            AstList *parts = &$1->list;
            int n = parts->count;
            $$ = ast_new(AST_FUNC_DEF, @1.first_line);
            $$->str1 = strdup(parts->items[n - 1]->str1);
            $$->type = NULL;
            $$->list = $4;
            $$->c = $6;    /* member-initializer list, or NULL -- see
                               opt_member_init_list's own doc comment */
            $$->a = $7;
            $$->b = ast_new(AST_QUALIFIED_ID, @1.first_line);
            for (int i = 0; i < n - 1; i++) {
                ast_list_append(&$$->b->list, parts->items[i]);
            }
            symtab_pop_scope(g_symtab);
            ool_leave();
        }
    | qname_prefix '~' TYPE_NAME '(' ')' { ool_enter(&$1, 0); } block
        {
            /* Destructor: Class::~Class() {} -- never takes parameters, so
             * no function-scope push/pop is needed here (unlike the two
             * alternatives above). */
            $$ = ast_new(AST_FUNC_DEF, @1.first_line);
            size_t len = strlen($3) + 2;
            char *dtor_name = malloc(len);
            snprintf(dtor_name, len, "~%s", $3);
            $$->str1 = dtor_name;
            $$->type = NULL;
            $$->list = ast_list_new();
            $$->a = $7;
            $$->b = ast_new(AST_QUALIFIED_ID, @1.first_line);
            $$->b->list = $1;
            ool_leave();
        }
    ;

opt_param_list:
      /* empty */   { $$ = ast_list_new(); }
    | VOID_KW        %dprec 2 { $$ = ast_list_new(); /* `(void)` -- real C's own "no parameters" spelling, same fix as opt_func_ptr_param_list's own VOID_KW alternative. A genuine, PRE-EXISTING gap, unrelated to function pointers -- found only because a function-pointer test happened to also declare an ordinary function using this spelling. A bare VOID_KW also matches param's unnamed-parameter form (`void leave(int);`); %dprec picks this one. */ }
    | param_list     %dprec 1 { $$ = $1; }
    ;

param_list:
      param                    { $$ = ast_list_new(); ast_list_append(&$$, $1); }
    | param_list ',' param     { $$ = $1; ast_list_append(&$$, $3); }
    ;

param:
    type_spec pointer_opt IDENTIFIER
        {
            symtab_insert(g_symtab, g_symtab->current, $3, SYM_PARAM);
            $$ = ast_new(AST_PARAM, @3.first_line);
            $$->str1 = strdup($3);
            $$->type = apply_ptr($1, $2, @1.first_line);
        }
    | type_spec pointer_opt IDENTIFIER '=' expr
        {
            /* Default parameter value -- `void greet(int x, int y = 5);`
             * -- stored in AST_PARAM's own previously-unused `a` slot
             * (see its own doc comment in ast.h). Reuses `expr` directly
             * rather than a narrower "constant-expression-only"
             * production: real C++ allows any expression here (a call,
             * another parameter... no, not another parameter, but a
             * global, a class's own static member, etc.), and this
             * grammar has no comma operator at the `expr` level at all
             * (confirmed before relying on it -- see `expr`'s own
             * production further down), so there's no ambiguity between
             * this default value and `param_list`'s own comma
             * separators the way there would be in a grammar that DID
             * have one. No arity/ordering validation happens here (real
             * C++ requires every parameter AFTER the first defaulted one
             * to also have a default) -- sema.c's own overload-resolution
             * arity check is where a call missing a required, non-
             * defaulted argument gets caught; a malformed declaration
             * that defaults an EARLIER parameter but not a later one is
             * accepted rather than specially diagnosed, matching this
             * project's own "miss a case rather than guess wrong"
             * philosophy for a pattern no real intro-level test is
             * likely to hit deliberately. */
            symtab_insert(g_symtab, g_symtab->current, $3, SYM_PARAM);
            $$ = ast_new(AST_PARAM, @3.first_line);
            $$->str1 = strdup($3);
            $$->type = apply_ptr($1, $2, @1.first_line);
            $$->a = $5;
        }
    | type_spec pointer_opt IDENTIFIER '[' ']'
        {
            /* Array PARAMETER syntax, `void foo(int arr[])` -- matches
             * real C/C++'s own array-to-pointer decay: a parameter
             * declared this way is semantically IDENTICAL to a pointer
             * parameter with no size information preserved at all, so
             * it's represented as an ordinary AST_POINTER_TYPE directly,
             * not AST_ARRAY_TYPE (which owns and carries its own known
             * length -- a parameter never does). Nothing downstream
             * needs to know this parameter was ever spelled with
             * brackets at all; by the time sema.c or codegen.c sees it,
             * it's just a pointer, the same as `int *arr` would produce. */
            symtab_insert(g_symtab, g_symtab->current, $3, SYM_PARAM);
            $$ = ast_new(AST_PARAM, @3.first_line);
            $$->str1 = strdup($3);
            AstNode *base = apply_ptr($1, $2, @1.first_line);
            $$->type = ast_wrap_pointer(base, @1.first_line);
        }
    | type_spec pointer_opt IDENTIFIER '[' array_dim ']'
        {
            /* Array parameter WITH a size written, `void foo(int
             * arr[8])` or `int arr[MAX]` -- real C++ accepts and silently
             * ignores the size here too (it plays no role at all; the
             * parameter is still just a pointer), so this project does
             * the same: $5 (the size) is intentionally unused. Same decay
             * reasoning as the empty-bracket alternative immediately
             * above. */
            symtab_insert(g_symtab, g_symtab->current, $3, SYM_PARAM);
            $$ = ast_new(AST_PARAM, @3.first_line);
            $$->str1 = strdup($3);
            AstNode *base = apply_ptr($1, $2, @1.first_line);
            $$->type = ast_wrap_pointer(base, @1.first_line);
        }
    | type_spec pointer_opt
        {
            /* `void leave(int);` -- a prototype may leave its parameters
             * unnamed. Vircon32 C requires a name, so one is made up. */
            $$ = ast_new(AST_PARAM, @1.first_line);
            $$->str1 = unnamed_param_name();
            $$->type = apply_ptr($1, $2, @1.first_line);
        }
    | type_spec pointer_opt '[' ']'
        {
            $$ = ast_new(AST_PARAM, @1.first_line);
            $$->str1 = unnamed_param_name();
            $$->type = ast_wrap_pointer(apply_ptr($1, $2, @1.first_line), @1.first_line);
        }
    | ELLIPSIS
        {
            /* `...`: the extra arguments arrive as one pointer to an array
             * of words, which cmode.c builds at each call (see
             * rewrite_variadic_calls there). str2 marks the parameter. */
            symtab_insert(g_symtab, g_symtab->current, "__v32_va", SYM_PARAM);
            $$ = ast_new(AST_PARAM, @1.first_line);
            $$->str1 = strdup("__v32_va");
            $$->str2 = strdup("...");
            $$->type = ast_wrap_pointer(ast_ident("int", @1.first_line), @1.first_line);
        }
    | type_spec pointer_opt '(' '*' IDENTIFIER ')' '(' opt_func_ptr_param_list ')'
        {
            /* a function pointer parameter: `void (*func)(int)` */
            symtab_insert(g_symtab, g_symtab->current, $5, SYM_PARAM);
            $$ = ast_new(AST_PARAM, @5.first_line);
            $$->str1 = strdup($5);
            $$->type = ast_wrap_func_ptr(apply_ptr($1, $2, @1.first_line), $8, @1.first_line);
        }
    | type_spec pointer_opt IDENTIFIER '(' opt_func_ptr_param_list ')'
        {
            /* a parameter of function type, `int run(void f(char *), char *s)`:
             * C adjusts it to a pointer to that function, so it is the
             * same parameter as `void (*f)(char *)` (G8) */
            symtab_insert(g_symtab, g_symtab->current, $3, SYM_PARAM);
            $$ = ast_new(AST_PARAM, @3.first_line);
            $$->str1 = strdup($3);
            $$->type = ast_wrap_func_ptr(apply_ptr($1, $2, @1.first_line), $5, @1.first_line);
        }
    | type_spec pointer_opt '(' '*' ')' '(' opt_func_ptr_param_list ')'
        {
            $$ = ast_new(AST_PARAM, @1.first_line);
            $$->str1 = unnamed_param_name();
            $$->type = ast_wrap_func_ptr(apply_ptr($1, $2, @1.first_line), $7, @1.first_line);
        }
    | type_spec pointer_opt '(' func_ptr_param_list ')'
        {
            /* an unnamed parameter of function type, `void apply(void (char *))`:
             * the same adjustment to a function pointer as the named form */
            $$ = ast_new(AST_PARAM, @1.first_line);
            $$->str1 = unnamed_param_name();
            $$->type = ast_wrap_func_ptr(apply_ptr($1, $2, @1.first_line), $4, @1.first_line);
        }
    ;

pointer_opt:
      /* empty */  { $$ = 0; }
    | '*' '*'      { $$ = 3; }
    | '*' '*' '*'  { $$ = 4; }
    | '*'          { $$ = 1; }
    | '&'          { $$ = 2; }
    | '*' '&'      { $$ = 5; /* `T*&`: a reference to a pointer (lowered to `T**` like any `T&`) */ }
    | '*' CONST    { $$ = 1; /* `T* const p` -- a const POINTER (as opposed
                                to pointer-to-const, `const T*`). Accepted
                                and emitted as a plain `T*`: the qualifier
                                only forbids reseating p, which nothing in
                                this project enforces for any const, and
                                keeping it would only feed Vircon32 C's
                                const strictness (lower.c, phase 11). */ }
    ;

/* The stars of `new T*[n]` / `new T**[n]` (pointer_opt's codes 1 and 3). */
new_stars:
      '*'          { $$ = 1; }
    | '*' '*'      { $$ = 3; }
    ;

/* ---- types ------------------------------------------------------------ */

/* A struct, union or enum DEFINED where a variable is declared: `struct
 * rdes { ... } rdes[9];`, a struct member that is itself an unnamed
 * struct. The definition moves to file scope (hoist_tag_def) and what is
 * left is its name. Only var_decl uses this -- deliberately not part of
 * type_spec: there, the parser could not tell `class X { ... };` from the
 * start of a declaration until the closing brace, and would run the whole
 * class body with its actions deferred (GLR), which the lexer's use of
 * the symbol table cannot survive. */
tag_def_type:
      class_decl                   { $$ = hoist_tag_def($1); }
    | union_decl                   { $$ = hoist_tag_def($1); }
    | enum_decl                    { $$ = hoist_tag_def($1); }
    | anon_tag_decl                { $$ = hoist_tag_def($1); }
    ;

type_spec:
      INT_KW        { $$ = ast_ident("int", @1.first_line); $$->is_unsigned = $1; }
    | FLOAT_KW      { $$ = ast_ident("float", @1.first_line); }
    | VOID_KW       { $$ = ast_ident("void", @1.first_line); }
    | BOOL_KW       { $$ = ast_ident("bool", @1.first_line); }
    | CHAR_KW       { $$ = ast_ident("char", @1.first_line); }
    | TYPE_NAME     { $$ = parse_type_name_node($1, @1.first_line); }
    | TAG_NAME      { $$ = tag_ref($1, @1.first_line); /* C input: a tag
                         used bare, Vircon32 C style -- see c_tag_known */ }
    | class_or_struct_kw name_tok  { $$ = tag_ref($2, @2.first_line);
                                     if (g_c_mode) ast_list_append(&g_struct_refs, $$); }
    | UNION name_tok               { $$ = tag_ref($2, @2.first_line); }
    | ENUM name_tok                { $$ = tag_ref($2, @2.first_line); }

    | qualified_type { $$ = $1; }
    | STD_ARRAY '<' type_spec pointer_opt ',' INT_LITERAL '>'
        {
            /* std::array<T, N> -- NOT template syntax. Like the four
             * cast keywords further down, this is one fixed form that
             * only exists right after the STD_ARRAY token, so '<' and
             * '>' here never compete with the comparison operators.
             * The type it produces is an ordinary class, written out
             * by generic.c; see generic.h. */
            if ($4 == 2) {
                yyerror("std::array cannot hold references");
                g_parse_errors++;
                YYERROR;
            }
            AstNode *elem = ($4 == 1) ? ast_wrap_pointer($3, @3.first_line) : $3;
            $$ = generic_array_type(elem, $6.ival, NULL, @1.first_line);
            if ($$ == NULL) YYERROR;
        }
    | STD_VECTOR '<' type_spec pointer_opt '>'
        {
            /* std::vector<T> -- same fixed form as std::array, one
             * argument. */
            if ($4 == 2) {
                yyerror("std::vector cannot hold references");
                g_parse_errors++;
                YYERROR;
            }
            AstNode *elem = ($4 == 1) ? ast_wrap_pointer($3, @3.first_line) : $3;
            $$ = generic_vector_type(elem, @1.first_line);
            if ($$ == NULL) YYERROR;
        }
    | STD_ARRAY '<' type_spec pointer_opt ',' IDENTIFIER '>'
        {
            /* The length as a named constant (an enum constant or a
             * `const int`). A #define'd length arrives as INT_LITERAL
             * above, already expanded by the pre-scan. */
            if ($4 == 2) {
                yyerror("std::array cannot hold references");
                g_parse_errors++;
                YYERROR;
            }
            AstNode *elem = ($4 == 1) ? ast_wrap_pointer($3, @3.first_line) : $3;
            $$ = generic_array_type(elem, 0, $6, @1.first_line);
            if ($$ == NULL) YYERROR;
        }
    | CONST type_spec
        {
            /* `const T` -- a single new leading token (CONST) for
             * type_spec, unique among every one of its existing
             * alternatives' own starting tokens (INT_KW, FLOAT_KW,
             * VOID_KW, BOOL_KW, CHAR_KW, TYPE_NAME, IDENTIFIER-via-
             * qualified_type) -- so this doesn't create any NEW
             * ambiguity at the point type_spec itself is expected;
             * wherever type_spec could already start (var_decl, param,
             * func_ptr_param_type, typedef_decl, a function's own
             * return type, ...), `const` becomes available there too,
             * for free, with no need to touch each of those
             * productions individually. Right-recursive on type_spec
             * itself rather than a fixed "CONST base_type_only" shape,
             * so `const` composes correctly with a qualified type too
             * (`const Foo::Bar x;`) the same way plain type_spec
             * already does -- and, harmlessly, allows nonsensical
             * repetition like `const const int` to parse (matching
             * real C++'s own permissiveness here; redundant `const` is
             * legal, if pointless, in real C++ too). See
             * AST_CONST_TYPE's own doc comment in ast.h for this
             * project's own scope boundary: only ever a PREFIX before
             * a type (pointee-const), never a suffix after a pointer's
             * own '*' (a const POINTER itself, `int * const p`, isn't
             * accepted), and no actual const-correctness ENFORCEMENT
             * anywhere -- accepted and correctly emitted, not
             * validated. */
            $$ = ast_wrap_const($2, @1.first_line);
        }
    ;

/* Qualified names (v32::Timer, Outer::Inner, ...). The lexer has already
 * resolved TYPE_NAME-vs-IDENTIFIER classification for every component by
 * the time these tokens reach the parser (see lexer.l) -- these rules just
 * assemble the AST, no symbol-table calls needed here. */

name_tok:
      IDENTIFIER  { $$ = $1; }
    | TYPE_NAME   { $$ = $1; }
    ;

qname_prefix:
      name_tok COLONCOLON
        {
            $$ = ast_list_new();
            ast_list_append(&$$, ast_ident($1, @1.first_line));
            if (parse_take_rooted($1, @1.first_line)) $$.items[0]->ival = 1;   /* `::a::...` */
        }
    | qname_prefix name_tok COLONCOLON
        {
            $$ = $1;
            ast_list_append(&$$, ast_ident($2, @2.first_line));
        }
    ;

qualified_type:
    qname_prefix TYPE_NAME
        {
            AstNode *en = parse_qualified_type_node(&$1, $2, @1.first_line, $1.items[0]->ival == 1);
            if (en != NULL) $$ = en;      /* an enum of a namespace: the one mangled name */
            else {
                $$ = ast_new(AST_QUALIFIED_ID, @1.first_line);
                $$->list = $1;
                ast_list_append(&$$->list, ast_ident($2, @2.first_line));
            }
        }
    ;

qualified_id_expr:
    qname_prefix IDENTIFIER
        {
            $$ = ast_new(AST_QUALIFIED_ID, @1.first_line);
            $$->ival = ($1.items[0]->ival == 1);        /* `::a::x`: looked up from the file scope */
            $$->list = $1;
            ast_list_append(&$$->list, ast_ident($2, @2.first_line));
        }
    ;

/* ---- declarations ------------------------------------------------------ */

var_decl:
      tag_def_type pointer_opt IDENTIFIER opt_initializer more_plain_declarators
        {
            symtab_insert(g_symtab, g_symtab->current, $3, SYM_VAR);
            AstNode *first = ast_new(AST_VAR_DECL, @3.first_line);
            first->str1 = strdup($3);
            first->type = apply_ptr($1, $2, @1.first_line);
            first->a = $4;
            $$ = finish_declarators(first, $1, $5, @1.first_line);
        }
    | tag_def_type pointer_opt IDENTIFIER array_bracket_list opt_array_initializer more_plain_declarators
        {
            symtab_insert(g_symtab, g_symtab->current, $3, SYM_VAR);
            AstNode *first = ast_new(AST_VAR_DECL, @3.first_line);
            first->str1 = strdup($3);
            size_unsized_array($4, $5, @3.first_line);
            first->type = ast_wrap_array_dims(apply_ptr($1, $2, @1.first_line), $4, @1.first_line);
            first->a = $5;
            $$ = finish_declarators(first, $1, $6, @1.first_line);
        }
    | type_spec pointer_opt IDENTIFIER opt_initializer more_plain_declarators
        {
            parse_note_const_int($1, $2, $3, $4);
            /* The plain declarator, now with an optional comma-separated
             * tail of MORE plain declarators sharing this SAME base type
             * -- real C/C++'s own "multiple declarators in one
             * statement" idiom (`int a, b, c;`, `int a, *b, c = 5;`,
             * pointer-ness genuinely PER-declarator, matching real C++:
             * `int *a, b;` declares a pointer and a plain int, not two
             * pointers). Deliberately narrower than real C++'s full
             * declarator grammar: an array or function-pointer
             * declarator can't appear after the first comma here (or as
             * the first declarator when a comma follows) -- see
             * AST_VAR_DECL_GROUP's own doc comment in ast.h for the full
             * reasoning on that scope boundary; those shapes keep using
             * this production's own sibling alternatives below,
             * unchanged, exactly as before this round.
             *
             * more_plain_declarators can't see `$1` (a separate
             * nonterminal only ever sees its own RHS symbols in bison,
             * never a parent rule's), so it hands back each additional
             * declarator as a bare, UNRESOLVED carrier (name + pointer_
             * opt value in ->ival + initializer -- see its own comment)
             * for THIS action, which does have `$1`, to finish
             * resolving into a real AST_VAR_DECL each, the same
             * pointer_opt-to-type resolution the primary declarator just
             * below already does. */
            symtab_insert(g_symtab, g_symtab->current, $3, SYM_VAR);
            AstNode *first = ast_new(AST_VAR_DECL, @3.first_line);
            first->str1 = strdup($3);
            first->type = apply_ptr($1, $2, @1.first_line);
            first->a = $4;

            $$ = finish_declarators(first, $1, $5, @1.first_line);
        }
    | type_spec IDENTIFIER '(' arg_list ')' more_plain_declarators
        {
            /* Direct-initialization with constructor arguments on a
             * stack-allocated local -- `Shape shape(7);` -- a real,
             * previously-flagged gap (README.md, "What doesn't exist yet")
             * finally closed. Deliberately narrower than this grammar's
             * other var_decl alternatives in two ways, both scoping
             * choices rather than oversights:
             *
             *   1. No `pointer_opt` -- this production exists specifically
             *      for a VALUE local (matching every existing example and
             *      the user's own stated request); a pointer local
             *      already has its own, unambiguous direct-init spelling
             *      (`Shape *p = someShapePtr;`) that doesn't need this at
             *      all, and admitting one here would only reopen the
             *      "most vexing parse" ambiguity point 2 below sidesteps.
             *
             *   2. `arg_list`, not `opt_arg_list` -- empty parens
             *      (`Shape shape();`) are deliberately NOT accepted by
             *      this alternative at all, matching real C++'s own
             *      "most vexing parse" resolution: `Shape shape();` is a
             *      FUNCTION DECLARATION in real C++ (a function named
             *      `shape`, taking no arguments, returning `Shape`), not
             *      object construction, however surprising that reads to
             *      someone writing it for the first time. Requiring at
             *      least one argument here means this alternative's own
             *      first token after '(' is always something that starts
             *      an EXPRESSION (an identifier, a literal, a unary
             *      operator, `new`, `this`, ...) -- never something that
             *      starts a TYPE (a primitive keyword, TYPE_NAME, `const`),
             *      which is exactly what func_header's own parameter-list
             *      alternative starting from this same
             *      "type_spec IDENTIFIER '('" prefix requires instead.
             *      Those two first-sets are disjoint (confirmed directly
             *      against this grammar's own primary_expr, which never
             *      accepts a bare TYPE_NAME as an expression-starting
             *      token -- see the C-style-cast production's own doc
             *      comment above for that same fact stated and relied on
             *      already), so bison can tell the two productions apart
             *      by ordinary one-token lookahead the moment it sees
             *      what comes right after '(' -- no new shift/reduce
             *      conflict, confirmed by an actual clean bison
             *      regeneration with the pre-existing %expect count
             *      unchanged, not merely reasoned about on paper.
             *
             * Resolving WHICH constructor overload `arg_list` matches
             * happens later, in sema.c (mirroring `new T(args)`'s own
             * resolve_new_expr) -- the parser only records the raw
             * argument list here, on a dedicated AST_DIRECT_INIT marker
             * node (never anywhere an ordinary expression is expected;
             * see its own doc comment in ast.h for the full mechanism
             * and why it isn't just AST_NEW reused). */
            symtab_insert(g_symtab, g_symtab->current, $2, SYM_VAR);
            AstNode *first = ast_new(AST_VAR_DECL, @2.first_line);
            first->str1 = strdup($2);
            first->type = $1;
            AstNode *direct_init = ast_new(AST_DIRECT_INIT, @3.first_line);
            direct_init->list = $4;
            first->a = direct_init;
            /* further declarators: `Handle a(&x), b(nullptr);` */
            $$ = finish_declarators(first, $1, $6, @1.first_line);
        }
    | type_spec pointer_opt IDENTIFIER array_bracket_list opt_array_initializer more_plain_declarators
        {
            /* Standard C/C++ array declarator: length AFTER the name --
             * `int scores[8];`, or multi-dimensional (`int grid[8][4];`,
             * handled uniformly here since array_bracket_list already
             * accepts one OR MORE bracket groups -- see its own comment
             * below and ast_wrap_array_dims's in ast.c for how the
             * correct nesting gets built regardless of dimension
             * count), optionally `= {1, 2, 3};` alongside it. */
            symtab_insert(g_symtab, g_symtab->current, $3, SYM_VAR);
            AstNode *first = ast_new(AST_VAR_DECL, @3.first_line);
            first->str1 = strdup($3);
            AstNode *base = apply_ptr($1, $2, @1.first_line);
            size_unsized_array($4, $5, @3.first_line);
            first->type = ast_wrap_array_dims(base, $4, @1.first_line);
            first->a = $5;
            /* `int b[ 4 ], a;` -- further declarators after an array one */
            $$ = finish_declarators(first, $1, $6, @1.first_line);
        }
    | type_spec pointer_opt array_bracket_list IDENTIFIER opt_array_initializer
        {
            /* Vircon32-native-style array declarator, accepted as an
             * ALTERNATE valid C++-side input form -- same meaning as
             * the standard-C alternative above, length BEFORE the name
             * instead of after (`int [8] scores;`, or multi-dimensional
             * `int [8][4] grid;`), matching Vircon32 C itself.
             * A pointer element type may precede the bracket
             * (`Gnode* [4] rooms;` is an array of 4 pointers, as in
             * Vircon32 C) -- this form exists specifically to let someone
             * already fluent in Vircon32 C, or transitioning from it,
             * keep writing what's already familiar to them without
             * having to also learn a second, unrelated declarator
             * convention; it isn't trying to be a general C-declarator
             * sublanguage of its own. Both forms produce an identical,
             * identically-nested AST_ARRAY_TYPE structure regardless of
             * dimension count -- codegen always emits Vircon32's own
             * required form regardless of which one the source used, so
             * this choice is purely a source-reading preference, never
             * a behavioral one. */
            symtab_insert(g_symtab, g_symtab->current, $4, SYM_VAR);
            $$ = ast_new(AST_VAR_DECL, @4.first_line);
            $$->str1 = strdup($4);
            size_unsized_array($3, $5, @4.first_line);
            $$->type = ast_wrap_array_dims(apply_ptr($1, $2, @1.first_line), $3, @1.first_line);
            $$->a = $5;
        }
    | type_spec pointer_opt '(' '*' IDENTIFIER ')' '(' opt_func_ptr_param_list ')' opt_initializer
        {
            /* Standard-C function-pointer declarator --
             * `ReturnType (*name)(ParamTypes);`. Accepted as an
             * ALTERNATE valid C++-side input form alongside the
             * Vircon32-native one just below -- same "two spellings,
             * one AST shape, one always-Vircon32-style output"
             * treatment the array declarators above already
             * established (see AST_FUNC_PTR_TYPE's own doc comment in
             * ast.h, and docs/VIRCON32_QUIRKS.md's "Function-pointer
             * declarator syntax reversed" entry, confirmed against the
             * real compiler for vtable-slot emission well before this
             * grammar existed to reach the same node from a source-
             * level declaration). Disambiguated from the Vircon32-style
             * alternative below by the very next token after this
             * rule's own opening '(': a bare '*' can only ever start
             * THIS form (type_spec's own first-set never includes
             * '*'), so the two never actually compete for the same
             * lookahead. */
            symtab_insert(g_symtab, g_symtab->current, $5, SYM_VAR);
            $$ = ast_new(AST_VAR_DECL, @5.first_line);
            $$->str1 = strdup($5);
            AstNode *ret = apply_ptr($1, $2, @1.first_line);
            $$->type = ast_wrap_func_ptr(ret, $8, @1.first_line);
            $$->a = $10;
        }
    | type_spec pointer_opt '(' opt_func_ptr_param_list ')' '*' IDENTIFIER opt_initializer
        {
            /* Vircon32-native function-pointer declarator --
             * `ReturnType(ParamTypes)* name;` -- see the standard-C
             * alternative just above for the full reasoning (shared
             * between both). Both alternatives build the identical
             * AST_FUNC_PTR_TYPE regardless of which one matched; the
             * AST itself carries no memory of which spelling the
             * source used. */
            symtab_insert(g_symtab, g_symtab->current, $7, SYM_VAR);
            $$ = ast_new(AST_VAR_DECL, @7.first_line);
            $$->str1 = strdup($7);
            AstNode *ret = apply_ptr($1, $2, @1.first_line);
            $$->type = ast_wrap_func_ptr(ret, $4, @1.first_line);
            $$->a = $8;
        }
    | type_spec pointer_opt '(' '*' IDENTIFIER '[' array_dim ']' ')' '(' opt_func_ptr_param_list ')' opt_array_initializer
        {
            /* Standard-C ARRAY-of-function-pointers declarator --
             * `ReturnType (*name[N])(ParamTypes);`. Builds an
             * AST_ARRAY_TYPE whose own element type is an
             * AST_FUNC_PTR_TYPE -- exactly the same structural
             * composition an ordinary array of any other type already
             * has (see AST_FUNC_PTR_TYPE's own doc comment in ast.h
             * for why this composes for free, needing no special
             * casing in ast_wrap_array or print_type beyond
             * AST_FUNC_PTR_TYPE having its own case). */
            symtab_insert(g_symtab, g_symtab->current, $5, SYM_VAR);
            $$ = ast_new(AST_VAR_DECL, @5.first_line);
            $$->str1 = strdup($5);
            AstNode *ret = apply_ptr($1, $2, @1.first_line);
            AstNode *fp = ast_wrap_func_ptr(ret, $11, @1.first_line);
            $$->type = ast_wrap_array(fp, $7->ival, @1.first_line);
            $$->type->b = $7->a;
            $$->a = $13;
        }
    | type_spec pointer_opt '(' '*' IDENTIFIER '[' ']' ')' '(' opt_func_ptr_param_list ')' opt_array_initializer
        {
            /* `ReturnType (*name[])(ParamTypes) = { f, g };` -- the same
             * array of function pointers, its length taken from the
             * initializer (the idiom for a syscall dispatch table). */
            symtab_insert(g_symtab, g_symtab->current, $5, SYM_VAR);
            $$ = ast_new(AST_VAR_DECL, @5.first_line);
            $$->str1 = strdup($5);
            AstNode *ret = apply_ptr($1, $2, @1.first_line);
            AstNode *fp = ast_wrap_func_ptr(ret, $10, @1.first_line);
            AstNode *dim = ast_new(AST_INT_LIT, @6.first_line);
            dim->ival = -1;
            AstList dims = ast_list_new();
            ast_list_append(&dims, dim);
            size_unsized_array(dims, $12, @5.first_line);
            $$->type = ast_wrap_array(fp, dim->ival, @1.first_line);
            $$->a = $12;
        }
    | type_spec pointer_opt '(' opt_func_ptr_param_list ')' '*' '[' array_dim ']' IDENTIFIER opt_array_initializer
        {
            /* Vircon32-native ARRAY-of-function-pointers declarator.
             * CONFIRMED against the real compiler (Matthew directly):
             * "ReturnType(ParamTypes)* [N] name;" -- the array
             * brackets positioned exactly where they'd go for an
             * ordinary array of any other Vircon32-style type,
             * directly before the name -- is genuinely correct
             * Vircon32 syntax, not just this project's own
             * extrapolation from the two individually-confirmed
             * patterns it was originally reasoned from. */
            symtab_insert(g_symtab, g_symtab->current, $10, SYM_VAR);
            $$ = ast_new(AST_VAR_DECL, @10.first_line);
            $$->str1 = strdup($10);
            AstNode *ret = apply_ptr($1, $2, @1.first_line);
            AstNode *fp = ast_wrap_func_ptr(ret, $4, @1.first_line);
            $$->type = ast_wrap_array(fp, $8->ival, @1.first_line);
            $$->type->b = $8->a;
            $$->a = $11;
        }
    ;

/* ---- additional plain declarators, for the multi-declarator statement
 * form (`int a, b, c;`) ---------------------------------------------------
 *
 * Deliberately produces bare, UNRESOLVED carrier nodes rather than real
 * AST_VAR_DECLs: a nonterminal can't see a PARENT rule's own symbols in
 * bison (var_decl's own `$1`, the shared base type, isn't visible here),
 * so each entry defers its own pointer_opt-to-type resolution to
 * var_decl's own plain-declarator action, which does have `$1` in hand.
 * Reuses the AST_VAR_DECL node shape purely as a convenient carrier
 * (str1=name, ival=pointer_opt's raw 0/1/2 value, a=initializer,
 * type=NULL -- the "not yet resolved" signal) rather than inventing a
 * separate struct/node kind just to pass three values up one level; the
 * carrier itself is discarded the moment var_decl's action finishes
 * reading it (see that action's own comment). Only a PLAIN declarator is
 * accepted here -- no array or function-pointer shape -- matching
 * AST_VAR_DECL_GROUP's own stated scope boundary (ast.h).
 */
more_plain_declarators:
      /* empty */
        { $$ = ast_list_new(); }
    | more_plain_declarators ',' pointer_opt IDENTIFIER opt_initializer
        {
            $$ = $1;
            AstNode *spec = ast_new(AST_VAR_DECL, @4.first_line);
            spec->str1 = strdup($4);
            spec->ival = $3;
            spec->a = $5;
            ast_list_append(&$$, spec);
        }
    | more_plain_declarators ',' pointer_opt IDENTIFIER '(' arg_list ')'
        {
            /* `Handle a(&x), b(nullptr);` -- each object constructed
             * from its own arguments. (pointer_opt only so this shares
             * its prefix with the alternatives above; a pointer is not
             * constructed.) */
            if ($3 != 0) {
                yyerror("a pointer cannot be initialized with `(...)` here -- use `= value`");
                g_parse_errors++;
            }
            $$ = $1;
            AstNode *spec = ast_new(AST_VAR_DECL, @4.first_line);
            spec->str1 = strdup($4);
            spec->ival = 0;
            AstNode *direct_init = ast_new(AST_DIRECT_INIT, @5.first_line);
            direct_init->list = $6;
            spec->a = direct_init;
            ast_list_append(&$$, spec);
        }
    | more_plain_declarators ',' pointer_opt IDENTIFIER array_bracket_list opt_array_initializer
        {
            /* `int a, b[ 4 ];` -- an ARRAY declarator among the others.
             * Same carrier as the plain one, with its dimensions parked
             * in `list` for finish_declarators to wrap around the base. */
            $$ = $1;
            AstNode *spec = ast_new(AST_VAR_DECL, @4.first_line);
            spec->str1 = strdup($4);
            spec->ival = $3;
            spec->list = $5;
            spec->a = $6;
            ast_list_append(&$$, spec);
        }
    ;

/* ---- function-pointer parameter-type lists -----------------------------
 *
 * Deliberately separate from this file's own existing param_list/
 * opt_param_list (used for an ordinary function's own parameters,
 * which DO carry names) -- a function-pointer TYPE's own parameter
 * list carries bare TYPES only, matching real C++ exactly
 * (`int (*)(int, float)`, never `int (*)(int x, float y)`).
 */
func_ptr_param_type:
    type_spec pointer_opt
        {
            $$ = apply_ptr($1, $2, @1.first_line);
        }
    | type_spec pointer_opt name_tok
        {
            $$ = apply_ptr($1, $2, @1.first_line);
        }
    ;

func_ptr_param_list:
      func_ptr_param_type
        { $$ = ast_list_new(); ast_list_append(&$$, $1); }
    | func_ptr_param_list ',' func_ptr_param_type
        { $$ = $1; ast_list_append(&$$, $3); }
    ;

opt_func_ptr_param_list:
      /* empty */          { $$ = ast_list_new(); }
    | func_ptr_param_list   { $$ = $1; }
    ;

/* `(void)` -- real C's own "no parameters" spelling -- deliberately has
 * NO dedicated alternative of its own here, unlike opt_param_list's own
 * VOID_KW alternative just above (for an ORDINARY function's params,
 * which DO require a name after each type). A real, caught-on-
 * regeneration bug once lived here: this rule used to have its own
 * explicit "| VOID_KW { $$ = ast_list_new(); }" alternative, matching
 * opt_param_list's -- but func_ptr_param_type's own "type_spec
 * pointer_opt" ALREADY accepts a bare VOID_KW as a complete, valid
 * type (needed for a `void *` parameter, and type_spec itself has no
 * way to know it's being used in a context where a BARE void isn't
 * meaningful) -- so a lone "(void)" was reducible TWO different ways
 * to the exact same AST shape's worth of meaning, a genuine reduce/
 * reduce conflict bison correctly refused to resolve silently. Fixed
 * by removing the redundant alternative rather than trying to keep
 * both: "(void)" still parses correctly and still prints as "(void)"
 * in generated output, now via the ONE remaining path -- a single-
 * entry func_ptr_param_list whose own entry is the bare `void` type,
 * exactly what real C's own "no parameters" spelling already looks
 * like syntactically, so nothing about the accepted INPUT or produced
 * OUTPUT actually changed, only which internal path reaches it. */

/* Collects one or more `[N]` bracket groups, in SOURCE order (left to
 * right), as a list of bare AST_INT_LIT nodes -- reused for both
 * accepted array-declarator forms above (standard-C length-after-name
 * and Vircon32-style length-before-name), and for BOTH single- and
 * multi-dimensional arrays uniformly, since "one bracket group" is
 * simply the one-element case of "one or more". See
 * ast_wrap_array_dims (ast.c) for how the caller turns this source-
 * order list into the correctly-nested AST_ARRAY_TYPE structure real
 * C's own multi-dimensional semantics need (outermost node = FIRST
 * bracket's length, not the last).
 */
array_bracket_list:
      '[' array_dim ']'
        {
            $$ = ast_list_new();
            ast_list_append(&$$, $2);
        }
    | '[' ']'
        {
            /* `int t[] = { 10, 20, 30 };` -- length left for the
             * initializer to decide; ival -1 until size_unsized_array
             * fills it in (Vircon32 C itself has no `int[] t`). */
            AstNode *dim = ast_new(AST_INT_LIT, @1.first_line);
            dim->ival = -1;
            $$ = ast_list_new();
            ast_list_append(&$$, dim);
        }
    | array_bracket_list '[' array_dim ']'
        {
            $$ = $1;
            ast_list_append(&$$, $3);
        }
    ;

/* One array dimension: any integer constant expression -- a literal,
 * a #define (already expanded by the pre-scan, so `[MAX]` arrives here
 * as an INT_LITERAL that remembers its macro name), an enum constant,
 * or arithmetic on those (`[ROWS * COLS]`, `[N + 1]`). Folded to its
 * value right here, at parse time, because AST_ARRAY_TYPE's length is
 * a plain int everything downstream already relies on. Produces an
 * AST_INT_LIT carrying the value, with `a` = the source expression when
 * it was anything more than a bare, unnamed literal -- ast_wrap_array_
 * dims moves that onto AST_ARRAY_TYPE's `b` so codegen can print
 * `int [MAX] a;` rather than `int [5] a;`. */
array_dim:
      expr
        {
            int v = 0;
            if (!ast_fold_int($1, parse_enum_value, &v)) {
                fprintf(stderr, "%s:%d: error: array size is not an integer constant "
                        "expression (use a literal, a #define, an enum constant, or "
                        "arithmetic on those)\n", g_current_filename, @1.first_line);
                g_parse_errors++;
                v = 1;
            } else if (v < 0) {
                fprintf(stderr, "%s:%d: error: array size is negative (%d)\n",
                        g_current_filename, @1.first_line, v);
                g_parse_errors++;
                v = 1;
            }
            $$ = ast_new(AST_INT_LIT, @1.first_line);
            $$->ival = v;
            $$->a = ($1->kind == AST_INT_LIT && $1->macro_name == NULL) ? NULL : $1;
        }
    ;

/* A braced initializer, nested to any depth: `{ 1, 2 }`, `{ {1,2}, {3,4} }`,
 * `{ { 1, 2 }, 3 }`, with an optional trailing comma. One AST_INIT_LIST per
 * brace pair. Vircon32 C takes the same positional form for arrays, structs
 * and any nesting of the two (confirmed against the real compiler), so the
 * list is printed back exactly as written. */
braced_init:
      '{' '}'
        { $$ = ast_new(AST_INIT_LIST, @1.first_line); }
    | '{' init_items '}'
        { $$ = ast_new(AST_INIT_LIST, @1.first_line); $$->list = expand_designator_ranges($2); }
    | '{' init_items ',' '}'
        { $$ = ast_new(AST_INIT_LIST, @1.first_line); $$->list = expand_designator_ranges($2); }
    ;

init_items:
      init_item                  { $$ = ast_list_new(); ast_list_append(&$$, $1); }
    | init_items ',' init_item   { $$ = $1; ast_list_append(&$$, $3); }
    ;

init_item:
      expr          { $$ = $1; }
    | braced_init   { $$ = $1; }
    | designation '=' expr
        { $$ = ast_new(AST_DESIG_INIT, @1.first_line); $$->list = $1; $$->a = $3; }
    | designation '=' braced_init
        { $$ = ast_new(AST_DESIG_INIT, @1.first_line); $$->list = $1; $$->a = $3; }
    ;

/* C99 designators: `[idx]` and `.field`, chained (`[2].x`, `.a[1]`). The
 * index is folded here, at parse time, exactly like an array size (a
 * literal, a #define, an enumerator or arithmetic on those). Nothing is
 * lowered yet: resolve_designated_inits (lower.c) needs the declared type
 * to turn a designator into a position. */
designation:
      designator                { $$ = ast_list_new(); ast_list_append(&$$, $1); }
    | designation designator    { $$ = $1; ast_list_append(&$$, $2); }
    ;

designator:
      '[' expr ']'
        {
            int v = 0;
            if (!ast_fold_int($2, parse_enum_value, &v) || v < 0) {
                fprintf(stderr, "%s:%d: error: a designator's array index is not a "
                        "non-negative integer constant expression (use a literal, a "
                        "#define, an enum constant, or arithmetic on those)\n",
                        g_current_filename, @1.first_line);
                g_parse_errors++;
                v = 0;
            }
            $$ = ast_new(AST_INT_LIT, @1.first_line);
            $$->ival = v;
        }
    | '[' expr ELLIPSIS expr ']'
        {
            /* GNU `[lo ... hi] = v`: kept as one designator whose `b` is
             * the upper bound; expand_designator_ranges turns it into one
             * `[i] = v` per index once the braces close. */
            int lo = 0, hi = 0;
            if (!ast_fold_int($2, parse_enum_value, &lo) || !ast_fold_int($4, parse_enum_value, &hi) ||
                lo < 0 || hi < lo) {
                fprintf(stderr, "%s:%d: error: a designator's index range is not a "
                        "constant range lo ... hi with 0 <= lo <= hi\n",
                        g_current_filename, @1.first_line);
                g_parse_errors++;
                lo = hi = 0;
            }
            $$ = ast_new(AST_INT_LIT, @1.first_line);
            $$->ival = lo;
            $$->b = ast_new(AST_INT_LIT, @1.first_line);
            $$->b->ival = hi;
        }
    | '.' IDENTIFIER
        { $$ = ast_new(AST_IDENT, @1.first_line); $$->str1 = $2; }
    ;

opt_array_initializer:
      /* empty */                     { $$ = NULL; }
    | '=' braced_init         { $$ = $2; }
    | braced_init             { $$ = $1; /* `int a[3]{1, 2, 3};` */ }
    | '=' string_seq
        {
            /* `int msg[8] = "Hello";` -- a string literal as an array
             * initializer, either accepted array-declarator spelling
             * (both route through opt_array_initializer). Expanded
             * here into the same AST_INIT_LIST shape `= {1, 2, 3}`
             * already produces -- one AST_INT_LIT per decoded
             * character plus the trailing terminator -- so sema.c's
             * existing item recursion, lower.c, and codegen.c's
             * print_expr all handle it unchanged, and the generated
             * C (`int msg[8] = {72, 101, ...};`) is valid under BOTH
             * --target modes, whereas a pass-through `= "Hello"`
             * would be invalid standard C for a non-char array and
             * would depend on unverified Vircon32 string-escape
             * parity. No new AST kind, no codegen changes. */
            $$ = string_literal_init_list(@1.first_line, $2);
        }
    ;



opt_initializer:
      /* empty */    { $$ = NULL; }
    | '=' expr        { $$ = $2; }
    | '=' braced_init { $$ = $2; /* `Point2 p = { 1, 2 };` -- a struct
                                    (or any aggregate) initialized positionally */ }
    | braced_init { $$ = $1; }
    ;

/* `typedef` wrapped around a struct/union/enum DEFINITION -- see the
 * tag-typedef note in the prologue for the desugaring. Top-level/
 * namespace-level only (reachable from top_decl, not from stmt), the same
 * boundary class_decl/union_decl/enum_decl themselves have. */
tag_typedef_decl:
      TYPEDEF class_decl pointer_opt name_tok
        { $$ = tag_typedef_group($2, $3, $4, @4.first_line); }
    | TYPEDEF union_decl pointer_opt name_tok
        { $$ = tag_typedef_group($2, $3, $4, @4.first_line); }
    | TYPEDEF enum_decl pointer_opt name_tok
        { $$ = tag_typedef_group($2, $3, $4, @4.first_line); }
    | TYPEDEF class_or_struct_kw
        {
            /* Anonymous: the typedef name (not seen yet) becomes the
             * struct's own name. Nothing inside the body can mention a
             * name it doesn't have, so a placeholder scope owner is
             * enough while the members are parsed. */
            g_current_class_sym = NULL;
            symtab_push_scope(g_symtab, "__anonymous", 1);
        }
      class_body name_tok
        {
            Scope *body = g_symtab->current;
            symtab_pop_scope(g_symtab);
            Symbol *sym = symtab_insert(g_symtab, g_symtab->current, $5, SYM_CLASS);
            sym->inner_scope = body;
            $$ = ast_new(AST_CLASS_DECL, @1.first_line);
            $$->str1 = strdup($5);
            $$->str2 = NULL;
            $$->access = ACC_PUBLIC;
            $$->list = $4;
            $$->ival = $2;
        }
    | TYPEDEF UNION '{' union_member_list '}' name_tok
        {
            symtab_insert(g_symtab, g_symtab->current, $6, SYM_UNION);
            $$ = ast_new(AST_UNION_DECL, @1.first_line);
            $$->str1 = strdup($6);
            $$->list = $4;
        }
    | TYPEDEF ENUM '{' enumerator_list '}' name_tok
        {
            parse_record_enum_values(&$4, $6, 0);
            symtab_insert(g_symtab, g_symtab->current, $6, SYM_ENUM);
            $$ = ast_new(AST_ENUM_DECL, @1.first_line);
            $$->str1 = strdup($6);
            $$->list = $4;
        }
    ;

typedef_decl:
    TYPEDEF type_spec pointer_opt name_tok
        {
            /* name_tok, not IDENTIFIER: in `typedef struct Actor Actor;`
             * written after the struct's definition, the second Actor
             * already lexes as TYPE_NAME. */
            if ($3 == 0 && $2->kind == AST_IDENT && strcmp($2->str1, $4) == 0) {
                /* `typedef struct Actor Actor;` (or union/enum): the tag
                 * already is the type name here, so there is nothing to
                 * emit -- a `typedef Actor Actor;` in the output would
                 * only be a redefinition. See the tag-typedef note in the
                 * prologue. */
                declare_type_name($4, SYM_TYPEDEF);
                $$ = decl_group_new(@4.first_line);
            } else {
                symtab_insert(g_symtab, g_symtab->current, $4, SYM_TYPEDEF);
                $$ = ast_new(AST_TYPEDEF_DECL, @4.first_line);
                $$->str1 = strdup($4);
                $$->type = apply_ptr($2, $3, @2.first_line);
            }
        }
    | TYPEDEF type_spec pointer_opt '(' '*' IDENTIFIER ')' '(' opt_func_ptr_param_list ')'
        {
            /* Standard-C function-pointer typedef --
             * `typedef ReturnType (*Name)(ParamTypes);`. Reuses
             * AST_FUNC_PTR_TYPE/ast_wrap_func_ptr exactly as var_decl's
             * own standard-C function-pointer declarator does (see
             * var_decl's own comment on that production) -- a typedef
             * is just another place a function-pointer TYPE can be
             * named, and print_type_and_name (codegen.c) already
             * builds the correct declarator for either target from
             * this same AST shape, so no new codegen case was needed,
             * only routing emit_typedefs through print_type_and_name
             * instead of the plain print_type it used before this
             * production existed (print_type alone can't place a name
             * INSIDE the parens the standard-C form needs). Disambiguated
             * from the plain alternative above by the '(' immediately
             * after pointer_opt (an IDENTIFIER can't also be a '('), and
             * from the Vircon32-style alternative just below by the next
             * token after that same '(' -- a bare '*' can only ever start
             * THIS form, since type_spec's own first-set never includes
             * '*' (identical reasoning to var_decl's own two function-
             * pointer productions, not re-derived from scratch here). */
            symtab_insert(g_symtab, g_symtab->current, $6, SYM_TYPEDEF);
            $$ = ast_new(AST_TYPEDEF_DECL, @6.first_line);
            $$->str1 = strdup($6);
            AstNode *ret = apply_ptr($2, $3, @2.first_line);
            $$->type = ast_wrap_func_ptr(ret, $9, @2.first_line);
        }
    | TYPEDEF type_spec pointer_opt '(' opt_func_ptr_param_list ')' '*' IDENTIFIER
        {
            /* Vircon32-native function-pointer typedef --
             * `typedef ReturnType(ParamTypes)* Name;` -- see the
             * standard-C alternative just above for the full reasoning
             * (shared between both). Both alternatives build the
             * identical AST_FUNC_PTR_TYPE regardless of which one
             * matched, the same "AST carries no memory of which
             * spelling was used" treatment every other dual-accepted
             * declarator in this grammar already has. */
            symtab_insert(g_symtab, g_symtab->current, $8, SYM_TYPEDEF);
            $$ = ast_new(AST_TYPEDEF_DECL, @8.first_line);
            $$->str1 = strdup($8);
            AstNode *ret = apply_ptr($2, $3, @2.first_line);
            $$->type = ast_wrap_func_ptr(ret, $5, @2.first_line);
        }
    ;

/* ---- enums -----------------------------------------------------------
 *
 * Top-level/namespace-level only (reachable via top_decl, which
 * namespace_decl's own body already reuses -- see namespace_decl's own
 * grammar for that reuse) -- deliberately NOT also reachable as a class
 * member (a nested enum, e.g. `class Foo { enum Bar { ... }; };`), a
 * real C++ pattern this project doesn't parse yet. Registered as a
 * single, non-split action (unlike class_decl's own mid-rule
 * registration) since nothing inside an enum's own body can ever
 * reference the enum's own name recursively -- there's no ordering
 * requirement a mid-rule action would exist to satisfy here.
 */
enum_decl:
    ENUM name_tok '{' enumerator_list '}'
        { $$ = make_enum_decl($2, $4, 0, @1.first_line); }
    | ENUM class_or_struct_kw name_tok opt_enum_base '{' enumerator_list '}'
        {
            /* `enum class Color : int { Red, Green };` -- scoped: Color::Red, no bare Red. The
             * underlying type is accepted and ignored (every enum is an int here). */
            $$ = make_enum_decl($3, $6, 1, @1.first_line);
        }
    ;

opt_enum_base:
      /* empty */
    | ':' type_spec
    ;

enumerator_list:
      enumerator                        { $$ = ast_list_new(); ast_list_append(&$$, $1); }
    | enumerator_list ',' enumerator
        { $$ = $1; ast_list_append(&$$, $3); }
    | enumerator_list ','
        { $$ = $1; /* trailing comma -- real C++ allows one after the last enumerator */ }
    ;

enumerator:
      IDENTIFIER
        { $$ = ast_new(AST_ENUM_VALUE, @1.first_line); $$->str1 = strdup($1); }
    | IDENTIFIER '=' expr
        { $$ = ast_new(AST_ENUM_VALUE, @1.first_line); $$->str1 = strdup($1); $$->a = $3; }
    ;

/* ---- unions ------------------------------------------------------------
 *
 * Top-level/namespace-level only, same scope boundary as enum_decl
 * above (no nested union-as-class-member support). Deliberately NOT
 * routed through class_decl the way `struct` is -- see AST_UNION_DECL's
 * own doc comment in ast.h for why a union needs its own, narrower
 * construct rather than inheriting class_decl's full machinery (real
 * C++ itself restricts what a union can contain far more than a
 * struct). Each member reuses var_decl directly (a union member is
 * syntactically just "type name;", the same shape any other variable
 * declaration already is) rather than a dedicated member grammar --
 * this project doesn't attempt to validate real C++'s own additional
 * union-specific restrictions (no member with a user-defined
 * constructor/destructor unless it's the union's own anonymous-union
 * special case, at most one member with a default initializer, ...);
 * a union violating one of those still parses and transpiles here,
 * left for the downstream C/C++ compiler to catch, the same best-
 * effort philosophy this project already applies elsewhere (e.g. an
 * invalid octal digit in a numeric literal).
 */
union_decl:
    UNION name_tok '{' union_member_list '}'
        {
            if (!g_c_mode) symtab_insert(g_symtab, g_symtab->current, $2, SYM_UNION);
            $$ = ast_new(AST_UNION_DECL, @1.first_line);
            $$->str1 = strdup($2);
            $$->list = $4;
            tag_decl($$);
        }
    ;

union_member_list:
      /* empty */                          { $$ = ast_list_new(); }
    | union_member_list var_decl ';'        { $$ = $1; ast_list_append_flatten(&$$, $2); }
    ;

/* ---- statements --------------------------------------------------------- */

block:
    '{' { symtab_push_scope(g_symtab, NULL, 0); enum_block_open(); } stmt_list '}'
        {
            symtab_pop_scope(g_symtab);
            $$ = ast_new(AST_BLOCK, @1.first_line);
            $$->list = $3;
            enum_block_close($$);
        }
    ;

stmt_list:
      /* empty */        { $$ = ast_list_new(); }
    | stmt_list stmt      { $$ = $1; ast_list_append_flatten(&$$, $2); }
    ;

stmt:
      block                              { $$ = $1; }
    | enum_decl ';'                      { $$ = local_tag_stmt($1, @1.first_line); }
    | ANON_ENUM '{' enumerator_list '}' ';'
        {
            parse_record_enum_values(&$3, NULL, 0);
            AstNode *e = ast_new(AST_ENUM_DECL, @1.first_line);
            e->str1 = anon_tag_name();
            e->list = $3;
            $$ = local_tag_stmt(e, @1.first_line);
        }
    | static_assert_stmt ';'             { $$ = $1; }
    | IF '(' expr ')' stmt  %prec LOWER_THAN_ELSE
        {
            $$ = ast_new(AST_IF, @1.first_line);
            $$->a = $3; $$->b = $5; $$->c = NULL;
        }
    | IF '(' expr ')' stmt ELSE stmt
        {
            $$ = ast_new(AST_IF, @1.first_line);
            $$->a = $3; $$->b = $5; $$->c = $7;
        }
    | WHILE '(' expr ')' stmt
        {
            $$ = ast_new(AST_WHILE, @1.first_line);
            $$->a = $3; $$->b = $5;
        }
    | DO stmt WHILE '(' expr ')' ';'
        {
            /* do-while -- reuses AST_WHILE (a=cond, b=body) with
             * ival=1 marking "test after", rather than a separate node
             * kind -- see AST_WHILE's own doc comment in ast.h for why
             * every OTHER pass that walks this node treats the two
             * identically, only codegen.c's own printing needs to
             * check the flag. */
            $$ = ast_new(AST_WHILE, @1.first_line);
            $$->a = $5; $$->b = $2;
            $$->ival = 1;
        }
    | SWITCH '(' expr ')' '{' switch_body '}'
        {
            /* Real C's own fall-through switch, passed through to
             * codegen.c essentially unchanged -- see AST_SWITCH's own
             * doc comment in ast.h for why no lowering transformation
             * happens here at all (Vircon32 C already has native
             * switch/case). switch_body builds one FLAT list mixing
             * CASE/DEFAULT labels with ordinary statements, in source
             * order -- not a list of separate per-case containers --
             * exactly matching real C's own grammar shape (a case/
             * default is a LABEL on the statement that follows it, not
             * a container), which is what makes fall-through "just
             * happen" rather than needing to be specially implemented
             * anywhere in this pipeline. */
            $$ = ast_new(AST_SWITCH, @1.first_line);
            $$->a = $3;
            $$->list = $6;
        }
    | for_open type_spec pointer_opt IDENTIFIER ':' expr ')' stmt
        {
            /* Range-based for: `for (Enemy &e : enemies) body`. Written
             * out here, at parse time, as the loop it stands for --
             *
             *     for (Enemy *it = enemies.begin(); it != enemies.end(); ++it) {
             *         Enemy &e = *it;
             *         body
             *     }
             *
             * -- so every later pass sees an ordinary for loop over
             * pointers. Works for anything with begin()/end() returning
             * `T *`: std::array, std::vector, or a class of your own.
             * The element type may be `auto` (`auto`, `auto &`,
             * `const auto &`). A plain C array has no begin()/end() to
             * call.
             *
             * Differences from C++: the range expression is evaluated
             * once for begin() and once for end() (C++ evaluates it once);
             * end() is asked for once, up front, as in C++ (since
             * 20261224: it was asked for on every pass). */
            symtab_pop_scope(g_symtab);
            static int range_counter = 0;
            char it_name[64];
            snprintf(it_name, sizeof it_name, "__v32_it%d", range_counter++);
            int line = @1.first_line;

            AstNode *elem = $2;                      /* element type, const dropped */
            while (elem->kind == AST_CONST_TYPE) elem = elem->a;
            if ($3 == 1) elem = ast_wrap_pointer(elem, line);

            AstNode *begin = ast_new(AST_MEMBER, line);
            begin->str1 = strdup("."); begin->str2 = strdup("begin"); begin->a = $6;
            AstNode *begin_call = ast_new(AST_CALL, line);
            begin_call->a = begin; begin_call->list = ast_list_new();
            AstNode *end = ast_new(AST_MEMBER, line);
            end->str1 = strdup("."); end->str2 = strdup("end"); end->a = ast_clone_expr($6);
            AstNode *end_call = ast_new(AST_CALL, line);
            end_call->a = end; end_call->list = ast_list_new();

            AstNode *it_decl = ast_new(AST_VAR_DECL, line);
            it_decl->str1 = strdup(it_name);
            it_decl->type = ast_wrap_pointer(elem, line);
            {
                /* The iterator is whatever begin() returns, and sema deduces
                 * it from there: `T *` for std::vector, std::array and a
                 * class whose begin() returns a pointer, or a class of its
                 * own (`for (int id : train)` over a List whose begin()
                 * returns a CarIter, with operator!=, ++ and *). Until
                 * 20261224 only `auto` elements got this, and any other
                 * element type assumed a `T *` iterator. */
                it_decl->type = ast_ident("auto", line);
            }
            it_decl->a = begin_call;

            /* end() once, up front, into a variable of its own (as C++ does):
             * the loop's test compares the iterator with that variable, so
             * an operator!= taking a reference gets an lvalue to point at
             * (`&IntList__end__void(o)` is not C). */
            char end_name[64];
            snprintf(end_name, sizeof end_name, "__v32_end%d", range_counter - 1);
            AstNode *end_decl = ast_new(AST_VAR_DECL, line);
            end_decl->str1 = strdup(end_name);
            end_decl->type = ast_ident("auto", line);
            end_decl->a = end_call;

            AstNode *cond = ast_new(AST_BINOP, line);
            cond->str1 = strdup("!=");
            cond->a = ast_ident(it_name, line);
            cond->b = ast_ident(end_name, line);

            AstNode *step = ast_new(AST_UNOP, line);
            step->str1 = strdup("pre++");
            step->a = ast_ident(it_name, line);

            AstNode *deref = ast_new(AST_UNOP, line);
            deref->str1 = strdup("deref");
            deref->a = ast_ident(it_name, line);
            AstNode *var = ast_new(AST_VAR_DECL, @4.first_line);
            var->str1 = strdup($4);
            var->type = apply_ptr($2, $3, line);
            var->a = deref;

            AstNode *body = ast_new(AST_BLOCK, line);
            body->list = ast_list_new();
            ast_list_append(&body->list, var);
            ast_list_append(&body->list, $8);

            AstNode *loop = ast_new(AST_FOR, line);
            loop->a = it_decl; loop->b = cond; loop->c = step; loop->d = body;
            $$ = ast_new(AST_BLOCK, line);
            $$->list = ast_list_new();
            ast_list_append(&$$->list, end_decl);
            ast_list_append(&$$->list, loop);
        }
    | for_open for_init ';' comma_expr_opt ';' comma_expr_opt ')' stmt
        {
            /* Own scope so a loop-local `int i` in for_init doesn't leak
             * into the enclosing block/function (and so a second, later
             * `for (int i ...)` in the same function doesn't collide with
             * it in the symbol table). */
            symtab_pop_scope(g_symtab);
            $$ = ast_new(AST_FOR, @1.first_line);
            $$->a = $2; $$->b = $4; $$->c = $6; $$->d = $8;
            if ($2 != NULL && $2->kind == AST_VAR_DECL_GROUP) {
                /* `for (int i = 0, j = 5; ...)`: the declarations move
                 * into a block wrapped around the loop -- the same
                 * scope they had (nothing outside the loop sees them),
                 * and plain C in both output dialects. */
                AstNode *wrapper = ast_new(AST_BLOCK, @1.first_line);
                wrapper->list = ast_list_new();
                ast_list_append_flatten(&wrapper->list, $2);
                $$->a = NULL;
                ast_list_append(&wrapper->list, $$);
                $$ = wrapper;
            }
        }
    | STATIC var_decl ';'
        {
            /* A static LOCAL: one object for the whole program, visible
             * only in this block. Marked here and moved to file scope
             * under a unique name by hoist_static_locals (ast.c), right
             * after the parse. File-scope `static` never reaches the
             * grammar (the lexer drops it there -- see lexer.l). */
            $$ = $2;
            if ($$->kind == AST_VAR_DECL_GROUP) {
                for (int i = 0; i < $$->list.count; i++) $$->list.items[i]->is_static_local = 1;
            } else {
                $$->is_static_local = 1;
            }
        }
    | RETURN comma_expr_opt ';'
        {
            /* comma_expr_opt, not expr_opt: `return a += 1, a + b;` is
             * the comma operator, which lower.c's phase 10 turns into
             * statements for Vircon32 like any other. */
            $$ = ast_new(AST_RETURN, @1.first_line);
            $$->a = $2;
        }
    | BREAK ';'
        { $$ = ast_new(AST_BREAK, @1.first_line); }
    | CONTINUE ';'
        { $$ = ast_new(AST_CONTINUE, @1.first_line); }
    | GOTO IDENTIFIER ';'
        { $$ = ast_new(AST_GOTO, @1.first_line); $$->str1 = strdup($2); }
    | IDENTIFIER ':' stmt
        {
            /* Labeled statement -- `label: stmt`. The one genuinely
             * higher-risk grammar addition of this round, worth being
             * direct about: a bare IDENTIFIER at the START of a
             * statement is ALSO how an ordinary expression-statement
             * begins (`expr ';'` below, where expr reduces from
             * IDENTIFIER through primary_expr -- `foo();`, `foo = 5;`,
             * ...), so the parser cannot know which production it's
             * building until it sees whether ':' or something else
             * follows the identifier. This project's own %glr-parser
             * declaration exists precisely for this kind of situation
             * (see this file's own header comment on it) -- GLR
             * defers the choice, exploring both readings until the
             * next token resolves it, rather than requiring one token
             * of lookahead to be enough the way plain LALR(1) would.
             * This is not a novel problem: real C's own yacc/bison
             * grammars have successfully modeled labeled-statement vs.
             * expression-statement this exact way for decades. Still,
             * this is a case actually worth Matthew's own attention on
             * regeneration -- more likely than most of this project's
             * other recent grammar additions to shift the %expect
             * count by more than one, or, in the worst case, to
             * surface a genuine reduce/reduce conflict GLR can't
             * resolve on its own -- flagged here and in
             * docs/DESIGN_NOTES.md, not discovered by surprise. */
            $$ = ast_new(AST_LABEL, @1.first_line);
            $$->str1 = strdup($1);
            $$->a = $3;
        }
    | ASM '{' asm_string_list '}'
        {
            /* Vircon32 C's own native form -- pure pass-through. */
            $$ = ast_new(AST_ASM, @1.first_line);
            $$->list = $3;
            $$->ival = 0;  /* written in brace form */
        }
    | ASM '(' asm_string_list ')' ';'
        {
            /* GCC/Clang basic asm. No operands allowed (basic asm has
             * none); codegen re-emits this as Vircon32 brace form when
             * targeting Vircon32, or keeps the parenthesized spelling
             * in --target=standard. An extended asm (with ':'
             * constraint sections) does NOT parse here -- the ':' after
             * the string list is a syntax error at this rule; see the
             * targeted diagnostic note below. */
            $$ = ast_new(AST_ASM, @1.first_line);
            $$->list = $3;
            $$->ival = 1;  /* written in GCC parenthesized form */
        }
    | VOLATILE ASM '(' asm_string_list ')' ';'
        {
            /* `asm volatile("...")` -- the qualifier only governs
             * optimization/reordering, which this transpiler performs
             * neither of, so it is accepted and dropped. */
            $$ = ast_new(AST_ASM, @2.first_line);
            $$->list = $4;
            $$->ival = 1;
        }
    | ASM VOLATILE '(' asm_string_list ')' ';'
        {
            /* __volatile__ spelled after the keyword (GCC documents
             * both orders historically; harmless to accept). */
            $$ = ast_new(AST_ASM, @1.first_line);
            $$->list = $4;
            $$->ival = 1;
        }
    | ASM '(' asm_string_list ':' /* deliberately incomplete */
        {
            yyerror("extended asm with operand constraints is not "
                    "supported: Vircon32 C uses '{param}' interpolation "
                    "inside the literal instead; write the operands "
                    "directly in the instruction text");
            YYERROR;
        }
    | var_decl ';'      { $$ = $1; }
    | EXTERN var_decl ';'
        {
            /* `extern int seed;` inside a function names a file-scope
             * variable; it declares nothing here. (The lexer only returns
             * EXTERN inside a function body.) If nothing else declares it
             * (`extern char **environ;`: the C library has no such
             * variable), the declaration IS the variable, like a file-scope
             * `extern` with no definition: hoist_static_locals (ast.c)
             * moves it to file scope (is_static_local == 2), and
             * merge_tentative_globals drops it when the program defines or
             * declares the name itself. */
            $$ = $2;
            if ($$->kind == AST_VAR_DECL_GROUP) {
                for (int i = 0; i < $$->list.count; i++) {
                    $$->list.items[i]->is_static_local = 2;
                    $$->list.items[i]->is_extern = 1;
                }
            } else {
                $$->is_static_local = 2;
                $$->is_extern = 1;
            }
        }
    | EXTERN func_header ';'
        {
            symtab_pop_scope(g_symtab);
            $$ = $2;
        }
    | type_spec pointer_opt IDENTIFIER '(' { symtab_push_scope(g_symtab, NULL, 0); } opt_param_list ')' ';'
        {
            /* a function declared inside a function: just a prototype */
            symtab_pop_scope(g_symtab);
            $$ = make_func_header(apply_ptr($1, $2, @1.first_line), $3, $6, 0, @3.first_line);
        }
    | typedef_decl ';'  { $$ = $1; }
    | comma_expr ';'
        {
            $$ = ast_new(AST_EXPR_STMT, @1.first_line);
            $$->a = $1;
        }
    | ';'
        {
            $$ = ast_new(AST_EXPR_STMT, @1.first_line);
        }
    | using_decl
        {
            /* block scope: the directive lasts until the block's end (the
             * symbol table pops it with the block's scope) */
            $$ = ast_new(AST_EXPR_STMT, @1.first_line);
        }
    ;

/* `for (` -- shared by the classic and the range-based form, so the
 * scope push is ONE mid-rule action rather than two competing ones. */
for_open:
    FOR '(' { symtab_push_scope(g_symtab, NULL, 0); }
    ;

for_init:
      /* empty */  { $$ = NULL; }
    | var_decl      {
            /* A multi-declarator group (`int i = 0, j = 5`) is passed up
             * as-is: the FOR rule above wraps the loop in a block that
             * holds the declarations. */
            $$ = $1;
        }
    | comma_expr
        {
            $$ = ast_new(AST_EXPR_STMT, @1.first_line);
            $$->a = $1;
        }
    ;

/* The COMMA OPERATOR -- `a, b` evaluates a, then b, and is b. Only where
 * C++ allows it unparenthesized without ambiguity: an expression
 * statement, the three for-loop clauses, and inside parentheses
 * (`x = (a++, b)`). Call arguments, initializer lists and declarators keep
 * their own commas, as in C++. An AST_BINOP with operator ",": every
 * lowering walker already visits binops. Vircon32 C has no comma operator,
 * so lower.c's phase 10 turns the left side into a statement of its own
 * (see tern_lower_expr); standard C prints it back as written. */
comma_expr:
      expr                     { $$ = $1; }
    | comma_expr ',' expr
        {
            $$ = ast_new(AST_BINOP, @2.first_line);
            $$->str1 = strdup(",");
            $$->a = $1;
            $$->b = $3;
        }
    ;

comma_expr_opt:
      /* empty */      { $$ = NULL; }
    | comma_expr       { $$ = $1; }
    ;

/* ---- switch bodies -------------------------------------------------------
 *
 * A flat, source-ordered list -- CASE/DEFAULT entries are LABELS
 * appended directly alongside ordinary statements, never containers of
 * their own. This is deliberately the SAME shape real C's own grammar
 * gives a switch body (a labeled-statement is just a statement with a
 * label attached, not a special container), which is exactly what
 * makes fall-through behavior fall out for free -- nothing about
 * "don't insert an implicit break" needs to be implemented anywhere;
 * the list is simply walked in order, the same way an AST_BLOCK's own
 * list already is.
 */
switch_body:
      /* empty */                    { $$ = ast_list_new(); }
    | switch_body CASE expr ':'
        {
            $$ = $1;
            AstNode *c = ast_new(AST_CASE, @2.first_line);
            c->a = $3;
            ast_list_append(&$$, c);
        }
    | switch_body DEFAULT ':'
        {
            $$ = $1;
            AstNode *d = ast_new(AST_DEFAULT, @2.first_line);
            ast_list_append(&$$, d);
        }
    | switch_body stmt
        { $$ = $1; ast_list_append(&$$, $2); }
    ;

/* ---- expressions ---------------------------------------------------------
 *
 * Layered primary/postfix/unary/expr grammar (the standard C-grammar
 * idiom): postfix operators (call, member access, subscript, postfix ++/--)
 * bind tighter than prefix unary operators, which bind tighter than the
 * binary operators in `expr`. Because each layer is its own nonterminal,
 * this structural precedence falls out of the grammar shape itself -- the
 * %left/%right declarations above are only needed to resolve the genuine
 * ambiguity in the flat `expr op expr` alternation below (operator
 * precedence/associativity among binary operators), not for the unary
 * layer.
 */

primary_expr:
      IDENTIFIER
        {
            if (parse_take_rooted($1, @1.first_line)) {
                /* `::x`, `::f`: the file-scope name, whatever a namespace or a local declares of that name. A
                 * ROOTED (`ival` 1) one-component qualified name: sema looks it up in the file scope only,
                 * phase 0c leaves a file-scope variable alone (its C name is the bare name), codegen prints it. */
                $$ = ast_new(AST_QUALIFIED_ID, @1.first_line);
                $$->ival = 1;
                ast_list_append(&$$->list, ast_ident($1, @1.first_line));
            } else {
                $$ = ast_ident($1, @1.first_line);
            }
        }
    | '(' type_spec pointer_opt ')' braced_init
        {
            /* `(struct P){1, 2}`, `(int){3}`: a C99 compound literal */
            $$ = ast_new(AST_COMPOUND_LIT, @1.first_line);
            $$->type = apply_ptr($2, $3, @1.first_line);
            $$->a = $5;
        }
    | '(' type_spec pointer_opt array_bracket_list ')' braced_init
        {
            /* `(char *[]){"a", 0}`, `(int[3]){1}`: an array compound
             * literal; `[]` takes its length from the list */
            $$ = ast_new(AST_COMPOUND_LIT, @1.first_line);
            size_unsized_array($4, $6, @1.first_line);
            $$->type = ast_wrap_array_dims(apply_ptr($2, $3, @1.first_line), $4, @1.first_line);
            $$->a = $6;
        }
    | INT_LITERAL         { $$ = ast_new(AST_INT_LIT, @1.first_line); $$->ival = $1.ival; $$->macro_name = $1.macro; $$->is_unsigned = $1.uns; }
    | FLOAT_LITERAL        { $$ = ast_new(AST_FLOAT_LIT, @1.first_line); $$->fval = $1.fval; $$->macro_name = $1.macro; }
    | string_seq            { $$ = ast_new(AST_STRING_LIT, @1.first_line); $$->str1 = $1; }
    | CHAR_LITERAL            { $$ = ast_new(AST_CHAR_LIT, @1.first_line); $$->ival = $1.ival; $$->macro_name = $1.macro; }
    | VA_ARG '(' expr ',' type_spec pointer_opt ')'
        {
            /* va_arg(ap, T): the next extra argument. A va_list is a
             * pointer into an array of words, one per argument (see the
             * ELLIPSIS parameter), so this is *((T *)((ap += 1) - 1)). */
            int line = @1.first_line;
            AstNode *one = ast_new(AST_INT_LIT, line);
            one->ival = 1;
            AstNode *step = ast_new(AST_ASSIGN, line);
            step->str1 = strdup("+=");
            step->a = $3;
            step->b = one;
            AstNode *one2 = ast_new(AST_INT_LIT, line);
            one2->ival = 1;
            AstNode *back = ast_new(AST_BINOP, line);
            back->str1 = strdup("-");
            back->a = step;
            back->b = one2;
            AstNode *cast = ast_new(AST_CAST, line);
            cast->type = ast_wrap_pointer(apply_ptr($5, $6, line), line);
            cast->a = back;
            $$ = ast_new(AST_UNOP, line);
            $$->str1 = strdup("deref");
            $$->a = cast;
        }
    | TRUE_KW                  { $$ = ast_new(AST_BOOL_LIT, @1.first_line); $$->ival = 1; }
    | FALSE_KW                  { $$ = ast_new(AST_BOOL_LIT, @1.first_line); $$->ival = 0; }
    | NULLPTR_KW                 { $$ = ast_new(AST_NULL_LIT, @1.first_line); }
    | THIS                        { $$ = ast_new(AST_THIS, @1.first_line); }
    | qualified_id_expr             { $$ = $1; }
    | '(' comma_expr ')'              { $$ = $2; }
    | qualified_type '(' opt_arg_list ')'
        {
            /* `std::string("pong")`, `v::Channel(0)`: the same unnamed object / function-style cast
             * as `Enemy(1, 2, 3)` below, the class named through its namespace (classes keep their
             * bare names in the output). */
            $$ = ast_new(AST_DIRECT_INIT, @1.first_line);
            $$->str1 = strdup($1->kind == AST_QUALIFIED_ID ? $1->list.items[$1->list.count - 1]->str1 : $1->str1);
            $$->list = $3;
        }
    | TYPE_NAME '(' opt_arg_list ')'
        {
            /* `Enemy(1, 2, 3)` as an EXPRESSION -- an unnamed object
             * (`v.push_back(Enemy(1, 2, 3));`, `return Vec(x, y);`) or,
             * for a typedef/enum name, a function-style cast
             * (`Fixed(3)`). Parsed into a marker node (AST_DIRECT_INIT
             * with str1 = the type's name) that never reaches sema:
             * desugar_unnamed_objects (ast.c) turns each one into an
             * ordinary named local, declared just ahead of the
             * statement that uses it, or into an AST_CAST. */
            $$ = ast_new(AST_DIRECT_INIT, @1.first_line);
            $$->str1 = strdup($1);
            $$->list = $3;
        }
    ;

postfix_expr:
      primary_expr                          { $$ = $1; }
    | OPERATOR operator_symbol
        {
            /* `operator==( o )` inside a member: the method of that name,
             * called like any other (20261222) */
            $$ = ast_ident($2, @1.first_line);
        }
    | postfix_expr '.' OPERATOR operator_symbol
        {
            /* `a.operator+( b )` */
            $$ = ast_new(AST_MEMBER, @1.first_line);
            $$->str1 = strdup(".");
            $$->str2 = $4;
            $$->a = $1;
        }
    | postfix_expr ARROW OPERATOR operator_symbol
        {
            /* `this->operator==( o )`, `p->operator[]( i )` */
            $$ = ast_new(AST_MEMBER, @1.first_line);
            $$->str1 = strdup("->");
            $$->str2 = $4;
            $$->a = $1;
        }
    | postfix_expr '(' opt_arg_list ')'
        {
            $$ = ast_new(AST_CALL, @1.first_line);
            $$->a = $1;
            $$->list = $3;
            if ($1->kind == AST_IDENT && $3.count >= 1 &&
                (strcmp($1->str1, "va_start") == 0 || strcmp($1->str1, "va_end") == 0)) {
                /* va_start(ap, last): ap = the pointer `...` arrived as.
                 * va_end(ap): ap = 0. */
                int start = ($1->str1[3] == 's');
                $$ = ast_new(AST_ASSIGN, @1.first_line);
                $$->str1 = strdup("=");
                $$->a = $3.items[0];
                if (start) {
                    $$->b = ast_ident("__v32_va", @1.first_line);
                } else {
                    $$->b = ast_new(AST_INT_LIT, @1.first_line);
                    $$->b->ival = 0;
                }
            }
        }
    | postfix_expr '.' IDENTIFIER
        {
            $$ = ast_new(AST_MEMBER, @1.first_line);
            $$->str1 = strdup(".");
            $$->str2 = strdup($3);
            $$->a = $1;
        }
    | postfix_expr ARROW IDENTIFIER
        {
            $$ = ast_new(AST_MEMBER, @1.first_line);
            $$->str1 = strdup("->");
            $$->str2 = strdup($3);
            $$->a = $1;
        }
    | postfix_expr '[' expr ']'
        {
            $$ = ast_new(AST_SUBSCRIPT, @1.first_line);
            $$->a = $1;
            $$->b = $3;
        }
    | postfix_expr INC
        {
            $$ = ast_new(AST_UNOP, @1.first_line);
            $$->str1 = strdup("post++");
            $$->a = $1;
        }
    | postfix_expr DEC
        {
            $$ = ast_new(AST_UNOP, @1.first_line);
            $$->str1 = strdup("post--");
            $$->a = $1;
        }
    ;

unary_expr:
      postfix_expr           { $$ = $1; }
    | '!' unary_expr
        { $$ = ast_new(AST_UNOP, @1.first_line); $$->str1 = strdup("!"); $$->a = $2; }
    | '~' unary_expr
        { $$ = ast_new(AST_UNOP, @1.first_line); $$->str1 = strdup("~"); $$->a = $2; }
    | '-' unary_expr
        { $$ = ast_new(AST_UNOP, @1.first_line); $$->str1 = strdup("neg"); $$->a = $2; }
    | '+' unary_expr
        { $$ = ast_new(AST_UNOP, @1.first_line); $$->str1 = strdup("+"); $$->a = $2; }
    | '&' unary_expr
        { $$ = ast_new(AST_UNOP, @1.first_line); $$->str1 = strdup("addr"); $$->a = $2; }
    | '*' unary_expr
        { $$ = ast_new(AST_UNOP, @1.first_line); $$->str1 = strdup("deref"); $$->a = $2; }
    | INC unary_expr
        { $$ = ast_new(AST_UNOP, @1.first_line); $$->str1 = strdup("pre++"); $$->a = $2; }
    | DEC unary_expr
        { $$ = ast_new(AST_UNOP, @1.first_line); $$->str1 = strdup("pre--"); $$->a = $2; }
    | NEW type_spec %prec NEW_PLAIN_PREC
        { $$ = ast_new(AST_NEW, @1.first_line); $$->type = $2; }
    | NEW type_spec '(' opt_arg_list ')'
        { $$ = ast_new(AST_NEW, @1.first_line); $$->type = $2; $$->list = $4; }
    | NEW type_spec braced_init
        {
            /* `new P{}`, `new P{1, 2}`, `new Counter{3}`, `new int{7}`: list-initialization of one object.
             * The items are the argument list of `new T(...)`; ival = 1 marks the braces (a class
             * with a constructor takes them as arguments, a plain aggregate as its member list,
             * a scalar as its value: sema.c and lower.c phase 6). */
            $$ = ast_new(AST_NEW, @1.first_line);
            $$->type = $2;
            $$->list = $3->list;
            $$->ival = 1;
        }
    | NEW type_spec new_stars
        {
            /* `new Node*`: one pointer, null */
            $$ = ast_new(AST_NEW, @1.first_line);
            $$->type = apply_ptr($2, $3, @1.first_line);
        }
    | NEW type_spec new_stars '(' opt_arg_list ')'
        { $$ = ast_new(AST_NEW, @1.first_line); $$->type = apply_ptr($2, $3, @1.first_line); $$->list = $5; }
    | NEW type_spec new_stars braced_init
        {
            $$ = ast_new(AST_NEW, @1.first_line);
            $$->type = apply_ptr($2, $3, @1.first_line);
            $$->list = $4->list;
            $$->ival = 1;
        }
    | NEW type_spec '[' expr ']'
        {
            /* new T[N] -- heap-allocated array. N is any runtime
             * expression (not restricted to a compile-time constant the
             * way a stack array's own declared length is), held
             * directly as an expression node in `a`. Constructor
             * arguments alongside an array size (`new T[N](args)`)
             * aren't accepted by this grammar at all -- see ast.h's own
             * doc comment on AST_NEW for why, and lower.c/codegen.c for
             * how this lowers (allocation only, no per-element
             * construction yet). */
            $$ = ast_new(AST_NEW, @1.first_line);
            $$->type = $2;
            $$->a = $4;
        }
    | NEW type_spec new_stars '[' expr ']'
        {
            /* new T*[N], new T**[N] -- an array of pointers: the element
             * type is the pointer type, so this is a plain array of
             * pointer-sized words (no constructors, no count header). */
            $$ = ast_new(AST_NEW, @1.first_line);
            $$->type = apply_ptr($2, $3, @1.first_line);
            $$->a = $5;
        }
    | NEW type_spec '[' expr ']' braced_init
        {
            /* new T[N]{a, b, ...} -- list-initialized array new: the braced
             * list (an AST_INIT_LIST, in `b`) builds the first elements,
             * the rest are default-constructed (zero for a scalar). Lowered
             * in lower.c, "phase 6c". */
            $$ = ast_new(AST_NEW, @1.first_line);
            $$->type = $2;
            $$->a = $4;
            $$->b = $6;
        }
    | NEW type_spec new_stars '[' expr ']' braced_init
        {
            /* new T*[N]{a, b, ...} -- an array of pointers with a list: the
             * listed pointers first, the rest null. Same lowering as the
             * list-initialized array new above (lower.c, "phase 6c"), with
             * the pointer helpers v32_new_arr_ptr_init/_rest. */
            $$ = ast_new(AST_NEW, @1.first_line);
            $$->type = apply_ptr($2, $3, @1.first_line);
            $$->a = $5;
            $$->b = $7;
        }
    | NEW type_spec '[' expr ']' '(' ')'
        {
            /* new T[N]() -- value-initialized array: same as new T[N]{} */
            $$ = ast_new(AST_NEW, @1.first_line);
            $$->type = $2;
            $$->a = $4;
            $$->b = ast_new(AST_INIT_LIST, @1.first_line);
        }
    | NEW type_spec new_stars '[' expr ']' '(' ')'
        {
            $$ = ast_new(AST_NEW, @1.first_line);
            $$->type = apply_ptr($2, $3, @1.first_line);
            $$->a = $5;
            $$->b = ast_new(AST_INIT_LIST, @1.first_line);
        }
    | DELETE unary_expr
        { $$ = ast_new(AST_DELETE, @1.first_line); $$->a = $2; }
    | DELETE '[' ']' unary_expr
        {
            /* delete[] ptr -- see ast.h's own doc comment on AST_DELETE
             * for why this currently lowers identically to plain
             * `delete` (no per-element destructor invocation exists for
             * either new[] or delete[] yet); the distinction is
             * recorded (ival=1) but not yet acted on anywhere. */
            $$ = ast_new(AST_DELETE, @1.first_line);
            $$->a = $4;
            $$->ival = 1;
        }
    | '(' type_spec pointer_opt '(' '*' ')' '(' opt_func_ptr_param_list ')' ')' unary_expr
        {
            /* a cast to a function pointer: `(void (*)(int))handler` */
            $$ = ast_new(AST_CAST, @1.first_line);
            $$->type = ast_wrap_func_ptr(apply_ptr($2, $3, @1.first_line), $8, @1.first_line);
            $$->a = $11;
        }
    | '(' type_spec pointer_opt ')' unary_expr
        {
            /* C-style cast -- (Type)expr, (Type *)expr, (Type &)expr.
             * AST_CAST already existed (lower.c has been synthesizing
             * one internally for a while -- implicit-upcast insertion,
             * receiver casts -- see ast.h's own doc comment on it,
             * updated here now that user-written source can produce
             * one too, not just lowering).
             *
             * No genuine ambiguity with primary_expr's own
             * "'(' expr ')'" parenthesized-expression alternative,
             * confirmed directly from primary_expr's own grammar
             * before writing this, not assumed: primary_expr only ever
             * accepts a bare IDENTIFIER as an expression-starting
             * token, never TYPE_NAME -- so a TYPE_NAME (or a built-in
             * type keyword: INT_KW/FLOAT_KW/VOID_KW/BOOL_KW/CHAR_KW, all
             * of which start type_spec and nothing in expr's own
             * first-set) immediately after '(' can ONLY mean a cast is
             * starting here, never the start of a plain parenthesized
             * expression. */
            $$ = ast_new(AST_CAST, @1.first_line);
            $$->type = apply_ptr($2, $3, @1.first_line);
            $$->a = $5;
        }
    | SIZEOF '(' type_spec pointer_opt ')'  %prec SIZEOF_TYPE_PREC
        {
            /* sizeof(Type) -- the type-taking form. Same disambiguation
             * reasoning as the C-style cast just above for WHETHER this
             * form or the expression form applies (a TYPE_NAME, or
             * built-in type keyword, immediately after SIZEOF's own
             * '(' can only mean this form, never the expression form
             * below, since type_spec's own first-set never overlaps
             * with expr's) -- but a SEPARATE, genuine ambiguity exists
             * even once that much is settled, and needs its own fix,
             * below.
             *
             * The %prec SIZEOF_TYPE_PREC is that fix, for a real bug
             * caught by bison itself on regeneration, not cosmetic:
             * without it, `sizeof(int) - 5` -- extremely ordinary code
             * -- would by default parse as `sizeof((int)(-5))` instead
             * of the obviously-intended `(sizeof(int)) - 5`. The root
             * cause: this rule's own closing ')' is ALSO exactly where
             * unary_expr's own C-style-cast production
             * ("'(' type_spec pointer_opt ')' unary_expr", just above)
             * could instead keep going, treating the same
             * "'(' type_spec pointer_opt ')'" prefix as the START of a
             * cast rather than a complete, standalone sizeof argument
             * -- so a lookahead token that could begin a new
             * unary_expr ('-', '&', '*', ...) creates a real shift/
             * reduce conflict: shift, and keep building toward
             * "sizeof applied to a cast-expression"; or reduce this
             * rule now, treating sizeof(Type) as already complete and
             * whatever follows as a separate, subsequent operator.
             * Real C++ always takes the second reading once the
             * parenthesized content is unambiguously a type -- sizeof's
             * own type-form terminates at its closing paren, full
             * stop, never continuing into a cast -- so REDUCE is the
             * only correct choice here, not merely bison's own
             * default. SIZEOF_TYPE_PREC is declared as the single
             * highest-precedence level in this grammar specifically so
             * this rule's own reduction always wins against any of
             * those lookahead tokens, whichever binary/unary operator
             * token it turns out to be -- deliberately a dedicated,
             * virtual token with no lexer rule ever returning it
             * (bison only needs it declared via the %nonassoc line
             * near the top of this file to have a precedence to
             * reference here), the same pattern LOWER_THAN_ELSE
             * already uses for the dangling-else problem elsewhere in
             * this grammar. */
            $$ = ast_new(AST_SIZEOF, @1.first_line);
            $$->type = apply_ptr($3, $4, @1.first_line);
        }
    | SIZEOF '(' type_spec pointer_opt array_bracket_list ')'
        {
            /* sizeof(int[10]), sizeof(Particle[4][2]): the size of an array type */
            $$ = ast_new(AST_SIZEOF, @1.first_line);
            $$->type = ast_wrap_array_dims(apply_ptr($3, $4, @1.first_line), $5, @1.first_line);
        }
    | SIZEOF unary_expr
        {
            /* sizeof expr / sizeof(expr) -- the expression-taking form.
             * No separate parenthesized alternative needed here:
             * `sizeof(x)` where x is an ordinary expression already
             * reaches this same production, since unary_expr's own
             * reduction through primary_expr already covers
             * "'(' expr ')'" -- the parens aren't sizeof's own syntax
             * in that case, they're just an ordinary parenthesized
             * expression being sized, same as they'd be anywhere else. */
            $$ = ast_new(AST_SIZEOF, @1.first_line);
            $$->a = $2;
        }
    | cpp_cast_kw '<' type_spec pointer_opt '>' '(' expr ')'
        {
            /* C++-style cast -- static_cast<T>(x), const_cast<T>(x),
             * reinterpret_cast<T>(x), dynamic_cast<T>(x). All four
             * build the exact same AST_CAST node the C-style cast above
             * does -- see AST_CAST's own doc comment in ast.h for why
             * real C++'s distinctions between them collapse to nothing
             * once the target is C, which has no notion of any of
             * these cast KINDS, only a single generic cast syntax.
             * dynamic_cast is marked (ival=1) so sema.c's own
             * check_node can warn about the one real, substantive gap
             * this collapsing introduces: no actual RTTI-backed runtime
             * check happens, unlike what real dynamic_cast promises.
             *
             * The '<' '>' here are the same tokens comparison operators
             * already use, not new ones -- no ambiguity in practice,
             * since they only ever appear in THIS shape immediately
             * after one of the four cast keywords, a grammar position
             * comparison never occurs in. This is NOT template syntax
             * and doesn't open the door to one -- it's a fixed, four-
             * keyword special form, not a general
             * "identifier < args >" production the way an actual
             * template instantiation would need. */
            $$ = ast_new(AST_CAST, @1.first_line);
            $$->type = apply_ptr($3, $4, @1.first_line);
            $$->a = $7;
            $$->ival = ($1 == 3) ? 1 : 0; /* 1 only for dynamic_cast */
        }
    ;

/* Distinguishes which of the four C++-style cast keywords introduced
 * this cast -- see the unary_expr production above for how the value
 * is used. Grouped as one shared production (matching class_or_struct_kw's
 * own established pattern) rather than four separate, nearly-identical
 * unary_expr alternatives, since three of the four are semantically
 * IDENTICAL here (see AST_CAST's own doc comment in ast.h) and the
 * fourth (dynamic_cast) differs only in setting one extra flag
 * afterward, not in any part of the grammar shape itself. */
cpp_cast_kw:
      STATIC_CAST        { $$ = 0; }
    | CONST_CAST          { $$ = 1; }
    | REINTERPRET_CAST     { $$ = 2; }
    | DYNAMIC_CAST          { $$ = 3; }
    ;

expr:
      unary_expr           { $$ = $1; }
    | expr '*' expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("*"); $$->a = $1; $$->b = $3; }
    | expr '/' expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("/"); $$->a = $1; $$->b = $3; }
    | expr '%' expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("%"); $$->a = $1; $$->b = $3; }
    | expr '+' expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("+"); $$->a = $1; $$->b = $3; }
    | expr '-' expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("-"); $$->a = $1; $$->b = $3; }
    | expr '<' expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("<"); $$->a = $1; $$->b = $3; }
    | expr '>' expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup(">"); $$->a = $1; $$->b = $3; }
    | expr LE expr     { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("<="); $$->a = $1; $$->b = $3; }
    | expr GE expr     { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup(">="); $$->a = $1; $$->b = $3; }
    | expr EQ expr     { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("=="); $$->a = $1; $$->b = $3; }
    | expr NE expr     { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("!="); $$->a = $1; $$->b = $3; }
    | expr ANDAND expr  { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("&&"); $$->a = $1; $$->b = $3; }
    | expr OROR expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("||"); $$->a = $1; $$->b = $3; }
    | expr '&' expr
        {
            /* Binary bitwise-AND -- coexists with unary_expr's own
             * "'&' unary_expr" (address-of) the exact same way binary
             * '-' already coexists with unary_expr's own "'-' unary_expr"
             * (negation): the two never conflict, since unary_expr is a
             * different grammar POSITION (a prefix, at the start of an
             * operand) than this rule's own infix use (between two
             * already-reduced expr's) -- the same proven disambiguation
             * this grammar already relies on, not a new risk. */
            $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("&"); $$->a = $1; $$->b = $3;
        }
    | expr '|' expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("|"); $$->a = $1; $$->b = $3; }
    | expr '^' expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("^"); $$->a = $1; $$->b = $3; }
    | expr SHL expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup("<<"); $$->a = $1; $$->b = $3; }
    | expr SHR expr    { $$ = ast_new(AST_BINOP, @1.first_line); $$->str1 = strdup(">>"); $$->a = $1; $$->b = $3; }
    | expr '=' expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("="); $$->a = $1; $$->b = $3; }
    | expr PLUSEQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("+="); $$->a = $1; $$->b = $3; }
    | expr MINUSEQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("-="); $$->a = $1; $$->b = $3; }
    | expr STAREQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("*="); $$->a = $1; $$->b = $3; }
    | expr SLASHEQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("/="); $$->a = $1; $$->b = $3; }
    | expr ANDEQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("&="); $$->a = $1; $$->b = $3; }
    | expr OREQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("|="); $$->a = $1; $$->b = $3; }
    | expr MODEQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("%="); $$->a = $1; $$->b = $3; }
    | expr XOREQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("^="); $$->a = $1; $$->b = $3; }
    | expr SHLEQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup("<<="); $$->a = $1; $$->b = $3; }
    | expr SHREQ expr
        { $$ = ast_new(AST_ASSIGN, @1.first_line); $$->str1 = strdup(">>="); $$->a = $1; $$->b = $3; }
    | expr '?' expr ':' expr %prec '?'
        {
            /* Ternary/conditional expression -- cond ? true : false.
             * Explicit %prec '?' overrides bison's own default (the
             * LAST terminal in the rule, which would otherwise be
             * ':') -- deliberately: ':' is reused across many other,
             * unrelated grammar contexts in this file (switch/case
             * labels, access specifiers, base-class lists, member-init
             * lists) with no precedence of its own declared anywhere,
             * so leaning on ITS precedence here would be both
             * meaningless (it has none) and risk entangling this
             * production with all those other, unrelated ones. '?'
             * appears NOWHERE else in this grammar, so giving it its
             * own dedicated precedence level (see the new %right '?'
             * declaration above, sitting between assignment and '||',
             * matching real C++'s own conditional-expression placement)
             * and pointing this rule at it explicitly is both correct
             * and fully self-contained. %right makes chaining
             * right-associative, matching real C++: `a ? b : c ? d : e`
             * parses as `a ? b : (c ? d : e)`. */
            $$ = ast_new(AST_TERNARY, @1.first_line);
            $$->a = $1;
            $$->b = $3;
            $$->c = $5;
        }
    ;

opt_arg_list:
      /* empty */  { $$ = ast_list_new(); }
    | arg_list      { $$ = $1; }
    ;

arg_list:
      expr                  { $$ = ast_list_new(); ast_list_append(&$$, $1); }
    | arg_list ',' expr      { $$ = $1; ast_list_append(&$$, $3); }
    | braced_init            { braced_arg_error(@1.first_line); $$ = ast_list_new(); ast_list_append(&$$, $1); }
    | arg_list ',' braced_init { braced_arg_error(@3.first_line); $$ = $1; ast_list_append(&$$, $3); }
    ;

/* Adjacent string literals concatenate, as in C/C++: "foo" "bar" is
 * "foobar" (also what makes "v" STR(x) work after macro expansion). The
 * lexer keeps escapes raw, so joining is plain text concatenation --
 * except where the left piece ends in a hex or octal escape the right
 * piece's first character would extend ("\x41" "B" must not become
 * "\x41B"); see join_string_literals. asm bodies keep their own list
 * (asm_string_list below) -- one line per literal there. */
string_seq:
      STRING_LITERAL                { $$ = $1; }
    | string_seq STRING_LITERAL     { $$ = join_string_literals($1, $2); }
    ;

/* Consecutive string literals forming one asm body -- `asm { "a" "b" }`
 * and asm("a" "b") both allow implicit concatenation, same as real C's
 * own adjacent-literal rule. One AST_STRING_LIT per literal, in source
 * order; codegen re-quotes and prints one per line. The lexer already
 * stripped the quotes and left escapes raw, so a `{param}` inside the
 * literal (Vircon32's own operand-interpolation syntax, see video.h)
 * survives this round trip verbatim -- we never interpret the body. */
 asm_string_list:
      STRING_LITERAL
        {
            $$ = ast_list_new();
            AstNode *lit = ast_new(AST_STRING_LIT, @1.first_line);
            lit->str1 = $1;
            ast_list_append(&$$, lit);
        }
    | asm_string_list STRING_LITERAL
        {
            $$ = $1;
            AstNode *lit = ast_new(AST_STRING_LIT, @2.first_line);
            lit->str1 = $2;
            ast_list_append(&$$, lit);
        }
    ;

/* ---- member-initializer lists: `Derived::Derived(args) : Base(base_args)
 * { ... }` -- base-class constructor delegation. Grammatically also
 * accepts `: field(val)` (an ORDINARY member field's own name, lexed as
 * IDENTIFIER rather than TYPE_NAME -- the same distinction this grammar
 * already relies on everywhere else to tell a registered class/type name
 * apart from an ordinary identifier), even though this round only ACTS on
 * the base-class-delegation case -- sema.c's resolve_member_init_list
 * reports the member-field case as a clear, explicit "not yet supported"
 * error, rather than have the grammar reject valid C++ syntax outright
 * with a confusing parse failure instead of a clear semantic diagnostic.
 *
 * opt_member_init_list produces NULL (not an empty list) when no ": ..."
 * was written at all -- callers (func_def, out_of_line_def's constructor
 * alternative) store this directly in AST_FUNC_DEF's own `c` slot, so
 * `c == NULL` is exactly "no member-initializer list was written",
 * matching how `b` on AST_FUNC_DEF is NULL for an in-class definition. */
opt_member_init_list:
      /* empty */                    { $$ = NULL; }
    | ':' member_init_list            { $$ = ast_new(AST_MEMBER_INIT_LIST, @1.first_line); $$->list = $2; }
    ;

member_init_list:
      member_init                          { $$ = ast_list_new(); ast_list_append(&$$, $1); }
    | member_init_list ',' member_init      { $$ = $1; ast_list_append(&$$, $3); }
    ;

member_init:
      IDENTIFIER '(' opt_arg_list ')'
        {
            /* An ordinary member field's own name -- see this section's
             * own header comment above for why this is accepted
             * syntactically despite not being acted on yet. */
            $$ = ast_new(AST_MEMBER_INIT, @1.first_line);
            $$->str1 = strdup($1);
            $$->list = $3;
        }
    | IDENTIFIER braced_init
        {
            /* `: m{ {1}, {2} }` / `: x{5}` -- the C++11 braced form. The items
             * are the argument list of the parenthesized form (for an array
             * member of class type, the brace list of its elements: a
             * nested `{1}` stays an AST_INIT_LIST until ast.c turns it into
             * an element constructor call). */
            $$ = ast_new(AST_MEMBER_INIT, @1.first_line);
            $$->str1 = strdup($1);
            $$->list = $2->list;
        }
    | TYPE_NAME braced_init
        {
            $$ = ast_new(AST_MEMBER_INIT, @1.first_line);
            $$->str1 = strdup($1);
            $$->list = $2->list;
        }
    | TYPE_NAME '(' opt_arg_list ')'
        {
            /* A registered class name -- the base-class-delegation case
             * this round actually implements. Whether $1 is genuinely
             * THIS constructor's own direct base (as opposed to some
             * other, unrelated class name that merely happens to be
             * registered) is sema.c's job, not the parser's -- same
             * division of labor as everywhere else in this grammar. */
            $$ = ast_new(AST_MEMBER_INIT, @1.first_line);
            $$->str1 = strdup($1);
            $$->list = $3;
        }
    ;

%%

void yyerror(const char *msg) {
    fprintf(stderr, "%s:%d: error: %s\n", g_current_filename, g_lex_lineno, msg);
}

/* ---- the global scope qualifier --------------------------------------------
 * `::x`, `::f()`, `::a::D`, `: public ::B`. yylex (the lexer) returns COLONCOLON for it as for any `::`; a
 * `::` that does not follow a name is leading, and is dropped here, so the grammar (whose conflict counts
 * are pinned) never sees it. What it means is carried by the name that follows:
 *   - the lexer looks the next name up from the scope the previous `::` armed (a class or namespace the name
 *     before it named); there is none, so the file scope is armed by hand, and `::a::D` finds the namespace
 *     `a` even where a local or an inner name `a` hides it;
 *   - the name token's text is remembered (pointer and line) for parse_take_rooted(): `primary_expr: IDENTIFIER`
 *     builds a ROOTED qualified name (AST_QUALIFIED_ID, ival 1, one component for `::x`), `qname_prefix` marks
 *     its first component, and qualified_id_expr / qualified_type carry the mark on. */
#undef yylex
static const char *g_rooted_str = NULL;
static int g_rooted_line = 0;
static int g_lex_prev_tok = 0;

static int parse_take_rooted(const char *str, int line) {
    if (g_rooted_str == NULL || str != g_rooted_str || line != g_rooted_line) return 0;
    g_rooted_str = NULL;
    return 1;
}

static int parse_lex(void) {
    int tok = yylex();
    while (tok == COLONCOLON && !g_c_mode && g_lex_prev_tok != IDENTIFIER && g_lex_prev_tok != TYPE_NAME &&
           g_lex_prev_tok != TAG_NAME) {
        g_lex_prev_tok = COLONCOLON;
        if (g_symtab != NULL) g_symtab->pending_qualifier = g_symtab->global;
        tok = yylex();
        if (tok == IDENTIFIER || tok == TYPE_NAME) {
            g_rooted_str = yylval.str;
            g_rooted_line = yylloc.first_line;
        } else if (tok != COLONCOLON) {
            yyerror("a leading '::' is only supported before a name (`::x`, `::f()`, `::ns::T`); "
                    "`::new`, `::delete` and `::operator` are not supported");
            g_parse_errors++;
        }
    }
    g_lex_prev_tok = tok;
    return tok;
}
