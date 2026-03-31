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
    FigType fn_return_type;         /* tracked return type of current fn */
    const char *fn_return_struct;   /* struct name if returns instance */
    SymTable symbols;
} CheckCtx;

/* Forward declarations */
static FigType check_expr(FigNode *node, CheckCtx *ctx);
static void check_node(FigNode *node, CheckCtx *ctx);
static void check_block(FigNode *node, CheckCtx *ctx);
static FigType check_fn(FigNode *node, CheckCtx *ctx,
                         const char **out_struct_name);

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
                             FigType type, int line, int col) {
    SymEntry *e = fig_alloc(sizeof(SymEntry));
    size_t len = strlen(name);
    e->name = fig_alloc(len + 1);
    memcpy(e->name, name, len + 1);
    e->kind = kind;
    e->type = type;
    e->line = line;
    e->col = col;
    e->used = 0;
    e->assigned = 0;
    e->initialized = 0;
    e->fn_min_argc = 0;
    e->fn_max_argc = 0;
    e->return_type = TYPE_UNKNOWN;
    e->return_struct_name = NULL;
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
        if (e->name[0] == '_') continue;
        switch (e->kind) {
            case SYM_VAR:
                fig_warning_report(ctx->source, ctx->filename, e->line, e->col,
                    "variable '%s' declared but never used", e->name);
                ctx->warnings++;
                break;
            case SYM_FN:
                fig_warning_report(ctx->source, ctx->filename, e->line, e->col,
                    "function '%s' declared but never used", e->name);
                ctx->warnings++;
                break;
            case SYM_PARAM:
                if (strcmp(e->name, "_") != 0) {
                    fig_warning_report(ctx->source, ctx->filename, e->line, e->col,
                        "parameter '%s' is unused", e->name);
                    ctx->warnings++;
                }
                break;
            case SYM_MODULE:
                fig_warning_report(ctx->source, ctx->filename, e->line, e->col,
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
        fig_free(e->return_struct_name);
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
            fig_free(e->return_struct_name);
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
    { "print",        1, -1, TYPE_NULL,   "...values", "Prints values to stdout" },
    { "range",        1,  3, TYPE_LIST,   "start?, stop, step?", "Creates a list of numbers" },
    { "enumerate",    1,  1, TYPE_LIST,   "list", "Returns list of [index, element] pairs" },
    { "bool",         1,  1, TYPE_BOOL,   "value", "Converts value to boolean" },
    { "int",          1,  1, TYPE_INT,    "value", "Converts value to integer" },
    { "float",        1,  1, TYPE_FLOAT,  "value", "Converts value to float" },
    { "string",       1,  1, TYPE_STRING, "value", "Converts value to string" },
    { "str",          1,  1, TYPE_STRING, "value", "Converts value to string" },
    { "typeof",       1,  1, TYPE_STRING, "value", "Returns the type name of value" },
    { "parse_int",    1,  1, TYPE_INT,    "value", "Parses string to int, returns null on failure" },
    { "parse_float",  1,  1, TYPE_FLOAT,  "value", "Parses string to float, returns null on failure" },
    { "parse_bool",   1,  1, TYPE_BOOL,   "value", "Parses string to bool, returns null on failure" },
    { "parse_string", 1,  1, TYPE_STRING, "value", "Converts value to string, null if result is \"null\"" },
    { "is_null",      1,  1, TYPE_BOOL,   "value", "Returns true if value is null" },
    { "is_int",       1,  1, TYPE_BOOL,   "value", "Returns true if value is int" },
    { "is_float",     1,  1, TYPE_BOOL,   "value", "Returns true if value is float" },
    { "is_string",    1,  1, TYPE_BOOL,   "value", "Returns true if value is string" },
    { "is_bool",      1,  1, TYPE_BOOL,   "value", "Returns true if value is bool" },
    { "is_array",     1,  1, TYPE_BOOL,   "value", "Returns true if value is list" },
    { "is_object",    1,  1, TYPE_BOOL,   "value", "Returns true if value is object" },
    { "is_fn",        1,  1, TYPE_BOOL,   "value", "Returns true if value is function" },
    { "is_struct",    1,  1, TYPE_BOOL,   "value", "Returns true if value is struct instance" },
    { "default",      2,  2, TYPE_UNKNOWN, "value, fallback", "Returns value if truthy, otherwise fallback" },
    { "panic",        1,  1, TYPE_UNKNOWN, "message?", "Terminates execution with an error message" },
    { "assert",       1,  2, TYPE_NULL,   "condition, message?", "Terminates if condition is falsy" },
};

#define BUILTIN_COUNT (sizeof(builtin_sigs) / sizeof(builtin_sigs[0]))

/* ================================================================
**  Valid Module Names
** ================================================================ */

static const char *valid_modules[] = {
    "arrays", "crypto", "csv", "date", "debug", "ffi", "figtest", "flex",
    "http", "io", "json", "math", "objects", "path", "regex", "runtime",
    "socket", "sqlite", "strings", "system", "term"
};

#define MODULE_COUNT (sizeof(valid_modules) / sizeof(valid_modules[0]))

/* ================================================================
**  Module Function Signature Registry
** ================================================================ */

static const ModFnSignature mod_fn_sigs[] = {
    /* ---- arrays (40) ---- */
    { "arrays", "len",         1, 1, TYPE_INT,     "list", "Returns the length of a list" },
    { "arrays", "get",         2, 3, TYPE_UNKNOWN,  "list, index, default?", "Gets element at index" },
    { "arrays", "first",       1, 1, TYPE_UNKNOWN,  "list", "Returns the first element" },
    { "arrays", "last",        1, 1, TYPE_UNKNOWN,  "list", "Returns the last element" },
    { "arrays", "isEmpty",     1, 1, TYPE_BOOL,    "list", "Checks if list is empty" },
    { "arrays", "push",        2, 2, TYPE_LIST,    "list, value", "Appends value to the end" },
    { "arrays", "pop",         1, 1, TYPE_UNKNOWN,  "list", "Removes and returns the last element" },
    { "arrays", "unshift",     2, 2, TYPE_LIST,    "list, value", "Prepends value to the beginning" },
    { "arrays", "shift",       1, 1, TYPE_UNKNOWN,  "list", "Removes and returns the first element" },
    { "arrays", "insert",      3, 3, TYPE_LIST,    "list, index, value", "Inserts value at index" },
    { "arrays", "remove",      2, 2, TYPE_LIST,    "list, index", "Removes element at index" },
    { "arrays", "clear",       1, 1, TYPE_LIST,    "list", "Removes all elements" },
    { "arrays", "indexOf",     2, 2, TYPE_INT,     "list, value", "First index of value, or -1" },
    { "arrays", "lastIndexOf", 2, 2, TYPE_INT,     "list, value", "Last index of value, or -1" },
    { "arrays", "contains",    2, 2, TYPE_BOOL,    "list, value", "Whether list contains value" },
    { "arrays", "find",        2, 2, TYPE_UNKNOWN,  "list, fn", "First element where fn returns true" },
    { "arrays", "findIndex",   2, 2, TYPE_INT,     "list, fn", "Index of first match, or -1" },
    { "arrays", "count",       2, 2, TYPE_INT,     "list, fn", "Count of elements where fn returns true" },
    { "arrays", "map",         2, 2, TYPE_LIST,    "list, fn", "Applies fn to each element" },
    { "arrays", "filter",      2, 2, TYPE_LIST,    "list, fn", "Keeps elements where fn returns true" },
    { "arrays", "reduce",      2, 3, TYPE_UNKNOWN,  "list, fn, initial?", "Reduces list via fn(acc, elem)" },
    { "arrays", "forEach",     2, 2, TYPE_NULL,    "list, fn", "Calls fn for each element" },
    { "arrays", "flat",        1, 2, TYPE_LIST,    "list", "Flattens one level of nested lists" },
    { "arrays", "flatMap",     2, 2, TYPE_LIST,    "list, fn", "Maps then flattens one level" },
    { "arrays", "sort",        1, 2, TYPE_LIST,    "list, fn?", "Sorts in-place with optional comparator" },
    { "arrays", "reverse",     1, 1, TYPE_LIST,    "list", "Reverses in-place" },
    { "arrays", "slice",       2, 3, TYPE_LIST,    "list, start, end?", "Sub-list from start to end" },
    { "arrays", "concat",      2, 2, TYPE_LIST,    "listA, listB", "Concatenates two lists" },
    { "arrays", "join",        1, 2, TYPE_STRING,  "list, separator?", "Joins elements as string" },
    { "arrays", "zip",         2, 2, TYPE_LIST,    "listA, listB", "Pairs elements from two lists" },
    { "arrays", "chunk",       2, 2, TYPE_LIST,    "list, size", "Splits into sub-lists of given size" },
    { "arrays", "every",       2, 2, TYPE_BOOL,    "list, fn", "True if fn is true for all elements" },
    { "arrays", "some",        2, 2, TYPE_BOOL,    "list, fn", "True if fn is true for any element" },
    { "arrays", "unique",      1, 1, TYPE_LIST,    "list", "Removes duplicate elements" },
    { "arrays", "diff",        2, 2, TYPE_LIST,    "listA, listB", "Elements in A not in B" },
    { "arrays", "intersect",   2, 2, TYPE_LIST,    "listA, listB", "Elements in both lists" },
    { "arrays", "clone",       1, 1, TYPE_LIST,    "list", "Shallow copy of the list" },
    { "arrays", "sum",         1, 1, TYPE_UNKNOWN,  "list", "Sum of all numeric elements" },
    { "arrays", "min",         1, 1, TYPE_UNKNOWN,  "list", "Minimum numeric element" },
    { "arrays", "max",         1, 1, TYPE_UNKNOWN,  "list", "Maximum numeric element" },

    /* ---- strings (24) ---- */
    { "strings", "len",          1, 1, TYPE_INT,    "str", "Returns the length of a string" },
    { "strings", "upper",        1, 1, TYPE_STRING, "str", "Converts to uppercase" },
    { "strings", "lower",        1, 1, TYPE_STRING, "str", "Converts to lowercase" },
    { "strings", "capitalize",   1, 1, TYPE_STRING, "str", "Capitalizes the first character" },
    { "strings", "trim",         1, 1, TYPE_STRING, "str", "Removes leading and trailing whitespace" },
    { "strings", "trimStart",    1, 1, TYPE_STRING, "str", "Removes leading whitespace" },
    { "strings", "trimEnd",      1, 1, TYPE_STRING, "str", "Removes trailing whitespace" },
    { "strings", "startsWith",   2, 2, TYPE_BOOL,   "str, prefix", "Whether str starts with prefix" },
    { "strings", "endsWith",     2, 2, TYPE_BOOL,   "str, suffix", "Whether str ends with suffix" },
    { "strings", "contains",     2, 2, TYPE_BOOL,   "str, substr", "Whether str contains substr" },
    { "strings", "indexOf",      2, 2, TYPE_INT,    "str, substr", "Index of first occurrence, or -1" },
    { "strings", "lastIndexOf",  2, 2, TYPE_INT,    "str, substr", "Index of last occurrence, or -1" },
    { "strings", "count",        2, 2, TYPE_INT,    "str, substr", "Number of occurrences of substr" },
    { "strings", "replace",      3, 3, TYPE_STRING, "str, old, new", "Replaces first occurrence" },
    { "strings", "replaceAll",   3, 3, TYPE_STRING, "str, old, new", "Replaces all occurrences" },
    { "strings", "split",        2, 2, TYPE_LIST,   "str, separator", "Splits string by separator" },
    { "strings", "join",         2, 2, TYPE_STRING, "list, separator", "Joins list elements with separator" },
    { "strings", "repeat",       2, 2, TYPE_STRING, "str, n", "Repeats string n times" },
    { "strings", "charAt",       2, 2, TYPE_STRING, "str, index", "Character at index" },
    { "strings", "slice",        2, 3, TYPE_STRING, "str, start, end?", "Substring from start to end" },
    { "strings", "reverse",      1, 1, TYPE_STRING, "str", "Reverses the string" },
    { "strings", "padStart",     2, 3, TYPE_STRING, "str, length, fill?", "Pads start to target length" },
    { "strings", "padEnd",       2, 3, TYPE_STRING, "str, length, fill?", "Pads end to target length" },
    { "strings", "chars",        1, 1, TYPE_LIST,   "str", "Splits into list of characters" },

    /* ---- math (88) ---- */
    { "math", "abs",            1, 1, TYPE_UNKNOWN, "x", "Absolute value" },
    { "math", "sign",           1, 1, TYPE_INT,     "x", "Returns -1, 0, or 1" },
    { "math", "max",            2, 2, TYPE_UNKNOWN, "a, b", "Larger of two numbers" },
    { "math", "min",            2, 2, TYPE_UNKNOWN, "a, b", "Smaller of two numbers" },
    { "math", "clamp",          3, 3, TYPE_UNKNOWN, "x, lo, hi", "Constrains x between lo and hi" },
    { "math", "lerp",           3, 3, TYPE_FLOAT,   "a, b, t", "Linear interpolation" },
    { "math", "map",            5, 5, TYPE_FLOAT,   "x, inMin, inMax, outMin, outMax", "Maps x from one range to another" },
    { "math", "floor",          1, 1, TYPE_INT,     "x", "Rounds down" },
    { "math", "ceil",           1, 1, TYPE_INT,     "x", "Rounds up" },
    { "math", "round",          1, 1, TYPE_INT,     "x", "Rounds to nearest integer" },
    { "math", "trunc",          1, 1, TYPE_INT,     "x", "Truncates toward zero" },
    { "math", "fract",          1, 1, TYPE_FLOAT,   "x", "Fractional part" },
    { "math", "roundTo",        2, 2, TYPE_FLOAT,   "x, decimals", "Rounds to N decimal places" },
    { "math", "pow",            2, 2, TYPE_FLOAT,   "base, exp", "Raises base to exp" },
    { "math", "sqrt",           1, 1, TYPE_FLOAT,   "x", "Square root" },
    { "math", "cbrt",           1, 1, TYPE_FLOAT,   "x", "Cube root" },
    { "math", "nroot",          2, 2, TYPE_FLOAT,   "x, n", "Nth root of x" },
    { "math", "exp",            1, 1, TYPE_FLOAT,   "x", "e raised to x" },
    { "math", "exp2",           1, 1, TYPE_FLOAT,   "x", "2 raised to x" },
    { "math", "log",            1, 1, TYPE_FLOAT,   "x", "Natural logarithm" },
    { "math", "log2",           1, 1, TYPE_FLOAT,   "x", "Base-2 logarithm" },
    { "math", "log10",          1, 1, TYPE_FLOAT,   "x", "Base-10 logarithm" },
    { "math", "logBase",        2, 2, TYPE_FLOAT,   "x, base", "Logarithm of x in given base" },
    { "math", "hypot",          2, 2, TYPE_FLOAT,   "x, y", "Hypotenuse: sqrt(x^2 + y^2)" },
    { "math", "sin",            1, 1, TYPE_FLOAT,   "x", "Sine (radians)" },
    { "math", "cos",            1, 1, TYPE_FLOAT,   "x", "Cosine (radians)" },
    { "math", "tan",            1, 1, TYPE_FLOAT,   "x", "Tangent (radians)" },
    { "math", "asin",           1, 1, TYPE_FLOAT,   "x", "Arcsine" },
    { "math", "acos",           1, 1, TYPE_FLOAT,   "x", "Arccosine" },
    { "math", "atan",           1, 1, TYPE_FLOAT,   "x", "Arctangent" },
    { "math", "atan2",          2, 2, TYPE_FLOAT,   "y, x", "Two-argument arctangent" },
    { "math", "toRadians",      1, 1, TYPE_FLOAT,   "degrees", "Converts degrees to radians" },
    { "math", "toDegrees",      1, 1, TYPE_FLOAT,   "radians", "Converts radians to degrees" },
    { "math", "sinh",           1, 1, TYPE_FLOAT,   "x", "Hyperbolic sine" },
    { "math", "cosh",           1, 1, TYPE_FLOAT,   "x", "Hyperbolic cosine" },
    { "math", "tanh",           1, 1, TYPE_FLOAT,   "x", "Hyperbolic tangent" },
    { "math", "asinh",          1, 1, TYPE_FLOAT,   "x", "Inverse hyperbolic sine" },
    { "math", "acosh",          1, 1, TYPE_FLOAT,   "x", "Inverse hyperbolic cosine" },
    { "math", "atanh",          1, 1, TYPE_FLOAT,   "x", "Inverse hyperbolic tangent" },
    { "math", "mod",            2, 2, TYPE_UNKNOWN, "a, b", "Euclidean remainder" },
    { "math", "div",            2, 2, TYPE_INT,     "a, b", "Floor division" },
    { "math", "divmod",         2, 2, TYPE_LIST,    "a, b", "Floor division and remainder as list" },
    { "math", "fmod",           2, 2, TYPE_FLOAT,   "a, b", "Floating-point remainder" },
    { "math", "isNaN",          1, 1, TYPE_BOOL,    "x", "Whether x is NaN" },
    { "math", "isInf",          1, 1, TYPE_BOOL,    "x", "Whether x is infinite" },
    { "math", "isFinite",       1, 1, TYPE_BOOL,    "x", "Whether x is finite" },
    { "math", "isEven",         1, 1, TYPE_BOOL,    "x", "Whether integer is even" },
    { "math", "isOdd",          1, 1, TYPE_BOOL,    "x", "Whether integer is odd" },
    { "math", "isPrime",        1, 1, TYPE_BOOL,    "x", "Whether integer is prime" },
    { "math", "approxEqual",    2, 3, TYPE_BOOL,    "a, b, epsilon?", "Whether |a-b| <= epsilon" },
    { "math", "factorial",      1, 1, TYPE_INT,     "n", "Factorial of n" },
    { "math", "gcd",            2, 2, TYPE_INT,     "a, b", "Greatest common divisor" },
    { "math", "lcm",            2, 2, TYPE_INT,     "a, b", "Least common multiple" },
    { "math", "fib",            1, 1, TYPE_INT,     "n", "Nth Fibonacci number" },
    { "math", "comb",           2, 2, TYPE_INT,     "n, k", "Binomial coefficient C(n,k)" },
    { "math", "perm",           2, 2, TYPE_INT,     "n, k", "Permutations P(n,k)" },
    { "math", "sum",            1, 1, TYPE_UNKNOWN, "list", "Sum of all elements" },
    { "math", "product",        1, 1, TYPE_UNKNOWN, "list", "Product of all elements" },
    { "math", "mean",           1, 1, TYPE_FLOAT,   "list", "Arithmetic mean" },
    { "math", "median",         1, 1, TYPE_FLOAT,   "list", "Median value" },
    { "math", "mode",           1, 1, TYPE_UNKNOWN, "list", "Most frequent element" },
    { "math", "variance",       1, 1, TYPE_FLOAT,   "list", "Population variance" },
    { "math", "stddev",         1, 1, TYPE_FLOAT,   "list", "Population standard deviation" },
    { "math", "maxList",        1, 1, TYPE_UNKNOWN, "list", "Maximum element in list" },
    { "math", "minList",        1, 1, TYPE_UNKNOWN, "list", "Minimum element in list" },
    { "math", "random",         0, 0, TYPE_FLOAT,   "", "Random float in [0, 1)" },
    { "math", "randomInt",      2, 2, TYPE_INT,     "min, max", "Random integer in [min, max]" },
    { "math", "randomFloat",    2, 2, TYPE_FLOAT,   "min, max", "Random float in [min, max)" },
    { "math", "randomSeed",     1, 1, TYPE_NULL,    "seed", "Sets the random seed" },
    { "math", "shuffle",        1, 1, TYPE_LIST,    "list", "Returns a shuffled copy" },
    { "math", "choice",         1, 1, TYPE_UNKNOWN, "list", "Random element from list" },
    { "math", "sample",         2, 2, TYPE_LIST,    "list, n", "Random n unique elements" },
    { "math", "toBin",          1, 1, TYPE_STRING,  "n", "Integer to binary string" },
    { "math", "toOct",          1, 1, TYPE_STRING,  "n", "Integer to octal string" },
    { "math", "toHex",          1, 1, TYPE_STRING,  "n", "Integer to hex string" },
    { "math", "fromBin",        1, 1, TYPE_INT,     "str", "Binary string to integer" },
    { "math", "fromOct",        1, 1, TYPE_INT,     "str", "Octal string to integer" },
    { "math", "fromHex",        1, 1, TYPE_INT,     "str", "Hex string to integer" },
    { "math", "bitAnd",         2, 2, TYPE_INT,     "a, b", "Bitwise AND" },
    { "math", "bitOr",          2, 2, TYPE_INT,     "a, b", "Bitwise OR" },
    { "math", "bitXor",         2, 2, TYPE_INT,     "a, b", "Bitwise XOR" },
    { "math", "bitNot",         1, 1, TYPE_INT,     "a", "Bitwise NOT" },
    { "math", "bitShiftL",      2, 2, TYPE_INT,     "a, n", "Left shift by n bits" },
    { "math", "bitShiftR",      2, 2, TYPE_INT,     "a, n", "Right shift by n bits" },
    { "math", "popcount",       1, 1, TYPE_INT,     "n", "Number of set bits" },
    { "math", "dist2D",         4, 4, TYPE_FLOAT,   "x1, y1, x2, y2", "Euclidean distance in 2D" },
    { "math", "dist3D",         6, 6, TYPE_FLOAT,   "x1, y1, z1, x2, y2, z2", "Euclidean distance in 3D" },
    { "math", "manhattan",      4, 4, TYPE_FLOAT,   "x1, y1, x2, y2", "Manhattan distance in 2D" },

    /* ---- crypto (15) ---- */
    { "crypto", "md5",                1, 1, TYPE_STRING, "data", "Compute MD5 hash of data" },
    { "crypto", "sha1",               1, 1, TYPE_STRING, "data", "Compute SHA-1 hash of data" },
    { "crypto", "sha256",             1, 1, TYPE_STRING, "data", "Compute SHA-256 hash of data" },
    { "crypto", "sha512",             1, 1, TYPE_STRING, "data", "Compute SHA-512 hash of data" },
    { "crypto", "hmac",               3, 3, TYPE_STRING, "algorithm, key, data", "Compute HMAC using the given algorithm" },
    { "crypto", "base64Encode",       1, 1, TYPE_STRING, "data", "Encode data to Base64 string" },
    { "crypto", "base64Decode",       1, 1, TYPE_STRING, "encoded", "Decode a Base64 string" },
    { "crypto", "hexEncode",          1, 1, TYPE_STRING, "data", "Encode data to hexadecimal string" },
    { "crypto", "hexDecode",          1, 1, TYPE_STRING, "hex", "Decode a hexadecimal string" },
    { "crypto", "randomBytes",        1, 1, TYPE_STRING, "n", "Generate n random bytes" },
    { "crypto", "randomInt",          2, 2, TYPE_INT, "min, max", "Generate a random integer in [min, max]" },
    { "crypto", "uuid",              0, 0, TYPE_STRING, "", "Generate a UUID v4 string" },
    { "crypto", "constantTimeEqual",  2, 2, TYPE_BOOL, "a, b", "Constant-time string comparison" },
    { "crypto", "pbkdf2",             4, 5, TYPE_STRING, "password, salt, iterations, keyLength, algorithm?", "Derive key using PBKDF2" },
    { "crypto", "crc32",              1, 1, TYPE_INT, "data", "Compute CRC-32 checksum" },

    /* ---- csv (8) ---- */
    { "csv", "parse",               1, 2, TYPE_LIST, "str, opts?", "Parse CSV string into list of rows" },
    { "csv", "parseWithHeader",     1, 2, TYPE_LIST, "str, opts?", "Parse CSV with first row as header" },
    { "csv", "stringify",           1, 2, TYPE_STRING, "rows, opts?", "Convert rows to CSV string" },
    { "csv", "stringifyWithHeader", 1, 2, TYPE_STRING, "rows, opts?", "Convert rows to CSV with header" },
    { "csv", "readFile",            1, 2, TYPE_LIST, "path, opts?", "Read and parse a CSV file" },
    { "csv", "writeFile",           2, 3, TYPE_BOOL, "path, rows, opts?", "Write rows to a CSV file" },
    { "csv", "headers",             1, 2, TYPE_LIST, "str, opts?", "Extract headers from CSV string" },
    { "csv", "count",               1, 2, TYPE_INT, "str, opts?", "Count rows in CSV string" },

    /* ---- date (25) ---- */
    { "date", "now",         0, 0, TYPE_INT, "", "Current Unix timestamp in seconds" },
    { "date", "nowMs",       0, 0, TYPE_INT, "", "Current Unix timestamp in milliseconds" },
    { "date", "today",       0, 0, TYPE_STRING, "", "Current date as YYYY-MM-DD string" },
    { "date", "clock",       0, 0, TYPE_STRING, "", "Current time as HH:MM:SS string" },
    { "date", "year",        0, 1, TYPE_INT, "timestamp?", "Get year from timestamp or now" },
    { "date", "month",       0, 1, TYPE_INT, "timestamp?", "Get month (1-12) from timestamp or now" },
    { "date", "day",         0, 1, TYPE_INT, "timestamp?", "Get day of month from timestamp or now" },
    { "date", "hour",        0, 1, TYPE_INT, "timestamp?", "Get hour (0-23) from timestamp or now" },
    { "date", "minute",      0, 1, TYPE_INT, "timestamp?", "Get minute (0-59) from timestamp or now" },
    { "date", "second",      0, 1, TYPE_INT, "timestamp?", "Get second (0-59) from timestamp or now" },
    { "date", "weekday",     0, 1, TYPE_INT, "timestamp?", "Get weekday (0=Sun) from timestamp or now" },
    { "date", "yearday",     0, 1, TYPE_INT, "timestamp?", "Get day of year (1-366)" },
    { "date", "make",        3, 6, TYPE_INT, "year, month, day, hour?, minute?, second?", "Create timestamp from components" },
    { "date", "format",      2, 2, TYPE_STRING, "timestamp, pattern", "Format timestamp using pattern" },
    { "date", "parse",       2, 2, TYPE_INT, "dateString, pattern", "Parse date string into timestamp" },
    { "date", "addSeconds",  2, 2, TYPE_INT, "timestamp, n", "Add n seconds to timestamp" },
    { "date", "addMinutes",  2, 2, TYPE_INT, "timestamp, n", "Add n minutes to timestamp" },
    { "date", "addHours",    2, 2, TYPE_INT, "timestamp, n", "Add n hours to timestamp" },
    { "date", "addDays",     2, 2, TYPE_INT, "timestamp, n", "Add n days to timestamp" },
    { "date", "diff",        2, 2, TYPE_INT, "timestamp1, timestamp2", "Difference in seconds between timestamps" },
    { "date", "diffDays",    2, 2, TYPE_INT, "timestamp1, timestamp2", "Difference in days between timestamps" },
    { "date", "isLeapYear",  1, 1, TYPE_BOOL, "year", "Check if year is a leap year" },
    { "date", "daysInMonth", 2, 2, TYPE_INT, "year, month", "Number of days in given month" },
    { "date", "toUTC",       1, 1, TYPE_INT, "timestamp", "Convert local timestamp to UTC" },
    { "date", "toLocal",     1, 1, TYPE_INT, "timestamp", "Convert UTC timestamp to local" },

    /* ---- debug (21) ---- */
    { "debug", "inspect",        1, 1, TYPE_STRING, "value", "Return detailed string representation of value" },
    { "debug", "dump",           1, -1, TYPE_NULL, "...values", "Print values to stderr for debugging" },
    { "debug", "keys",           1, 1, TYPE_LIST, "object", "List keys of an object" },
    { "debug", "values",         1, 1, TYPE_LIST, "object", "List values of an object" },
    { "debug", "size",           1, 1, TYPE_INT, "value", "Get the size/length of a value" },
    { "debug", "timerStart",     0, 1, TYPE_STRING, "label?", "Start a named timer" },
    { "debug", "timerStop",      0, 1, TYPE_FLOAT, "label?", "Stop a named timer, return elapsed seconds" },
    { "debug", "elapsed",        0, 1, TYPE_FLOAT, "label?", "Get elapsed time without stopping timer" },
    { "debug", "sleep",          1, 1, TYPE_NULL, "ms", "Sleep for given milliseconds" },
    { "debug", "log",            1, -1, TYPE_NULL, "level, ...args", "Log message with level" },
    { "debug", "info",           1, -1, TYPE_NULL, "...args", "Log info message" },
    { "debug", "warn",           1, -1, TYPE_NULL, "...args", "Log warning message" },
    { "debug", "error",          1, -1, TYPE_NULL, "...args", "Log error message" },
    { "debug", "trace",          1, -1, TYPE_NULL, "...args", "Log trace message" },
    { "debug", "setLevel",       1, 1, TYPE_NULL, "level", "Set minimum log level" },
    { "debug", "snapshot",       2, 2, TYPE_NULL, "label, value", "Save a named snapshot of a value" },
    { "debug", "snapshots",      0, 0, TYPE_LIST, "", "Get all saved snapshots" },
    { "debug", "clearSnapshots", 0, 0, TYPE_NULL, "", "Clear all saved snapshots" },
    { "debug", "count",          0, 1, TYPE_INT, "label?", "Increment and return a named counter" },
    { "debug", "countGet",       0, 1, TYPE_INT, "label?", "Get current value of a named counter" },
    { "debug", "countReset",     0, 1, TYPE_NULL, "label?", "Reset a named counter to zero" },

    /* ---- http (17) ---- */
    { "http", "get",          1, 2, TYPE_OBJECT, "url, headers?", "Perform HTTP GET request" },
    { "http", "post",         2, 3, TYPE_OBJECT, "url, body, headers?", "Perform HTTP POST request" },
    { "http", "put",          2, 3, TYPE_OBJECT, "url, body, headers?", "Perform HTTP PUT request" },
    { "http", "patch",        2, 3, TYPE_OBJECT, "url, body, headers?", "Perform HTTP PATCH request" },
    { "http", "delete",       1, 2, TYPE_OBJECT, "url, headers?", "Perform HTTP DELETE request" },
    { "http", "head",         1, 2, TYPE_OBJECT, "url, headers?", "Perform HTTP HEAD request" },
    { "http", "setTimeout",   1, 1, TYPE_NULL, "ms", "Set request timeout in milliseconds" },
    { "http", "setBaseURL",   1, 1, TYPE_NULL, "url", "Set base URL for all requests" },
    { "http", "setHeader",    2, 2, TYPE_NULL, "key, value", "Set a default header" },
    { "http", "clearHeaders", 0, 0, TYPE_NULL, "", "Clear all default headers" },
    { "http", "urlEncode",    1, 1, TYPE_STRING, "string", "URL-encode a string" },
    { "http", "urlDecode",    1, 1, TYPE_STRING, "string", "URL-decode a string" },
    { "http", "buildURL",     2, 2, TYPE_STRING, "base, params", "Build URL with query parameters" },
    { "http", "parseURL",     1, 1, TYPE_OBJECT, "url", "Parse URL into components" },
    { "http", "parseQuery",   1, 1, TYPE_OBJECT, "queryString", "Parse query string into object" },
    { "http", "jsonEncode",   1, 1, TYPE_STRING, "value", "Encode value as JSON string" },
    { "http", "jsonDecode",   1, 1, TYPE_UNKNOWN, "string", "Decode JSON string into value" },

    /* ---- io (27) ---- */
    { "io", "readFile",   1, 1, TYPE_UNKNOWN, "path", "Read entire file as string" },
    { "io", "readLines",  1, 1, TYPE_UNKNOWN, "path", "Read file as list of lines" },
    { "io", "readBytes",  1, 1, TYPE_UNKNOWN, "path", "Read file as list of bytes" },
    { "io", "writeFile",  2, 2, TYPE_BOOL, "path, content", "Write string to file" },
    { "io", "appendFile", 2, 2, TYPE_BOOL, "path, content", "Append string to file" },
    { "io", "writeLines", 2, 2, TYPE_BOOL, "path, lines", "Write list of lines to file" },
    { "io", "writeBytes", 2, 2, TYPE_BOOL, "path, bytes", "Write list of bytes to file" },
    { "io", "exists",     1, 1, TYPE_BOOL, "path", "Check if path exists" },
    { "io", "isFile",     1, 1, TYPE_BOOL, "path", "Check if path is a file" },
    { "io", "isDir",      1, 1, TYPE_BOOL, "path", "Check if path is a directory" },
    { "io", "fileSize",   1, 1, TYPE_INT, "path", "Get file size in bytes" },
    { "io", "stat",       1, 1, TYPE_UNKNOWN, "path", "Get file metadata object" },
    { "io", "rename",     2, 2, TYPE_BOOL, "oldPath, newPath", "Rename or move a file" },
    { "io", "copy",       2, 2, TYPE_BOOL, "src, dst", "Copy a file" },
    { "io", "remove",     1, 1, TYPE_BOOL, "path", "Remove a file" },
    { "io", "mkdir",      1, 1, TYPE_BOOL, "path", "Create a directory" },
    { "io", "rmdir",      1, 1, TYPE_BOOL, "path", "Remove a directory" },
    { "io", "listDir",    1, 1, TYPE_UNKNOWN, "path", "List directory contents" },
    { "io", "glob",       1, 1, TYPE_LIST, "pattern", "Find files matching glob pattern" },
    { "io", "absPath",    1, 1, TYPE_STRING, "path", "Get absolute path" },
    { "io", "baseName",   1, 1, TYPE_STRING, "path", "Get base name of path" },
    { "io", "dirName",    1, 1, TYPE_STRING, "path", "Get directory name of path" },
    { "io", "extension",  1, 1, TYPE_STRING, "path", "Get file extension" },
    { "io", "join",       1, -1, TYPE_STRING, "...parts", "Join path components" },
    { "io", "input",      0, 1, TYPE_STRING, "prompt?", "Read line from stdin" },
    { "io", "tempDir",    0, 0, TYPE_STRING, "", "Get temporary directory path" },
    { "io", "tempFile",   0, 1, TYPE_STRING, "prefix?", "Create a temporary file" },

    /* ---- json ---- */
    { "json", "parse",      1, 1, TYPE_UNKNOWN, "str", "Parse JSON string into value" },
    { "json", "stringify",  1, 2, TYPE_STRING, "value, indent?", "Convert value to JSON string" },

    /* ---- objects (36) ---- */
    { "objects", "keys",        1, 1, TYPE_LIST, "obj", "Get list of object keys" },
    { "objects", "values",      1, 1, TYPE_LIST, "obj", "Get list of object values" },
    { "objects", "entries",     1, 1, TYPE_LIST, "obj", "Get list of [key, value] pairs" },
    { "objects", "len",         1, 1, TYPE_INT, "obj", "Get number of keys in object" },
    { "objects", "has",         2, 2, TYPE_BOOL, "obj, key", "Check if object has key" },
    { "objects", "get",         2, 3, TYPE_UNKNOWN, "obj, key, default?", "Get value by key with optional default" },
    { "objects", "isEmpty",     1, 1, TYPE_BOOL, "obj", "Check if object has no keys" },
    { "objects", "set",         3, 3, TYPE_OBJECT, "obj, key, value", "Set key-value pair in object" },
    { "objects", "remove",      2, 2, TYPE_OBJECT, "obj, key", "Remove key from object" },
    { "objects", "clear",       1, 1, TYPE_OBJECT, "obj", "Remove all keys from object" },
    { "objects", "merge",       2, 2, TYPE_OBJECT, "a, b", "Merge two objects" },
    { "objects", "pick",        2, 2, TYPE_OBJECT, "obj, keys", "Pick specified keys from object" },
    { "objects", "omit",        2, 2, TYPE_OBJECT, "obj, keys", "Omit specified keys from object" },
    { "objects", "map",         2, 2, TYPE_OBJECT, "obj, fn", "Map over object values" },
    { "objects", "filter",      2, 2, TYPE_OBJECT, "obj, fn", "Filter object entries by predicate" },
    { "objects", "forEach",     2, 2, TYPE_NULL, "obj, fn", "Iterate over object entries" },
    { "objects", "reduce",      3, 3, TYPE_UNKNOWN, "obj, fn, initial", "Reduce object to single value" },
    { "objects", "mapKeys",     2, 2, TYPE_OBJECT, "obj, fn", "Map over object keys" },
    { "objects", "fromEntries", 1, 1, TYPE_OBJECT, "entries", "Create object from [key, value] pairs" },
    { "objects", "toList",      1, 1, TYPE_LIST, "obj", "Convert object to list of entries" },
    { "objects", "toString",    1, 1, TYPE_STRING, "obj", "Convert object to string representation" },
    { "objects", "equals",      2, 2, TYPE_BOOL, "a, b", "Check deep equality of two objects" },
    { "objects", "contains",    2, 2, TYPE_BOOL, "obj, value", "Check if object contains value" },
    { "objects", "isObject",    1, 1, TYPE_BOOL, "value", "Check if value is an object" },
    { "objects", "copy",        1, 1, TYPE_OBJECT, "obj", "Shallow copy of object" },
    { "objects", "deepCopy",    1, 1, TYPE_OBJECT, "obj", "Deep copy of object" },
    { "objects", "find",        2, 2, TYPE_UNKNOWN, "obj, fn", "Find first entry matching predicate" },
    { "objects", "every",       2, 2, TYPE_BOOL, "obj, fn", "Check if all entries match predicate" },
    { "objects", "some",        2, 2, TYPE_BOOL, "obj, fn", "Check if any entry matches predicate" },
    { "objects", "count",       2, 2, TYPE_INT, "obj, fn", "Count entries matching predicate" },
    { "objects", "freeze",      1, 1, TYPE_OBJECT, "obj", "Freeze object (make immutable)" },
    { "objects", "assign",      1, -1, TYPE_OBJECT, "target, ...sources", "Assign properties from sources to target" },
    { "objects", "defaults",    2, 2, TYPE_OBJECT, "obj, defaults", "Fill missing keys from defaults" },
    { "objects", "invert",      1, 1, TYPE_OBJECT, "obj", "Swap keys and values" },
    { "objects", "groupBy",     2, 2, TYPE_OBJECT, "list, fn", "Group list items by function result" },
    { "objects", "zip",         2, 2, TYPE_OBJECT, "keys, values", "Create object from parallel lists" },

    /* ---- path (24) ---- */
    { "path", "basename",     1, 1, TYPE_STRING, "path", "Get last component of path" },
    { "path", "dirname",      1, 1, TYPE_STRING, "path", "Get directory part of path" },
    { "path", "extname",      1, 1, TYPE_STRING, "path", "Get file extension including dot" },
    { "path", "stem",         1, 1, TYPE_STRING, "path", "Get filename without extension" },
    { "path", "parse",        1, 1, TYPE_OBJECT, "path", "Parse path into components object" },
    { "path", "format",       1, 1, TYPE_STRING, "obj", "Format components object into path string" },
    { "path", "segments",     1, 1, TYPE_LIST, "path", "Split path into list of segments" },
    { "path", "join",         1, -1, TYPE_STRING, "...parts", "Join path segments" },
    { "path", "normalize",    1, 1, TYPE_STRING, "path", "Normalize path (resolve . and ..)" },
    { "path", "resolve",      1, -1, TYPE_STRING, "...parts", "Resolve path segments to absolute path" },
    { "path", "relative",     2, 2, TYPE_STRING, "from, to", "Compute relative path from one to another" },
    { "path", "isAbsolute",   1, 1, TYPE_BOOL, "path", "Check if path is absolute" },
    { "path", "isRelative",   1, 1, TYPE_BOOL, "path", "Check if path is relative" },
    { "path", "hasExt",       1, 2, TYPE_BOOL, "path, ext?", "Check if path has given extension" },
    { "path", "changeExt",    2, 2, TYPE_STRING, "path, ext", "Change file extension" },
    { "path", "removeExt",    1, 1, TYPE_STRING, "path", "Remove file extension" },
    { "path", "expand",       1, 1, TYPE_STRING, "path", "Expand ~ to home directory" },
    { "path", "addSep",       1, 1, TYPE_STRING, "path", "Ensure path ends with separator" },
    { "path", "removeSep",    1, 1, TYPE_STRING, "path", "Remove trailing separator" },
    { "path", "cwd",          0, 0, TYPE_STRING, "", "Get current working directory" },
    { "path", "home",         0, 0, TYPE_STRING, "", "Get home directory path" },
    { "path", "commonPrefix", 1, -1, TYPE_STRING, "...paths", "Find longest common path prefix" },
    { "path", "glob",         2, 2, TYPE_BOOL, "path, pattern", "Match path against glob pattern" },
    { "path", "tempDir",      0, 0, TYPE_STRING, "", "Get temporary directory path" },

    /* ---- regex (11) ---- */
    { "regex", "test",       2, 2, TYPE_BOOL, "str, pattern", "Test if pattern matches string" },
    { "regex", "find",       2, 2, TYPE_UNKNOWN, "str, pattern", "Find first match in string" },
    { "regex", "findAll",    2, 2, TYPE_LIST, "str, pattern", "Find all matches in string" },
    { "regex", "findIndex",  2, 2, TYPE_INT, "str, pattern", "Find index of first match" },
    { "regex", "findGroups", 2, 2, TYPE_UNKNOWN, "str, pattern", "Find first match with capture groups" },
    { "regex", "replace",    3, 3, TYPE_STRING, "str, pattern, replacement", "Replace first match" },
    { "regex", "replaceAll", 3, 3, TYPE_STRING, "str, pattern, replacement", "Replace all matches" },
    { "regex", "split",      2, 2, TYPE_LIST, "str, pattern", "Split string by pattern" },
    { "regex", "isMatch",    2, 2, TYPE_BOOL, "str, pattern", "Check if pattern matches entire string" },
    { "regex", "count",      2, 2, TYPE_INT, "str, pattern", "Count number of matches" },
    { "regex", "escape",     1, 1, TYPE_STRING, "str", "Escape special regex characters" },

    /* ---- runtime (12) ---- */
    { "runtime", "type",     1, 1, TYPE_STRING, "value", "Get type name of value" },
    { "runtime", "version",  0, 0, TYPE_STRING, "", "Get FigC version string" },
    { "runtime", "platform", 0, 0, TYPE_STRING, "", "Get OS platform name" },
    { "runtime", "arch",     0, 0, TYPE_STRING, "", "Get CPU architecture" },
    { "runtime", "exit",     0, 1, TYPE_UNKNOWN, "code?", "Exit process with optional code" },
    { "runtime", "env",      1, 1, TYPE_UNKNOWN, "key", "Get environment variable" },
    { "runtime", "setEnv",   2, 2, TYPE_NULL, "key, value", "Set environment variable" },
    { "runtime", "pid",      0, 0, TYPE_INT, "", "Get current process ID" },
    { "runtime", "cwd",      0, 0, TYPE_STRING, "", "Get current working directory" },
    { "runtime", "hostname", 0, 0, TYPE_STRING, "", "Get system hostname" },
    { "runtime", "clock",    0, 0, TYPE_FLOAT, "", "Get high-resolution clock in seconds" },
    { "runtime", "sleep",    1, 1, TYPE_NULL, "ms", "Sleep for given milliseconds" },

    /* ---- system (16) ---- */
    { "system", "exec",     1, 1, TYPE_STRING, "cmd", "Execute command and return stdout" },
    { "system", "execAll",  1, 1, TYPE_OBJECT, "cmd", "Execute command and return {stdout, stderr, code}" },
    { "system", "which",    1, 1, TYPE_UNKNOWN, "cmd", "Find full path of command" },
    { "system", "user",     0, 0, TYPE_STRING, "", "Get current username" },
    { "system", "uid",      0, 0, TYPE_INT, "", "Get current user ID" },
    { "system", "gid",      0, 0, TYPE_INT, "", "Get current group ID" },
    { "system", "shell",    0, 0, TYPE_UNKNOWN, "", "Get current shell path" },
    { "system", "isRoot",   0, 0, TYPE_BOOL, "", "Check if running as root" },
    { "system", "cpuCount", 0, 0, TYPE_INT, "", "Get number of CPU cores" },
    { "system", "totalMem", 0, 0, TYPE_FLOAT, "", "Get total memory in GB" },
    { "system", "freeMem",  0, 0, TYPE_FLOAT, "", "Get free memory in GB" },
    { "system", "uptime",   0, 0, TYPE_INT, "", "Get system uptime in seconds" },
    { "system", "loadAvg",  0, 0, TYPE_LIST, "", "Get load averages [1, 5, 15 min]" },
    { "system", "locale",   0, 0, TYPE_STRING, "", "Get system locale" },
    { "system", "kill",     2, 2, TYPE_BOOL, "pid, signal", "Send signal to process" },
    { "system", "open",     1, 1, TYPE_BOOL, "target", "Open file or URL with default app" },

    /* ---- term (71) ---- */
    { "term", "startRaw",       0, 0, TYPE_NULL, "", "Enter raw terminal mode" },
    { "term", "stopRaw",        0, 0, TYPE_NULL, "", "Exit raw terminal mode" },
    { "term", "isRaw",          0, 0, TYPE_BOOL, "", "Check if terminal is in raw mode" },
    { "term", "write",          1, 1, TYPE_NULL, "str", "Write string to terminal" },
    { "term", "writeln",        1, 1, TYPE_NULL, "str", "Write string with newline" },
    { "term", "writeAt",        3, 3, TYPE_NULL, "col, row, str", "Write string at position" },
    { "term", "flush",          0, 0, TYPE_NULL, "", "Flush terminal output" },
    { "term", "refresh",        0, 0, TYPE_NULL, "", "Refresh terminal display" },
    { "term", "fg",             1, 1, TYPE_NULL, "color", "Set foreground color" },
    { "term", "bg",             1, 1, TYPE_NULL, "color", "Set background color" },
    { "term", "bold",           0, 0, TYPE_NULL, "", "Enable bold text" },
    { "term", "underline",      0, 0, TYPE_NULL, "", "Enable underline text" },
    { "term", "invert",         0, 0, TYPE_NULL, "", "Enable inverted colors" },
    { "term", "resetStyle",     0, 0, TYPE_NULL, "", "Reset all text styles" },
    { "term", "style",          2, -1, TYPE_STRING, "text, ...attrs", "Apply styles to text and return styled string" },
    { "term", "rgb",            4, 4, TYPE_STRING, "text, r, g, b", "Apply RGB foreground color to text" },
    { "term", "bgRgb",          4, 4, TYPE_STRING, "text, r, g, b", "Apply RGB background color to text" },
    { "term", "color256",       2, 2, TYPE_STRING, "text, code", "Apply 256-color foreground to text" },
    { "term", "bgColor256",     2, 2, TYPE_STRING, "text, code", "Apply 256-color background to text" },
    { "term", "strip",          1, 1, TYPE_STRING, "text", "Strip ANSI escape codes from text" },
    { "term", "move",           2, 2, TYPE_NULL, "row, col", "Move cursor to position" },
    { "term", "moveUp",         0, 1, TYPE_NULL, "n?", "Move cursor up n lines" },
    { "term", "moveDown",       0, 1, TYPE_NULL, "n?", "Move cursor down n lines" },
    { "term", "moveLeft",       0, 1, TYPE_NULL, "n?", "Move cursor left n columns" },
    { "term", "moveRight",      0, 1, TYPE_NULL, "n?", "Move cursor right n columns" },
    { "term", "moveToCol",      1, 1, TYPE_NULL, "col", "Move cursor to column" },
    { "term", "saveCursor",     0, 0, TYPE_NULL, "", "Save cursor position" },
    { "term", "restoreCursor",  0, 0, TYPE_NULL, "", "Restore saved cursor position" },
    { "term", "cursorPos",      0, 0, TYPE_OBJECT, "", "Get current cursor position {row, col}" },
    { "term", "hideCursor",     0, 0, TYPE_NULL, "", "Hide cursor" },
    { "term", "showCursor",     0, 0, TYPE_NULL, "", "Show cursor" },
    { "term", "clear",          0, 0, TYPE_NULL, "", "Clear entire screen" },
    { "term", "clearLine",      0, 0, TYPE_NULL, "", "Clear current line" },
    { "term", "clearDown",      0, 0, TYPE_NULL, "", "Clear from cursor to bottom" },
    { "term", "clearUp",        0, 0, TYPE_NULL, "", "Clear from cursor to top" },
    { "term", "clearLineRight", 0, 0, TYPE_NULL, "", "Clear from cursor to end of line" },
    { "term", "clearLineLeft",  0, 0, TYPE_NULL, "", "Clear from cursor to start of line" },
    { "term", "scrollUp",       0, 1, TYPE_NULL, "n?", "Scroll up n lines" },
    { "term", "scrollDown",     0, 1, TYPE_NULL, "n?", "Scroll down n lines" },
    { "term", "enterAltScreen", 0, 0, TYPE_NULL, "", "Enter alternate screen buffer" },
    { "term", "exitAltScreen",  0, 0, TYPE_NULL, "", "Exit alternate screen buffer" },
    { "term", "size",           0, 0, TYPE_OBJECT, "", "Get terminal size {rows, cols}" },
    { "term", "rows",           0, 0, TYPE_INT, "", "Get number of terminal rows" },
    { "term", "cols",           0, 0, TYPE_INT, "", "Get number of terminal columns" },
    { "term", "fillRow",        2, 2, TYPE_NULL, "row, char", "Fill entire row with character" },
    { "term", "fillCol",        4, 4, TYPE_NULL, "col, char, startRow, endRow", "Fill column range with character" },
    { "term", "fillRect",       5, 5, TYPE_NULL, "row, col, width, height, char", "Fill rectangle with character" },
    { "term", "box",            4, 4, TYPE_NULL, "row, col, width, height", "Draw a box outline" },
    { "term", "createBuffer",   2, 2, TYPE_OBJECT, "width, height", "Create off-screen buffer" },
    { "term", "drawBuffer",     3, 3, TYPE_NULL, "buffer, row, col", "Draw buffer to screen" },
    { "term", "readKey",        0, 0, TYPE_STRING, "", "Read a key (non-blocking)" },
    { "term", "readKeyBlocking",0, 0, TYPE_STRING, "", "Read a key (blocking)" },
    { "term", "pollKey",        0, 0, TYPE_UNKNOWN, "", "Poll for key press" },
    { "term", "keyPressed",     0, 0, TYPE_BOOL, "", "Check if a key was pressed" },
    { "term", "insertLines",    0, 1, TYPE_NULL, "n?", "Insert n lines at cursor" },
    { "term", "deleteLines",    0, 1, TYPE_NULL, "n?", "Delete n lines at cursor" },
    { "term", "insertChars",    0, 1, TYPE_NULL, "n?", "Insert n characters at cursor" },
    { "term", "deleteChars",    0, 1, TYPE_NULL, "n?", "Delete n characters at cursor" },
    { "term", "mouseEnable",    0, 0, TYPE_NULL, "", "Enable mouse event tracking" },
    { "term", "mouseDisable",   0, 0, TYPE_NULL, "", "Disable mouse event tracking" },
    { "term", "onKey",          1, 1, TYPE_NULL, "fn", "Register key event callback" },
    { "term", "onResize",       1, 1, TYPE_NULL, "fn", "Register resize event callback" },
    { "term", "sleep",          1, 1, TYPE_NULL, "ms", "Sleep for given milliseconds" },
    { "term", "now",            0, 0, TYPE_FLOAT, "", "Get high-resolution timestamp" },
    { "term", "frameLimit",     1, 1, TYPE_NULL, "fps", "Limit frame rate to fps" },
    { "term", "setTitle",       1, 1, TYPE_NULL, "title", "Set terminal window title" },
    { "term", "bell",           0, 0, TYPE_NULL, "", "Ring terminal bell" },
    { "term", "isatty",         0, 0, TYPE_BOOL, "", "Check if stdout is a terminal" },
    { "term", "supportsColor",     0, 0, TYPE_BOOL, "", "Check if terminal supports color" },
    { "term", "supportsTrueColor", 0, 0, TYPE_BOOL, "", "Check if terminal supports true color" },
    { "term", "envTerm",        0, 0, TYPE_STRING, "", "Get TERM environment variable" },

    /* ---- ffi ---- */
    { "ffi", "open",          1, 1, TYPE_UNKNOWN, "path", "Open shared library" },
    { "ffi", "close",         1, 1, TYPE_NULL, "lib", "Close shared library" },
    { "ffi", "symbol",        2, 2, TYPE_UNKNOWN, "lib, name", "Get symbol from library" },
    { "ffi", "dlerror",       0, 0, TYPE_UNKNOWN, "", "Get last dynamic linker error" },
    { "ffi", "func",          3, 4, TYPE_UNKNOWN, "lib, name, retType, argTypes?", "Create callable foreign function" },
    { "ffi", "alloc",         1, 1, TYPE_UNKNOWN, "size", "Allocate memory block" },
    { "ffi", "free",          1, 1, TYPE_NULL, "ptr", "Free allocated memory" },
    { "ffi", "offset",        2, 2, TYPE_UNKNOWN, "ptr, bytes", "Offset pointer by bytes" },
    { "ffi", "memcpy",        3, 3, TYPE_NULL, "dest, src, n", "Copy n bytes from src to dest" },
    { "ffi", "memset",        3, 3, TYPE_NULL, "ptr, value, n", "Set n bytes to value" },
    { "ffi", "write_int",     2, 2, TYPE_NULL, "ptr, value", "Write int at pointer" },
    { "ffi", "read_int",      1, 1, TYPE_INT, "ptr", "Read int from pointer" },
    { "ffi", "write_long",    2, 2, TYPE_NULL, "ptr, value", "Write long at pointer" },
    { "ffi", "read_long",     1, 1, TYPE_INT, "ptr", "Read long from pointer" },
    { "ffi", "write_double",  2, 2, TYPE_NULL, "ptr, value", "Write double at pointer" },
    { "ffi", "read_double",   1, 1, TYPE_FLOAT, "ptr", "Read double from pointer" },
    { "ffi", "write_float",   2, 2, TYPE_NULL, "ptr, value", "Write float at pointer" },
    { "ffi", "read_float",    1, 1, TYPE_FLOAT, "ptr", "Read float from pointer" },
    { "ffi", "write_byte",    2, 2, TYPE_NULL, "ptr, value", "Write byte at pointer" },
    { "ffi", "read_byte",     1, 1, TYPE_INT, "ptr", "Read byte from pointer" },
    { "ffi", "write_string",  2, 2, TYPE_NULL, "ptr, str", "Write string at pointer" },
    { "ffi", "read_string",   1, 1, TYPE_STRING, "ptr", "Read null-terminated string from pointer" },
    { "ffi", "write_ptr",     2, 2, TYPE_NULL, "ptr, targetPtr", "Write pointer at pointer" },
    { "ffi", "read_ptr",      1, 1, TYPE_UNKNOWN, "ptr", "Read pointer from pointer" },
    { "ffi", "int_array",     1, 1, TYPE_UNKNOWN, "list", "Create native int array from list" },
    { "ffi", "double_array",  1, 1, TYPE_UNKNOWN, "list", "Create native double array from list" },
    { "ffi", "float_array",   1, 1, TYPE_UNKNOWN, "list", "Create native float array from list" },
    { "ffi", "to_list",       3, 3, TYPE_LIST, "ptr, type, count", "Convert native array to list" },
    { "ffi", "defstruct",     1, 1, TYPE_UNKNOWN, "schema", "Define a struct layout" },
    { "ffi", "callback",      3, 3, TYPE_UNKNOWN, "retType, argTypes, fn", "Create native callback from function" },
    { "ffi", "free_callback", 1, 1, TYPE_NULL, "cb", "Free a native callback" },
    { "ffi", "sizeof_type",   1, 1, TYPE_INT, "typeName", "Get size of a native type in bytes" },
    { "ffi", "errno",         0, 0, TYPE_INT, "", "Get last errno value" },
    { "ffi", "nullptr",       0, 0, TYPE_UNKNOWN, "", "Get null pointer constant" },
    { "ffi", "addr_of",       1, 1, TYPE_UNKNOWN, "ptr", "Get address of pointer" },
    { "ffi", "is_null",       1, 1, TYPE_BOOL, "value", "Check if value is null pointer" },
    { "ffi", "string_to_ptr", 1, 1, TYPE_UNKNOWN, "str", "Convert string to native pointer" },
    { "ffi", "cast_int",      1, 1, TYPE_INT, "value", "Cast value to int" },
    { "ffi", "cast_double",   1, 1, TYPE_FLOAT, "value", "Cast value to double" },
    { "ffi", "cast_string",   1, 1, TYPE_STRING, "ptr", "Cast pointer to string" },

    /* ---- flex (21) ---- */
    { "flex", "scanner",          1, 1, TYPE_OBJECT, "src", "Create a character-level scanner" },
    { "flex", "lexer",            1, 1, TYPE_OBJECT, "src", "Create a tokenizer from source" },
    { "flex", "parser",           1, 1, TYPE_OBJECT, "lexer", "Create a Pratt parser from a lexer" },
    { "flex", "is_digit",         1, 1, TYPE_BOOL,   "ch", "Check if char is digit" },
    { "flex", "is_alpha",         1, 1, TYPE_BOOL,   "ch", "Check if char is letter" },
    { "flex", "is_alnum",         1, 1, TYPE_BOOL,   "ch", "Check if char is alphanumeric" },
    { "flex", "is_space",         1, 1, TYPE_BOOL,   "ch", "Check if char is whitespace" },
    { "flex", "is_upper",         1, 1, TYPE_BOOL,   "ch", "Check if char is uppercase" },
    { "flex", "is_lower",         1, 1, TYPE_BOOL,   "ch", "Check if char is lowercase" },
    { "flex", "is_hex",           1, 1, TYPE_BOOL,   "ch", "Check if char is hexadecimal" },
    { "flex", "is_punct",         1, 1, TYPE_BOOL,   "ch", "Check if char is punctuation" },
    { "flex", "is_newline",       1, 1, TYPE_BOOL,   "ch", "Check if char is newline" },
    { "flex", "char_code",        1, 1, TYPE_INT,    "ch", "Get char code of a character" },
    { "flex", "from_code",        1, 1, TYPE_STRING,  "code", "Create char from code" },
    { "flex", "token",            4, 5, TYPE_OBJECT, "type, value, line, col, pos?", "Create a token object" },
    { "flex", "error",            1, 3, TYPE_NULL,   "msg, line?, col?", "Raise an error" },
    { "flex", "error_unexpected", 1, 1, TYPE_NULL,   "token", "Raise unexpected token error" },
    { "flex", "error_expected",   2, 2, TYPE_NULL,   "expected, got", "Raise expected token error" },

    /* ---- sqlite (28) ---- */
    { "sqlite", "open",           1, 1, TYPE_UNKNOWN, "path", "Open SQLite database" },
    { "sqlite", "close",          1, 1, TYPE_NULL, "db", "Close database connection" },
    { "sqlite", "inMemory",       0, 0, TYPE_UNKNOWN, "", "Create in-memory database" },
    { "sqlite", "exec",           2, 2, TYPE_LIST, "db, sql", "Execute SQL and return all results" },
    { "sqlite", "query",          2, 3, TYPE_LIST, "db, sql, params?", "Query with optional parameters" },
    { "sqlite", "queryOne",       2, 3, TYPE_UNKNOWN, "db, sql, params?", "Query single row" },
    { "sqlite", "run",            2, 3, TYPE_OBJECT, "db, sql, params?", "Run SQL statement" },
    { "sqlite", "prepare",        2, 2, TYPE_UNKNOWN, "db, sql", "Prepare SQL statement" },
    { "sqlite", "bind",           2, 2, TYPE_BOOL, "stmt, params", "Bind parameters to statement" },
    { "sqlite", "step",           1, 1, TYPE_UNKNOWN, "stmt", "Step prepared statement" },
    { "sqlite", "finalize",       1, 1, TYPE_NULL, "stmt", "Finalize prepared statement" },
    { "sqlite", "reset",          1, 1, TYPE_NULL, "stmt", "Reset prepared statement" },
    { "sqlite", "begin",          1, 1, TYPE_BOOL, "db", "Begin transaction" },
    { "sqlite", "commit",         1, 1, TYPE_BOOL, "db", "Commit transaction" },
    { "sqlite", "rollback",       1, 1, TYPE_BOOL, "db", "Rollback transaction" },
    { "sqlite", "error",          1, 1, TYPE_STRING, "db", "Get last error message" },
    { "sqlite", "changes",        1, 1, TYPE_INT, "db", "Get number of changed rows" },
    { "sqlite", "lastId",         1, 1, TYPE_INT, "db", "Get last inserted row ID" },
    { "sqlite", "totalChanges",   1, 1, TYPE_INT, "db", "Get total changes since open" },
    { "sqlite", "version",        0, 0, TYPE_STRING, "", "Get SQLite version string" },
    { "sqlite", "isAutocommit",   1, 1, TYPE_BOOL, "db", "Check if in autocommit mode" },
    { "sqlite", "exists",         2, 3, TYPE_BOOL, "db, sql, params?", "Check if query returns rows" },
    { "sqlite", "tableExists",    2, 2, TYPE_BOOL, "db, name", "Check if table exists" },
    { "sqlite", "tables",         1, 1, TYPE_LIST, "db", "List all tables" },
    { "sqlite", "columns",        2, 2, TYPE_LIST, "db, table", "List columns of table" },
    { "sqlite", "count",          2, 2, TYPE_INT, "db, table", "Count rows in table" },
    { "sqlite", "backup",         2, 2, TYPE_BOOL, "db, path", "Backup database to file" },

    /* ---- socket (16) ---- */
    { "socket", "tcpConnect",      2, 2, TYPE_OBJECT, "host, port", "Connect to TCP server" },
    { "socket", "tcpServer",       2, 2, TYPE_OBJECT, "host, port", "Create TCP server" },
    { "socket", "accept",          1, 1, TYPE_OBJECT, "server", "Accept incoming connection" },
    { "socket", "udpOpen",         0, 0, TYPE_OBJECT, "", "Open UDP socket" },
    { "socket", "udpBind",         3, 3, TYPE_BOOL, "sock, host, port", "Bind UDP socket to address" },
    { "socket", "send",            2, 2, TYPE_INT, "sock, data", "Send data on socket" },
    { "socket", "recv",            1, 2, TYPE_STRING, "sock, size?", "Receive data from socket" },
    { "socket", "sendTo",          4, 4, TYPE_INT, "sock, data, host, port", "Send UDP data to address" },
    { "socket", "recvFrom",        1, 2, TYPE_OBJECT, "sock, size?", "Receive UDP data with sender info" },
    { "socket", "close",           1, 1, TYPE_NULL, "sock", "Close socket" },
    { "socket", "setTimeout",      2, 2, TYPE_BOOL, "sock, ms", "Set socket timeout" },
    { "socket", "setOption",       3, 3, TYPE_BOOL, "sock, opt, val", "Set socket option" },
    { "socket", "getAddress",      1, 1, TYPE_OBJECT, "sock", "Get local socket address" },
    { "socket", "getPeerAddress",  1, 1, TYPE_OBJECT, "sock", "Get remote peer address" },
    { "socket", "listen",          1, 2, TYPE_BOOL, "sock, backlog?", "Start listening for connections" },
    { "socket", "isConnected",     1, 1, TYPE_BOOL, "sock", "Check if socket is connected" },

    /* ---- figtest (23) ---- */
    { "figtest", "test",           2, 2, TYPE_NULL, "name, fn", "Define a test case" },
    { "figtest", "describe",       2, 2, TYPE_NULL, "name, fn", "Define a test suite" },
    { "figtest", "skip",           2, 2, TYPE_NULL, "name, fn", "Define a skipped test" },
    { "figtest", "only",           2, 2, TYPE_NULL, "name, fn", "Run only this test" },
    { "figtest", "assert",         1, 2, TYPE_NULL, "cond, msg?", "Assert condition is true" },
    { "figtest", "assertEq",       2, 3, TYPE_NULL, "a, b, msg?", "Assert two values are equal" },
    { "figtest", "assertNeq",      2, 3, TYPE_NULL, "a, b, msg?", "Assert two values are not equal" },
    { "figtest", "assertError",    1, 2, TYPE_NULL, "fn, msg?", "Assert function throws error" },
    { "figtest", "assertNoError",  1, 2, TYPE_NULL, "fn, msg?", "Assert function does not throw" },
    { "figtest", "assertNear",     3, 4, TYPE_NULL, "a, b, epsilon, msg?", "Assert values are approximately equal" },
    { "figtest", "assertContains", 2, 3, TYPE_NULL, "container, item, msg?", "Assert container includes item" },
    { "figtest", "assertType",     2, 3, TYPE_NULL, "value, typeName, msg?", "Assert value has expected type" },
    { "figtest", "assertLength",   2, 3, TYPE_NULL, "value, len, msg?", "Assert value has expected length" },
    { "figtest", "beforeEach",     1, 1, TYPE_NULL, "fn", "Run function before each test" },
    { "figtest", "afterEach",      1, 1, TYPE_NULL, "fn", "Run function after each test" },
    { "figtest", "beforeAll",      1, 1, TYPE_NULL, "fn", "Run function before all tests" },
    { "figtest", "afterAll",       1, 1, TYPE_NULL, "fn", "Run function after all tests" },
    { "figtest", "summary",        0, 0, TYPE_NULL, "", "Print test summary" },
    { "figtest", "reset",          0, 0, TYPE_NULL, "", "Reset test state" },
    { "figtest", "count",          0, 0, TYPE_INT, "", "Get total test count" },
    { "figtest", "passed",         0, 0, TYPE_INT, "", "Get passed test count" },
    { "figtest", "failed",         0, 0, TYPE_INT, "", "Get failed test count" },
    { "figtest", "skipped",        0, 0, TYPE_INT, "", "Get skipped test count" },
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
    { "flex", "VERSION",   TYPE_INT },
    { "flex", "EOF",       TYPE_STRING },
    { "system", "args",    TYPE_LIST },
};

#define MOD_PROP_COUNT (sizeof(mod_properties) / sizeof(mod_properties[0]))

/* ================================================================
**  Module Object Methods (builtin module fn() → object shape)
** ================================================================ */

static const ModObjMethod mod_obj_methods[] = {
    /* flex.scanner() methods */
    { "flex", "scanner", "peek",       0, "Peek at current char" },
    { "flex", "scanner", "peek_at",    0, "Peek at char at offset" },
    { "flex", "scanner", "advance",    0, "Advance and return char" },
    { "flex", "scanner", "advance_n",  0, "Advance n chars and return string" },
    { "flex", "scanner", "try_match",  0, "Match a single char" },
    { "flex", "scanner", "match_str",  0, "Match a string" },
    { "flex", "scanner", "skip_while", 0, "Skip chars while predicate is true" },
    { "flex", "scanner", "take_while", 0, "Take chars while predicate is true" },
    { "flex", "scanner", "skip_until", 0, "Skip chars until char is found" },
    { "flex", "scanner", "take_until", 0, "Take chars until char is found" },
    { "flex", "scanner", "is_eof",     0, "Check if at end of input" },
    { "flex", "scanner", "rest",       0, "Return remaining input" },
    { "flex", "scanner", "slice",      0, "Slice input from start to end" },
    { "flex", "scanner", "mark",       0, "Mark current position" },
    { "flex", "scanner", "since",      0, "Get text since mark" },
    { "flex", "scanner", "reset",      0, "Reset scanner to beginning" },
    { "flex", "scanner", "src",        1, "Source string" },
    { "flex", "scanner", "len",        1, "Source length" },
    { "flex", "scanner", "pos",        1, "Current position" },
    { "flex", "scanner", "line",       1, "Current line" },
    { "flex", "scanner", "col",        1, "Current column" },
    /* flex.lexer() methods */
    { "flex", "lexer", "rule",         0, "Add a tokenization rule" },
    { "flex", "lexer", "skip",         0, "Add a skip callback" },
    { "flex", "lexer", "on_error",     0, "Set error handler" },
    { "flex", "lexer", "next",         0, "Consume and return next token" },
    { "flex", "lexer", "peek",         0, "Peek at next token" },
    { "flex", "lexer", "expect",       0, "Expect and consume token type" },
    { "flex", "lexer", "expect_value", 0, "Expect token type with value" },
    { "flex", "lexer", "try_match",    0, "Match token type if present" },
    { "flex", "lexer", "match_any",    0, "Match any of given token types" },
    { "flex", "lexer", "is_eof",       0, "Check if at end of tokens" },
    { "flex", "lexer", "all",          0, "Collect all tokens into list" },
    { "flex", "lexer", "collect",      0, "Collect all tokens into list" },
    { "flex", "lexer", "reset",        0, "Reset lexer to beginning" },
    /* flex.parser() methods */
    { "flex", "parser", "prefix",       0, "Register prefix parselet" },
    { "flex", "parser", "infix",        0, "Register infix parselet" },
    { "flex", "parser", "infix_right",  0, "Register right-assoc infix parselet" },
    { "flex", "parser", "postfix",      0, "Register postfix parselet" },
    { "flex", "parser", "stmt",         0, "Register statement parselet" },
    { "flex", "parser", "expr",         0, "Parse expression with min precedence" },
    { "flex", "parser", "parse",        0, "Parse full program" },
    { "flex", "parser", "parse_stmt",   0, "Parse a single statement" },
    { "flex", "parser", "block",        0, "Parse block of statements" },
    { "flex", "parser", "expect",       0, "Expect and consume token type" },
    { "flex", "parser", "expect_value", 0, "Expect token type with value" },
    { "flex", "parser", "try_match",    0, "Match token type if present" },
    { "flex", "parser", "match_value",  0, "Match token type with value" },
    { "flex", "parser", "match_any",    0, "Match any of given token types" },
    { "flex", "parser", "peek",         0, "Peek at current token" },
    { "flex", "parser", "peek_is",      0, "Check if next token is type" },
    { "flex", "parser", "peek_is_value",0, "Check if next token is type with value" },
    { "flex", "parser", "is_eof",       0, "Check if at end of tokens" },
    { "flex", "parser", "error",        0, "Raise a parser error" },
    { "flex", "parser", "sep_by",       0, "Parse items separated by delimiter" },
    { "flex", "parser", "many",         0, "Parse zero or more items" },
    { "flex", "parser", "between",      0, "Parse item between delimiters" },
};

#define MOD_OBJ_COUNT (sizeof(mod_obj_methods) / sizeof(mod_obj_methods[0]))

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

#define FILE_MOD_INIT_CAP 64

static ModFnSignature *file_mod_fn_sigs = NULL;
static int file_mod_fn_count = 0;
static int file_mod_fn_cap = 0;

static ModProperty *file_mod_props = NULL;
static int file_mod_prop_count = 0;
static int file_mod_prop_cap = 0;

/* Checker-side cache: canonical paths of already checked file modules */
static char **checked_file_mods = NULL;
static int checked_file_mod_count = 0;
static int checked_file_mod_cap = 0;

static void file_mod_registry_reset(void) {
    for (int i = 0; i < file_mod_fn_count; i++) {
        fig_free((char *)file_mod_fn_sigs[i].module);
        fig_free((char *)file_mod_fn_sigs[i].name);
    }
    fig_free(file_mod_fn_sigs);
    file_mod_fn_sigs = NULL;
    file_mod_fn_count = 0;
    file_mod_fn_cap = 0;

    for (int i = 0; i < file_mod_prop_count; i++) {
        fig_free((char *)file_mod_props[i].module);
        fig_free((char *)file_mod_props[i].name);
    }
    fig_free(file_mod_props);
    file_mod_props = NULL;
    file_mod_prop_count = 0;
    file_mod_prop_cap = 0;

    for (int i = 0; i < checked_file_mod_count; i++)
        fig_free(checked_file_mods[i]);
    fig_free(checked_file_mods);
    checked_file_mods = NULL;
    checked_file_mod_count = 0;
    checked_file_mod_cap = 0;
}

static void file_mod_add_fn(const char *module, const char *name,
                            int min_argc, int max_argc, FigType ret) {
    if (file_mod_fn_count >= file_mod_fn_cap) {
        file_mod_fn_cap = file_mod_fn_cap ? file_mod_fn_cap * 2
                                          : FILE_MOD_INIT_CAP;
        file_mod_fn_sigs = fig_realloc(file_mod_fn_sigs,
                                       sizeof(ModFnSignature) * file_mod_fn_cap);
    }
    ModFnSignature *s = &file_mod_fn_sigs[file_mod_fn_count++];
    s->module = fig_strdup(module);
    s->name = fig_strdup(name);
    s->min_argc = min_argc;
    s->max_argc = max_argc;
    s->return_type = ret;
    s->params = NULL;
    s->doc = NULL;
}

static void file_mod_add_prop(const char *module, const char *name,
                              FigType type) {
    if (file_mod_prop_count >= file_mod_prop_cap) {
        file_mod_prop_cap = file_mod_prop_cap ? file_mod_prop_cap * 2
                                              : FILE_MOD_INIT_CAP;
        file_mod_props = fig_realloc(file_mod_props,
                                     sizeof(ModProperty) * file_mod_prop_cap);
    }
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
    if (strcmp(type_str, "fn") == 0)     return TYPE_FUNCTION;
    if (strcmp(type_str, "any") == 0)    return TYPE_UNKNOWN;
    return (FigType)-1; /* invalid */
}

static FigType docstring_extract_return_ex(const char *doc,
                                            char **out_struct_name);

static FigType docstring_extract_return(const char *doc) {
    return docstring_extract_return_ex(doc, NULL);
}

static FigType docstring_extract_return_ex(const char *doc,
                                            char **out_struct_name) {
    if (out_struct_name) *out_struct_name = NULL;
    if (!doc) return TYPE_UNKNOWN;
    const char *p = doc;
    while (*p) {
        if (*p == '@' && strncmp(p, "@return ", 8) == 0) {
            p += 8;
            while (*p == ' ') p++;
            char type_buf[128];
            int i = 0;
            while (*p && *p != '\n' && *p != ' ' && i < 127)
                type_buf[i++] = *p++;
            type_buf[i] = '\0';
            FigType t = docstring_parse_type(type_buf);
            if (t != (FigType)-1)
                return t;
            /* Not a primitive type — treat as struct name (e.g. @return Point) */
            if (i > 0 && type_buf[0] >= 'A' && type_buf[0] <= 'Z') {
                if (out_struct_name)
                    *out_struct_name = fig_strdup(type_buf);
                return TYPE_INSTANCE;
            }
            return TYPE_UNKNOWN;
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
            if (ti > 0 && docstring_parse_type(type_buf) == (FigType)-1 &&
                !(type_buf[0] >= 'A' && type_buf[0] <= 'Z')) {
                fig_warning_report(ctx->source, ctx->filename,
                    fn_node->line, fn_node->col,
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
                    fn_node->line, fn_node->col,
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
            if (ti > 0 && docstring_parse_type(type_buf) == (FigType)-1 &&
                !(type_buf[0] >= 'A' && type_buf[0] <= 'Z')) {
                fig_warning_report(ctx->source, ctx->filename,
                    fn_node->line, fn_node->col,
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
            fn_node->line, fn_node->col,
            "docstring: %d @param(s) but function has %d parameter(s)",
            doc_param_count, fn_node->as.fn.param_count);
        ctx->warnings++;
    }
}

static void file_mod_mark_checked(const char *canonical) {
    if (checked_file_mod_count >= checked_file_mod_cap) {
        checked_file_mod_cap = checked_file_mod_cap ? checked_file_mod_cap * 2
                                                    : FILE_MOD_INIT_CAP;
        checked_file_mods = fig_realloc(checked_file_mods,
                                        sizeof(char *) * checked_file_mod_cap);
    }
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
        if ((stmt->type == NODE_FN_DECL || stmt->type == NODE_ASYNC_FN)
            && stmt->as.fn.name) {
            /* Count min args (respecting optional/defaults) and max args */
            int plimit = stmt->as.fn.has_rest
                ? stmt->as.fn.param_count - 1 : stmt->as.fn.param_count;
            int min_argc = 0;
            for (int p = 0; p < plimit; p++) {
                int is_opt = (stmt->as.fn.optional &&
                              stmt->as.fn.optional[p]);
                int has_def = (stmt->as.fn.defaults &&
                               stmt->as.fn.defaults[p]);
                if (is_opt || has_def)
                    break;
                min_argc++;
            }
            int max_argc = stmt->as.fn.has_rest
                ? -1 : stmt->as.fn.param_count;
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
                             int use_col, CheckCtx *ctx) {
    char canonical[PATH_MAX];
    if (!checker_resolve_path(rel_path, importer_file,
                              canonical, sizeof(canonical))) {
        fig_error_report(ctx->source, ctx->filename, use_line, use_col,
            "cannot find module '%s'", rel_path);
        return 1;
    }

    /* Already checked? Just extract sigs were already registered */
    if (file_mod_already_checked(canonical)) return 0;
    file_mod_mark_checked(canonical);

    /* Read file */
    char *source = checker_read_file(canonical);
    if (!source) {
        fig_error_report(ctx->source, ctx->filename, use_line, use_col,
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
                                  TYPE_FUNCTION, 0, 0);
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

static void report_argc_error(CheckCtx *ctx, int line, int col,
                               const char *name,
                               int min_argc, int max_argc, int got) {
    if (max_argc < 0) {
        fig_error_report(ctx->source, ctx->filename, line, col,
            "'%s' expects at least %d argument(s), got %d",
            name, min_argc, got);
    } else if (min_argc == max_argc) {
        fig_error_report(ctx->source, ctx->filename, line, col,
            "'%s' expects %d argument(s), got %d",
            name, min_argc, got);
    } else {
        fig_error_report(ctx->source, ctx->filename, line, col,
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
            fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                "invalid operands to '+': %s and %s",
                fig_type_name(left), fig_type_name(right));
            ctx->errors++;
            break;

        case TK_MINUS: case TK_STAR: case TK_SLASH:
            if (fig_type_is_numeric(left) && fig_type_is_numeric(right)) return;
            fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                "invalid operands to '%c': %s and %s",
                op == TK_MINUS ? '-' : op == TK_STAR ? '*' : '/',
                fig_type_name(left), fig_type_name(right));
            ctx->errors++;
            break;

        case TK_PERCENT:
            if (left == TYPE_INT && right == TYPE_INT) return;
            fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                "invalid operands to '%%': %s and %s (modulo requires int)",
                fig_type_name(left), fig_type_name(right));
            ctx->errors++;
            break;

        case TK_GT: case TK_LT: case TK_GE: case TK_LE:
            if (fig_type_is_numeric(left) && fig_type_is_numeric(right)) return;
            if (left == TYPE_STRING && right == TYPE_STRING) return;
            fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
        fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
            "division by zero");
        ctx->warnings++;
    } else if (right->type == NODE_FLOAT_LIT && right->as.float_val == 0.0) {
        fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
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
        fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
            "operation on null value");
        ctx->warnings++;
    }
}

/* ================================================================
**  Function Checking Helper (shared by FN_DECL, FN_EXPR, ASYNC_FN)
** ================================================================ */

static FigType check_fn(FigNode *node, CheckCtx *ctx,
                         const char **out_struct_name) {
    /* Check for duplicate parameters */
    for (int i = 0; i < node->as.fn.param_count; i++) {
        for (int j = 0; j < i; j++) {
            if (strcmp(node->as.fn.params[i], node->as.fn.params[j]) == 0) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
            fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
    FigType prev_ret_type = ctx->fn_return_type;
    const char *prev_ret_struct = ctx->fn_return_struct;

    ctx->in_loop = 0;
    ctx->in_function = 1;
    ctx->current_fn = node->as.fn.name;
    ctx->fn_return_type = TYPE_UNKNOWN;
    ctx->fn_return_struct = NULL;

    /* Push scope for parameters */
    sym_push_scope(&ctx->symbols);

    /* Declare "this" if inside a struct method */
    if (ctx->current_struct) {
        SymEntry *self = sym_declare(&ctx->symbols, "this", SYM_VAR,
                                     TYPE_INSTANCE, node->line, node->col);
        self->initialized = 1;
        self->used = 1;
    }

    /* Declare parameters */
    for (int i = 0; i < node->as.fn.param_count; i++) {
        SymEntry *p = sym_declare(&ctx->symbols, node->as.fn.params[i],
                                  SYM_PARAM, TYPE_UNKNOWN, node->line, node->col);
        p->initialized = 1;
    }

    /* Check default expressions */
    for (int i = 0; i < node->as.fn.param_count; i++) {
        if (node->as.fn.defaults && node->as.fn.defaults[i])
            check_expr(node->as.fn.defaults[i], ctx);
    }

    /* Check body */
    check_block(node->as.fn.body, ctx);

    /* Take ownership of the strdup'd return struct name */
    char *saved_return_struct = (char *)ctx->fn_return_struct;
    ctx->fn_return_struct = NULL;

    /* Pop parameter scope */
    sym_pop_scope(&ctx->symbols, ctx);

    /* Capture inferred return type before restoring */
    FigType inferred_ret = ctx->fn_return_type;
    const char *inferred_struct = saved_return_struct;

    /* Use @return docstring as fallback */
    if (inferred_ret == TYPE_UNKNOWN && node->as.fn.docstring) {
        char *doc_struct = NULL;
        FigType doc_ret = docstring_extract_return_ex(node->as.fn.docstring,
                                                       &doc_struct);
        if (doc_ret != TYPE_UNKNOWN) {
            inferred_ret = doc_ret;
            if (doc_ret == TYPE_INSTANCE && doc_struct && !inferred_struct) {
                fig_free(saved_return_struct);
                saved_return_struct = doc_struct;
                inferred_struct = saved_return_struct;
            } else {
                fig_free(doc_struct);
            }
        } else {
            fig_free(doc_struct);
        }
    }

    if (out_struct_name)
        *out_struct_name = inferred_struct;
    else
        fig_free(saved_return_struct);

    /* Restore context */
    ctx->in_loop = prev_loop;
    ctx->in_function = prev_fn;
    ctx->current_fn = prev_fn_name;
    ctx->fn_return_type = prev_ret_type;
    ctx->fn_return_struct = prev_ret_struct;

    return inferred_ret;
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
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                    "'this' can only be used inside a struct method");
                ctx->errors++;
                return TYPE_UNKNOWN;
            }
            SymEntry *e = sym_lookup(&ctx->symbols, node->as.name);
            if (!e) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                    "use of undeclared variable '%s'", node->as.name);
                ctx->errors++;
                return TYPE_UNKNOWN;
            }
            e->used = 1;
            if (!e->initialized && e->kind == SYM_VAR) {
                fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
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
                        SYM_VAR, TYPE_UNKNOWN, node->line, node->col);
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
                            node->line, node->col,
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
                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                        report_argc_error(ctx, node->line, node->col, name,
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
                                    node->line, node->col,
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
                                    node->line, node->col,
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
                                node->line, node->col,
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
                                    node->line, node->col,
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
                                    node->line, node->col,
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
                                node->line, node->col,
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
                                node->line, node->col,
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
                    report_argc_error(ctx, node->line, node->col, name,
                        e->fn_min_argc, e->fn_max_argc, argc);
                }
                return e->return_type;
            } else if (e->kind == SYM_STRUCT) {
                /* Struct constructor arg count validation (3.5) */
                if (!has_spread && (e->fn_min_argc > 0 || e->fn_max_argc > 0)) {
                    /* Has init method — use its argc */
                    if (argc < e->fn_min_argc ||
                        (e->fn_max_argc >= 0 && argc > e->fn_max_argc)) {
                        report_argc_error(ctx, node->line, node->col, name,
                            e->fn_min_argc, e->fn_max_argc, argc);
                    }
                } else if (!has_spread && e->field_count > 0) {
                    /* No init method: max args is field count */
                    int max_args = e->field_count;
                    if (argc > max_args) {
                        report_argc_error(ctx, node->line, node->col, name,
                            0, max_args, argc);
                    }
                }
                return TYPE_INSTANCE;
            } else if (e->kind == SYM_VAR || e->kind == SYM_PARAM) {
                /* Dynamic typing: any var/param could hold a function */
                return TYPE_UNKNOWN;
            } else if (e->kind != SYM_ENUM) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                            node->line, node->col,
                            "module '%s' used without 'use %s'",
                            obj_name, obj_name);
                        ctx->warnings++;
                    } else {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, node->col,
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
                        /* Check if it's a struct constructor (mod.Struct(...))
                        ** or a callable property (e.g. let InitWindow = ffi.func(...)) */
                        const ModProperty *prop =
                            lookup_module_property(obj_name, fn_name);
                        if (prop) {
                            e->used = 1;
                            if (prop->type == TYPE_STRUCT_DEF)
                                return TYPE_INSTANCE;
                            return TYPE_UNKNOWN; /* callable variable */
                        }
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, node->col,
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
                        report_argc_error(ctx, node->line, node->col, full_name,
                            sig->min_argc, sig->max_argc, argc);
                    }

                    return sig->return_type;
                }

                /* Struct: init is the constructor, not accessible via dot */
                if (e->kind == SYM_STRUCT) {
                    const char *fn_name = node->as.method_call.name;
                    if (fn_name && strcmp(fn_name, "init") == 0) {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, node->col,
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
                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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

                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                                node->line, node->col,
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
                            node->line, node->col,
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
                            node->line, node->col,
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
                        node->line, node->col,
                        "dot access on value of type '%s'",
                        fig_type_name(e->type));
                    ctx->warnings++;
                }
            } else {
                FigType obj_t = check_expr(node->as.dot.object, ctx);
                if (obj_t == TYPE_INT || obj_t == TYPE_FLOAT ||
                    obj_t == TYPE_BOOL || obj_t == TYPE_NULL) {
                    fig_warning_report(ctx->source, ctx->filename,
                        node->line, node->col,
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
                fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
                    "indexing a value of type '%s'", fig_type_name(obj_t));
                ctx->warnings++;
            }
            /* 12.1.2: index type check */
            if (idx_t != TYPE_UNKNOWN && obj_t != TYPE_UNKNOWN) {
                if ((obj_t == TYPE_LIST || obj_t == TYPE_STRING) &&
                    idx_t != TYPE_INT) {
                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                        "index on '%s' must be int, got '%s'",
                        fig_type_name(obj_t), fig_type_name(idx_t));
                    ctx->errors++;
                }
                if (obj_t == TYPE_OBJECT && idx_t != TYPE_STRING) {
                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
                    "slicing a value of type '%s'", fig_type_name(obj_t));
                ctx->warnings++;
            }
            if (node->as.slice.start) {
                FigType st = check_expr(node->as.slice.start, ctx);
                if (st != TYPE_UNKNOWN && st != TYPE_INT) {
                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                        "slice start must be int, got '%s'",
                        fig_type_name(st));
                    ctx->errors++;
                }
            }
            if (node->as.slice.stop) {
                FigType st = check_expr(node->as.slice.stop, ctx);
                if (st != TYPE_UNKNOWN && st != TYPE_INT) {
                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                        "slice stop must be int, got '%s'",
                        fig_type_name(st));
                    ctx->errors++;
                }
            }
            if (node->as.slice.step) {
                FigType st = check_expr(node->as.slice.step, ctx);
                if (st != TYPE_UNKNOWN && st != TYPE_INT) {
                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
            check_fn(node, ctx, NULL);
            return TYPE_FUNCTION;

        /* Await */
        case NODE_AWAIT:
            if (!ctx->in_async) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                        TYPE_OBJECT, node->line, node->col);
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
        fig_error_report(ctx->source, ctx->filename, node->line, node->col,
            "match requires at least one arm");
        ctx->errors++;
        return;
    }

    /* Last arm must be wildcard */
    if (!node->as.match_stmt.arms[ac - 1].is_wildcard) {
        fig_error_report(ctx->source, ctx->filename, node->line, node->col,
            "match requires a wildcard '_' as the last arm");
        ctx->errors++;
    }

    /* Wildcard only on last arm */
    for (int i = 0; i < ac - 1; i++) {
        if (node->as.match_stmt.arms[i].is_wildcard) {
            fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                            node->line, node->col, "duplicate pattern in match");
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
                        node->line, node->col,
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
            fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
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
            fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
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
                    node->as.block.stmts[i]->line,
                    node->as.block.stmts[i]->col,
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
static void check_destr_pattern(FigNode *pattern, CheckCtx *ctx,
                                int line, int col) {
    if (!pattern) return;
    if (pattern->type == NODE_IDENT) {
        const char *name = pattern->as.name;
        SymEntry *existing = sym_lookup_local(&ctx->symbols, name);
        if (existing) {
            fig_warning_report(ctx->source, ctx->filename, line, col,
                "redeclaration of '%s' (first declared at line %d)",
                name, existing->line);
            ctx->warnings++;
        }
        if (!existing) {
            SymEntry *e = sym_declare(&ctx->symbols, name,
                                      SYM_VAR, TYPE_UNKNOWN, line, col);
            e->initialized = 1;
        }
        return;
    }
    if (pattern->type == NODE_DESTR_LIST) {
        for (int i = 0; i < pattern->as.destr_list.count; i++) {
            check_destr_pattern(pattern->as.destr_list.elements[i], ctx,
                                line, col);
        }
        if (pattern->as.destr_list.rest_name) {
            const char *rn = pattern->as.destr_list.rest_name;
            SymEntry *existing = sym_lookup_local(&ctx->symbols, rn);
            if (!existing) {
                SymEntry *e = sym_declare(&ctx->symbols, rn,
                                          SYM_VAR, TYPE_LIST, line, col);
                e->initialized = 1;
            }
        }
        return;
    }
    if (pattern->type == NODE_DESTR_OBJ) {
        for (int i = 0; i < pattern->as.destr_obj.count; i++) {
            check_destr_pattern(pattern->as.destr_obj.patterns[i], ctx,
                                line, col);
        }
        if (pattern->as.destr_obj.rest_name) {
            const char *rn = pattern->as.destr_obj.rest_name;
            SymEntry *existing = sym_lookup_local(&ctx->symbols, rn);
            if (!existing) {
                SymEntry *e = sym_declare(&ctx->symbols, rn,
                                          SYM_VAR, TYPE_OBJECT, line, col);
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
                fig_warning_report(ctx->source, ctx->filename, node->line, node->as.let.name_col,
                    "redeclaration of '%s' (first declared at line %d)",
                    node->as.let.name, existing->line);
                ctx->warnings++;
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
                        docstring_parse_type(type_buf) == (FigType)-1 &&
                        !(type_buf[0] >= 'A' && type_buf[0] <= 'Z')) {
                        fig_warning_report(ctx->source, ctx->filename,
                            node->line, node->col,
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
                                          SYM_VAR, init_type, node->line,
                                          node->as.let.name_col);
                e->initialized = (node->as.let.init != NULL);
                /* If initialized with a struct constructor, record the name */
                if (init_type == TYPE_INSTANCE && node->as.let.init &&
                    node->as.let.init->type == NODE_CALL &&
                    node->as.let.init->as.call.name) {
                    SymEntry *se = sym_lookup(&ctx->symbols,
                        node->as.let.init->as.call.name);
                    if (se && se->kind == SYM_STRUCT) {
                        const char *sn = node->as.let.init->as.call.name;
                        size_t slen = strlen(sn);
                        e->return_struct_name = fig_alloc(slen + 1);
                        memcpy(e->return_struct_name, sn, slen + 1);
                    }
                }
            }
            break;
        }

        case NODE_LET_DESTRUCTURE: {
            /* Check the initializer expression */
            if (node->as.destr_let.init) {
                check_expr(node->as.destr_let.init, ctx);
            }
            /* Declare all variables from the pattern */
            check_destr_pattern(node->as.destr_let.pattern, ctx, node->line,
                                node->col);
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
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                                node->line, node->col,
                                "invalid type '%s' for '+=' operator",
                                fig_type_name(val_type));
                            ctx->errors++;
                        }
                    } else if (node->as.assign.op == TK_PERCENT_EQ) {
                        /* %= requires int operands */
                        if (val_type != TYPE_UNKNOWN &&
                            val_type != TYPE_INT) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, node->col,
                                "invalid type '%s' for '%%=' operator "
                                "(modulo requires int)",
                                fig_type_name(val_type));
                            ctx->errors++;
                        }
                        if (e->type != TYPE_UNKNOWN &&
                            e->type != TYPE_INT) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, node->col,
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
                                node->line, node->col,
                                "invalid type '%s' for compound assignment",
                                fig_type_name(val_type));
                            ctx->errors++;
                        }
                        if (e->type != TYPE_UNKNOWN &&
                            !fig_type_is_numeric(e->type)) {
                            fig_error_report(ctx->source, ctx->filename,
                                node->line, node->col,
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
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                            node->line, node->col,
                            "function '%s' conflicts with %s '%s' "
                            "(declared at line %d)",
                            node->as.fn.name, kind_str, existing->name,
                            existing->line);
                    } else {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, node->col,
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
                            node->line, node->col,
                            "function '%s' shadows a builtin function",
                            node->as.fn.name);
                        ctx->warnings++;
                    }

                    SymEntry *e = sym_declare(&ctx->symbols, node->as.fn.name,
                                              SYM_FN, TYPE_FUNCTION,
                                              node->line, node->col);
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

            {
                const char *ret_struct = NULL;
                FigType ret = check_fn(node, ctx, &ret_struct);
                /* Update SymEntry with inferred return type */
                if (node->as.fn.name) {
                    SymEntry *fe = sym_lookup(&ctx->symbols, node->as.fn.name);
                    if (fe && fe->kind == SYM_FN) {
                        fe->return_type = ret;
                        if (ret_struct) {
                            size_t slen = strlen(ret_struct);
                            fe->return_struct_name = fig_alloc(slen + 1);
                            memcpy(fe->return_struct_name, ret_struct, slen + 1);
                        }
                    }
                }
                fig_free((char *)ret_struct);
            }
            break;
        }

        case NODE_FN_EXPR:
            check_fn(node, ctx, NULL);
            break;

        case NODE_RETURN:
            if (!ctx->in_function) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                    "'return' used outside of a function");
                ctx->errors++;
            }
            if (node->as.return_stmt.value) {
                FigType rt = check_expr(node->as.return_stmt.value, ctx);
                /* Track return type for the current function */
                if (ctx->fn_return_type == TYPE_UNKNOWN && rt != TYPE_UNKNOWN) {
                    ctx->fn_return_type = rt;
                    /* If returning a struct constructor call, capture the name */
                    if (rt == TYPE_INSTANCE &&
                        node->as.return_stmt.value->type == NODE_CALL) {
                        ctx->fn_return_struct =
                            fig_strdup(node->as.return_stmt.value->as.call.name);
                    }
                    /* If returning an identifier that holds an instance */
                    if (rt == TYPE_INSTANCE &&
                        node->as.return_stmt.value->type == NODE_IDENT) {
                        SymEntry *re = sym_lookup(&ctx->symbols,
                            node->as.return_stmt.value->as.name);
                        if (re && re->return_struct_name)
                            ctx->fn_return_struct = fig_strdup(re->return_struct_name);
                    }
                }
            } else {
                check_expr(NULL, ctx);
                if (ctx->fn_return_type == TYPE_UNKNOWN)
                    ctx->fn_return_type = TYPE_NULL;
            }
            break;

        /* ---- Structs (Phase 3) ---- */

        case NODE_STRUCT_DECL: {
            /* Check for redeclaration */
            SymEntry *existing = sym_lookup_local(&ctx->symbols,
                                                   node->as.struct_decl.name);
            if (existing) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                    TYPE_STRUCT_DEF, node->line, node->col);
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
                            int plimit = init->as.fn.has_rest
                                ? init->as.fn.param_count - 1
                                : init->as.fn.param_count;
                            int min_a = 0;
                            for (int p = 0; p < plimit; p++) {
                                int is_opt = (init->as.fn.optional &&
                                              init->as.fn.optional[p]);
                                int has_def = (init->as.fn.defaults &&
                                               init->as.fn.defaults[p]);
                                if (is_opt || has_def)
                                    break;
                                min_a++;
                            }
                            e->fn_min_argc = min_a;
                            e->fn_max_argc = init->as.fn.has_rest
                                ? -1 : init->as.fn.param_count;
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
                            node->line, node->col,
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
                            node->line, node->col,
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
                            node->line, node->col,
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
                check_fn(node->as.struct_decl.methods[i], ctx, NULL);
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
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                    "redeclaration of '%s' (first declared at line %d)",
                    node->as.enum_decl.name, existing->line);
                ctx->errors++;
            } else {
                SymEntry *e = sym_declare(&ctx->symbols,
                    node->as.enum_decl.name, SYM_ENUM,
                    TYPE_ENUM, node->line, node->col);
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
                            node->line, node->col,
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
                            val->line, val->col,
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
                fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
                    "module '%s' already imported (line %d)",
                    mod_name, existing->line);
                ctx->warnings++;
                break;
            }

            if (node->as.use_stmt.is_file) {
                /* File module: resolve, check recursively, extract sigs */
                int mod_errors = check_file_module(
                    mod_name, node->as.use_stmt.path,
                    ctx->filename, node->line, node->col, ctx);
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
                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                    mod_name, tp_base, tp_full, node->line, node->col, ctx);
                if (mod_errors > 0) {
                    ctx->errors++;
                    break;
                }
            } else {
                /* Builtin module: validate name */
                if (!is_valid_module(mod_name)) {
                    fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                        "unknown module '%s'", mod_name);
                    ctx->errors++;
                    break;
                }
            }

            /* Declare module in scope */
            SymEntry *e = sym_declare(&ctx->symbols, mod_name, SYM_MODULE,
                                      TYPE_UNKNOWN, node->line, node->col);
            e->initialized = 1;
            break;
        }

        /* ---- Control flow (Phase 8) ---- */

        case NODE_BREAK:
            if (!ctx->in_loop) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                    "'break' used outside of a loop");
                ctx->errors++;
            }
            break;

        case NODE_CONTINUE:
            if (!ctx->in_loop) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                        node->line, node->col,
                        "condition is always false; loop body never executes");
                    ctx->warnings++;
                } else {
                    /* 8.2.7: while(true) without break */
                    if (!block_contains_break(node->as.while_stmt.body)) {
                        fig_warning_report(ctx->source, ctx->filename,
                            node->line, node->col,
                            "condition is always true and loop body has no "
                            "'break'; possible infinite loop");
                        ctx->warnings++;
                    } else {
                        fig_warning_report(ctx->source, ctx->filename,
                            node->line, node->col,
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
                fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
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
                fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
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
                        node->line, node->col,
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
                    TYPE_UNKNOWN, node->line, node->col);
                v->initialized = 1;
                v->used = 1; /* Loop vars are implicitly used */
            }
            if (node->as.for_in_stmt.var_name2) {
                SymEntry *v2 = sym_declare(&ctx->symbols,
                    node->as.for_in_stmt.var_name2, SYM_VAR,
                    TYPE_UNKNOWN, node->line, node->col);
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
                fig_warning_report(ctx->source, ctx->filename, node->line, node->col,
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
                        node->as.if_stmt.elif_conditions[i]->line,
                        node->as.if_stmt.elif_conditions[i]->col,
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
                            node->line, node->col,
                            "function '%s' conflicts with %s '%s' "
                            "(declared at line %d)",
                            node->as.fn.name, kind_str, existing->name,
                            existing->line);
                    } else {
                        fig_error_report(ctx->source, ctx->filename,
                            node->line, node->col,
                            "redeclaration of '%s' (first declared at "
                            "line %d)",
                            node->as.fn.name, existing->line);
                    }
                    ctx->errors++;
                } else {
                    SymEntry *e = sym_declare(&ctx->symbols, node->as.fn.name,
                                              SYM_FN, TYPE_FUNCTION,
                                              node->line, node->col);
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
            {
                const char *ret_struct_a = NULL;
                FigType ret_a = check_fn(node, ctx, &ret_struct_a);
                if (node->as.fn.name) {
                    SymEntry *fe = sym_lookup(&ctx->symbols, node->as.fn.name);
                    if (fe && fe->kind == SYM_FN) {
                        fe->return_type = ret_a;
                        if (ret_struct_a) {
                            size_t slen = strlen(ret_struct_a);
                            fe->return_struct_name = fig_alloc(slen + 1);
                            memcpy(fe->return_struct_name, ret_struct_a, slen + 1);
                        }
                    }
                }
                fig_free((char *)ret_struct_a);
            }
            ctx->in_async = prev_async;
            break;
        }

        case NODE_AWAIT:
            if (!ctx->in_async) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                    "'select' can only be used inside an async function");
                ctx->errors++;
            }
            if (node->as.select_stmt.branch_count == 0) {
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
                    "select requires at least one branch");
                ctx->errors++;
            }
            for (int i = 0; i < node->as.select_stmt.branch_count; i++) {
                /* Declare branch variable in current scope */
                if (node->as.select_stmt.branches[i].var_name) {
                    SymEntry *v = sym_declare(&ctx->symbols,
                        node->as.select_stmt.branches[i].var_name,
                        SYM_VAR, TYPE_UNKNOWN, node->line, node->col);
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
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                fig_error_report(ctx->source, ctx->filename, node->line, node->col,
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
                        TYPE_OBJECT, node->line, node->col);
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
    ctx.fn_return_type = TYPE_UNKNOWN;
    ctx.fn_return_struct = NULL;
    ctx.symbols.current = NULL;

    /* Push global scope and register builtins */
    sym_push_scope(&ctx.symbols);
    register_builtins(&ctx.symbols);

    /* __pkg_dir is a native variable — always available */
    {
        SymEntry *pd = sym_declare(&ctx.symbols, "__pkg_dir",
                                   SYM_VAR, TYPE_STRING, 0, 0);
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
    ctx.fn_return_type = TYPE_UNKNOWN;
    ctx.fn_return_struct = NULL;
    ctx.symbols.current = NULL;

    sym_push_scope(&ctx.symbols);
    register_builtins(&ctx.symbols);

    /* __pkg_dir is a native variable — always available */
    {
        SymEntry *pd = sym_declare(&ctx.symbols, "__pkg_dir",
                                   SYM_VAR, TYPE_STRING, 0, 0);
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

/* ---- LSP check: returns symbol table for type resolution ---- */

LspCheckResult fig_check_lsp(FigNode *program, const char *source,
                              const char *filename) {
    file_mod_registry_reset();

    CheckCtx ctx;
    ctx.source = source;
    ctx.filename = filename;
    ctx.errors = 0;
    ctx.warnings = 0;
    ctx.in_loop = 0;
    ctx.in_function = 0;
    ctx.in_async = 1;
    ctx.is_module = 0;
    ctx.ignore_unused = 1;  /* suppress unused warnings in LSP mode */
    ctx.current_fn = NULL;
    ctx.current_struct = NULL;
    ctx.fn_return_type = TYPE_UNKNOWN;
    ctx.fn_return_struct = NULL;
    ctx.symbols.current = NULL;

    sym_push_scope(&ctx.symbols);
    register_builtins(&ctx.symbols);

    {
        SymEntry *pd = sym_declare(&ctx.symbols, "__pkg_dir",
                                   SYM_VAR, TYPE_STRING, 0, 0);
        pd->initialized = 1;
        pd->used = 1;
    }

    check_node(program, &ctx);

    /* Extract top-level symbols before destroying */
    LspCheckResult lr;
    lr.result.errors = ctx.errors;
    lr.result.warnings = ctx.warnings;
    lr.symbols = NULL;
    lr.symbol_count = 0;

    if (ctx.symbols.current) {
        /* Count user symbols (skip builtins at line 0) */
        int count = 0;
        for (SymEntry *e = ctx.symbols.current->entries; e; e = e->next) {
            if (e->line > 0 || e->kind == SYM_MODULE)
                count++;
        }
        if (count > 0) {
            lr.symbols = malloc(count * sizeof(LspSymbol));
            int idx = 0;
            for (SymEntry *e = ctx.symbols.current->entries; e; e = e->next) {
                if (e->line <= 0 && e->kind != SYM_MODULE) continue;
                LspSymbol *ls = &lr.symbols[idx++];
                ls->name = strdup(e->name);
                ls->kind = e->kind;
                ls->type = e->type;
                ls->return_type = e->return_type;
                ls->return_struct_name = e->return_struct_name
                    ? strdup(e->return_struct_name) : NULL;
                ls->line = e->line;
                ls->col = e->col;
            }
            lr.symbol_count = idx;
        }
    }

    /* Clean up checker state */
    sym_free_all(&ctx.symbols);

    return lr;
}

void fig_lsp_result_free(LspCheckResult *r) {
    if (!r) return;
    for (int i = 0; i < r->symbol_count; i++) {
        free(r->symbols[i].name);
        free(r->symbols[i].return_struct_name);
    }
    free(r->symbols);
    r->symbols = NULL;
    r->symbol_count = 0;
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

const ModObjMethod *fig_get_mod_obj_methods(int *count) {
    *count = MOD_OBJ_COUNT;
    return mod_obj_methods;
}
