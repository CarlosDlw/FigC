/*
** fbaselib.c — built-in functions for FigC
*/

#include "fbaselib.h"
#include "fvm.h"
#include "fmem.h"

#include <errno.h>

/* ------------------------------------------------------------------ */
/*  Helper: evaluate single argument                                    */
/* ------------------------------------------------------------------ */

static int expect_argc(FigNode *node, FigState *state,
                       const char *fname, int expected) {
    int argc = node->as.call.arg_count;
    if (argc != expected) {
        fig_runtime_error(state, node->line,
            "%s() expects %d argument(s), got %d", fname, expected, argc);
        return 0;
    }
    return 1;
}

static int expect_argc_range(FigNode *node, FigState *state,
                              const char *fname, int min, int max) {
    int argc = node->as.call.arg_count;
    if (argc < min || argc > max) {
        fig_runtime_error(state, node->line,
            "%s() expects %d to %d arguments, got %d", fname, min, max, argc);
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/*  print                                                               */
/* ------------------------------------------------------------------ */

static FigValue builtin_print(FigNode *node, FigState *state) {
    int first = 1;
    for (int i = 0; i < node->as.call.arg_count; i++) {
        if (node->as.call.args[i]->type == NODE_SPREAD) {
            FigValue spread = fig_eval(node->as.call.args[i]->as.spread.operand, state);
            if (IS_LIST(spread)) {
                for (int j = 0; j < AS_LIST(spread)->count; j++) {
                    if (!first) printf("\t");
                    first = 0;
                    char *s = fig_value_tostring(AS_LIST(spread)->items[j]);
                    printf("%s", s);
                    fig_free(s);
                }
            } else {
                if (!first) printf("\t");
                first = 0;
                char *s = fig_value_tostring(spread);
                printf("%s", s);
                fig_free(s);
            }
            fig_value_free(&spread);
        } else {
            FigValue val = fig_eval(node->as.call.args[i], state);
            if (!first) printf("\t");
            first = 0;
            char *s = fig_value_tostring(val);
            printf("%s", s);
            fig_free(s);
            fig_value_free(&val);
        }
    }
    printf("\n");
    return fig_null();
}

/* ------------------------------------------------------------------ */
/*  range / enumerate                                                   */
/* ------------------------------------------------------------------ */

static FigValue builtin_range(FigNode *node, FigState *state) {
    int argc = node->as.call.arg_count;
    if (argc < 1 || argc > 3) {
        fig_runtime_error(state, node->line,
                      "range() expects 1 to 3 arguments, got %d", argc);
        return fig_null();
    }

    FigValue args[3];
    for (int i = 0; i < argc; i++) {
        args[i] = fig_eval(node->as.call.args[i], state);
        if (!IS_INT(args[i])) {
            fig_runtime_error(state, node->line,
                          "range() arguments must be integers");
            for (int j = 0; j <= i; j++) fig_value_free(&args[j]);
            return fig_null();
        }
    }

    long long start, stop, step;
    if (argc == 1) {
        start = 0;
        stop = AS_INT(args[0]);
        step = 1;
    } else if (argc == 2) {
        start = AS_INT(args[0]);
        stop = AS_INT(args[1]);
        step = 1;
    } else {
        start = AS_INT(args[0]);
        stop = AS_INT(args[1]);
        step = AS_INT(args[2]);
    }

    if (step == 0) {
        fig_runtime_error(state, node->line, "range() step cannot be zero");
        return fig_null();
    }

    FigList *list = fig_list_new();
    if (step > 0) {
        for (long long i = start; i < stop; i += step)
            fig_list_push(list, fig_int(i));
    } else {
        for (long long i = start; i > stop; i += step)
            fig_list_push(list, fig_int(i));
    }
    return fig_list(list);
}

static FigValue builtin_enumerate(FigNode *node, FigState *state) {
    if (node->as.call.arg_count != 1) {
        fig_runtime_error(state, node->line,
                      "enumerate() expects 1 argument, got %d",
                      node->as.call.arg_count);
        return fig_null();
    }
    FigValue arg = fig_eval(node->as.call.args[0], state);
    if (!IS_LIST(arg)) {
        fig_runtime_error(state, node->line,
                      "enumerate() argument must be a list");
        fig_value_free(&arg);
        return fig_null();
    }
    FigList *src = AS_LIST(arg);
    FigList *result = fig_list_new();
    for (int i = 0; i < src->count; i++) {
        FigList *pair = fig_list_new();
        fig_list_push(pair, fig_int(i));
        fig_list_push(pair, fig_value_copy(src->items[i]));
        fig_list_push(result, fig_list(pair));
    }
    fig_value_free(&arg);
    return fig_list(result);
}

/* ------------------------------------------------------------------ */
/*  Type casting: bool(), int(), float(), string()                      */
/* ------------------------------------------------------------------ */

static FigValue builtin_bool(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "bool", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    int result;
    if (IS_ENUM(v)) {
        result = fig_value_truthy(AS_ENUM(v)->value);
    } else {
        result = fig_value_truthy(v);
    }
    fig_value_free(&v);
    return fig_bool(result);
}

static FigValue builtin_int(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "int", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    FigValue result;
    switch (fig_typeof(v)) {
        case VAL_INT:
            result = v;
            break;
        case VAL_FLOAT:
            result = fig_int((fig_Integer)AS_DOUBLE(v));
            break;
        case VAL_BOOL:
            result = fig_int(AS_BOOL(v));
            break;
        case VAL_STRING: {
            char *end;
            errno = 0;
            long long n = strtoll(AS_STRING(v), &end, 10);
            if (end == AS_STRING(v) || *end != '\0' || errno == ERANGE) {
                fig_runtime_error(state, node->line,
                    "int() cannot convert '%s' to integer", AS_STRING(v));
                fig_value_free(&v);
                return fig_null();
            }
            result = fig_int(n);
            break;
        }
        case VAL_ENUM: {
            FigValue inner = AS_ENUM(v)->value;
            if (IS_INT(inner))        result = fig_int(AS_INT(inner));
            else if (IS_DOUBLE(inner)) result = fig_int((fig_Integer)AS_DOUBLE(inner));
            else if (IS_BOOL(inner))  result = fig_int(AS_BOOL(inner));
            else {
                fig_runtime_error(state, node->line,
                    "int() cannot convert enum value");
                fig_value_free(&v);
                return fig_null();
            }
            break;
        }
        default:
            fig_runtime_error(state, node->line,
                "int() cannot convert this type");
            fig_value_free(&v);
            return fig_null();
    }
    fig_value_free(&v);
    return result;
}

static FigValue builtin_float(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "float", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    FigValue result;
    switch (fig_typeof(v)) {
        case VAL_FLOAT:
            result = v;
            break;
        case VAL_INT:
            result = fig_float((fig_Number)AS_INT(v));
            break;
        case VAL_BOOL:
            result = fig_float(AS_BOOL(v) ? 1.0 : 0.0);
            break;
        case VAL_STRING: {
            char *end;
            errno = 0;
            double n = strtod(AS_STRING(v), &end);
            if (end == AS_STRING(v) || *end != '\0' || errno == ERANGE) {
                fig_runtime_error(state, node->line,
                    "float() cannot convert '%s' to float", AS_STRING(v));
                fig_value_free(&v);
                return fig_null();
            }
            result = fig_float(n);
            break;
        }
        case VAL_ENUM: {
            FigValue inner = AS_ENUM(v)->value;
            if (IS_DOUBLE(inner))      result = fig_float(AS_DOUBLE(inner));
            else if (IS_INT(inner))   result = fig_float((fig_Number)AS_INT(inner));
            else if (IS_BOOL(inner))  result = fig_float(AS_BOOL(inner) ? 1.0 : 0.0);
            else {
                fig_runtime_error(state, node->line,
                    "float() cannot convert enum value");
                fig_value_free(&v);
                return fig_null();
            }
            break;
        }
        default:
            fig_runtime_error(state, node->line,
                "float() cannot convert this type");
            fig_value_free(&v);
            return fig_null();
    }
    fig_value_free(&v);
    return result;
}

static FigValue builtin_string(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "string", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    if (IS_ENUM(v)) {
        char *s = fig_value_tostring(AS_ENUM(v)->value);
        FigValue result = fig_string(s);
        fig_free(s);
        fig_value_free(&v);
        return result;
    }
    char *s = fig_value_tostring(v);
    FigValue result = fig_string(s);
    fig_free(s);
    fig_value_free(&v);
    return result;
}

/* ------------------------------------------------------------------ */
/*  typeof()                                                            */
/* ------------------------------------------------------------------ */

static FigValue builtin_typeof(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "typeof", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    const char *name;
    switch (fig_typeof(v)) {
        case VAL_NULL:       name = "null";       break;
        case VAL_BOOL:       name = "bool";       break;
        case VAL_INT:        name = "int";        break;
        case VAL_FLOAT:      name = "float";      break;
        case VAL_STRING:     name = "string";     break;
        case VAL_LIST:       name = "list";       break;
        case VAL_OBJECT:     name = "object";     break;
        case VAL_FUNCTION:   name = "function";   break;
        case VAL_STRUCT_DEF: name = "struct_def"; break;
        case VAL_INSTANCE:   name = "instance";   break;
        case VAL_ENUM:       name = "enum";       break;
        default:             name = "unknown";    break;
    }
    fig_value_free(&v);
    return fig_string(name);
}

/* ------------------------------------------------------------------ */
/*  Safe parsing: parse_int(), parse_float(), parse_bool()              */
/* ------------------------------------------------------------------ */

static FigValue builtin_parse_int(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "parse_int", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    if (!IS_STRING(v)) {
        fig_value_free(&v);
        return fig_null();
    }
    char *end;
    errno = 0;
    const char *start = AS_STRING(v);
    long long n = strtoll(start, &end, 10);
    int ok = (end != start && *end == '\0' && errno != ERANGE);
    fig_value_free(&v);
    if (!ok) return fig_null();
    return fig_int(n);
}

static FigValue builtin_parse_float(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "parse_float", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    if (!IS_STRING(v)) {
        fig_value_free(&v);
        return fig_null();
    }
    char *end;
    errno = 0;
    const char *start = AS_STRING(v);
    double n = strtod(start, &end);
    int ok = (end != start && *end == '\0' && errno != ERANGE);
    fig_value_free(&v);
    if (!ok) return fig_null();
    return fig_float(n);
}

static FigValue builtin_parse_string(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "parse_string", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    if (IS_STRING(v)) {
        return v; /* already a string */
    }
    char *s = fig_value_tostring(v);
    fig_value_free(&v);
    if (strcmp(s, "null") == 0) {
        fig_free(s);
        return fig_null();
    }
    FigValue result = fig_string(s);
    fig_free(s);
    return result;
}

static FigValue builtin_parse_bool(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "parse_bool", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    if (!IS_STRING(v)) {
        fig_value_free(&v);
        return fig_null();
    }
    int result;
    if (strcmp(AS_STRING(v), "true") == 0 || strcmp(AS_STRING(v), "1") == 0) {
        result = 1;
    } else if (strcmp(AS_STRING(v), "false") == 0 || strcmp(AS_STRING(v), "0") == 0) {
        result = 0;
    } else {
        fig_value_free(&v);
        return fig_null();
    }
    fig_value_free(&v);
    return fig_bool(result);
}

/* ------------------------------------------------------------------ */
/*  Type reflection: is_int, is_float, is_string, etc.                  */
/* ------------------------------------------------------------------ */

static FigValue builtin_is_type(FigNode *node, FigState *state,
                                 const char *fname, FigValueType expected) {
    if (!expect_argc(node, state, fname, 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    int match = (fig_typeof(v) == expected);
    fig_value_free(&v);
    return fig_bool(match);
}

static FigValue builtin_is_null(FigNode *node, FigState *state) {
    return builtin_is_type(node, state, "is_null", VAL_NULL);
}

static FigValue builtin_is_int(FigNode *node, FigState *state) {
    return builtin_is_type(node, state, "is_int", VAL_INT);
}

static FigValue builtin_is_float(FigNode *node, FigState *state) {
    return builtin_is_type(node, state, "is_float", VAL_FLOAT);
}

static FigValue builtin_is_string(FigNode *node, FigState *state) {
    return builtin_is_type(node, state, "is_string", VAL_STRING);
}

static FigValue builtin_is_bool(FigNode *node, FigState *state) {
    return builtin_is_type(node, state, "is_bool", VAL_BOOL);
}

static FigValue builtin_is_array(FigNode *node, FigState *state) {
    return builtin_is_type(node, state, "is_array", VAL_LIST);
}

static FigValue builtin_is_object(FigNode *node, FigState *state) {
    return builtin_is_type(node, state, "is_object", VAL_OBJECT);
}

static FigValue builtin_is_fn(FigNode *node, FigState *state) {
    return builtin_is_type(node, state, "is_fn", VAL_FUNCTION);
}

static FigValue builtin_is_struct(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "is_struct", 1)) return fig_null();
    FigValue v = fig_eval(node->as.call.args[0], state);
    int match = (IS_INSTANCE(v) || IS_STRUCT_DEF(v));
    fig_value_free(&v);
    return fig_bool(match);
}

/* ------------------------------------------------------------------ */
/*  default(value, fallback)                                            */
/* ------------------------------------------------------------------ */

static FigValue builtin_default(FigNode *node, FigState *state) {
    if (!expect_argc(node, state, "default", 2)) return fig_null();
    FigValue val = fig_eval(node->as.call.args[0], state);
    if (fig_value_truthy(val)) {
        return val;
    }
    fig_value_free(&val);
    return fig_eval(node->as.call.args[1], state);
}

/* ------------------------------------------------------------------ */
/*  panic() / assert()                                                  */
/* ------------------------------------------------------------------ */

static FigValue builtin_panic(FigNode *node, FigState *state) {
    if (!expect_argc_range(node, state, "panic", 0, 1)) return fig_null();
    if (node->as.call.arg_count == 1) {
        FigValue v = fig_eval(node->as.call.args[0], state);
        char *s = fig_value_tostring(v);
        fig_runtime_error(state, node->line, "panic: %s", s);
        fig_free(s);
        fig_value_free(&v);
    } else {
        fig_runtime_error(state, node->line, "panic: explicit panic");
    }
    exit(1);
    return fig_null();
}

static FigValue builtin_assert(FigNode *node, FigState *state) {
    if (!expect_argc_range(node, state, "assert", 1, 2)) return fig_null();
    FigValue cond = fig_eval(node->as.call.args[0], state);
    int ok = fig_value_truthy(cond);
    fig_value_free(&cond);
    if (!ok) {
        if (node->as.call.arg_count == 2) {
            FigValue msg = fig_eval(node->as.call.args[1], state);
            char *s = fig_value_tostring(msg);
            fig_runtime_error(state, node->line, "assertion failed: %s", s);
            fig_free(s);
            fig_value_free(&msg);
        } else {
            fig_runtime_error(state, node->line, "assertion failed");
        }
        exit(1);
    }
    return fig_null();
}

/* ------------------------------------------------------------------ */
/*  Dispatch table                                                      */
/* ------------------------------------------------------------------ */

typedef FigValue (*BuiltinFn)(FigNode *, FigState *);

typedef struct {
    const char *name;
    BuiltinFn fn;
} BuiltinEntry;

static const BuiltinEntry builtins[] = {
    /* I/O */
    {"print",       builtin_print},

    /* Collections */
    {"range",       builtin_range},
    {"enumerate",   builtin_enumerate},

    /* Type casting */
    {"bool",        builtin_bool},
    {"int",         builtin_int},
    {"float",       builtin_float},
    {"string",      builtin_string},
    {"str",         builtin_string},

    /* Type info */
    {"typeof",      builtin_typeof},

    /* Safe parsing */
    {"parse_int",    builtin_parse_int},
    {"parse_float",  builtin_parse_float},
    {"parse_bool",   builtin_parse_bool},
    {"parse_string", builtin_parse_string},

    /* Type reflection */
    {"is_null",     builtin_is_null},
    {"is_int",      builtin_is_int},
    {"is_float",    builtin_is_float},
    {"is_string",   builtin_is_string},
    {"is_bool",     builtin_is_bool},
    {"is_array",    builtin_is_array},
    {"is_object",   builtin_is_object},
    {"is_fn",       builtin_is_fn},
    {"is_struct",   builtin_is_struct},

    /* Value control */
    {"default",     builtin_default},

    /* Debug / runtime */
    {"panic",       builtin_panic},
    {"assert",      builtin_assert},

    {NULL, NULL}
};

int fig_builtin_call(FigNode *node, FigState *state, FigValue *result) {
    const char *name = node->as.call.name;
    for (int i = 0; builtins[i].name != NULL; i++) {
        if (strcmp(name, builtins[i].name) == 0) {
            *result = builtins[i].fn(node, state);
            return 1;
        }
    }
    return 0;
}
