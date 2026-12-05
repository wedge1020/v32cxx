#include "warn.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cartxml.h"
#include "driver.h"
#include "pathutil.h"
#include "buildscript.h"
#include "v32build.h"
#include <ctype.h>

/* Collision warnings are printed once per run, not once per XML written. */
static int g_warn_collisions = 1;

/* Path components of `filename` ('/' or '\' separated), with empty, "."
 * and ".." parts dropped. Returns the count; `parts` points into `buf`
 * (a writable copy the caller owns). */
static int split_components(char *buf, const char **parts, int max_parts) {
    int n = 0;
    for (char *tok = buf; *tok != '\0'; ) {
        char *end = tok;
        while (*end != '\0' && *end != '/' && *end != '\\') end++;
        char saved = *end;
        *end = '\0';
        if (tok[0] != '\0' && strcmp(tok, ".") != 0 && strcmp(tok, "..") != 0 &&
            n < max_parts)
            parts[n++] = tok;
        if (saved == '\0') break;
        tok = end + 1;
    }
    return n;
}

/* The XML path of `filename` (extension swapped to `ext`) built from its
 * last `depth` directory/file components, joined with '/'. `*total`
 * receives how many components the path has, so the caller knows when
 * it has run out. */
static char *name_with_depth(const char *filename, int depth, const char *ext,
                             int *total) {
    char *buf = strdup(filename);
    const char *parts[64];
    int n = split_components(buf, parts, 64);
    if (n == 0) { parts[0] = path_basename(filename); n = 1; }
    if (depth > n) depth = n;
    size_t cap = strlen(filename) + 2;
    char *joined = malloc(cap);
    joined[0] = '\0';
    for (int k = n - depth; k < n; k++) {
        if (k > n - depth) strcat(joined, "/");
        strcat(joined, parts[k]);
    }
    *total = n;
    char *result = replace_extension(joined, ext);
    free(joined);
    free(buf);
    return result;
}

/* ASCII case-insensitive equality: two names that differ only in case are one file on Windows. */
static int same_name(const char *a, const char *b) {
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
}

/* "a/./b.png", "./a/b.png" and "a//b.png" are one file */
static char *plain_path(const char *path) {
    char *r = malloc(strlen(path) + 1), *o = r;
    for (const char *p = path; *p; ) {
        if (p[0] == '.' && (p[1] == '/' || p[1] == '\\') && (o == r || o[-1] == '/')) { p += 2; continue; }
        if ((*p == '/' || *p == '\\') && o != r) {
            if (o[-1] != '/') *o++ = '/';
            p++;
            continue;
        }
        *o++ = *p == '\\' ? '/' : *p;
        p++;
    }
    *o = '\0';
    return r;
}

static int same_file_listed(const char *a, const char *b) {
    char *x = plain_path(a), *y = plain_path(b);
    int same = strcmp(x, y) == 0;
    free(x); free(y);
    return same;
}

/* do two files lie in one folder (so that no number of directory names tells them apart)? */
static int same_folder(const char *a, const char *b) {
    char *x = plain_path(a), *y = plain_path(b);
    char *xd = path_dirname(x), *yd = path_dirname(y);
    int same = strcmp(xd, yd) == 0;
    free(x); free(y); free(xd); free(yd);
    return same;
}

/* is `name` taken by a different file already named? */
static int name_taken(const CartResourceList *list, char **names, int count, int i, const char *name) {
    for (int j = 0; j < count; j++)
        if (j != i && names[j] != NULL && same_name(names[j], name) &&
            !same_file_listed(list->items[j].filename, list->items[i].filename))
            return j;
    return -1;
}

/* (Exported: buildscript.c needs the same names.)
 * Works out the XML path of every entry of `list` (malloc'd array of
 * malloc'd strings; caller frees). With `preserve_paths` it is the
 * path as written. Otherwise it is the bare file name -- unless an
 * EARLIER, different asset already took that name, in which case the
 * later one keeps just enough of its own directories to be unique:
 * "textures/ship.png" then "textures/extra/ship.png" give "ship.vtex"
 * and "extra/ship.vtex" (so packrom wants the second in <xml dir>/extra/).
 * Files that directories cannot tell apart (ship.png and ship.jpg in one
 * folder) are told apart by a suffix: ship.vtex, ship_2.vtex. A file that is
 * converted already (.vtex/.vsnd) takes its name first. */
