/*
** fcheck.c — AST validation pass for FigC
**
** Pre-execution checks that catch structural, semantic, and type errors.
** Phases implemented:
**   0: Infrastructure (symbol table, signatures, type inference)
**   1: Variable validations
**   2: Function validations
**   3: Struct validations
**   4: Enum validations
**   5: Module validations
**   6: Builtin arg count
**   8: Control flow (return outside fn, break/continue)
**  10: Async/Await/Spawn/Select
**  11: Object literal duplicate keys
*/

#include "fcheck.h"
#include "ferror.h"
#include "fmem.h"
#include "fregistry.h"
#include <string.h>
#include <stdlib.h>
#include <libgen.h>
#include <limits.h>

/* ================================================================
**  CheckCtx — expanded checker context
** ================================================================ */

typedef struct {
    const char *source;
    const char *filename;
    int errors;
    int warnings;
    int in_loop;
    int in_function;
    int in_async;
    int is_module;       /* 1 = checking imported module (suppress top-level unused) */
    int ignore_unused;   /* 1 = ## @ignore_unused docstring active */
    const char *current_fn;
    const char *current_struct;
    SymTable symbols;
} CheckCtx;

/* Forward declarations */
static FigType check_expr(FigNode *node, CheckCtx *ctx);
static void check_node(FigNode *node, CheckCtx *ctx);
static void check_block(FigNode *node, CheckCtx *ctx);

/* ================================================================
**  Symbol Table
** ================================================================ */

static void sym_push_scope(SymTable *st) {
    Scope *s = fig_alloc(sizeof(Scope));
    s->entries = NULL;
    s->parent = st->current;
    st->current = s;
}

static SymEntry *sym_lookup_local(SymTable *st, const char *name) {
    if (!st->current) return NULL;
    for (SymEntry *e = st->current->entries; e; e = e->next) {
        if (strcmp(e->name, name) == 0) return e;
    }
    return NULL;
}

static SymEntry *sym_lookup(SymTable *st, const char *name) {
    for (Scope *s = st->current; s; s = s->parent) {
        for (SymEntry *e = s->entries; e; e = e->next) {
            if (strcmp(e->name, name) == 0) return e;
        }
    }
    return NULL;
}

static SymEntry *sym_declare(SymTable *st, const char *name, SymKind kind,
                             FigType type, int line) {
    SymEntry *e = fig_alloc(sizeof(SymEntry));
    size_t len = strlen(name);
    e->name = fig_alloc(len + 1);
    memcpy(e->name, name, len + 1);
    e->kind = kind;
    e->type = type;
    e->line = line;
    e->used = 0;
    e->assigned = 0;
    e->initialized = 0;
    e->fn_min_argc = 0;
    e->fn_max_argc = 0;
    e->field_count = 0;
    e->fields_with_defaults = 0;
    e->field_names = NULL;
    e->method_count = 0;
    e->method_names = NULL;
    e->variant_count = 0;
    e->variant_names = NULL;
    e->next = st->current->entries;
    st->current->entries = e;
    return e;
}

static void sym_pop_scope(SymTable *st, CheckCtx *ctx) {
    Scope *s = st->current;
    if (!s) return;

    /* In module context, skip unused checks for top-level (global) scope */
    int skip_unused = ctx->ignore_unused || (ctx->is_module && s->parent == NULL);

    /* Check for unused symbols */
    for (SymEntry *e = s->entries; e; e = e->next) {
        if (e->used || skip_unused) continue;
        switch (e->kind) {
            case SYM_VAR:
                fig_warning_report(ctx->source, ctx->filename, e->line, 0,
                    "variable '%s' declared but never used", e->name);
                ctx->warnings++;
                break;
            case SYM_FN:
                fig_warning_report(ctx->source, ctx->filename, e->line, 0,
                    "function '%s' declared but never used", e->name);
                ctx->warnings++;
                break;
            case SYM_PARAM:
                if (strcmp(e->name, "_") != 0) {
                    fig_warning_report(ctx->source, ctx->filename, e->line, 0,
                        "parameter '%s' is unused", e->name);
                    ctx->warnings++;
                }
                break;
            case SYM_MODULE:
                fig_warning_report(ctx->source, ctx->filename, e->line, 0,
                    "module '%s' imported but never used", e->name);
                ctx->warnings++;
                break;
            default:
                break; /* Don't warn for BUILTIN, STRUCT, ENUM */
        }
    }

    st->current = s->parent;

    /* Free entries */
    SymEntry *e = s->entries;
    while (e) {
        SymEntry *next = e->next;
        fig_free(e->name);
        fig_free(e->field_names);
        fig_free(e->method_names);
        fig_free(e->variant_names);
        fig_free(e);
        e = next;
    }
    fig_free(s);
}

static void sym_free_all(SymTable *st) {
    while (st->current) {
        Scope *s = st->current;
        st->current = s->parent;
        SymEntry *e = s->entries;
        while (e) {
            SymEntry *next = e->next;
            fig_free(e->name);
            fig_free(e->field_names);
            fig_free(e->method_names);
            fig_free(e->variant_names);
            fig_free(e);
            e = next;
        }
        fig_free(s);
    }
}

/* ================================================================
**  Builtin Signature Registry (24 builtins)
** ================================================================ */

static const FnSignature builtin_sigs[] = {
    { "print",        1, -1, TYPE_NULL },
    { "range",        1,  3, TYPE_LIST },
    { "enumerate",    1,  1, TYPE_LIST },
    { "bool",         1,  1, TYPE_BOOL },
    { "int",          1,  1, TYPE_INT },
    { "float",        1,  1, TYPE_FLOAT },
    { "string",       1,  1, TYPE_STRING },
    { "str",          1,  1, TYPE_STRING },
    { "typeof",       1,  1, TYPE_STRING },
    { "parse_int",    1,  1, TYPE_INT },
    { "parse_float",  1,  1, TYPE_FLOAT },
    { "parse_bool",   1,  1, TYPE_BOOL },
    { "parse_string", 1,  1, TYPE_STRING },
    { "is_null",      1,  1, TYPE_BOOL },
    { "is_int",       1,  1, TYPE_BOOL },
    { "is_float",     1,  1, TYPE_BOOL },
    { "is_string",    1,  1, TYPE_BOOL },
    { "is_bool",      1,  1, TYPE_BOOL },
    { "is_array",     1,  1, TYPE_BOOL },
    { "is_object",    1,  1, TYPE_BOOL },
    { "is_fn",        1,  1, TYPE_BOOL },
    { "is_struct",    1,  1, TYPE_BOOL },
    { "default",      2,  2, TYPE_UNKNOWN },
    { "panic",        1,  1, TYPE_UNKNOWN },
    { "assert",       1,  2, TYPE_NULL },
};

#define BUILTIN_COUNT (sizeof(builtin_sigs) / sizeof(builtin_sigs[0]))

/* ================================================================
**  Valid Module Names
** ================================================================ */

static const char *valid_modules[] = {
    "arrays", "crypto", "csv", "date", "debug", "ffi", "figtest", "http", "io",
    "json", "math", "objects", "path", "regex", "runtime", "socket", "sqlite",
    "strings", "system", "term"
};

#define MODULE_COUNT (sizeof(valid_modules) / sizeof(valid_modules[0]))

/* ================================================================
**  Module Function Signature Registry
** ================================================================ */

