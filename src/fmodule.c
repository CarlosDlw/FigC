/*
** fmodule.c — module registry for FigC
*/

#include "fmodule.h"
#include "fmodlib_test.h"
#include "fmodlib_arrays.h"
#include "fmodlib_crypto.h"
#include "fmodlib_csv.h"
#include "fmodlib_date.h"
#include "fmodlib_debug.h"
#include "fmodlib_http.h"
#include "fmodlib_io.h"
#include "fmodlib_json.h"
#include "fmodlib_math.h"
#include "fmodlib_objects.h"
#include "fmodlib_path.h"
#include "fmodlib_regex.h"
#include "fmodlib_runtime.h"
#include "fmodlib_strings.h"
#include "fmodlib_system.h"
#include "fmodlib_term.h"
#include "fmodlib_ffi.h"
#include "fmodlib_sqlite.h"
#include "fmodlib_socket.h"
#include "fparser.h"
#include "fcheck.h"
#include "fvm.h"
#include "fmem.h"

#include <libgen.h>
#include <limits.h>

typedef FigValue (*FigModuleInit)(FigState *state);

typedef struct {
    const char *name;
    FigModuleInit init;
} FigModuleEntry;

static FigModuleEntry module_table[] = {
    { "figtest", figtest_init },
    { "arrays", arrays_init },
    { "crypto", crypto_init },
    { "csv", csv_init },
    { "date", date_init },
    { "debug", debug_init },
    { "http", http_init },
    { "io", io_init },
    { "json", json_init },
    { "math", math_mod_init },
    { "objects", objects_init },
    { "path", path_init },
    { "regex", regex_init },
    { "runtime", runtime_init },
    { "strings", strings_init },
    { "system", system_init },
    { "term", term_init },
    { "ffi", ffi_init },
    { "socket", socket_mod_init },
    { "sqlite", sqlite_init },
    { NULL, NULL }
};

FigValue fig_module_load(const char *name, FigState *state) {
    for (int i = 0; module_table[i].name; i++) {
        if (strcmp(module_table[i].name, name) == 0) {
            return module_table[i].init(state);
        }
    }
    return fig_null();
}

int fig_module_is_builtin(const char *name) {
    for (int i = 0; module_table[i].name; i++) {
        if (strcmp(module_table[i].name, name) == 0) return 1;
    }
    return 0;
}

/* ================================================================
**  File Module Cache
** ================================================================ */

#define FIG_MAX_MODULES 64

typedef struct {
    char *canonical_path;
    FigValue module_value;
    int loading;            /* 1 = in progress (circular import detection) */
    FigNode *program;       /* keep AST alive — functions borrow from it */
    char *source;           /* keep source alive — AST references it */
} FigModuleCache;

static FigModuleCache module_cache[FIG_MAX_MODULES];
static int module_cache_count = 0;

static FigModuleCache *cache_find(const char *canonical) {
    for (int i = 0; i < module_cache_count; i++) {
        if (strcmp(module_cache[i].canonical_path, canonical) == 0)
            return &module_cache[i];
    }
    return NULL;
}

static FigModuleCache *cache_add(const char *canonical) {
    if (module_cache_count >= FIG_MAX_MODULES) return NULL;
    FigModuleCache *entry = &module_cache[module_cache_count++];
    entry->canonical_path = fig_strdup(canonical);
    entry->module_value = fig_null();
    entry->loading = 0;
    entry->program = NULL;
    entry->source = NULL;
    return entry;
}

void fig_module_cache_free(void) {
    for (int i = 0; i < module_cache_count; i++) {
        fig_free(module_cache[i].canonical_path);
        fig_value_free(&module_cache[i].module_value);
        if (module_cache[i].program)
            fig_node_free(module_cache[i].program);
        if (module_cache[i].source)
            fig_free(module_cache[i].source);
    }
    module_cache_count = 0;
}

/* ================================================================
**  File Reading (shared with fig.c)
** ================================================================ */

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = fig_alloc(size + 1);
    size_t nread = fread(buf, 1, size, f);
    buf[nread] = '\0';
    fclose(f);
    return buf;
}