char **cart_resource_names(const CartResourceList *list, const char *tag,
                           const char *ext, int preserve_paths) {
    char **names = calloc((size_t)list->count + 1, sizeof *names);
    int sound = strcmp(ext, ".vsnd") == 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < list->count; i++) {
            const char *filename = list->items[i].filename;
            if ((v32b_kind(filename, sound) == V32B_NATIVE) != (pass == 0)) continue;
            int depth = 1, total = 1, other;
            char *name;
            for (;;) {
                if (preserve_paths) name = replace_extension(filename, ext);
                else name = name_with_depth(filename, depth, ext, &total);
                other = name_taken(list, names, list->count, i, name);
                if (other < 0 || preserve_paths || depth >= total ||
                    same_folder(list->items[other].filename, filename)) break;
                free(name);
                depth++;
            }
            if (other >= 0) {
                char *stem = replace_extension(name, "");
                char *next = malloc(strlen(stem) + strlen(ext) + 16);
                int n = 2;
                do sprintf(next, "%s_%d%s", stem, n++, ext);
                while (name_taken(list, names, list->count, i, next) >= 0);
                if (g_warn_collisions)
                    v32_warnf("cart-name", "---- warning: %s '%s' and '%s' would both be '%s' in the XML: '%s' is written as '%s' ----\n",
                              tag, list->items[other].name, list->items[i].name, name, list->items[i].name, next);
                free(stem);
                free(name);
                name = next;
            }
            names[i] = name;
        }
    }
    return names;
}

/* Emits one <textures>...</textures> or <sounds>...</sounds> block for
 * `list` (g_cart_textures or g_cart_sounds), in original declaration
 * order -- that order IS the id (see driver.h's own doc comment on
 * CartResourceList), so this loop's own index has to match whatever
 * codegen.c's emit_cart_hint_defines assigned each name's #define to,
 * position for position. Each entry's own filename has its extension
 * swapped to `ext` (".vtex"/".vsnd") here, at XML-emission time -- not
 * stored pre-swapped in the list itself, since the list's only other
 * consumer (codegen.c's #define emission) never needed the swapped
 * form at all. Matches v32lua's own <texture>/<sound> element and
 * attribute names, and its own "<!-- var_name -->" trailing comment,
 * exactly -- confirmed directly from v32lua's source, not
 * approximated. Falls back to the empty, self-closing form when `list`
 * has nothing in it. */
static void emit_resource_list(FILE *xml, const CartResourceList *list,
                                const char *tag, const char *ext,
                                int preserve_paths) {
    if (list->count == 0) {
        fprintf(xml, "<%ss />\n", tag);
        return;
    }
    char **names = cart_resource_names(list, tag, ext, preserve_paths);
    fprintf(xml, "<%ss>\n", tag);
    for (int i = 0; i < list->count; i++) {
        fprintf(xml, "    <%s path=\"%s\" /> <!-- %s -->\n",
                tag, names[i], list->items[i].name);
        free(names[i]);
    }
    free(names);
    fprintf(xml, "</%ss>\n", tag);
}

char *cart_xml_filename(const char *output_filename, const char *source_filename,
                        int preserve_paths) {
    char *xml_name = replace_extension(output_filename, ".xml");
    if (!preserve_paths) return xml_name;
    /* Same file name as the default, but beside the source -- or in its
     * parent for the src/ + obj/ layout (see buildscript.h). */
    char *dir = build_script_dir(output_filename, source_filename);
    size_t cap = strlen(dir) + strlen(xml_name) + 2;
    char *result = malloc(cap);
    snprintf(result, cap, "%s/%s", dir, path_basename(xml_name));
    free(dir);
    free(xml_name);
    return result;
}

char *cart_opt_title(void) {
    const char *title = (g_cart_title != NULL) ? g_cart_title : "Vircon32 Program";
    if (g_cart_title_opt != NULL) return strdup(g_cart_title_opt);
    if (g_cart_no_diff_opt_title) return strdup(title);
    const char *suffix = " [optimized]";
    char *result = malloc(strlen(title) + strlen(suffix) + 1);
    strcpy(result, title);
    strcat(result, suffix);
    return result;
}

/* Writes one XML. `variant` is "" for the plain build and "Opt" for the
 * optimized one: it goes before the extension of both the XML name and
 * the <binary> it references (game.xml/game.vbin, gameOpt.xml/gameOpt.vbin). */