static const ModFnSignature mod_fn_sigs[] = {
    /* ---- arrays (40) ---- */
    { "arrays", "len",         1, 1, TYPE_INT },
    { "arrays", "get",         2, 3, TYPE_UNKNOWN },
    { "arrays", "first",       1, 1, TYPE_UNKNOWN },
    { "arrays", "last",        1, 1, TYPE_UNKNOWN },
    { "arrays", "isEmpty",     1, 1, TYPE_BOOL },
    { "arrays", "push",        2, 2, TYPE_LIST },
    { "arrays", "pop",         1, 1, TYPE_UNKNOWN },
    { "arrays", "unshift",     2, 2, TYPE_LIST },
    { "arrays", "shift",       1, 1, TYPE_UNKNOWN },
    { "arrays", "insert",      3, 3, TYPE_LIST },
    { "arrays", "remove",      2, 2, TYPE_LIST },
    { "arrays", "clear",       1, 1, TYPE_LIST },
    { "arrays", "indexOf",     2, 2, TYPE_INT },
    { "arrays", "lastIndexOf", 2, 2, TYPE_INT },
    { "arrays", "contains",    2, 2, TYPE_BOOL },
    { "arrays", "find",        2, 2, TYPE_UNKNOWN },
    { "arrays", "findIndex",   2, 2, TYPE_INT },
    { "arrays", "count",       2, 2, TYPE_INT },
    { "arrays", "map",         2, 2, TYPE_LIST },
    { "arrays", "filter",      2, 2, TYPE_LIST },
    { "arrays", "reduce",      2, 3, TYPE_UNKNOWN },
    { "arrays", "forEach",     2, 2, TYPE_NULL },
    { "arrays", "flat",        1, 2, TYPE_LIST },
    { "arrays", "flatMap",     2, 2, TYPE_LIST },
    { "arrays", "sort",        1, 2, TYPE_LIST },
    { "arrays", "reverse",     1, 1, TYPE_LIST },
    { "arrays", "slice",       2, 3, TYPE_LIST },
    { "arrays", "concat",      2, 2, TYPE_LIST },
    { "arrays", "join",        1, 2, TYPE_STRING },
    { "arrays", "zip",         2, 2, TYPE_LIST },
    { "arrays", "chunk",       2, 2, TYPE_LIST },
    { "arrays", "every",       2, 2, TYPE_BOOL },
    { "arrays", "some",        2, 2, TYPE_BOOL },
    { "arrays", "unique",      1, 1, TYPE_LIST },
    { "arrays", "diff",        2, 2, TYPE_LIST },
    { "arrays", "intersect",   2, 2, TYPE_LIST },
    { "arrays", "clone",       1, 1, TYPE_LIST },
    { "arrays", "sum",         1, 1, TYPE_UNKNOWN },
    { "arrays", "min",         1, 1, TYPE_UNKNOWN },
    { "arrays", "max",         1, 1, TYPE_UNKNOWN },

    /* ---- strings (24) ---- */
    { "strings", "len",          1, 1, TYPE_INT },
    { "strings", "upper",        1, 1, TYPE_STRING },
    { "strings", "lower",        1, 1, TYPE_STRING },
    { "strings", "capitalize",   1, 1, TYPE_STRING },
    { "strings", "trim",         1, 1, TYPE_STRING },
    { "strings", "trimStart",    1, 1, TYPE_STRING },
    { "strings", "trimEnd",      1, 1, TYPE_STRING },
    { "strings", "startsWith",   2, 2, TYPE_BOOL },
    { "strings", "endsWith",     2, 2, TYPE_BOOL },
    { "strings", "contains",     2, 2, TYPE_BOOL },
    { "strings", "indexOf",      2, 2, TYPE_INT },
    { "strings", "lastIndexOf",  2, 2, TYPE_INT },
    { "strings", "count",        2, 2, TYPE_INT },
    { "strings", "replace",      3, 3, TYPE_STRING },
    { "strings", "replaceAll",   3, 3, TYPE_STRING },
    { "strings", "split",        2, 2, TYPE_LIST },
    { "strings", "join",         2, 2, TYPE_STRING },
    { "strings", "repeat",       2, 2, TYPE_STRING },
    { "strings", "charAt",       2, 2, TYPE_STRING },
    { "strings", "slice",        2, 3, TYPE_STRING },
    { "strings", "reverse",      1, 1, TYPE_STRING },
    { "strings", "padStart",     2, 3, TYPE_STRING },
    { "strings", "padEnd",       2, 3, TYPE_STRING },
    { "strings", "chars",        1, 1, TYPE_LIST },

    /* ---- math (88) ---- */
    { "math", "abs",            1, 1, TYPE_UNKNOWN },
    { "math", "sign",           1, 1, TYPE_INT },
    { "math", "max",            2, 2, TYPE_UNKNOWN },
    { "math", "min",            2, 2, TYPE_UNKNOWN },
    { "math", "clamp",          3, 3, TYPE_UNKNOWN },
    { "math", "lerp",           3, 3, TYPE_FLOAT },
    { "math", "map",            5, 5, TYPE_FLOAT },
    { "math", "floor",          1, 1, TYPE_INT },
    { "math", "ceil",           1, 1, TYPE_INT },
    { "math", "round",          1, 1, TYPE_INT },
    { "math", "trunc",          1, 1, TYPE_INT },
    { "math", "fract",          1, 1, TYPE_FLOAT },
    { "math", "roundTo",        2, 2, TYPE_FLOAT },
    { "math", "pow",            2, 2, TYPE_FLOAT },
    { "math", "sqrt",           1, 1, TYPE_FLOAT },
    { "math", "cbrt",           1, 1, TYPE_FLOAT },
    { "math", "nroot",          2, 2, TYPE_FLOAT },
    { "math", "exp",            1, 1, TYPE_FLOAT },
    { "math", "exp2",           1, 1, TYPE_FLOAT },
    { "math", "log",            1, 1, TYPE_FLOAT },
    { "math", "log2",           1, 1, TYPE_FLOAT },
    { "math", "log10",          1, 1, TYPE_FLOAT },
    { "math", "logBase",        2, 2, TYPE_FLOAT },
    { "math", "hypot",          2, 2, TYPE_FLOAT },
    { "math", "sin",            1, 1, TYPE_FLOAT },
    { "math", "cos",            1, 1, TYPE_FLOAT },
    { "math", "tan",            1, 1, TYPE_FLOAT },
    { "math", "asin",           1, 1, TYPE_FLOAT },
    { "math", "acos",           1, 1, TYPE_FLOAT },
    { "math", "atan",           1, 1, TYPE_FLOAT },
    { "math", "atan2",          2, 2, TYPE_FLOAT },
    { "math", "toRadians",      1, 1, TYPE_FLOAT },
    { "math", "toDegrees",      1, 1, TYPE_FLOAT },
    { "math", "sinh",           1, 1, TYPE_FLOAT },
    { "math", "cosh",           1, 1, TYPE_FLOAT },
    { "math", "tanh",           1, 1, TYPE_FLOAT },
    { "math", "asinh",          1, 1, TYPE_FLOAT },
    { "math", "acosh",          1, 1, TYPE_FLOAT },
    { "math", "atanh",          1, 1, TYPE_FLOAT },
    { "math", "mod",            2, 2, TYPE_UNKNOWN },
    { "math", "div",            2, 2, TYPE_INT },
    { "math", "divmod",         2, 2, TYPE_LIST },
    { "math", "fmod",           2, 2, TYPE_FLOAT },
    { "math", "isNaN",          1, 1, TYPE_BOOL },
    { "math", "isInf",          1, 1, TYPE_BOOL },
    { "math", "isFinite",       1, 1, TYPE_BOOL },
    { "math", "isEven",         1, 1, TYPE_BOOL },
    { "math", "isOdd",          1, 1, TYPE_BOOL },
    { "math", "isPrime",        1, 1, TYPE_BOOL },
    { "math", "approxEqual",    2, 3, TYPE_BOOL },
    { "math", "factorial",      1, 1, TYPE_INT },
    { "math", "gcd",            2, 2, TYPE_INT },
    { "math", "lcm",            2, 2, TYPE_INT },
    { "math", "fib",            1, 1, TYPE_INT },
    { "math", "comb",           2, 2, TYPE_INT },
    { "math", "perm",           2, 2, TYPE_INT },
    { "math", "sum",            1, 1, TYPE_UNKNOWN },
    { "math", "product",        1, 1, TYPE_UNKNOWN },
    { "math", "mean",           1, 1, TYPE_FLOAT },
    { "math", "median",         1, 1, TYPE_FLOAT },
    { "math", "mode",           1, 1, TYPE_UNKNOWN },
    { "math", "variance",       1, 1, TYPE_FLOAT },
    { "math", "stddev",         1, 1, TYPE_FLOAT },
    { "math", "maxList",        1, 1, TYPE_UNKNOWN },
    { "math", "minList",        1, 1, TYPE_UNKNOWN },
    { "math", "random",         0, 0, TYPE_FLOAT },
    { "math", "randomInt",      2, 2, TYPE_INT },
    { "math", "randomFloat",    2, 2, TYPE_FLOAT },
    { "math", "randomSeed",     1, 1, TYPE_NULL },
    { "math", "shuffle",        1, 1, TYPE_LIST },
    { "math", "choice",         1, 1, TYPE_UNKNOWN },
    { "math", "sample",         2, 2, TYPE_LIST },
    { "math", "toBin",          1, 1, TYPE_STRING },
    { "math", "toOct",          1, 1, TYPE_STRING },
    { "math", "toHex",          1, 1, TYPE_STRING },
    { "math", "fromBin",        1, 1, TYPE_INT },
    { "math", "fromOct",        1, 1, TYPE_INT },
    { "math", "fromHex",        1, 1, TYPE_INT },
    { "math", "bitAnd",         2, 2, TYPE_INT },
    { "math", "bitOr",          2, 2, TYPE_INT },
    { "math", "bitXor",         2, 2, TYPE_INT },
    { "math", "bitNot",         1, 1, TYPE_INT },
    { "math", "bitShiftL",      2, 2, TYPE_INT },
    { "math", "bitShiftR",      2, 2, TYPE_INT },
    { "math", "popcount",       1, 1, TYPE_INT },
    { "math", "dist2D",         4, 4, TYPE_FLOAT },
    { "math", "dist3D",         6, 6, TYPE_FLOAT },
    { "math", "manhattan",      4, 4, TYPE_FLOAT },

    /* ---- crypto (15) ---- */
    { "crypto", "md5",                1, 1, TYPE_STRING },
    { "crypto", "sha1",               1, 1, TYPE_STRING },
    { "crypto", "sha256",             1, 1, TYPE_STRING },
    { "crypto", "sha512",             1, 1, TYPE_STRING },
    { "crypto", "hmac",               3, 3, TYPE_STRING },
    { "crypto", "base64Encode",       1, 1, TYPE_STRING },
    { "crypto", "base64Decode",       1, 1, TYPE_STRING },
    { "crypto", "hexEncode",          1, 1, TYPE_STRING },
    { "crypto", "hexDecode",          1, 1, TYPE_STRING },
    { "crypto", "randomBytes",        1, 1, TYPE_STRING },
    { "crypto", "randomInt",          2, 2, TYPE_INT },
    { "crypto", "uuid",              0, 0, TYPE_STRING },
    { "crypto", "constantTimeEqual",  2, 2, TYPE_BOOL },
    { "crypto", "pbkdf2",             4, 5, TYPE_STRING },
    { "crypto", "crc32",              1, 1, TYPE_INT },

    /* ---- csv (8) ---- */
    { "csv", "parse",               1, 2, TYPE_LIST },
    { "csv", "parseWithHeader",     1, 2, TYPE_LIST },
    { "csv", "stringify",           1, 2, TYPE_STRING },
    { "csv", "stringifyWithHeader", 1, 2, TYPE_STRING },
    { "csv", "readFile",            1, 2, TYPE_LIST },
    { "csv", "writeFile",           2, 3, TYPE_BOOL },
    { "csv", "headers",             1, 2, TYPE_LIST },
    { "csv", "count",               1, 2, TYPE_INT },

    /* ---- date (25) ---- */
    { "date", "now",         0, 0, TYPE_INT },
    { "date", "nowMs",       0, 0, TYPE_INT },
    { "date", "today",       0, 0, TYPE_STRING },
    { "date", "clock",       0, 0, TYPE_STRING },
    { "date", "year",        0, 1, TYPE_INT },
    { "date", "month",       0, 1, TYPE_INT },
    { "date", "day",         0, 1, TYPE_INT },
    { "date", "hour",        0, 1, TYPE_INT },
    { "date", "minute",      0, 1, TYPE_INT },
    { "date", "second",      0, 1, TYPE_INT },
    { "date", "weekday",     0, 1, TYPE_INT },
    { "date", "yearday",     0, 1, TYPE_INT },
    { "date", "make",        3, 6, TYPE_INT },
    { "date", "format",      2, 2, TYPE_STRING },
    { "date", "parse",       2, 2, TYPE_INT },
    { "date", "addSeconds",  2, 2, TYPE_INT },
    { "date", "addMinutes",  2, 2, TYPE_INT },
    { "date", "addHours",    2, 2, TYPE_INT },
    { "date", "addDays",     2, 2, TYPE_INT },
    { "date", "diff",        2, 2, TYPE_INT },
    { "date", "diffDays",    2, 2, TYPE_INT },
    { "date", "isLeapYear",  1, 1, TYPE_BOOL },
    { "date", "daysInMonth", 2, 2, TYPE_INT },
    { "date", "toUTC",       1, 1, TYPE_INT },
    { "date", "toLocal",     1, 1, TYPE_INT },

    /* ---- debug (21) ---- */
    { "debug", "inspect",        1, 1, TYPE_STRING },
    { "debug", "dump",           1, -1, TYPE_NULL },
    { "debug", "keys",           1, 1, TYPE_LIST },
    { "debug", "values",         1, 1, TYPE_LIST },
    { "debug", "size",           1, 1, TYPE_INT },
    { "debug", "timerStart",     0, 1, TYPE_STRING },
    { "debug", "timerStop",      0, 1, TYPE_FLOAT },
    { "debug", "elapsed",        0, 1, TYPE_FLOAT },
    { "debug", "sleep",          1, 1, TYPE_NULL },
    { "debug", "log",            1, -1, TYPE_NULL },
    { "debug", "info",           1, -1, TYPE_NULL },
    { "debug", "warn",           1, -1, TYPE_NULL },
    { "debug", "error",          1, -1, TYPE_NULL },
    { "debug", "trace",          1, -1, TYPE_NULL },
    { "debug", "setLevel",       1, 1, TYPE_NULL },
    { "debug", "snapshot",       2, 2, TYPE_NULL },
    { "debug", "snapshots",      0, 0, TYPE_LIST },
    { "debug", "clearSnapshots", 0, 0, TYPE_NULL },
    { "debug", "count",          0, 1, TYPE_INT },
    { "debug", "countGet",       0, 1, TYPE_INT },
    { "debug", "countReset",     0, 1, TYPE_NULL },

    /* ---- http (17) ---- */
    { "http", "get",          1, 2, TYPE_OBJECT },
    { "http", "post",         2, 3, TYPE_OBJECT },
    { "http", "put",          2, 3, TYPE_OBJECT },
    { "http", "patch",        2, 3, TYPE_OBJECT },
    { "http", "delete",       1, 2, TYPE_OBJECT },
    { "http", "head",         1, 2, TYPE_OBJECT },
    { "http", "setTimeout",   1, 1, TYPE_NULL },
    { "http", "setBaseURL",   1, 1, TYPE_NULL },
    { "http", "setHeader",    2, 2, TYPE_NULL },
    { "http", "clearHeaders", 0, 0, TYPE_NULL },
    { "http", "urlEncode",    1, 1, TYPE_STRING },
    { "http", "urlDecode",    1, 1, TYPE_STRING },
    { "http", "buildURL",     2, 2, TYPE_STRING },
    { "http", "parseURL",     1, 1, TYPE_OBJECT },
    { "http", "parseQuery",   1, 1, TYPE_OBJECT },
    { "http", "jsonEncode",   1, 1, TYPE_STRING },
    { "http", "jsonDecode",   1, 1, TYPE_UNKNOWN },

    /* ---- io (27) ---- */
    { "io", "readFile",   1, 1, TYPE_UNKNOWN },
    { "io", "readLines",  1, 1, TYPE_UNKNOWN },
    { "io", "readBytes",  1, 1, TYPE_UNKNOWN },
    { "io", "writeFile",  2, 2, TYPE_BOOL },
    { "io", "appendFile", 2, 2, TYPE_BOOL },
    { "io", "writeLines", 2, 2, TYPE_BOOL },
    { "io", "writeBytes", 2, 2, TYPE_BOOL },
    { "io", "exists",     1, 1, TYPE_BOOL },
    { "io", "isFile",     1, 1, TYPE_BOOL },
    { "io", "isDir",      1, 1, TYPE_BOOL },
    { "io", "fileSize",   1, 1, TYPE_INT },
    { "io", "stat",       1, 1, TYPE_UNKNOWN },
    { "io", "rename",     2, 2, TYPE_BOOL },
    { "io", "copy",       2, 2, TYPE_BOOL },
    { "io", "remove",     1, 1, TYPE_BOOL },
    { "io", "mkdir",      1, 1, TYPE_BOOL },
    { "io", "rmdir",      1, 1, TYPE_BOOL },
    { "io", "listDir",    1, 1, TYPE_UNKNOWN },
    { "io", "glob",       1, 1, TYPE_LIST },
    { "io", "absPath",    1, 1, TYPE_STRING },
    { "io", "baseName",   1, 1, TYPE_STRING },
    { "io", "dirName",    1, 1, TYPE_STRING },
    { "io", "extension",  1, 1, TYPE_STRING },
    { "io", "join",       1, -1, TYPE_STRING },
    { "io", "input",      0, 1, TYPE_STRING },
    { "io", "tempDir",    0, 0, TYPE_STRING },
    { "io", "tempFile",   0, 1, TYPE_STRING },

    /* ---- json ---- */
    { "json", "parse",      1, 1, TYPE_UNKNOWN },
    { "json", "stringify",  1, 2, TYPE_STRING },

    /* ---- objects (36) ---- */
    { "objects", "keys",        1, 1, TYPE_LIST },
    { "objects", "values",      1, 1, TYPE_LIST },
    { "objects", "entries",     1, 1, TYPE_LIST },
    { "objects", "len",         1, 1, TYPE_INT },
    { "objects", "has",         2, 2, TYPE_BOOL },
    { "objects", "get",         2, 3, TYPE_UNKNOWN },
    { "objects", "isEmpty",     1, 1, TYPE_BOOL },
    { "objects", "set",         3, 3, TYPE_OBJECT },
    { "objects", "remove",      2, 2, TYPE_OBJECT },
    { "objects", "clear",       1, 1, TYPE_OBJECT },
    { "objects", "merge",       2, 2, TYPE_OBJECT },
    { "objects", "pick",        2, 2, TYPE_OBJECT },
    { "objects", "omit",        2, 2, TYPE_OBJECT },
    { "objects", "map",         2, 2, TYPE_OBJECT },
    { "objects", "filter",      2, 2, TYPE_OBJECT },
    { "objects", "forEach",     2, 2, TYPE_NULL },
    { "objects", "reduce",      3, 3, TYPE_UNKNOWN },
    { "objects", "mapKeys",     2, 2, TYPE_OBJECT },
    { "objects", "fromEntries", 1, 1, TYPE_OBJECT },
    { "objects", "toList",      1, 1, TYPE_LIST },
    { "objects", "toString",    1, 1, TYPE_STRING },
    { "objects", "equals",      2, 2, TYPE_BOOL },
    { "objects", "contains",    2, 2, TYPE_BOOL },
    { "objects", "isObject",    1, 1, TYPE_BOOL },
    { "objects", "copy",        1, 1, TYPE_OBJECT },
    { "objects", "deepCopy",    1, 1, TYPE_OBJECT },
    { "objects", "find",        2, 2, TYPE_UNKNOWN },
    { "objects", "every",       2, 2, TYPE_BOOL },
    { "objects", "some",        2, 2, TYPE_BOOL },
    { "objects", "count",       2, 2, TYPE_INT },
    { "objects", "freeze",      1, 1, TYPE_OBJECT },
    { "objects", "assign",      1, -1, TYPE_OBJECT },
    { "objects", "defaults",    2, 2, TYPE_OBJECT },
    { "objects", "invert",      1, 1, TYPE_OBJECT },
    { "objects", "groupBy",     2, 2, TYPE_OBJECT },
    { "objects", "zip",         2, 2, TYPE_OBJECT },

    /* ---- path (24) ---- */
    { "path", "basename",     1, 1, TYPE_STRING },
    { "path", "dirname",      1, 1, TYPE_STRING },
    { "path", "extname",      1, 1, TYPE_STRING },
    { "path", "stem",         1, 1, TYPE_STRING },
    { "path", "parse",        1, 1, TYPE_OBJECT },
    { "path", "format",       1, 1, TYPE_STRING },
    { "path", "segments",     1, 1, TYPE_LIST },
    { "path", "join",         1, -1, TYPE_STRING },
    { "path", "normalize",    1, 1, TYPE_STRING },
    { "path", "resolve",      1, -1, TYPE_STRING },
    { "path", "relative",     2, 2, TYPE_STRING },
    { "path", "isAbsolute",   1, 1, TYPE_BOOL },
    { "path", "isRelative",   1, 1, TYPE_BOOL },
    { "path", "hasExt",       1, 2, TYPE_BOOL },
    { "path", "changeExt",    2, 2, TYPE_STRING },
    { "path", "removeExt",    1, 1, TYPE_STRING },
    { "path", "expand",       1, 1, TYPE_STRING },
    { "path", "addSep",       1, 1, TYPE_STRING },
    { "path", "removeSep",    1, 1, TYPE_STRING },
    { "path", "cwd",          0, 0, TYPE_STRING },
    { "path", "home",         0, 0, TYPE_STRING },
    { "path", "commonPrefix", 1, -1, TYPE_STRING },
    { "path", "glob",         2, 2, TYPE_BOOL },
    { "path", "tempDir",      0, 0, TYPE_STRING },

    /* ---- regex (11) ---- */
    { "regex", "test",       2, 2, TYPE_BOOL },
    { "regex", "find",       2, 2, TYPE_UNKNOWN },
    { "regex", "findAll",    2, 2, TYPE_LIST },
    { "regex", "findIndex",  2, 2, TYPE_INT },
    { "regex", "findGroups", 2, 2, TYPE_UNKNOWN },
    { "regex", "replace",    3, 3, TYPE_STRING },
    { "regex", "replaceAll", 3, 3, TYPE_STRING },
    { "regex", "split",      2, 2, TYPE_LIST },
    { "regex", "isMatch",    2, 2, TYPE_BOOL },
    { "regex", "count",      2, 2, TYPE_INT },
    { "regex", "escape",     1, 1, TYPE_STRING },

    /* ---- runtime (12) ---- */
    { "runtime", "type",     1, 1, TYPE_STRING },
    { "runtime", "version",  0, 0, TYPE_STRING },
    { "runtime", "platform", 0, 0, TYPE_STRING },
    { "runtime", "arch",     0, 0, TYPE_STRING },
    { "runtime", "exit",     0, 1, TYPE_UNKNOWN },
    { "runtime", "env",      1, 1, TYPE_UNKNOWN },
    { "runtime", "setEnv",   2, 2, TYPE_NULL },
    { "runtime", "pid",      0, 0, TYPE_INT },
    { "runtime", "cwd",      0, 0, TYPE_STRING },
    { "runtime", "hostname", 0, 0, TYPE_STRING },
    { "runtime", "clock",    0, 0, TYPE_FLOAT },
    { "runtime", "sleep",    1, 1, TYPE_NULL },

    /* ---- system (16) ---- */
    { "system", "exec",     1, 1, TYPE_STRING },
    { "system", "execAll",  1, 1, TYPE_OBJECT },
    { "system", "which",    1, 1, TYPE_UNKNOWN },
    { "system", "user",     0, 0, TYPE_STRING },
    { "system", "uid",      0, 0, TYPE_INT },
    { "system", "gid",      0, 0, TYPE_INT },
    { "system", "shell",    0, 0, TYPE_UNKNOWN },
    { "system", "isRoot",   0, 0, TYPE_BOOL },
    { "system", "cpuCount", 0, 0, TYPE_INT },
    { "system", "totalMem", 0, 0, TYPE_FLOAT },
    { "system", "freeMem",  0, 0, TYPE_FLOAT },
    { "system", "uptime",   0, 0, TYPE_INT },
    { "system", "loadAvg",  0, 0, TYPE_LIST },
    { "system", "locale",   0, 0, TYPE_STRING },
    { "system", "kill",     2, 2, TYPE_BOOL },
    { "system", "open",     1, 1, TYPE_BOOL },

    /* ---- term (71) ---- */
    { "term", "startRaw",       0, 0, TYPE_NULL },
    { "term", "stopRaw",        0, 0, TYPE_NULL },
    { "term", "isRaw",          0, 0, TYPE_BOOL },
    { "term", "write",          1, 1, TYPE_NULL },
    { "term", "writeln",        1, 1, TYPE_NULL },
    { "term", "writeAt",        3, 3, TYPE_NULL },
    { "term", "flush",          0, 0, TYPE_NULL },
    { "term", "refresh",        0, 0, TYPE_NULL },
    { "term", "fg",             1, 1, TYPE_NULL },
    { "term", "bg",             1, 1, TYPE_NULL },
    { "term", "bold",           0, 0, TYPE_NULL },
    { "term", "underline",      0, 0, TYPE_NULL },
    { "term", "invert",         0, 0, TYPE_NULL },
    { "term", "resetStyle",     0, 0, TYPE_NULL },
    { "term", "style",          2, -1, TYPE_STRING },
    { "term", "rgb",            4, 4, TYPE_STRING },
    { "term", "bgRgb",          4, 4, TYPE_STRING },
    { "term", "color256",       2, 2, TYPE_STRING },
    { "term", "bgColor256",     2, 2, TYPE_STRING },
    { "term", "strip",          1, 1, TYPE_STRING },
    { "term", "move",           2, 2, TYPE_NULL },
    { "term", "moveUp",         0, 1, TYPE_NULL },
    { "term", "moveDown",       0, 1, TYPE_NULL },
    { "term", "moveLeft",       0, 1, TYPE_NULL },
    { "term", "moveRight",      0, 1, TYPE_NULL },
    { "term", "moveToCol",      1, 1, TYPE_NULL },
    { "term", "saveCursor",     0, 0, TYPE_NULL },
    { "term", "restoreCursor",  0, 0, TYPE_NULL },
    { "term", "cursorPos",      0, 0, TYPE_OBJECT },
    { "term", "hideCursor",     0, 0, TYPE_NULL },
    { "term", "showCursor",     0, 0, TYPE_NULL },
    { "term", "clear",          0, 0, TYPE_NULL },
    { "term", "clearLine",      0, 0, TYPE_NULL },
    { "term", "clearDown",      0, 0, TYPE_NULL },
    { "term", "clearUp",        0, 0, TYPE_NULL },
    { "term", "clearLineRight", 0, 0, TYPE_NULL },
    { "term", "clearLineLeft",  0, 0, TYPE_NULL },
    { "term", "scrollUp",       0, 1, TYPE_NULL },
    { "term", "scrollDown",     0, 1, TYPE_NULL },
    { "term", "enterAltScreen", 0, 0, TYPE_NULL },
    { "term", "exitAltScreen",  0, 0, TYPE_NULL },
    { "term", "size",           0, 0, TYPE_OBJECT },
    { "term", "rows",           0, 0, TYPE_INT },
    { "term", "cols",           0, 0, TYPE_INT },
    { "term", "fillRow",        2, 2, TYPE_NULL },
    { "term", "fillCol",        4, 4, TYPE_NULL },
    { "term", "fillRect",       5, 5, TYPE_NULL },
    { "term", "box",            4, 4, TYPE_NULL },
    { "term", "createBuffer",   2, 2, TYPE_OBJECT },
    { "term", "drawBuffer",     3, 3, TYPE_NULL },
    { "term", "readKey",        0, 0, TYPE_STRING },
    { "term", "readKeyBlocking",0, 0, TYPE_STRING },
    { "term", "pollKey",        0, 0, TYPE_UNKNOWN },
    { "term", "keyPressed",     0, 0, TYPE_BOOL },
    { "term", "insertLines",    0, 1, TYPE_NULL },
    { "term", "deleteLines",    0, 1, TYPE_NULL },
    { "term", "insertChars",    0, 1, TYPE_NULL },
    { "term", "deleteChars",    0, 1, TYPE_NULL },
    { "term", "mouseEnable",    0, 0, TYPE_NULL },
    { "term", "mouseDisable",   0, 0, TYPE_NULL },
    { "term", "onKey",          1, 1, TYPE_NULL },
    { "term", "onResize",       1, 1, TYPE_NULL },
    { "term", "sleep",          1, 1, TYPE_NULL },
    { "term", "now",            0, 0, TYPE_FLOAT },
    { "term", "frameLimit",     1, 1, TYPE_NULL },
    { "term", "setTitle",       1, 1, TYPE_NULL },
    { "term", "bell",           0, 0, TYPE_NULL },
    { "term", "isatty",         0, 0, TYPE_BOOL },
    { "term", "supportsColor",     0, 0, TYPE_BOOL },
    { "term", "supportsTrueColor", 0, 0, TYPE_BOOL },
    { "term", "envTerm",        0, 0, TYPE_STRING },

    /* ---- ffi ---- */
    { "ffi", "open",          1, 1, TYPE_UNKNOWN },
    { "ffi", "close",         1, 1, TYPE_NULL },
    { "ffi", "symbol",        2, 2, TYPE_UNKNOWN },
    { "ffi", "dlerror",       0, 0, TYPE_UNKNOWN },
    { "ffi", "func",          3, 4, TYPE_UNKNOWN },
    { "ffi", "alloc",         1, 1, TYPE_UNKNOWN },
    { "ffi", "free",          1, 1, TYPE_NULL },
    { "ffi", "offset",        2, 2, TYPE_UNKNOWN },
    { "ffi", "memcpy",        3, 3, TYPE_NULL },
    { "ffi", "memset",        3, 3, TYPE_NULL },
    { "ffi", "write_int",     2, 2, TYPE_NULL },
    { "ffi", "read_int",      1, 1, TYPE_INT },
    { "ffi", "write_long",    2, 2, TYPE_NULL },
    { "ffi", "read_long",     1, 1, TYPE_INT },
    { "ffi", "write_double",  2, 2, TYPE_NULL },
    { "ffi", "read_double",   1, 1, TYPE_FLOAT },
    { "ffi", "write_float",   2, 2, TYPE_NULL },
    { "ffi", "read_float",    1, 1, TYPE_FLOAT },
    { "ffi", "write_byte",    2, 2, TYPE_NULL },
    { "ffi", "read_byte",     1, 1, TYPE_INT },
    { "ffi", "write_string",  2, 2, TYPE_NULL },
    { "ffi", "read_string",   1, 1, TYPE_STRING },
    { "ffi", "write_ptr",     2, 2, TYPE_NULL },
    { "ffi", "read_ptr",      1, 1, TYPE_UNKNOWN },
    { "ffi", "int_array",     1, 1, TYPE_UNKNOWN },
    { "ffi", "double_array",  1, 1, TYPE_UNKNOWN },
    { "ffi", "float_array",   1, 1, TYPE_UNKNOWN },
    { "ffi", "to_list",       3, 3, TYPE_LIST },
    { "ffi", "defstruct",     1, 1, TYPE_UNKNOWN },
    { "ffi", "callback",      3, 3, TYPE_UNKNOWN },
    { "ffi", "free_callback", 1, 1, TYPE_NULL },
    { "ffi", "sizeof_type",   1, 1, TYPE_INT },
    { "ffi", "errno",         0, 0, TYPE_INT },
    { "ffi", "nullptr",       0, 0, TYPE_UNKNOWN },
    { "ffi", "addr_of",       1, 1, TYPE_UNKNOWN },
    { "ffi", "is_null",       1, 1, TYPE_BOOL },
    { "ffi", "string_to_ptr", 1, 1, TYPE_UNKNOWN },
    { "ffi", "cast_int",      1, 1, TYPE_INT },
    { "ffi", "cast_double",   1, 1, TYPE_FLOAT },
    { "ffi", "cast_string",   1, 1, TYPE_STRING },

    /* ---- sqlite (28) ---- */
    { "sqlite", "open",           1, 1, TYPE_UNKNOWN },
    { "sqlite", "close",          1, 1, TYPE_NULL },
    { "sqlite", "inMemory",       0, 0, TYPE_UNKNOWN },
    { "sqlite", "exec",           2, 2, TYPE_LIST },
    { "sqlite", "query",          2, 3, TYPE_LIST },
    { "sqlite", "queryOne",       2, 3, TYPE_UNKNOWN },
    { "sqlite", "run",            2, 3, TYPE_OBJECT },
    { "sqlite", "prepare",        2, 2, TYPE_UNKNOWN },
    { "sqlite", "bind",           2, 2, TYPE_BOOL },
    { "sqlite", "step",           1, 1, TYPE_UNKNOWN },
    { "sqlite", "finalize",       1, 1, TYPE_NULL },
    { "sqlite", "reset",          1, 1, TYPE_NULL },
    { "sqlite", "begin",          1, 1, TYPE_BOOL },
    { "sqlite", "commit",         1, 1, TYPE_BOOL },
    { "sqlite", "rollback",       1, 1, TYPE_BOOL },
    { "sqlite", "error",          1, 1, TYPE_STRING },
    { "sqlite", "changes",        1, 1, TYPE_INT },
    { "sqlite", "lastId",         1, 1, TYPE_INT },
    { "sqlite", "totalChanges",   1, 1, TYPE_INT },
    { "sqlite", "version",        0, 0, TYPE_STRING },
    { "sqlite", "isAutocommit",   1, 1, TYPE_BOOL },
    { "sqlite", "exists",         2, 3, TYPE_BOOL },
    { "sqlite", "tableExists",    2, 2, TYPE_BOOL },
    { "sqlite", "tables",         1, 1, TYPE_LIST },
    { "sqlite", "columns",        2, 2, TYPE_LIST },
    { "sqlite", "count",          2, 2, TYPE_INT },
    { "sqlite", "backup",         2, 2, TYPE_BOOL },

    /* ---- socket (16) ---- */
    { "socket", "tcpConnect",      2, 2, TYPE_OBJECT },
    { "socket", "tcpServer",       2, 2, TYPE_OBJECT },
    { "socket", "accept",          1, 1, TYPE_OBJECT },
    { "socket", "udpOpen",         0, 0, TYPE_OBJECT },
    { "socket", "udpBind",         3, 3, TYPE_BOOL },
    { "socket", "send",            2, 2, TYPE_INT },
    { "socket", "recv",            1, 2, TYPE_STRING },
    { "socket", "sendTo",          4, 4, TYPE_INT },
    { "socket", "recvFrom",        1, 2, TYPE_OBJECT },
    { "socket", "close",           1, 1, TYPE_NULL },
    { "socket", "setTimeout",      2, 2, TYPE_BOOL },
    { "socket", "setOption",       3, 3, TYPE_BOOL },
    { "socket", "getAddress",      1, 1, TYPE_OBJECT },
    { "socket", "getPeerAddress",  1, 1, TYPE_OBJECT },
    { "socket", "listen",          1, 2, TYPE_BOOL },
    { "socket", "isConnected",     1, 1, TYPE_BOOL },

    /* ---- figtest (23) ---- */
    { "figtest", "test",           2, 2, TYPE_NULL },
    { "figtest", "describe",       2, 2, TYPE_NULL },
    { "figtest", "skip",           2, 2, TYPE_NULL },
    { "figtest", "only",           2, 2, TYPE_NULL },
    { "figtest", "assert",         1, 2, TYPE_NULL },
    { "figtest", "assertEq",       2, 3, TYPE_NULL },
    { "figtest", "assertNeq",      2, 3, TYPE_NULL },
    { "figtest", "assertError",    1, 2, TYPE_NULL },
    { "figtest", "assertNoError",  1, 2, TYPE_NULL },
    { "figtest", "assertNear",     3, 4, TYPE_NULL },
    { "figtest", "assertContains", 2, 3, TYPE_NULL },
    { "figtest", "assertType",     2, 3, TYPE_NULL },
    { "figtest", "assertLength",   2, 3, TYPE_NULL },
    { "figtest", "beforeEach",     1, 1, TYPE_NULL },
    { "figtest", "afterEach",      1, 1, TYPE_NULL },
    { "figtest", "beforeAll",      1, 1, TYPE_NULL },
    { "figtest", "afterAll",       1, 1, TYPE_NULL },
    { "figtest", "summary",        0, 0, TYPE_NULL },
    { "figtest", "reset",          0, 0, TYPE_NULL },
    { "figtest", "count",          0, 0, TYPE_INT },
    { "figtest", "passed",         0, 0, TYPE_INT },
    { "figtest", "failed",         0, 0, TYPE_INT },
    { "figtest", "skipped",        0, 0, TYPE_INT },
};