/* ================================================================
**  Extract module exports from a state
** ================================================================ */

static FigValue module_extract(FigState *mod_state) {
    FigObject *obj = fig_object_new();
    for (int i = 0; i < mod_state->var_count; i++) {
        fig_object_set(obj, mod_state->vars[i].name,
                       fig_value_copy(mod_state->vars[i].value));
    }
    return fig_object(obj);
}

/* ================================================================
**  Resolve path relative to importer
** ================================================================ */

static int resolve_module_path(const char *rel_path, const char *importer_file,
                               char *out, size_t out_size) {
    /* Get directory of the importer file */
    char importer_copy[PATH_MAX];
    snprintf(importer_copy, sizeof(importer_copy), "%s", importer_file);
    char *dir = dirname(importer_copy);

    /* Build full path: dir/rel_path.fig */
    char full[PATH_MAX];
    snprintf(full, sizeof(full), "%s/%s.fig", dir, rel_path);

    /* Canonicalize */
    char *resolved = realpath(full, NULL);
    if (!resolved) return 0;

    snprintf(out, out_size, "%s", resolved);
    free(resolved);
    return 1;
}

/* ================================================================
**  Load a file module
** ================================================================ */

FigValue fig_module_load_file(const char *rel_path, const char *importer_file,
                              FigState *state) {
    char canonical[PATH_MAX];

    if (!resolve_module_path(rel_path, importer_file, canonical, sizeof(canonical))) {
        fprintf(stderr, "\n  \033[1;31merror\033[0m: cannot find module '%s'\n"
                "  resolved from: %s\n\n", rel_path, importer_file);
        state->had_error = 1;
        return fig_null();
    }

    /* Check cache */
    FigModuleCache *cached = cache_find(canonical);
    if (cached) {
        if (cached->loading) {
            fprintf(stderr, "\n  \033[1;31merror\033[0m: circular import detected: '%s'\n\n",
                    canonical);
            state->had_error = 1;
            return fig_null();
        }
        return fig_value_copy(cached->module_value);
    }

    /* Add to cache and mark as loading */
    FigModuleCache *entry = cache_add(canonical);
    if (!entry) {
        fprintf(stderr, "\n  \033[1;31merror\033[0m: too many modules loaded (max %d)\n\n",
                FIG_MAX_MODULES);
        state->had_error = 1;
        return fig_null();
    }
    entry->loading = 1;

    /* Read file */
    char *source = read_file(canonical);
    if (!source) {
        fprintf(stderr, "\n  \033[1;31merror\033[0m: cannot read module '%s'\n\n",
                canonical);
        state->had_error = 1;
        entry->loading = 0;
        return fig_null();
    }

    /* Parse */
    FigParser parser;
    FigNode *program = fig_parse(source, canonical, &parser);
    if (parser.had_error) {
        fig_node_free(program);
        fig_free(source);
        state->had_error = 1;
        entry->loading = 0;
        return fig_null();
    }

    /* Check */
    CheckResult cr = fig_check_module(program, source, canonical);
    if (cr.errors > 0) {
        fig_node_free(program);
        fig_free(source);
        state->had_error = 1;
        entry->loading = 0;
        return fig_null();
    }

    /* Execute in isolated state */
    FigState mod_state;
    fig_state_init(&mod_state);

    int result = fig_execute(program, &mod_state, source, canonical);
    if (result != 0) {
        fig_state_free(&mod_state);
        fig_node_free(program);
        fig_free(source);
        state->had_error = 1;
        entry->loading = 0;
        return fig_null();
    }

    /* Extract exports */
    FigValue mod_val = module_extract(&mod_state);

    /* Cache result */
    entry->module_value = mod_val;
    entry->loading = 0;

    /* Keep AST and source alive — functions borrow body pointers from AST */
    entry->program = program;
    entry->source = source;

    fig_state_free(&mod_state);

    return fig_value_copy(mod_val);
}