static void write_cart_xml(const char *output_filename, const char *source_filename,
                           int is_bios, int preserve_paths, const char *variant) {
    char *plain_xml = cart_xml_filename(output_filename, source_filename,
                                        preserve_paths);
    char *variant_ext = malloc(strlen(variant) + 8);
    sprintf(variant_ext, "%s.xml", variant);
    char *xml_filename = replace_extension(plain_xml, variant_ext);
    free(plain_xml);
    sprintf(variant_ext, "%s.vbin", variant);
    char *vbin_path;
    if (preserve_paths) {
        char *xml_dir = path_dirname(xml_filename);
        char *vbin_full = replace_extension(output_filename, variant_ext);
        vbin_path = path_relative_to(xml_dir, vbin_full);
        free(xml_dir);
        free(vbin_full);
    } else {
        char *vbin_full = replace_extension(output_filename, variant_ext);
        vbin_path = strdup(path_basename(vbin_full));
        free(vbin_full);
    }

    free(variant_ext);
    FILE *xml = v32_fopen_out(xml_filename, "w");
    if (xml == NULL) {
        perror(xml_filename);
        free(xml_filename);
        free(vbin_path);
        return;
    }

    /* Matches v32lua's own emit_cart_xml output exactly -- same
     * element/attribute names, same indentation (or lack of it --
     * v32lua's own <binary>/<textures>/<sounds>/</rom-definition>
     * lines are all emitted at column 0, only the <rom> line and each
     * individual <texture>/<sound> entry get the 4-space indent;
     * reproduced faithfully here rather than "improved," since
     * matching the sibling project's own convention was the point). */
    fprintf(xml, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\" ?>\n");
    fprintf(xml, "<rom-definition version=\"1.0\">\n");
    char *opt_title = (variant[0] != '\0') ? cart_opt_title() : NULL;
    fprintf(xml, "    <rom type=\"%s\" title=\"%s\" version=\"%s\" />\n",
            is_bios ? "bios" : "cartridge",
            (opt_title != NULL) ? opt_title
                : (g_cart_title != NULL) ? g_cart_title : "Vircon32 Program",
            (g_cart_version != NULL) ? g_cart_version : "1.0");
    free(opt_title);
    fprintf(xml, "<binary path=\"%s\" />\n", vbin_path);
    emit_resource_list(xml, &g_cart_textures, "texture", ".vtex", preserve_paths);
    emit_resource_list(xml, &g_cart_sounds, "sound", ".vsnd", preserve_paths);
    fprintf(xml, "</rom-definition>\n");

    fclose(xml);
    free(xml_filename);
    free(vbin_path);
}

/* `#texture` / `#sound` paths are relative to the folder of the source file (as v32as and v32lua read
 * theirs), not to wherever v32c++ happens to run or the build script sits: with src/main.cpp and
 * "../assets/ship.png" the file is assets/ship.png beside src/. The list is rewritten once, before the
 * XML and the scripts are written: to the path from the current folder, or -- with --xml-preserve-paths,
 * where the XML lists the path as written -- to the path from the XML's own folder. A source in the
 * current folder (a flat project) leaves every path as it was written. */
void cart_resolve_hint_paths(const char *output_filename, const char *source_filename, int preserve_paths) {
    static int done = 0;
    if (done) return;
    done = 1;
    char *src_dir = path_dirname(source_filename);
    if (strcmp(src_dir, ".") == 0) { free(src_dir); return; }
    char *xml_dir = NULL;
    if (preserve_paths) {
        char *xml = cart_xml_filename(output_filename, source_filename, 1);
        xml_dir = path_dirname(xml);
        free(xml);
    }
    CartResourceList *lists[2] = { &g_cart_textures, &g_cart_sounds };
    for (int l = 0; l < 2; l++) {
        for (int i = 0; i < lists[l]->count; i++) {
            char *name = lists[l]->items[i].filename;
            if (name[0] == '/' || name[0] == '\\' || (name[0] != '\0' && name[1] == ':')) continue;   /* absolute */
            size_t cap = strlen(src_dir) + strlen(name) + 2;
            char *joined = malloc(cap);
            snprintf(joined, cap, "%s/%s", src_dir, name);
            lists[l]->items[i].filename = path_relative_to(xml_dir != NULL ? xml_dir : ".", joined);
            free(joined);
            free(name);
        }
    }
    free(src_dir);
    free(xml_dir);
}

void emit_cart_xml(const char *output_filename, const char *source_filename,
                   int is_bios, int preserve_paths) {
    cart_resolve_hint_paths(output_filename, source_filename, preserve_paths);
    g_warn_collisions = 1;
    write_cart_xml(output_filename, source_filename, is_bios, preserve_paths, "");
    g_warn_collisions = 0;   /* the Opt twin would only repeat the warnings */
    write_cart_xml(output_filename, source_filename, is_bios, preserve_paths, "Opt");
}