#define MOD_FN_COUNT (sizeof(mod_fn_sigs) / sizeof(mod_fn_sigs[0]))

/* ================================================================
**  Module Properties
** ================================================================ */

static const ModProperty mod_properties[] = {
    { "math", "PI",        TYPE_FLOAT },
    { "math", "E",         TYPE_FLOAT },
    { "math", "TAU",       TYPE_FLOAT },
    { "math", "INF",       TYPE_FLOAT },
    { "math", "NAN",       TYPE_FLOAT },
    { "math", "MAX_INT",   TYPE_INT },
    { "math", "MIN_INT",   TYPE_INT },
    { "math", "MAX_FLOAT", TYPE_FLOAT },
    { "math", "EPSILON",   TYPE_FLOAT },
    { "path", "sep",       TYPE_STRING },
    { "path", "delimiter", TYPE_STRING },
    { "system", "args",    TYPE_LIST },
};

#define MOD_PROP_COUNT (sizeof(mod_properties) / sizeof(mod_properties[0]))

/* ================================================================
**  Signature Lookup Functions
** ================================================================ */

static const FnSignature *lookup_builtin_sig(const char *name) {
    for (int i = 0; i < (int)BUILTIN_COUNT; i++) {
        if (strcmp(builtin_sigs[i].name, name) == 0)
            return &builtin_sigs[i];
    }
    return NULL;
}

static int is_valid_module(const char *name) {
    for (int i = 0; i < (int)MODULE_COUNT; i++) {
        if (strcmp(valid_modules[i], name) == 0) return 1;
    }
    return 0;
}

/* ================================================================
**  Dynamic File-Module Signature Registry
** ================================================================ */

#define MAX_FILE_MOD_FNS  256
#define MAX_FILE_MOD_PROPS 128
#define MAX_FILE_MODS      64

static ModFnSignature file_mod_fn_sigs[MAX_FILE_MOD_FNS];
static int file_mod_fn_count = 0;

static ModProperty file_mod_props[MAX_FILE_MOD_PROPS];
static int file_mod_prop_count = 0;

/* Checker-side cache: canonical paths of already checked file modules */
static char *checked_file_mods[MAX_FILE_MODS];
static int checked_file_mod_count = 0;

static void file_mod_registry_reset(void) {
    for (int i = 0; i < file_mod_fn_count; i++) {
        fig_free((char *)file_mod_fn_sigs[i].module);
        fig_free((char *)file_mod_fn_sigs[i].name);
    }
    file_mod_fn_count = 0;
    for (int i = 0; i < file_mod_prop_count; i++) {
        fig_free((char *)file_mod_props[i].module);
        fig_free((char *)file_mod_props[i].name);
    }
    file_mod_prop_count = 0;
    for (int i = 0; i < checked_file_mod_count; i++)
        fig_free(checked_file_mods[i]);
    checked_file_mod_count = 0;
}

static void file_mod_add_fn(const char *module, const char *name,
                            int min_argc, int max_argc, FigType ret) {
    if (file_mod_fn_count >= MAX_FILE_MOD_FNS) return;
    ModFnSignature *s = &file_mod_fn_sigs[file_mod_fn_count++];
    s->module = fig_strdup(module);
    s->name = fig_strdup(name);
    s->min_argc = min_argc;
    s->max_argc = max_argc;
    s->return_type = ret;
}

static void file_mod_add_prop(const char *module, const char *name,
                              FigType type) {
    if (file_mod_prop_count >= MAX_FILE_MOD_PROPS) return;
    ModProperty *p = &file_mod_props[file_mod_prop_count++];
    p->module = fig_strdup(module);
    p->name = fig_strdup(name);
    p->type = type;
}

static int file_mod_already_checked(const char *canonical) {
    for (int i = 0; i < checked_file_mod_count; i++) {
        if (strcmp(checked_file_mods[i], canonical) == 0) return 1;
    }
    return 0;
}

/* ---- Docstring helpers ---- */

static FigType docstring_parse_type(const char *type_str) {
    if (strcmp(type_str, "int") == 0)    return TYPE_INT;
    if (strcmp(type_str, "float") == 0)  return TYPE_FLOAT;
    if (strcmp(type_str, "string") == 0) return TYPE_STRING;
    if (strcmp(type_str, "bool") == 0)   return TYPE_BOOL;
    if (strcmp(type_str, "list") == 0)   return TYPE_LIST;
    if (strcmp(type_str, "object") == 0) return TYPE_OBJECT;
    if (strcmp(type_str, "null") == 0)   return TYPE_NULL;
    if (strcmp(type_str, "any") == 0)    return TYPE_UNKNOWN;
    return (FigType)-1; /* invalid */
}

static FigType docstring_extract_return(const char *doc) {
    if (!doc) return TYPE_UNKNOWN;
    const char *p = doc;
    while (*p) {
        if (*p == '@' && strncmp(p, "@return ", 8) == 0) {
            p += 8;
            while (*p == ' ') p++;
            char type_buf[32];
            int i = 0;
            while (*p && *p != '\n' && *p != ' ' && i < 31)
                type_buf[i++] = *p++;
            type_buf[i] = '\0';
            FigType t = docstring_parse_type(type_buf);
            return t == (FigType)-1 ? TYPE_UNKNOWN : t;
        }
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
    }
    return TYPE_UNKNOWN;
}

static void check_docstring(const char *doc, FigNode *fn_node,
                            CheckCtx *ctx) {
    if (!doc || !fn_node) return;
    const char *p = doc;
    int doc_param_count = 0;

    while (*p) {
        if (*p == '@' && strncmp(p, "@param ", 7) == 0) {
            p += 7;
            while (*p == ' ') p++;
            /* Parse param name (strip trailing ?) */
            char name_buf[64];
            int ni = 0;
            while (*p && *p != ' ' && *p != '\n' && ni < 63)
                name_buf[ni++] = *p++;
            name_buf[ni] = '\0';
            /* Strip trailing ? from name */
            if (ni > 0 && name_buf[ni - 1] == '?')
                name_buf[--ni] = '\0';

            /* Parse type */
            while (*p == ' ') p++;
            char type_buf[32];
            int ti = 0;
            while (*p && *p != '\n' && *p != ' ' && ti < 31)
                type_buf[ti++] = *p++;
            type_buf[ti] = '\0';

            /* Validate type name */
            if (ti > 0 && docstring_parse_type(type_buf) == (FigType)-1) {
                fig_warning_report(ctx->source, ctx->filename,
                    fn_node->line, 0,
                    "docstring: unknown type '%s' for param '%s'",
                    type_buf, name_buf);
                ctx->warnings++;
            }

            /* Check param name exists */
            int found = 0;
            for (int i = 0; i < fn_node->as.fn.param_count; i++) {
                if (strcmp(fn_node->as.fn.params[i], name_buf) == 0) {
                    found = 1;
                    break;
                }
            }
            if (!found) {
                fig_error_report(ctx->source, ctx->filename,
                    fn_node->line, 0,
                    "docstring: @param '%s' does not match any parameter",
                    name_buf);
                ctx->errors++;
            }
            doc_param_count++;
        } else if (*p == '@' && strncmp(p, "@return ", 8) == 0) {
            p += 8;
            while (*p == ' ') p++;
            char type_buf[32];
            int ti = 0;
            while (*p && *p != '\n' && *p != ' ' && ti < 31)
                type_buf[ti++] = *p++;
            type_buf[ti] = '\0';
            if (ti > 0 && docstring_parse_type(type_buf) == (FigType)-1) {
                fig_warning_report(ctx->source, ctx->filename,
                    fn_node->line, 0,
                    "docstring: unknown return type '%s'", type_buf);
                ctx->warnings++;
            }
        }
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
    }

    /* Warn if @param count != param count */
    if (doc_param_count > 0 &&
        doc_param_count != fn_node->as.fn.param_count) {
        fig_warning_report(ctx->source, ctx->filename,
            fn_node->line, 0,
            "docstring: %d @param(s) but function has %d parameter(s)",
            doc_param_count, fn_node->as.fn.param_count);
        ctx->warnings++;
    }
}

static void file_mod_mark_checked(const char *canonical) {
    if (checked_file_mod_count >= MAX_FILE_MODS) return;
    checked_file_mods[checked_file_mod_count++] = fig_strdup(canonical);
}

/* Read a file (checker-local version) */
static char *checker_read_file(const char *path) {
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

/* Resolve a relative module path to canonical absolute path */
static int checker_resolve_path(const char *rel_path, const char *importer_file,
                                char *out, size_t out_size) {
    char importer_copy[PATH_MAX];
    snprintf(importer_copy, sizeof(importer_copy), "%s", importer_file);
    char *dir = dirname(importer_copy);
    char full[PATH_MAX];
    snprintf(full, sizeof(full), "%s/%s.fig", dir, rel_path);
    char *resolved = realpath(full, NULL);
    if (!resolved) return 0;
    snprintf(out, out_size, "%s", resolved);
    free(resolved);
    return 1;
}

/* Extract top-level function and variable signatures from a module AST */
static void extract_module_sigs(const char *mod_name, FigNode *program) {
    if (!program || program->type != NODE_PROGRAM) return;
    for (int i = 0; i < program->as.program.count; i++) {
        FigNode *stmt = program->as.program.stmts[i];
        if (!stmt) continue;
        if (stmt->type == NODE_FN_DECL && stmt->as.fn.name) {
            /* Count min args (without defaults) and max args */
            int min_argc = 0;
            int max_argc = stmt->as.fn.param_count;
            for (int p = 0; p < stmt->as.fn.param_count; p++) {
                if (!stmt->as.fn.defaults || !stmt->as.fn.defaults[p])
                    min_argc = p + 1;
            }
            file_mod_add_fn(mod_name, stmt->as.fn.name,
                            min_argc, max_argc,
                            docstring_extract_return(stmt->as.fn.docstring));
        } else if (stmt->type == NODE_LET && stmt->as.let.name) {
            file_mod_add_prop(mod_name, stmt->as.let.name, TYPE_UNKNOWN);
        } else if (stmt->type == NODE_STRUCT_DECL && stmt->as.struct_decl.name) {
            file_mod_add_prop(mod_name, stmt->as.struct_decl.name,
                              TYPE_STRUCT_DEF);
        } else if (stmt->type == NODE_ENUM_DECL && stmt->as.enum_decl.name) {
            file_mod_add_prop(mod_name, stmt->as.enum_decl.name, TYPE_UNKNOWN);
        }
    }
}

/* Check a file module: parse, check recursively, extract sigs.
** Returns number of errors found in the module. */
static int check_file_module(const char *mod_name, const char *rel_path,
                             const char *importer_file, int use_line,
                             CheckCtx *ctx) {
    char canonical[PATH_MAX];
    if (!checker_resolve_path(rel_path, importer_file,
                              canonical, sizeof(canonical))) {
        fig_error_report(ctx->source, ctx->filename, use_line, 0,
            "cannot find module '%s'", rel_path);
        return 1;
    }

    /* Already checked? Just extract sigs were already registered */
    if (file_mod_already_checked(canonical)) return 0;
    file_mod_mark_checked(canonical);

    /* Read file */
    char *source = checker_read_file(canonical);
    if (!source) {
        fig_error_report(ctx->source, ctx->filename, use_line, 0,
            "cannot read module '%s'", rel_path);
        return 1;
    }

    /* Parse */
    FigParser parser;
    FigNode *program = fig_parse(source, canonical, &parser);
    if (parser.had_error) {
        fprintf(stderr, "\n  import trace:\n    %s:%d   use \"%s\"\n\n",
                ctx->filename, use_line, rel_path);
        fig_node_free(program);
        fig_free(source);
        return 1;
    }

    /* Check recursively */
    CheckResult cr = fig_check_ex(program, source, canonical);
    if (cr.errors > 0) {
        fprintf(stderr, "\n  import trace:\n    %s:%d   use \"%s\"\n\n",
                ctx->filename, use_line, rel_path);
        fig_node_free(program);
        fig_free(source);
        return cr.errors;
    }

    /* Extract signatures */
    extract_module_sigs(mod_name, program);

    fig_node_free(program);
    fig_free(source);
    return 0;
}

static const ModFnSignature *lookup_module_fn_sig(const char *module,
                                                   const char *name) {
    for (int i = 0; i < (int)MOD_FN_COUNT; i++) {
        if (strcmp(mod_fn_sigs[i].module, module) == 0 &&
            strcmp(mod_fn_sigs[i].name, name) == 0)
            return &mod_fn_sigs[i];
    }
    /* Also search dynamic file module signatures */
    for (int i = 0; i < file_mod_fn_count; i++) {
        if (strcmp(file_mod_fn_sigs[i].module, module) == 0 &&
            strcmp(file_mod_fn_sigs[i].name, name) == 0)
            return &file_mod_fn_sigs[i];
    }
    return NULL;
}

static const ModProperty *lookup_module_property(const char *module,
                                                  const char *name) {
    for (int i = 0; i < (int)MOD_PROP_COUNT; i++) {
        if (strcmp(mod_properties[i].module, module) == 0 &&
            strcmp(mod_properties[i].name, name) == 0)
            return &mod_properties[i];
    }
    /* Also search dynamic file module properties */
    for (int i = 0; i < file_mod_prop_count; i++) {
        if (strcmp(file_mod_props[i].module, module) == 0 &&
            strcmp(file_mod_props[i].name, name) == 0)
            return &file_mod_props[i];
    }
    return NULL;
}

/* Pre-populate global scope with builtin names */
static void register_builtins(SymTable *st) {
    for (int i = 0; i < (int)BUILTIN_COUNT; i++) {
        SymEntry *e = sym_declare(st, builtin_sigs[i].name, SYM_BUILTIN,
                                  TYPE_FUNCTION, 0);
        e->initialized = 1;
        e->used = 1; /* Never warn about unused builtins */
        e->fn_min_argc = builtin_sigs[i].min_argc;
        e->fn_max_argc = builtin_sigs[i].max_argc;
    }
}

/* ================================================================
**  Helpers
** ================================================================ */

static int is_literal(FigNode *n) {
    return n->type == NODE_INT_LIT || n->type == NODE_FLOAT_LIT ||
           n->type == NODE_BOOL_LIT || n->type == NODE_STRING_LIT ||
           n->type == NODE_NULL_LIT;
}

static int literals_equal(FigNode *a, FigNode *b) {
    if (a->type != b->type) return 0;
    switch (a->type) {
        case NODE_INT_LIT:    return a->as.int_val == b->as.int_val;
        case NODE_FLOAT_LIT:  return a->as.float_val == b->as.float_val;
        case NODE_BOOL_LIT:   return a->as.bool_val == b->as.bool_val;
        case NODE_STRING_LIT: return strcmp(a->as.string_val, b->as.string_val) == 0;
        case NODE_NULL_LIT:   return 1;
        default:              return 0;
    }
}

static void report_argc_error(CheckCtx *ctx, int line, const char *name,
                               int min_argc, int max_argc, int got) {
    if (max_argc < 0) {
        fig_error_report(ctx->source, ctx->filename, line, 0,
            "'%s' expects at least %d argument(s), got %d",
            name, min_argc, got);
    } else if (min_argc == max_argc) {
        fig_error_report(ctx->source, ctx->filename, line, 0,
            "'%s' expects %d argument(s), got %d",
            name, min_argc, got);
    } else {
        fig_error_report(ctx->source, ctx->filename, line, 0,
            "'%s' expects %d to %d arguments, got %d",
            name, min_argc, max_argc, got);
    }
    ctx->errors++;
}

/* Type inference for binary operators */
static FigType infer_binary_type(FigTokenType op, FigType left, FigType right) {
    if (left == TYPE_UNKNOWN || right == TYPE_UNKNOWN) return TYPE_UNKNOWN;

    switch (op) {
        case TK_PLUS:
            if (left == TYPE_STRING || right == TYPE_STRING) return TYPE_STRING;
            if (left == TYPE_INT && right == TYPE_INT) return TYPE_INT;
            if (fig_type_is_numeric(left) && fig_type_is_numeric(right))
                return TYPE_FLOAT;
            return TYPE_UNKNOWN;

        case TK_MINUS:
        case TK_STAR:
            if (left == TYPE_INT && right == TYPE_INT) return TYPE_INT;
            if (fig_type_is_numeric(left) && fig_type_is_numeric(right))
                return TYPE_FLOAT;
            return TYPE_UNKNOWN;

        case TK_SLASH:
            if (fig_type_is_numeric(left) && fig_type_is_numeric(right))
                return TYPE_FLOAT; /* division always returns float */
            return TYPE_UNKNOWN;

        case TK_PERCENT:
            if (left == TYPE_INT && right == TYPE_INT) return TYPE_INT;
            return TYPE_UNKNOWN;

        case TK_EQEQ: case TK_NEQ:
        case TK_GT: case TK_LT: case TK_GE: case TK_LE:
        case TK_AND: case TK_OR:
            return TYPE_BOOL;

        default:
            return TYPE_UNKNOWN;
    }
}

/* Validate binary operator type compatibility (Phase 7.1) */
static void check_binary_types(FigNode *node, FigType left, FigType right,
                                CheckCtx *ctx) {
    if (left == TYPE_UNKNOWN || right == TYPE_UNKNOWN) return;
    FigTokenType op = node->as.binary.op;

    switch (op) {
        case TK_PLUS:
            /* string + string OK, numeric + numeric OK, string + any = concat */
            if (left == TYPE_STRING || right == TYPE_STRING) return;
            if (fig_type_is_numeric(left) && fig_type_is_numeric(right)) return;
            fig_error_report(ctx->source, ctx->filename, node->line, 0,
                "invalid operands to '+': %s and %s",
                fig_type_name(left), fig_type_name(right));
            ctx->errors++;
            break;

        case TK_MINUS: case TK_STAR: case TK_SLASH:
            if (fig_type_is_numeric(left) && fig_type_is_numeric(right)) return;
            fig_error_report(ctx->source, ctx->filename, node->line, 0,
                "invalid operands to '%c': %s and %s",
                op == TK_MINUS ? '-' : op == TK_STAR ? '*' : '/',
                fig_type_name(left), fig_type_name(right));
            ctx->errors++;
            break;

        case TK_PERCENT:
            if (left == TYPE_INT && right == TYPE_INT) return;
            fig_error_report(ctx->source, ctx->filename, node->line, 0,
                "invalid operands to '%%': %s and %s (modulo requires int)",
                fig_type_name(left), fig_type_name(right));
            ctx->errors++;
            break;

        case TK_GT: case TK_LT: case TK_GE: case TK_LE:
            if (fig_type_is_numeric(left) && fig_type_is_numeric(right)) return;
            if (left == TYPE_STRING && right == TYPE_STRING) return;
            fig_error_report(ctx->source, ctx->filename, node->line, 0,
                "invalid operands to comparison: %s and %s",
                fig_type_name(left), fig_type_name(right));
            ctx->errors++;
            break;

        default:
            break; /* ==, !=, &&, || always valid */
    }
}

/* Check for division by zero literal (Phase 7.1.8 / 15.1) */
static void check_division_by_zero(FigNode *node, CheckCtx *ctx) {
    FigTokenType op = node->as.binary.op;
    if (op != TK_SLASH && op != TK_PERCENT) return;
    FigNode *right = node->as.binary.right;
    if (right->type == NODE_INT_LIT && right->as.int_val == 0) {
        fig_warning_report(ctx->source, ctx->filename, node->line, 0,
            "division by zero");
        ctx->warnings++;
    } else if (right->type == NODE_FLOAT_LIT && right->as.float_val == 0.0) {
        fig_warning_report(ctx->source, ctx->filename, node->line, 0,
            "division by zero");
        ctx->warnings++;
    }
}

/* Check for operations on null literal (Phase 15.5) */
static void check_null_operation(FigNode *node, FigType left, FigType right,
                                  CheckCtx *ctx) {
    FigTokenType op = node->as.binary.op;
    if (op == TK_EQEQ || op == TK_NEQ) return; /* null == null is valid */
    if (left == TYPE_NULL || right == TYPE_NULL) {
        fig_warning_report(ctx->source, ctx->filename, node->line, 0,
            "operation on null value");
        ctx->warnings++;
    }
}

/* ================================================================
**  Function Checking Helper (shared by FN_DECL, FN_EXPR, ASYNC_FN)
** ================================================================ */

static void check_fn(FigNode *node, CheckCtx *ctx) {
    /* Check for duplicate parameters */
    for (int i = 0; i < node->as.fn.param_count; i++) {
        for (int j = 0; j < i; j++) {
            if (strcmp(node->as.fn.params[i], node->as.fn.params[j]) == 0) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "duplicate parameter '%s'", node->as.fn.params[i]);
                ctx->errors++;
            }
        }
    }

    /* Check required param after optional */
    int seen_optional = 0;
    int param_limit = node->as.fn.has_rest
        ? node->as.fn.param_count - 1 : node->as.fn.param_count;
    for (int i = 0; i < param_limit; i++) {
        if (node->as.fn.optional && node->as.fn.optional[i]) {
            seen_optional = 1;
        } else if (seen_optional) {
            fig_error_report(ctx->source, ctx->filename, node->line, 0,
                "required parameter '%s' after optional parameter",
                node->as.fn.params[i]);
            ctx->errors++;
            break;
        }
    }

    /* Save and set context */
    int prev_loop = ctx->in_loop;
    int prev_fn = ctx->in_function;
    const char *prev_fn_name = ctx->current_fn;

    ctx->in_loop = 0;
    ctx->in_function = 1;
    ctx->current_fn = node->as.fn.name;

    /* Push scope for parameters */
    sym_push_scope(&ctx->symbols);

    /* Declare "this" if inside a struct method */
    if (ctx->current_struct) {
        SymEntry *self = sym_declare(&ctx->symbols, "this", SYM_VAR,
                                     TYPE_INSTANCE, node->line);
        self->initialized = 1;
        self->used = 1;
    }

    /* Declare parameters */
    for (int i = 0; i < node->as.fn.param_count; i++) {
        SymEntry *p = sym_declare(&ctx->symbols, node->as.fn.params[i],
                                  SYM_PARAM, TYPE_UNKNOWN, node->line);
        p->initialized = 1;
    }

    /* Check default expressions */
    for (int i = 0; i < node->as.fn.param_count; i++) {
        if (node->as.fn.defaults && node->as.fn.defaults[i])
            check_expr(node->as.fn.defaults[i], ctx);
    }

    /* Check body */
    check_block(node->as.fn.body, ctx);

    /* Pop parameter scope */
    sym_pop_scope(&ctx->symbols, ctx);

    /* Restore context */
    ctx->in_loop = prev_loop;
    ctx->in_function = prev_fn;
    ctx->current_fn = prev_fn_name;
}

/* ================================================================
**  Expression Checking (returns inferred FigType)
** ================================================================ */

/* Lightweight type inference for an already-checked argument node.
   Does NOT report errors — used for builtin arg type validation (2.2.4). */
static FigType infer_arg_type(FigNode *node, CheckCtx *ctx) {
    if (!node) return TYPE_UNKNOWN;
    switch (node->type) {
        case NODE_INT_LIT:    return TYPE_INT;
        case NODE_FLOAT_LIT:  return TYPE_FLOAT;
        case NODE_STRING_LIT: return TYPE_STRING;
        case NODE_FSTRING:    return TYPE_STRING;
        case NODE_BOOL_LIT:   return TYPE_BOOL;
        case NODE_NULL_LIT:   return TYPE_NULL;
        case NODE_LIST_LIT:   return TYPE_LIST;
        case NODE_LIST_COMP:  return TYPE_LIST;
        case NODE_OBJECT_LIT: return TYPE_OBJECT;
        case NODE_IDENT: {
            SymEntry *e = sym_lookup(&ctx->symbols, node->as.name);
            return e ? e->type : TYPE_UNKNOWN;
        }
        default: return TYPE_UNKNOWN;
    }
}

static FigType check_expr(FigNode *node, CheckCtx *ctx) {
    if (!node) return TYPE_UNKNOWN;

    switch (node->type) {
        /* Literals */
        case NODE_INT_LIT:    return TYPE_INT;
        case NODE_FLOAT_LIT:  return TYPE_FLOAT;
        case NODE_STRING_LIT: return TYPE_STRING;
        case NODE_FSTRING: {
            for (int i = 0; i < node->as.fstring.part_count; i++) {
                check_expr(node->as.fstring.parts[i], ctx);
            }
            return TYPE_STRING;
        }
        case NODE_BOOL_LIT:   return TYPE_BOOL;
        case NODE_NULL_LIT:   return TYPE_NULL;

        /* Variable reference */
        case NODE_IDENT: {
            /* 'this' outside struct method (3.6) */
            if (strcmp(node->as.name, "this") == 0 &&
                !ctx->current_struct) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "'this' can only be used inside a struct method");
                ctx->errors++;
                return TYPE_UNKNOWN;
            }
            SymEntry *e = sym_lookup(&ctx->symbols, node->as.name);
            if (!e) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "use of undeclared variable '%s'", node->as.name);
                ctx->errors++;
                return TYPE_UNKNOWN;
            }
            e->used = 1;
            if (!e->initialized && e->kind == SYM_VAR) {
                fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                    "variable '%s' used before being initialized", e->name);
                ctx->warnings++;
            }
            return e->type;
        }

        /* List literal */
        case NODE_LIST_LIT:
            for (int i = 0; i < node->as.list.count; i++)
                check_expr(node->as.list.elements[i], ctx);
            return TYPE_LIST;

        /* List comprehension */
        case NODE_LIST_COMP: {
            check_expr(node->as.list_comp.iterable, ctx);
            sym_push_scope(&ctx->symbols);
            SymEntry *e = sym_declare(&ctx->symbols, node->as.list_comp.var_name,
                        SYM_VAR, TYPE_UNKNOWN, node->line);
            e->used = 1;
            e->initialized = 1;
            check_expr(node->as.list_comp.expr, ctx);
            if (node->as.list_comp.condition)
                check_expr(node->as.list_comp.condition, ctx);
            sym_pop_scope(&ctx->symbols, ctx);
            return TYPE_LIST;
        }

        /* Object literal — check duplicate keys */
        case NODE_OBJECT_LIT: {
            for (int i = 0; i < node->as.object.count; i++) {
                if (node->as.object.keys[i] == NULL) {
                    /* Spread entry — check operand */
                    check_expr(node->as.object.values[i], ctx);
                    continue;
                }
                for (int j = 0; j < i; j++) {
                    if (node->as.object.keys[j] == NULL) continue;
                    if (strcmp(node->as.object.keys[i],
                              node->as.object.keys[j]) == 0) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "duplicate key '%s' in object literal",
                            node->as.object.keys[i]);
                        ctx->errors++;
                    }
                }
                check_expr(node->as.object.values[i], ctx);
            }
            return TYPE_OBJECT;
        }

        /* Binary operator */
        case NODE_BINARY: {
            FigType left = check_expr(node->as.binary.left, ctx);
            FigType right = check_expr(node->as.binary.right, ctx);
            check_binary_types(node, left, right, ctx);
            check_division_by_zero(node, ctx);
            check_null_operation(node, left, right, ctx);
            return infer_binary_type(node->as.binary.op, left, right);
        }

        /* Unary operator */
        case NODE_UNARY: {
            FigType operand = check_expr(node->as.unary.operand, ctx);
            if (node->as.unary.op == TK_NOT) return TYPE_BOOL;
            if (node->as.unary.op == TK_MINUS || node->as.unary.op == TK_PLUS) {
                if (operand != TYPE_UNKNOWN && !fig_type_is_numeric(operand)) {
                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "invalid operand to unary '%c': %s",
                        node->as.unary.op == TK_MINUS ? '-' : '+',
                        fig_type_name(operand));
                    ctx->errors++;
                }
                return operand;
            }
            return TYPE_UNKNOWN;
        }

        /* Function call */
        case NODE_CALL: {
            const char *name = node->as.call.name;
            int argc = node->as.call.arg_count;
            int has_spread = 0;
            for (int i = 0; i < argc; i++) {
                if (node->as.call.args[i]->type == NODE_SPREAD)
                    has_spread = 1;
            }
            SymEntry *e = sym_lookup(&ctx->symbols, name);

            /* Check args first */
            for (int i = 0; i < argc; i++)
                check_expr(node->as.call.args[i], ctx);

            if (!e) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "call to undeclared function '%s'", name);
                ctx->errors++;
                return TYPE_UNKNOWN;
            }

            e->used = 1;

            if (e->kind == SYM_BUILTIN) {
                const FnSignature *sig = lookup_builtin_sig(name);
                if (sig) {
                    if (!has_spread &&
                        (argc < sig->min_argc ||
                        (sig->max_argc >= 0 && argc > sig->max_argc))) {
                        report_argc_error(ctx, node->line, name,
                            sig->min_argc, sig->max_argc, argc);
                    }

                    /* int("abc") — non-numeric string literal (15.2) */
                    if (strcmp(name, "int") == 0 && argc >= 1) {
                        FigNode *arg = node->as.call.args[0];
                        if (arg->type == NODE_STRING_LIT) {
                            const char *s = arg->as.string_val;
                            char *end;
                            (void)strtod(s, &end);
                            if (*end != '\0') {
                                fig_warning_report(ctx->source, ctx->filename,
                                    node->line, 0,
                                    "int() called with non-numeric string "
                                    "\"%s\"", s);
                                ctx->warnings++;
                            }
                        }
                    }

                    /* float("abc") — same check (15.2) */
                    if (strcmp(name, "float") == 0 && argc >= 1) {
                        FigNode *arg = node->as.call.args[0];
                        if (arg->type == NODE_STRING_LIT) {
                            const char *s = arg->as.string_val;
                            char *end;
                            (void)strtod(s, &end);
                            if (*end != '\0') {
                                fig_warning_report(ctx->source, ctx->filename,
                                    node->line, 0,
                                    "float() called with non-numeric string "
                                    "\"%s\"", s);
                                ctx->warnings++;
                            }
                        }
                    }

                    /* range(a, b, 0) — step is zero (15.3) */
                    if (strcmp(name, "range") == 0 && argc >= 3) {
                        FigNode *step = node->as.call.args[2];
                        if ((step->type == NODE_INT_LIT &&
                             step->as.int_val == 0) ||
                            (step->type == NODE_FLOAT_LIT &&
                             step->as.float_val == 0.0)) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, 0,
                                "range() step cannot be zero");
                            ctx->errors++;
                        }
                    }

                    /* range(10, 1, 1) — step wrong direction (15.4) */
                    if (strcmp(name, "range") == 0 && argc >= 3) {
                        FigNode *start = node->as.call.args[0];
                        FigNode *end_n = node->as.call.args[1];
                        FigNode *step = node->as.call.args[2];
                        if (start->type == NODE_INT_LIT &&
                            end_n->type == NODE_INT_LIT &&
                            step->type == NODE_INT_LIT) {
                            fig_Integer s = start->as.int_val;
                            fig_Integer e2 = end_n->as.int_val;
                            fig_Integer st = step->as.int_val;
                            if (st != 0 &&
                                ((s < e2 && st < 0) ||
                                 (s > e2 && st > 0))) {
                                fig_warning_report(ctx->source, ctx->filename,
                                    node->line, 0,
                                    "range() step has wrong direction; "
                                    "loop will not execute");
                                ctx->warnings++;
                            }
                        }
                    }

                    /* range() args must be int (2.2.4) */
                    if (strcmp(name, "range") == 0) {
                        for (int i = 0; i < argc; i++) {
                            FigType at = infer_arg_type(
                                node->as.call.args[i], ctx);
                            if (at != TYPE_UNKNOWN && at != TYPE_INT) {
                                fig_warning_report(ctx->source, ctx->filename,
                                    node->line, 0,
                                    "range() argument %d should be int, "
                                    "got %s", i + 1, fig_type_name(at));
                                ctx->warnings++;
                            }
                        }
                    }

                    /* enumerate() arg must be list (2.2.4) */
                    if (strcmp(name, "enumerate") == 0 && argc >= 1) {
                        FigType at = infer_arg_type(node->as.call.args[0],
                                                     ctx);
                        if (at != TYPE_UNKNOWN && at != TYPE_LIST) {
                            fig_warning_report(ctx->source, ctx->filename,
                                node->line, 0,
                                "enumerate() expects a list, got %s",
                                fig_type_name(at));
                            ctx->warnings++;
                        }
                    }

                    /* parse_int/parse_float/parse_bool arg must be string
                       (2.2.4) */
                    if ((strcmp(name, "parse_int") == 0 ||
                         strcmp(name, "parse_float") == 0 ||
                         strcmp(name, "parse_bool") == 0) && argc >= 1) {
                        FigType at = infer_arg_type(node->as.call.args[0],
                                                     ctx);
                        if (at != TYPE_UNKNOWN && at != TYPE_STRING) {
                            fig_warning_report(ctx->source, ctx->filename,
                                node->line, 0,
                                "%s() expects a string, got %s",
                                name, fig_type_name(at));
                            ctx->warnings++;
                        }
                    }

                    return sig->return_type;
                }
            } else if (e->kind == SYM_FN) {
                if (!has_spread &&
                    (argc < e->fn_min_argc ||
                    (e->fn_max_argc >= 0 && argc > e->fn_max_argc))) {
                    report_argc_error(ctx, node->line, name,
                        e->fn_min_argc, e->fn_max_argc, argc);
                }
                return TYPE_UNKNOWN;
            } else if (e->kind == SYM_STRUCT) {
                /* Struct constructor arg count validation (3.5) */
                if (!has_spread && (e->fn_min_argc > 0 || e->fn_max_argc > 0)) {
                    /* Has init method — use its argc */
                    if (argc < e->fn_min_argc ||
                        (e->fn_max_argc >= 0 && argc > e->fn_max_argc)) {
                        report_argc_error(ctx, node->line, name,
                            e->fn_min_argc, e->fn_max_argc, argc);
                    }
                } else if (!has_spread && e->field_count > 0) {
                    /* No init method: max args is field count */
                    int max_args = e->field_count;
                    if (argc > max_args) {
                        report_argc_error(ctx, node->line, name,
                            0, max_args, argc);
                    }
                }
                return TYPE_INSTANCE;
            } else if (e->kind == SYM_VAR || e->kind == SYM_PARAM) {
                /* Dynamic typing: any var/param could hold a function */
                return TYPE_UNKNOWN;
            } else if (e->kind != SYM_ENUM) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "'%s' is not a function", name);
                ctx->errors++;
            }

            return TYPE_UNKNOWN;
        }

        /* Method call: expr.method(args) */
        case NODE_METHOD_CALL: {
            int argc = node->as.method_call.arg_count;
            int has_spread_m = 0;
            for (int i = 0; i < argc; i++) {
                if (node->as.method_call.args[i]->type == NODE_SPREAD)
                    has_spread_m = 1;
            }

            /* Check argument expressions */
            for (int i = 0; i < argc; i++)
                check_expr(node->as.method_call.args[i], ctx);

            /* Check if object is an identifier (module, struct instance, etc.) */
            if (node->as.method_call.object &&
                node->as.method_call.object->type == NODE_IDENT) {
                const char *obj_name = node->as.method_call.object->as.name;
                SymEntry *e = sym_lookup(&ctx->symbols, obj_name);

                if (!e) {
                    if (is_valid_module(obj_name)) {
                        fig_warning_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "module '%s' used without 'use %s'",
                            obj_name, obj_name);
                        ctx->warnings++;
                    } else {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "use of undeclared identifier '%s'", obj_name);
                        ctx->errors++;
                    }
                    return TYPE_UNKNOWN;
                }

                e->used = 1;

                if (e->kind == SYM_MODULE) {
                    const char *fn_name = node->as.method_call.name;
                    const ModFnSignature *sig =
                        lookup_module_fn_sig(obj_name, fn_name);

                    if (!sig) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "module '%s' has no function '%s'",
                            obj_name, fn_name);
                        ctx->errors++;
                        return TYPE_UNKNOWN;
                    }

                    if (!has_spread_m &&
                        (argc < sig->min_argc ||
                        (sig->max_argc >= 0 && argc > sig->max_argc))) {
                        char full_name[128];
                        snprintf(full_name, sizeof(full_name), "%s.%s",
                                 obj_name, fn_name);
                        report_argc_error(ctx, node->line, full_name,
                            sig->min_argc, sig->max_argc, argc);
                    }

                    return sig->return_type;
                }

                /* Struct: init is the constructor, not accessible via dot */
                if (e->kind == SYM_STRUCT) {
                    const char *fn_name = node->as.method_call.name;
                    if (fn_name && strcmp(fn_name, "init") == 0) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "'init' is the constructor of '%s' and cannot "
                            "be called directly; use '%s(...)' instead",
                            obj_name, obj_name);
                        ctx->errors++;
                        return TYPE_UNKNOWN;
                    }
                }
            } else {
                check_expr(node->as.method_call.object, ctx);
            }

            return TYPE_UNKNOWN;
        }

        /* Dot access: expr.name */
        case NODE_DOT_ACCESS: {
            if (node->as.dot.object &&
                node->as.dot.object->type == NODE_IDENT) {
                const char *obj_name = node->as.dot.object->as.name;
                SymEntry *e = sym_lookup(&ctx->symbols, obj_name);

                if (!e) {
                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "use of undeclared identifier '%s'", obj_name);
                    ctx->errors++;
                    return TYPE_UNKNOWN;
                }

                e->used = 1;

                if (e->kind == SYM_MODULE) {
                    const ModProperty *prop =
                        lookup_module_property(obj_name, node->as.dot.name);
                    if (prop) return prop->type;

                    /* Could be a function reference (without call) */
                    const ModFnSignature *sig =
                        lookup_module_fn_sig(obj_name, node->as.dot.name);
                    if (sig) return TYPE_FUNCTION;

                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "module '%s' has no member '%s'",
                        obj_name, node->as.dot.name);
                    ctx->errors++;
                    return TYPE_UNKNOWN;
                }

                if (e->kind == SYM_ENUM) {
                    e->used = 1;
                    /* 4.4: check variant exists */
                    if (e->variant_count > 0 && node->as.dot.name) {
                        int found = 0;
                        for (int i = 0; i < e->variant_count; i++) {
                            if (strcmp(e->variant_names[i],
                                       node->as.dot.name) == 0) {
                                found = 1;
                                break;
                            }
                        }
                        if (!found) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, 0,
                                "enum '%s' has no variant '%s'",
                                e->name, node->as.dot.name);
                            ctx->errors++;
                        }
                    }
                    return TYPE_ENUM;
                }

                /* 3.7 / 12.2.3: struct field/method check */
                if (e->kind == SYM_STRUCT && node->as.dot.name) {
                    /* init is the constructor, not accessible via dot */
                    if (strcmp(node->as.dot.name, "init") == 0) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "'init' is the constructor of '%s' and cannot "
                            "be accessed directly; use '%s(...)' instead",
                            e->name, e->name);
                        ctx->errors++;
                        return TYPE_UNKNOWN;
                    }
                    int found = 0;
                    for (int i = 0; i < e->field_count && !found; i++) {
                        if (e->field_names &&
                            strcmp(e->field_names[i],
                                   node->as.dot.name) == 0)
                            found = 1;
                    }
                    for (int i = 0; i < e->method_count && !found; i++) {
                        if (e->method_names &&
                            strcmp(e->method_names[i],
                                   node->as.dot.name) == 0)
                            found = 1;
                    }
                    if (!found) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "struct '%s' has no field or method '%s'",
                            e->name, node->as.dot.name);
                        ctx->errors++;
                    }
                    return TYPE_UNKNOWN;
                }

                /* Dot on primitive type (12.2.1) */
                if (e->type == TYPE_INT || e->type == TYPE_FLOAT ||
                    e->type == TYPE_BOOL || e->type == TYPE_NULL) {
                    fig_warning_report(ctx->source, ctx->filename,
                        node->line, 0,
                        "dot access on value of type '%s'",
                        fig_type_name(e->type));
                    ctx->warnings++;
                }
            } else {
                FigType obj_t = check_expr(node->as.dot.object, ctx);
                if (obj_t == TYPE_INT || obj_t == TYPE_FLOAT ||
                    obj_t == TYPE_BOOL || obj_t == TYPE_NULL) {
                    fig_warning_report(ctx->source, ctx->filename,
                        node->line, 0,
                        "dot access on value of type '%s'",
                        fig_type_name(obj_t));
                    ctx->warnings++;
                }
            }
            return TYPE_UNKNOWN;
        }

        /* Index access */
        case NODE_INDEX: {
            FigType obj_t = check_expr(node->as.index.object, ctx);
            FigType idx_t = check_expr(node->as.index.index, ctx);
            /* Index on non-indexable type (12.1.1) */
            if (obj_t != TYPE_UNKNOWN && obj_t != TYPE_LIST &&
                obj_t != TYPE_STRING && obj_t != TYPE_OBJECT &&
                obj_t != TYPE_INSTANCE) {
                fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                    "indexing a value of type '%s'", fig_type_name(obj_t));
                ctx->warnings++;
            }
            /* 12.1.2: index type check */
            if (idx_t != TYPE_UNKNOWN && obj_t != TYPE_UNKNOWN) {
                if ((obj_t == TYPE_LIST || obj_t == TYPE_STRING) &&
                    idx_t != TYPE_INT) {
                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "index on '%s' must be int, got '%s'",
                        fig_type_name(obj_t), fig_type_name(idx_t));
                    ctx->errors++;
                }
                if (obj_t == TYPE_OBJECT && idx_t != TYPE_STRING) {
                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "index on object must be string, got '%s'",
                        fig_type_name(idx_t));
                    ctx->errors++;
                }
            }
            return TYPE_UNKNOWN;
        }

        /* Slice expression (12.2) */
        case NODE_SLICE: {
            FigType obj_t = check_expr(node->as.slice.object, ctx);
            if (obj_t != TYPE_UNKNOWN && obj_t != TYPE_LIST &&
                obj_t != TYPE_STRING) {
                fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                    "slicing a value of type '%s'", fig_type_name(obj_t));
                ctx->warnings++;
            }
            if (node->as.slice.start) {
                FigType st = check_expr(node->as.slice.start, ctx);
                if (st != TYPE_UNKNOWN && st != TYPE_INT) {
                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "slice start must be int, got '%s'",
                        fig_type_name(st));
                    ctx->errors++;
                }
            }
            if (node->as.slice.stop) {
                FigType st = check_expr(node->as.slice.stop, ctx);
                if (st != TYPE_UNKNOWN && st != TYPE_INT) {
                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "slice stop must be int, got '%s'",
                        fig_type_name(st));
                    ctx->errors++;
                }
            }
            if (node->as.slice.step) {
                FigType st = check_expr(node->as.slice.step, ctx);
                if (st != TYPE_UNKNOWN && st != TYPE_INT) {
                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "slice step must be int, got '%s'",
                        fig_type_name(st));
                    ctx->errors++;
                }
            }
            return obj_t != TYPE_UNKNOWN ? obj_t : TYPE_UNKNOWN;
        }

        /* Ternary */
        case NODE_TERNARY: {
            check_expr(node->as.ternary.condition, ctx);
            FigType then_t = check_expr(node->as.ternary.then_expr, ctx);
            FigType else_t = check_expr(node->as.ternary.else_expr, ctx);
            if (then_t == else_t) return then_t;
            return TYPE_UNKNOWN;
        }

        /* Match expression */
        case NODE_MATCH:
            check_node(node, ctx);
            return TYPE_UNKNOWN;

        /* Anonymous function */
        case NODE_FN_EXPR:
            check_fn(node, ctx);
            return TYPE_FUNCTION;

        /* Await */
        case NODE_AWAIT:
            if (!ctx->in_async) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "'await' can only be used inside an async function");
                ctx->errors++;
            }
            check_expr(node->as.await_expr.expr, ctx);
            return TYPE_UNKNOWN;

        /* Spawn */
        case NODE_SPAWN:
            if (node->as.await_expr.expr &&
                node->as.await_expr.expr->type != NODE_CALL &&
                node->as.await_expr.expr->type != NODE_METHOD_CALL &&
                node->as.await_expr.expr->type != NODE_BLOCK) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "'spawn' requires a function call or block");
                ctx->errors++;
            }
            /* spawn block acts like anonymous async fn */
            if (node->as.await_expr.expr &&
                node->as.await_expr.expr->type == NODE_BLOCK) {
                int prev_fn = ctx->in_function;
                int prev_async = ctx->in_async;
                ctx->in_function = 1;
                ctx->in_async = 1;
                check_expr(node->as.await_expr.expr, ctx);
                ctx->in_function = prev_fn;
                ctx->in_async = prev_async;
            } else {
                check_expr(node->as.await_expr.expr, ctx);
            }
            return TYPE_FUTURE;

        /* Block as expression (e.g. spawn { ... }) */
        case NODE_BLOCK:
            check_block(node, ctx);
            return TYPE_UNKNOWN;

        /* try/onerror as expression */
        case NODE_TRY_ONERROR: {
            int prev_fn = ctx->in_function;
            ctx->in_function = 1;
            if (node->as.try_stmt.body->type == NODE_BLOCK) {
                check_block(node->as.try_stmt.body, ctx);
            } else {
                check_expr(node->as.try_stmt.body, ctx);
            }
            if (node->as.try_stmt.handler) {
                if (node->as.try_stmt.error_var) {
                    sym_push_scope(&ctx->symbols);
                    SymEntry *ev = sym_declare(&ctx->symbols,
                        node->as.try_stmt.error_var, SYM_VAR,
                        TYPE_OBJECT, node->line);
                    ev->initialized = 1;
                    ev->used = 1;
                    check_block(node->as.try_stmt.handler, ctx);
                    sym_pop_scope(&ctx->symbols, ctx);
                } else {
                    check_block(node->as.try_stmt.handler, ctx);
                }
            }
            ctx->in_function = prev_fn;
            return TYPE_UNKNOWN;
        }

        /* Null coalescing */
        case NODE_COALESCE:
            check_expr(node->as.coalesce.left, ctx);
            check_expr(node->as.coalesce.right, ctx);
            return TYPE_UNKNOWN;

        /* throw */
        case NODE_THROW:
            check_expr(node->as.throw_stmt.expr, ctx);
            return TYPE_UNKNOWN;

        case NODE_SPREAD:
            check_expr(node->as.spread.operand, ctx);
            return TYPE_UNKNOWN;

        default:
            return TYPE_UNKNOWN;
    }
}

/* ================================================================
**  Match Validation (preserved + expanded)
** ================================================================ */

static void check_match(FigNode *node, CheckCtx *ctx) {
    int ac = node->as.match_stmt.arm_count;

    /* Must have at least one arm */
    if (ac == 0) {
        fig_error_report(ctx->source, ctx->filename, node->line, 0,
            "match requires at least one arm");
        ctx->errors++;
        return;
    }

    /* Last arm must be wildcard */
    if (!node->as.match_stmt.arms[ac - 1].is_wildcard) {
        fig_error_report(ctx->source, ctx->filename, node->line, 0,
            "match requires a wildcard '_' as the last arm");
        ctx->errors++;
    }

    /* Wildcard only on last arm */
    for (int i = 0; i < ac - 1; i++) {
        if (node->as.match_stmt.arms[i].is_wildcard) {
            fig_error_report(ctx->source, ctx->filename, node->line, 0,
                "wildcard '_' must be the last arm in match");
            ctx->errors++;
        }
    }

    /* Check for duplicate literal patterns */
    for (int i = 0; i < ac; i++) {
        for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count; j++) {
            FigNode *pat = node->as.match_stmt.arms[i].patterns[j];
            if (!is_literal(pat)) continue;

            for (int ii = 0; ii <= i; ii++) {
                int jlim = (ii == i) ? j
                    : node->as.match_stmt.arms[ii].pattern_count;
                for (int jj = 0; jj < jlim; jj++) {
                    FigNode *other = node->as.match_stmt.arms[ii].patterns[jj];
                    if (is_literal(other) && literals_equal(pat, other)) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0, "duplicate pattern in match");
                        ctx->errors++;
                    }
                }
            }
        }
    }

    /* Recurse into subject */
    FigType subj_t = check_expr(node->as.match_stmt.subject, ctx);

    /* 9.2.2: subject type vs pattern type mismatch */
    if (subj_t != TYPE_UNKNOWN) {
        for (int i = 0; i < ac; i++) {
            if (node->as.match_stmt.arms[i].is_wildcard) continue;
            for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count;
                 j++) {
                FigNode *pat = node->as.match_stmt.arms[i].patterns[j];
                FigType pat_t = TYPE_UNKNOWN;
                if (pat->type == NODE_INT_LIT) pat_t = TYPE_INT;
                else if (pat->type == NODE_FLOAT_LIT) pat_t = TYPE_FLOAT;
                else if (pat->type == NODE_STRING_LIT) pat_t = TYPE_STRING;
                else if (pat->type == NODE_BOOL_LIT) pat_t = TYPE_BOOL;
                else if (pat->type == NODE_NULL_LIT) pat_t = TYPE_NULL;
                if (pat_t != TYPE_UNKNOWN && pat_t != subj_t) {
                    fig_warning_report(ctx->source, ctx->filename,
                        node->line, 0,
                        "match subject is '%s' but pattern is '%s'",
                        fig_type_name(subj_t), fig_type_name(pat_t));
                    ctx->warnings++;
                }
            }
        }
    }

    /* 9.2.3: all non-wildcard patterns have the same value */
    {
        int total_patterns = 0;
        int all_same = 1;
        FigNode *first_pat = NULL;
        for (int i = 0; i < ac && all_same; i++) {
            if (node->as.match_stmt.arms[i].is_wildcard) continue;
            for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count;
                 j++) {
                FigNode *pat = node->as.match_stmt.arms[i].patterns[j];
                if (!is_literal(pat)) { all_same = 0; break; }
                if (!first_pat) {
                    first_pat = pat;
                } else if (!literals_equal(first_pat, pat)) {
                    all_same = 0;
                }
                total_patterns++;
            }
        }
        if (all_same && total_patterns > 1) {
            fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                "all match patterns have the same value");
            ctx->warnings++;
        }
    }

    /* Recurse into pattern expressions and bodies */
    for (int i = 0; i < ac; i++) {
        for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count; j++) {
            check_expr(node->as.match_stmt.arms[i].patterns[j], ctx);
        }
        FigNode *body = node->as.match_stmt.arms[i].body;
        /* Empty match arm body (9.2.1) */
        if (!body || (body->type == NODE_BLOCK && body->as.block.count == 0)) {
            fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                "match arm has empty body");
            ctx->warnings++;
        }
        check_node(body, ctx);
    }
}

/* ================================================================
**  Block Checking (with scope management)
** ================================================================ */

/* Helper: return 1 if node is a terminator (return/break/continue) */
static int is_terminator(FigNode *node) {
    if (!node) return 0;
    return node->type == NODE_RETURN ||
           node->type == NODE_BREAK ||
           node->type == NODE_CONTINUE;
}

/* Helper: return 1 if block (or subtree) contains a break statement (8.2.7) */
static int block_contains_break(FigNode *node) {
    if (!node) return 0;
    if (node->type == NODE_BREAK) return 1;
    if (node->type == NODE_BLOCK) {
        for (int i = 0; i < node->as.block.count; i++) {
            if (block_contains_break(node->as.block.stmts[i])) return 1;
        }
    }
    if (node->type == NODE_IF) {
        if (block_contains_break(node->as.if_stmt.then_block)) return 1;
        for (int i = 0; i < node->as.if_stmt.elif_count; i++) {
            if (block_contains_break(node->as.if_stmt.elif_blocks[i])) return 1;
        }
        if (block_contains_break(node->as.if_stmt.else_block)) return 1;
    }
    if (node->type == NODE_MATCH) {
        for (int i = 0; i < node->as.match_stmt.arm_count; i++) {
            if (block_contains_break(node->as.match_stmt.arms[i].body))
                return 1;
        }
    }
    /* Don't recurse into nested loops — break in nested loop doesn't
       break the outer loop */
    return 0;
}

static void check_block(FigNode *node, CheckCtx *ctx) {
    if (!node) return;
    if (node->type == NODE_BLOCK) {
        sym_push_scope(&ctx->symbols);
        int terminated = 0;
        for (int i = 0; i < node->as.block.count; i++) {
            if (terminated) {
                fig_warning_report(ctx->source, ctx->filename,
                    node->as.block.stmts[i]->line, 0,
                    "unreachable code after %s",
                    node->as.block.stmts[i - 1]->type == NODE_RETURN
                        ? "return"
                        : node->as.block.stmts[i - 1]->type == NODE_BREAK
                            ? "break" : "continue");
                ctx->warnings++;
                /* Only warn once per block */
                break;
            }
            check_node(node->as.block.stmts[i], ctx);
            if (is_terminator(node->as.block.stmts[i]))
                terminated = 1;
        }
        sym_pop_scope(&ctx->symbols, ctx);
    } else {
        check_node(node, ctx);
    }
}

/* Walk a destructuring pattern and declare all bound variables */
static void check_destr_pattern(FigNode *pattern, CheckCtx *ctx, int line) {
    if (!pattern) return;
    if (pattern->type == NODE_IDENT) {
        const char *name = pattern->as.name;
        SymEntry *existing = sym_lookup_local(&ctx->symbols, name);
        if (existing) {
            fig_warning_report(ctx->source, ctx->filename, line, 0,
                "redeclaration of '%s' (first declared at line %d)",
                name, existing->line);
            ctx->warnings++;
        }
        if (!existing) {
            SymEntry *outer = sym_lookup(&ctx->symbols, name);
            if (outer && outer->kind == SYM_VAR) {
                fig_warning_report(ctx->source, ctx->filename, line, 0,
                    "variable '%s' shadows variable from outer scope "
                    "(line %d)", name, outer->line);
                ctx->warnings++;
            }
        }
        if (!existing) {
            SymEntry *e = sym_declare(&ctx->symbols, name,
                                      SYM_VAR, TYPE_UNKNOWN, line);
            e->initialized = 1;
        }
        return;
    }
    if (pattern->type == NODE_DESTR_LIST) {
        for (int i = 0; i < pattern->as.destr_list.count; i++) {
            check_destr_pattern(pattern->as.destr_list.elements[i], ctx, line);
        }
        if (pattern->as.destr_list.rest_name) {
            const char *rn = pattern->as.destr_list.rest_name;
            SymEntry *existing = sym_lookup_local(&ctx->symbols, rn);
            if (!existing) {
                SymEntry *e = sym_declare(&ctx->symbols, rn,
                                          SYM_VAR, TYPE_LIST, line);
                e->initialized = 1;
            }
        }
        return;
    }
    if (pattern->type == NODE_DESTR_OBJ) {
        for (int i = 0; i < pattern->as.destr_obj.count; i++) {
            check_destr_pattern(pattern->as.destr_obj.patterns[i], ctx, line);
        }
        if (pattern->as.destr_obj.rest_name) {
            const char *rn = pattern->as.destr_obj.rest_name;
            SymEntry *existing = sym_lookup_local(&ctx->symbols, rn);
            if (!existing) {
                SymEntry *e = sym_declare(&ctx->symbols, rn,
                                          SYM_VAR, TYPE_OBJECT, line);
                e->initialized = 1;
            }
        }
        return;
    }
}

/* ================================================================
**  Statement/Node Checking
** ================================================================ */

static void check_node(FigNode *node, CheckCtx *ctx) {
    if (!node) return;

    switch (node->type) {

        case NODE_PROGRAM:
            for (int i = 0; i < node->as.program.count; i++)
                check_node(node->as.program.stmts[i], ctx);
            break;

        case NODE_BLOCK:
            check_block(node, ctx);
            break;

        /* ---- Variables (Phase 1) ---- */

        case NODE_LET: {
            /* Check for redeclaration in same scope */
            SymEntry *existing = sym_lookup_local(&ctx->symbols,
                                                   node->as.let.name);
            if (existing) {
                fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                    "redeclaration of '%s' (first declared at line %d)",
                    node->as.let.name, existing->line);
                ctx->warnings++;
            }

            /* Check shadowing of outer scope variable */
            if (!existing) {
                SymEntry *outer = sym_lookup(&ctx->symbols, node->as.let.name);
                if (outer && outer->kind == SYM_VAR) {
                    fig_warning_report(ctx->source, ctx->filename,
                        node->line, 0,
                        "variable '%s' shadows variable from outer scope "
                        "(line %d)", node->as.let.name, outer->line);
                    ctx->warnings++;
                }
            }

            /* Validate @type in docstring */
            if (node->as.let.docstring) {
                const char *r = strstr(node->as.let.docstring, "@type");
                if (r) {
                    const char *s = r + 5;
                    while (*s == ' ') s++;
                    char type_buf[32];
                    int ti = 0;
                    while (*s && *s != '\n' && *s != ' ' && ti < 31)
                        type_buf[ti++] = *s++;
                    type_buf[ti] = '\0';
                    if (ti > 0 &&
                        docstring_parse_type(type_buf) == (FigType)-1) {
                        fig_warning_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "docstring: unknown type '%s' for @type",
                            type_buf);
                        ctx->warnings++;
                    }
                }
            }

            /* Infer type from initializer */
            FigType init_type = TYPE_UNKNOWN;
            if (node->as.let.init) {
                init_type = check_expr(node->as.let.init, ctx);
            }

            /* Declare variable */
            if (!existing) {
                SymEntry *e = sym_declare(&ctx->symbols, node->as.let.name,
                                          SYM_VAR, init_type, node->line);
                e->initialized = (node->as.let.init != NULL);
            }
            break;
        }

        case NODE_LET_DESTRUCTURE: {
            /* Check the initializer expression */
            if (node->as.destr_let.init) {
                check_expr(node->as.destr_let.init, ctx);
            }
            /* Declare all variables from the pattern */
            check_destr_pattern(node->as.destr_let.pattern, ctx, node->line);
            break;
        }

        case NODE_DESTR_LIST:
        case NODE_DESTR_OBJ:
            break;

        case NODE_ASSIGN: {
            /* Check value expression */
            FigType val_type = check_expr(node->as.assign.value, ctx);

            /* Check variable is declared */
            SymEntry *e = sym_lookup(&ctx->symbols, node->as.assign.name);
            if (!e) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "assignment to undeclared variable '%s'",
                    node->as.assign.name);
                ctx->errors++;
            } else {
                e->used = 1;
                e->assigned = 1;

                /* Compound assignment type checks (7.4) */
                if (node->as.assign.op != TK_EQ) {
                    /* For +=, value can be string (concat) if var is string */
                    if (node->as.assign.op == TK_PLUS_EQ) {
                        if (val_type != TYPE_UNKNOWN &&
                            e->type != TYPE_UNKNOWN &&
                            !fig_type_is_numeric(val_type) &&
                            val_type != TYPE_STRING &&
                            e->type != TYPE_STRING) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, 0,
                                "invalid type '%s' for '+=' operator",
                                fig_type_name(val_type));
                            ctx->errors++;
                        }
                    } else if (node->as.assign.op == TK_PERCENT_EQ) {
                        /* %= requires int operands */
                        if (val_type != TYPE_UNKNOWN &&
                            val_type != TYPE_INT) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, 0,
                                "invalid type '%s' for '%%=' operator "
                                "(modulo requires int)",
                                fig_type_name(val_type));
                            ctx->errors++;
                        }
                        if (e->type != TYPE_UNKNOWN &&
                            e->type != TYPE_INT) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, 0,
                                "variable '%s' of type '%s' does not support "
                                "'%%=' (modulo requires int)",
                                node->as.assign.name,
                                fig_type_name(e->type));
                            ctx->errors++;
                        }
                    } else {
                        /* -=, *=, /= require numeric */
                        if (val_type != TYPE_UNKNOWN &&
                            !fig_type_is_numeric(val_type)) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, 0,
                                "invalid type '%s' for compound assignment",
                                fig_type_name(val_type));
                            ctx->errors++;
                        }
                        if (e->type != TYPE_UNKNOWN &&
                            !fig_type_is_numeric(e->type)) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, 0,
                                "variable '%s' of type '%s' does not support "
                                "arithmetic assignment",
                                node->as.assign.name,
                                fig_type_name(e->type));
                            ctx->errors++;
                        }
                    }
                }

                if (node->as.assign.op == TK_EQ && val_type != TYPE_UNKNOWN) {
                    e->type = val_type;
                }
                e->initialized = 1;
            }
            break;
        }

        case NODE_INCDEC: {
            FigType t = check_expr(node->as.incdec.target, ctx);
            if (t != TYPE_UNKNOWN && !fig_type_is_numeric(t)) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "cannot apply '%s' to type '%s'",
                    node->as.incdec.op == TK_PLUSPLUS ? "++" : "--",
                    fig_type_name(t));
                ctx->errors++;
            }
            break;
        }

        /* ---- Functions (Phase 2) ---- */

        case NODE_FN_DECL: {
            /* Declare function in current scope */
            if (node->as.fn.name) {
                SymEntry *existing = sym_lookup_local(&ctx->symbols,
                                                       node->as.fn.name);
                if (existing) {
                    /* 2.1.5: specific conflict messages */
                    const char *kind_str =
                        existing->kind == SYM_STRUCT ? "struct" :
                        existing->kind == SYM_ENUM   ? "enum" :
                        existing->kind == SYM_MODULE ? "module" :
                        existing->kind == SYM_FN     ? "function" : NULL;
                    if (kind_str) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "function '%s' conflicts with %s '%s' "
                            "(declared at line %d)",
                            node->as.fn.name, kind_str, existing->name,
                            existing->line);
                    } else {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "redeclaration of '%s' (first declared at "
                            "line %d)",
                            node->as.fn.name, existing->line);
                    }
                    ctx->errors++;
                } else {
                    /* Check conflict with builtin */
                    const FnSignature *bsig =
                        lookup_builtin_sig(node->as.fn.name);
                    if (bsig) {
                        fig_warning_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "function '%s' shadows a builtin function",
                            node->as.fn.name);
                        ctx->warnings++;
                    }

                    SymEntry *e = sym_declare(&ctx->symbols, node->as.fn.name,
                                              SYM_FN, TYPE_FUNCTION,
                                              node->line);
                    e->initialized = 1;

                    /* Calculate min/max argc */
                    int plimit = node->as.fn.has_rest
                        ? node->as.fn.param_count - 1 : node->as.fn.param_count;
                    int min = 0;
                    for (int i = 0; i < plimit; i++) {
                        int is_opt = (node->as.fn.optional &&
                                      node->as.fn.optional[i]);
                        int has_def = (node->as.fn.defaults &&
                                       node->as.fn.defaults[i]);
                        if (is_opt || has_def)
                            break;
                        min++;
                    }
                    e->fn_min_argc = min;
                    e->fn_max_argc = node->as.fn.has_rest
                        ? -1 : node->as.fn.param_count;
                }
            }
            if (node->as.fn.docstring)
                check_docstring(node->as.fn.docstring, node, ctx);
            check_fn(node, ctx);
            break;
        }

        case NODE_FN_EXPR:
            check_fn(node, ctx);
            break;

        case NODE_RETURN:
            if (!ctx->in_function) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "'return' used outside of a function");
                ctx->errors++;
            }
            check_expr(node->as.return_stmt.value, ctx);
            break;

        /* ---- Structs (Phase 3) ---- */

        case NODE_STRUCT_DECL: {
            /* Check for redeclaration */
            SymEntry *existing = sym_lookup_local(&ctx->symbols,
                                                   node->as.struct_decl.name);
            if (existing) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "redeclaration of '%s' (first declared at line %d)",
                    node->as.struct_decl.name, existing->line);
                ctx->errors++;
            } else {
                /* Count fields with defaults */
                int defaults = 0;
                for (int i = 0; i < node->as.struct_decl.field_count; i++) {
                    if (node->as.struct_decl.field_defaults[i]) defaults++;
                }
                SymEntry *e = sym_declare(&ctx->symbols,
                    node->as.struct_decl.name, SYM_STRUCT,
                    TYPE_STRUCT_DEF, node->line);
                e->initialized = 1;
                e->used = 1; /* Don't warn about unused struct defs */
                e->field_count = node->as.struct_decl.field_count;
                e->fields_with_defaults = defaults;
                /* Store field names for 3.7 */
                if (e->field_count > 0) {
                    e->field_names = fig_alloc(
                        sizeof(char *) * e->field_count);
                    for (int i = 0; i < e->field_count; i++)
                        e->field_names[i] =
                            node->as.struct_decl.field_names[i];
                }
                /* Store method names for 3.7 */
                e->method_count = node->as.struct_decl.method_count;
                if (e->method_count > 0) {
                    e->method_names = fig_alloc(
                        sizeof(char *) * e->method_count);
                    for (int i = 0; i < e->method_count; i++) {
                        e->method_names[i] =
                            node->as.struct_decl.methods[i]->as.fn.name;
                        /* Track init method argc for 3.5 */
                        if (e->method_names[i] &&
                            strcmp(e->method_names[i], "init") == 0) {
                            FigNode *init = node->as.struct_decl.methods[i];
                            int min_a = 0, max_a = init->as.fn.param_count;
                            for (int p = init->as.fn.param_count - 1;
                                 p >= 0; p--) {
                                if (init->as.fn.optional &&
                                    init->as.fn.optional[p])
                                    min_a = 0; /* keep counting */
                                else { min_a = p + 1; break; }
                            }
                            e->fn_min_argc = min_a;
                            e->fn_max_argc = max_a;
                        }
                    }
                }
            }

            /* Check duplicate field names */
            for (int i = 0; i < node->as.struct_decl.field_count; i++) {
                for (int j = 0; j < i; j++) {
                    if (strcmp(node->as.struct_decl.field_names[i],
                              node->as.struct_decl.field_names[j]) == 0) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "duplicate field '%s' in struct '%s'",
                            node->as.struct_decl.field_names[i],
                            node->as.struct_decl.name);
                        ctx->errors++;
                    }
                }
            }

            /* Check duplicate method names */
            for (int i = 0; i < node->as.struct_decl.method_count; i++) {
                for (int j = 0; j < i; j++) {
                    FigNode *mi = node->as.struct_decl.methods[i];
                    FigNode *mj = node->as.struct_decl.methods[j];
                    if (mi->as.fn.name && mj->as.fn.name &&
                        strcmp(mi->as.fn.name, mj->as.fn.name) == 0) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "duplicate method '%s' in struct '%s'",
                            mi->as.fn.name, node->as.struct_decl.name);
                        ctx->errors++;
                    }
                }
            }

            /* Cross-check: field name conflicts with method name (3.3) */
            for (int i = 0; i < node->as.struct_decl.field_count; i++) {
                for (int j = 0; j < node->as.struct_decl.method_count; j++) {
                    FigNode *mj = node->as.struct_decl.methods[j];
                    if (mj->as.fn.name &&
                        strcmp(node->as.struct_decl.field_names[i],
                               mj->as.fn.name) == 0) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "field '%s' conflicts with method of same name "
                            "in struct '%s'",
                            node->as.struct_decl.field_names[i],
                            node->as.struct_decl.name);
                        ctx->errors++;
                    }
                }
            }

            /* Check field defaults */
            for (int i = 0; i < node->as.struct_decl.field_count; i++) {
                if (node->as.struct_decl.field_defaults[i])
                    check_expr(node->as.struct_decl.field_defaults[i], ctx);
            }

            /* Check methods with struct context (use check_fn to avoid
               declaring method names in the outer scope) */
            const char *prev_struct = ctx->current_struct;
            ctx->current_struct = node->as.struct_decl.name;
            for (int i = 0; i < node->as.struct_decl.method_count; i++) {
                check_fn(node->as.struct_decl.methods[i], ctx);
            }
            ctx->current_struct = prev_struct;
            break;
        }

        /* ---- Enums (Phase 4) ---- */

        case NODE_ENUM_DECL: {
            /* Check for redeclaration */
            SymEntry *existing = sym_lookup_local(&ctx->symbols,
                                                   node->as.enum_decl.name);
            if (existing) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "redeclaration of '%s' (first declared at line %d)",
                    node->as.enum_decl.name, existing->line);
                ctx->errors++;
            } else {
                SymEntry *e = sym_declare(&ctx->symbols,
                    node->as.enum_decl.name, SYM_ENUM,
                    TYPE_ENUM, node->line);
                e->initialized = 1;
                e->used = 1;
                /* Store variant names for 4.4 */
                e->variant_count = node->as.enum_decl.variant_count;
                if (e->variant_count > 0) {
                    e->variant_names = fig_alloc(
                        sizeof(char *) * e->variant_count);
                    for (int i = 0; i < e->variant_count; i++)
                        e->variant_names[i] =
                            node->as.enum_decl.variant_names[i];
                }
            }

            /* Check duplicate variant names */
            for (int i = 0; i < node->as.enum_decl.variant_count; i++) {
                for (int j = 0; j < i; j++) {
                    if (strcmp(node->as.enum_decl.variant_names[i],
                              node->as.enum_decl.variant_names[j]) == 0) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "duplicate variant '%s' in enum '%s'",
                            node->as.enum_decl.variant_names[i],
                            node->as.enum_decl.name);
                        ctx->errors++;
                    }
                }
            }

            /* Check variant values — should be literals (4.3) */
            for (int i = 0; i < node->as.enum_decl.variant_count; i++) {
                FigNode *val = node->as.enum_decl.variant_values[i];
                if (val) {
                    if (val->type != NODE_INT_LIT &&
                        val->type != NODE_FLOAT_LIT &&
                        val->type != NODE_STRING_LIT &&
                        val->type != NODE_BOOL_LIT &&
                        val->type != NODE_NULL_LIT) {
                        fig_error_report(ctx->source, ctx->filename,
                            val->line, 0,
                            "enum variant value must be a literal");
                        ctx->errors++;
                    }
                    check_expr(val, ctx);
                }
            }
            break;
        }

        /* ---- Module imports (Phase 5) ---- */

        case NODE_USE: {
            const char *mod_name = node->as.use_stmt.name;
            if (!mod_name) break;

            /* Check duplicate import */
            SymEntry *existing = sym_lookup(&ctx->symbols, mod_name);
            if (existing && existing->kind == SYM_MODULE) {
                fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                    "module '%s' already imported (line %d)",
                    mod_name, existing->line);
                ctx->warnings++;
                break;
            }

            if (node->as.use_stmt.is_file) {
                /* File module: resolve, check recursively, extract sigs */
                int mod_errors = check_file_module(
                    mod_name, node->as.use_stmt.path,
                    ctx->filename, node->line, ctx);
                if (mod_errors > 0) {
                    ctx->errors++;
                    break;
                }
            } else if (node->as.use_stmt.is_third_party) {
                /* Third-party: resolve via registry, check like file module */
                static FigRegistry checker_reg;
                static int checker_reg_loaded = 0;
                if (!checker_reg_loaded) {
                    fig_registry_load(&checker_reg);
                    checker_reg_loaded = 1;
                }
                FigRegEntry *re = fig_registry_find(&checker_reg,
                                                    node->as.use_stmt.path);
                if (!re) {
                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "package '%s' not installed", node->as.use_stmt.path);
                    ctx->errors++;
                    break;
                }
                /* Build absolute path, strip .fig for checker_resolve_path */
                char tp_full[PATH_MAX];
                snprintf(tp_full, sizeof(tp_full), "%s/%s",
                         re->path, re->main_file);
                const char *tp_slash = strrchr(tp_full, '/');
                char tp_base[PATH_MAX];
                snprintf(tp_base, sizeof(tp_base), "%s",
                         tp_slash ? tp_slash + 1 : tp_full);
                size_t tp_blen = strlen(tp_base);
                if (tp_blen > 4 && strcmp(tp_base + tp_blen - 4, ".fig") == 0)
                    tp_base[tp_blen - 4] = '\0';
                int mod_errors = check_file_module(
                    mod_name, tp_base, tp_full, node->line, ctx);
                if (mod_errors > 0) {
                    ctx->errors++;
                    break;
                }
            } else {
                /* Builtin module: validate name */
                if (!is_valid_module(mod_name)) {
                    fig_error_report(ctx->source, ctx->filename, node->line, 0,
                        "unknown module '%s'", mod_name);
                    ctx->errors++;
                    break;
                }
            }

            /* Declare module in scope */
            SymEntry *e = sym_declare(&ctx->symbols, mod_name, SYM_MODULE,
                                      TYPE_UNKNOWN, node->line);
            e->initialized = 1;
            break;
        }

        /* ---- Control flow (Phase 8) ---- */

        case NODE_BREAK:
            if (!ctx->in_loop) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "'break' used outside of a loop");
                ctx->errors++;
            }
            break;

        case NODE_CONTINUE:
            if (!ctx->in_loop) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "'continue' used outside of a loop");
                ctx->errors++;
            }
            break;

        /* ---- Match (Phase 9) ---- */

        case NODE_MATCH:
            check_match(node, ctx);
            break;

        /* ---- Loops ---- */

        case NODE_WHILE:
        case NODE_DO_WHILE: {
            /* Constant condition warnings (8.2.5-8) */
            FigNode *cond = node->as.while_stmt.condition;
            if (cond && cond->type == NODE_BOOL_LIT) {
                if (!cond->as.bool_val) {
                    fig_warning_report(ctx->source, ctx->filename,
                        node->line, 0,
                        "condition is always false; loop body never executes");
                    ctx->warnings++;
                } else {
                    /* 8.2.7: while(true) without break */
                    if (!block_contains_break(node->as.while_stmt.body)) {
                        fig_warning_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "condition is always true and loop body has no "
                            "'break'; possible infinite loop");
                        ctx->warnings++;
                    } else {
                        fig_warning_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "condition is always true; possible infinite loop");
                        ctx->warnings++;
                    }
                }
            }
            check_expr(node->as.while_stmt.condition, ctx);
            int prev = ctx->in_loop;
            ctx->in_loop = 1;
            check_block(node->as.while_stmt.body, ctx);
            ctx->in_loop = prev;
            break;
        }

        case NODE_FOR: {
            /* Push scope for loop variable (e.g. let i = 0) */
            sym_push_scope(&ctx->symbols);
            check_node(node->as.for_stmt.init, ctx);
            /* 8.2.8: constant false condition in for */
            if (node->as.for_stmt.condition &&
                node->as.for_stmt.condition->type == NODE_BOOL_LIT &&
                !node->as.for_stmt.condition->as.bool_val) {
                fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                    "for condition is always false; loop body never executes");
                ctx->warnings++;
            }
            check_expr(node->as.for_stmt.condition, ctx);
            check_node(node->as.for_stmt.update, ctx);
            int prev = ctx->in_loop;
            ctx->in_loop = 1;
            check_block(node->as.for_stmt.body, ctx);
            ctx->in_loop = prev;
            sym_pop_scope(&ctx->symbols, ctx);
            break;
        }

        case NODE_FOR_IN: {
            FigType iter_t = check_expr(node->as.for_in_stmt.iterable, ctx);
            /* For-in on non-iterable type (13.1) */
            if (iter_t != TYPE_UNKNOWN && iter_t != TYPE_LIST &&
                iter_t != TYPE_STRING && iter_t != TYPE_OBJECT &&
                iter_t != TYPE_INSTANCE) {
                fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                    "for-in on value of type '%s' may not be iterable",
                    fig_type_name(iter_t));
                ctx->warnings++;
            }
            /* 13.2: k,v for-in on list/string — only one var needed
             * Exception: enumerate() returns pairs, so two vars is correct */
            if (node->as.for_in_stmt.var_name2 &&
                (iter_t == TYPE_LIST || iter_t == TYPE_STRING)) {
                int is_enumerate = 0;
                FigNode *it = node->as.for_in_stmt.iterable;
                if (it && it->type == NODE_CALL && it->as.call.name &&
                    strcmp(it->as.call.name, "enumerate") == 0)
                    is_enumerate = 1;
                if (!is_enumerate) {
                    fig_warning_report(ctx->source, ctx->filename,
                        node->line, 0,
                        "for-in with two variables on '%s'; "
                        "use 'for x in ...' or wrap with enumerate()",
                        fig_type_name(iter_t));
                    ctx->warnings++;
                }
            }
            int prev = ctx->in_loop;
            ctx->in_loop = 1;
            /* Push scope for loop variable(s) */
            sym_push_scope(&ctx->symbols);
            if (node->as.for_in_stmt.var_name) {
                SymEntry *v = sym_declare(&ctx->symbols,
                    node->as.for_in_stmt.var_name, SYM_VAR,
                    TYPE_UNKNOWN, node->line);
                v->initialized = 1;
                v->used = 1; /* Loop vars are implicitly used */
            }
            if (node->as.for_in_stmt.var_name2) {
                SymEntry *v2 = sym_declare(&ctx->symbols,
                    node->as.for_in_stmt.var_name2, SYM_VAR,
                    TYPE_UNKNOWN, node->line);
                v2->initialized = 1;
                v2->used = 1;
            }
            check_block(node->as.for_in_stmt.body, ctx);
            sym_pop_scope(&ctx->symbols, ctx);
            ctx->in_loop = prev;
            break;
        }

        /* ---- If/Elif/Else ---- */

        case NODE_IF:
            /* Constant condition warning (8.2.5) */
            if (node->as.if_stmt.condition &&
                node->as.if_stmt.condition->type == NODE_BOOL_LIT) {
                fig_warning_report(ctx->source, ctx->filename, node->line, 0,
                    "condition is always %s",
                    node->as.if_stmt.condition->as.bool_val
                        ? "true" : "false");
                ctx->warnings++;
            }
            check_expr(node->as.if_stmt.condition, ctx);
            check_block(node->as.if_stmt.then_block, ctx);
            for (int i = 0; i < node->as.if_stmt.elif_count; i++) {
                if (node->as.if_stmt.elif_conditions[i] &&
                    node->as.if_stmt.elif_conditions[i]->type
                        == NODE_BOOL_LIT) {
                    fig_warning_report(ctx->source, ctx->filename,
                        node->as.if_stmt.elif_conditions[i]->line, 0,
                        "elif condition is always %s",
                        node->as.if_stmt.elif_conditions[i]->as.bool_val
                            ? "true" : "false");
                    ctx->warnings++;
                }
                check_expr(node->as.if_stmt.elif_conditions[i], ctx);
                check_block(node->as.if_stmt.elif_blocks[i], ctx);
            }
            if (node->as.if_stmt.else_block)
                check_block(node->as.if_stmt.else_block, ctx);
            break;

        /* ---- Async/Await/Spawn/Select (Phase 10) ---- */

        case NODE_ASYNC_FN: {
            /* Same as FN_DECL but with in_async = 1 */
            if (node->as.fn.name) {
                SymEntry *existing = sym_lookup_local(&ctx->symbols,
                                                       node->as.fn.name);
                if (existing) {
                    /* 2.1.5: specific conflict messages */
                    const char *kind_str =
                        existing->kind == SYM_STRUCT ? "struct" :
                        existing->kind == SYM_ENUM   ? "enum" :
                        existing->kind == SYM_MODULE ? "module" :
                        existing->kind == SYM_FN     ? "function" : NULL;
                    if (kind_str) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "function '%s' conflicts with %s '%s' "
                            "(declared at line %d)",
                            node->as.fn.name, kind_str, existing->name,
                            existing->line);
                    } else {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, 0,
                            "redeclaration of '%s' (first declared at "
                            "line %d)",
                            node->as.fn.name, existing->line);
                    }
                    ctx->errors++;
                } else {
                    SymEntry *e = sym_declare(&ctx->symbols, node->as.fn.name,
                                              SYM_FN, TYPE_FUNCTION,
                                              node->line);
                    e->initialized = 1;
                    int plimit2 = node->as.fn.has_rest
                        ? node->as.fn.param_count - 1 : node->as.fn.param_count;
                    int min = 0;
                    for (int i = 0; i < plimit2; i++) {
                        int is_opt = (node->as.fn.optional &&
                                      node->as.fn.optional[i]);
                        int has_def = (node->as.fn.defaults &&
                                       node->as.fn.defaults[i]);
                        if (is_opt || has_def)
                            break;
                        min++;
                    }
                    e->fn_min_argc = min;
                    e->fn_max_argc = node->as.fn.has_rest
                        ? -1 : node->as.fn.param_count;
                }
            }
            if (node->as.fn.docstring)
                check_docstring(node->as.fn.docstring, node, ctx);
            int prev_async = ctx->in_async;
            ctx->in_async = 1;
            check_fn(node, ctx);
            ctx->in_async = prev_async;
            break;
        }

        case NODE_AWAIT:
            if (!ctx->in_async) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "'await' can only be used inside an async function");
                ctx->errors++;
            }
            check_expr(node->as.await_expr.expr, ctx);
            break;

        case NODE_SPAWN:
            check_expr(node->as.await_expr.expr, ctx);
            break;

        case NODE_SELECT: {
            if (!ctx->in_async) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "'select' can only be used inside an async function");
                ctx->errors++;
            }
            if (node->as.select_stmt.branch_count == 0) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "select requires at least one branch");
                ctx->errors++;
            }
            for (int i = 0; i < node->as.select_stmt.branch_count; i++) {
                /* Declare branch variable in current scope */
                if (node->as.select_stmt.branches[i].var_name) {
                    SymEntry *v = sym_declare(&ctx->symbols,
                        node->as.select_stmt.branches[i].var_name,
                        SYM_VAR, TYPE_UNKNOWN, node->line);
                    v->initialized = 1;
                }
                check_expr(node->as.select_stmt.branches[i].expr, ctx);
            }
            break;
        }

        /* ---- Index/Dot assignment ---- */

        case NODE_INDEX_ASSIGN: {
            FigType obj_t = check_expr(node->as.index_assign.object, ctx);
            check_expr(node->as.index_assign.index, ctx);
            check_expr(node->as.index_assign.value, ctx);
            /* Index assign on non-indexable type (14.2) */
            if (obj_t != TYPE_UNKNOWN && obj_t != TYPE_LIST &&
                obj_t != TYPE_OBJECT && obj_t != TYPE_INSTANCE) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "cannot assign by index to value of type '%s'",
                    fig_type_name(obj_t));
                ctx->errors++;
            }
            break;
        }

        case NODE_DOT_ASSIGN: {
            FigType obj_t = check_expr(node->as.dot_assign.object, ctx);
            check_expr(node->as.dot_assign.value, ctx);
            /* Dot assign on primitive type (14.3) */
            if (obj_t == TYPE_INT || obj_t == TYPE_FLOAT ||
                obj_t == TYPE_BOOL || obj_t == TYPE_NULL ||
                obj_t == TYPE_STRING) {
                fig_error_report(ctx->source, ctx->filename, node->line, 0,
                    "cannot assign property on value of type '%s'",
                    fig_type_name(obj_t));
                ctx->errors++;
            }
            break;
        }

        /* ---- Expression statements ---- */

        case NODE_CALL:
        case NODE_METHOD_CALL:
        case NODE_BINARY:
        case NODE_UNARY:
        case NODE_INDEX:
        case NODE_SLICE:
        case NODE_LIST_COMP:
        case NODE_DOT_ACCESS:
        case NODE_LIST_LIT:
        case NODE_OBJECT_LIT:
        case NODE_TERNARY:
        case NODE_COALESCE:
            check_expr(node, ctx);
            break;

        /* ---- Try/Onerror (statement form) ---- */

        case NODE_TRY_ONERROR: {
            int prev_fn = ctx->in_function;
            ctx->in_function = 1;
            if (node->as.try_stmt.body->type == NODE_BLOCK) {
                check_block(node->as.try_stmt.body, ctx);
            } else {
                check_expr(node->as.try_stmt.body, ctx);
            }
            if (node->as.try_stmt.handler) {
                if (node->as.try_stmt.error_var) {
                    sym_push_scope(&ctx->symbols);
                    SymEntry *ev = sym_declare(&ctx->symbols,
                        node->as.try_stmt.error_var, SYM_VAR,
                        TYPE_OBJECT, node->line);
                    ev->initialized = 1;
                    ev->used = 1;
                    check_block(node->as.try_stmt.handler, ctx);
                    sym_pop_scope(&ctx->symbols, ctx);
                } else {
                    check_block(node->as.try_stmt.handler, ctx);
                }
            }
            ctx->in_function = prev_fn;
            break;
        }

        /* ---- Throw ---- */

        case NODE_THROW:
            check_expr(node->as.throw_stmt.expr, ctx);
            break;

        /* ---- Leaf nodes ---- */

        case NODE_INT_LIT:
        case NODE_FLOAT_LIT:
        case NODE_STRING_LIT:
        case NODE_FSTRING:
        case NODE_BOOL_LIT:
        case NODE_NULL_LIT:
        case NODE_IDENT:
        case NODE_SPREAD:
            check_expr(node, ctx);
            break;
    }
}

/* ================================================================
**  Entry Points
** ================================================================ */

CheckResult fig_check_ex(FigNode *program, const char *source,
                          const char *filename) {
    static int check_depth = 0;
    int is_top_level = (check_depth == 0);
    check_depth++;

    /* Reset dynamic file-module registry at top-level entry only */
    if (is_top_level)
        file_mod_registry_reset();

    CheckCtx ctx;
    ctx.source = source;
    ctx.filename = filename;
    ctx.errors = 0;
    ctx.warnings = 0;
    ctx.in_loop = 0;
    ctx.in_function = 0;
    ctx.in_async = 1;  /* Top-level is implicit async context */
    ctx.is_module = !is_top_level;
    ctx.ignore_unused = (source && strncmp(source, "## @ignore_unused", 17) == 0);
    ctx.current_fn = NULL;
    ctx.current_struct = NULL;
    ctx.symbols.current = NULL;

    /* Push global scope and register builtins */
    sym_push_scope(&ctx.symbols);
    register_builtins(&ctx.symbols);

    /* __pkg_dir is a native variable — always available */
    {
        SymEntry *pd = sym_declare(&ctx.symbols, "__pkg_dir",
                                   SYM_VAR, TYPE_STRING, 0);
        pd->initialized = 1;
        pd->used = 1;
    }

    /* Check the program */
    check_node(program, &ctx);

    /* Pop global scope (reports unused globals) */
    sym_pop_scope(&ctx.symbols, &ctx);

    /* Safety: free any remaining scopes */
    sym_free_all(&ctx.symbols);

    check_depth--;

    CheckResult result;
    result.errors = ctx.errors;
    result.warnings = ctx.warnings;
    return result;
}

CheckResult fig_check_module(FigNode *program, const char *source,
                              const char *filename) {
    static int check_depth_mod = 0;
    check_depth_mod++;

    CheckCtx ctx;
    ctx.source = source;
    ctx.filename = filename;
    ctx.errors = 0;
    ctx.warnings = 0;
    ctx.in_loop = 0;
    ctx.in_function = 0;
    ctx.in_async = 1;
    ctx.is_module = 1;  /* Always suppress top-level unused warnings */
    ctx.ignore_unused = (source && strncmp(source, "## @ignore_unused", 17) == 0);
    ctx.current_fn = NULL;
    ctx.current_struct = NULL;
    ctx.symbols.current = NULL;

    sym_push_scope(&ctx.symbols);
    register_builtins(&ctx.symbols);

    /* __pkg_dir is a native variable — always available */
    {
        SymEntry *pd = sym_declare(&ctx.symbols, "__pkg_dir",
                                   SYM_VAR, TYPE_STRING, 0);
        pd->initialized = 1;
        pd->used = 1;
    }

    check_node(program, &ctx);
    sym_pop_scope(&ctx.symbols, &ctx);
    sym_free_all(&ctx.symbols);

    check_depth_mod--;

    CheckResult result;
    result.errors = ctx.errors;
    result.warnings = ctx.warnings;
    return result;
}

int fig_check(FigNode *program, const char *source, const char *filename) {
    CheckResult result = fig_check_ex(program, source, filename);
    return result.errors;
}

/* ---- Accessor functions for LSP ---- */

const FnSignature *fig_get_builtin_sigs(int *count) {
    *count = BUILTIN_COUNT;
    return builtin_sigs;
}

const char *const *fig_get_valid_modules(int *count) {
    *count = MODULE_COUNT;
    return valid_modules;
}

const ModFnSignature *fig_get_mod_fn_sigs(int *count) {
    *count = MOD_FN_COUNT;
    return mod_fn_sigs;
}

const ModProperty *fig_get_mod_properties(int *count) {
    *count = MOD_PROP_COUNT;
    return (const ModProperty *)mod_properties;
}
