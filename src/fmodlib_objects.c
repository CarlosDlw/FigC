/*
** fmodlib_objects.c — objects builtin module for FigC
**
** Provides: keys, values, entries, len, has, get, isEmpty,
**           set, remove, clear,
**           merge, pick, omit, map, filter, forEach, reduce, mapKeys,
**           fromEntries, toList, toString,
**           equals, contains, isObject,
**           copy, deepCopy,
**           find, every, some, count,
**           freeze, assign, defaults, invert, groupBy, zip.
*/

#include "fmodlib_objects.h"
#include "fvm.h"
#include "ferror.h"
#include <string.h>

/* ---- Helper: call a FigFunction with arguments ---- */

static FigValue call_callback(FigFunction *fn, FigValue *args, int argc,
                               FigState *state) {
    fig_state_push_scope(state);

    for (int i = 0; i < fn->capture_count; i++) {
        fig_state_declare(state, fn->captures[i].name,
                          fig_value_copy(fn->captures[i].value));
    }
    for (int i = 0; i < fn->param_count && i < argc; i++) {
        fig_state_declare(state, fn->param_names[i], fig_value_copy(args[i]));
    }
    for (int i = argc; i < fn->param_count; i++) {
        fig_state_declare(state, fn->param_names[i], fig_null());
    }

    fig_value_free(&state->return_value);
    state->return_value = fig_null();
    int exec_result = fig_exec_statement(fn->body, state);

    FigValue result;
    if (exec_result == FIG_EXEC_RETURN) {
        result = state->return_value;
        state->return_value = fig_null();
    } else {
        result = fig_null();
    }

    fig_state_pop_scope(state);
    return result;
}

/* ================================================================
** Acesso e Inspeção
** ================================================================ */

/* objects.keys(obj) → list */
static FigValue obj_keys(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.keys(obj) expects an object");
        return fig_null();
    }
    FigObject *obj = args[0].as.object;
    FigList *list = fig_list_new();
    for (int i = 0; i < obj->count; i++) {
        fig_list_push(list, fig_string(obj->keys[i]));
    }
    return fig_list(list);
}

/* objects.values(obj) → list */
static FigValue obj_values(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.values(obj) expects an object");
        return fig_null();
    }
    FigObject *obj = args[0].as.object;
    FigList *list = fig_list_new();
    for (int i = 0; i < obj->count; i++) {
        fig_list_push(list, fig_value_copy(obj->values[i]));
    }
    return fig_list(list);
}

/* objects.entries(obj) → list of [key, value] */
static FigValue obj_entries(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.entries(obj) expects an object");
        return fig_null();
    }
    FigObject *obj = args[0].as.object;
    FigList *list = fig_list_new();
    for (int i = 0; i < obj->count; i++) {
        FigList *pair = fig_list_new();
        fig_list_push(pair, fig_string(obj->keys[i]));
        fig_list_push(pair, fig_value_copy(obj->values[i]));
        fig_list_push(list, fig_list(pair));
    }
    return fig_list(list);
}

/* objects.len(obj) → int */
static FigValue obj_len(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.len(obj) expects an object");
        return fig_null();
    }
    return fig_int(args[0].as.object->count);
}

/* objects.has(obj, key) → bool */
static FigValue obj_has(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "objects.has(obj, key) expects an object and a string");
        return fig_null();
    }
    FigValue *val = fig_object_get(args[0].as.object, args[1].as.string);
    return fig_bool(val != NULL);
}

/* objects.get(obj, key, default?) → value */
static FigValue obj_get(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "objects.get(obj, key) expects an object and a string");
        return fig_null();
    }
    FigValue *val = fig_object_get(args[0].as.object, args[1].as.string);
    if (val) return fig_value_copy(*val);
    if (argc >= 3) return fig_value_copy(args[2]);
    return fig_null();
}

/* objects.isEmpty(obj) → bool */
static FigValue obj_isEmpty(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.isEmpty(obj) expects an object");
        return fig_null();
    }
    return fig_bool(args[0].as.object->count == 0);
}

/* ================================================================
** Adição e Remoção
** ================================================================ */

/* objects.set(obj, key, value) → new object */
static FigValue obj_set(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[0].type != VAL_OBJECT || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "objects.set(obj, key, value) expects an object, a string, and a value");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigObject *result = fig_object_new();
    for (int i = 0; i < src->count; i++) {
        fig_object_set(result, src->keys[i], fig_value_copy(src->values[i]));
    }
    fig_object_set(result, args[1].as.string, fig_value_copy(args[2]));
    return fig_object(result);
}

/* objects.remove(obj, key) → new object */
static FigValue obj_remove(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "objects.remove(obj, key) expects an object and a string");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    const char *key = args[1].as.string;
    FigObject *result = fig_object_new();
    for (int i = 0; i < src->count; i++) {
        if (strcmp(src->keys[i], key) != 0) {
            fig_object_set(result, src->keys[i], fig_value_copy(src->values[i]));
        }
    }
    return fig_object(result);
}

/* objects.clear(obj) → empty object */
static FigValue obj_clear(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.clear(obj) expects an object");
        return fig_null();
    }
    return fig_object(fig_object_new());
}

/* ================================================================
** Transformação
** ================================================================ */

/* objects.merge(a, b) → new object */
static FigValue obj_merge(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.merge(a, b) expects two objects");
        return fig_null();
    }
    FigObject *a = args[0].as.object;
    FigObject *b = args[1].as.object;
    FigObject *result = fig_object_new();
    for (int i = 0; i < a->count; i++) {
        fig_object_set(result, a->keys[i], fig_value_copy(a->values[i]));
    }
    for (int i = 0; i < b->count; i++) {
        fig_object_set(result, b->keys[i], fig_value_copy(b->values[i]));
    }
    return fig_object(result);
}

/* objects.pick(obj, keysList) → new object */
static FigValue obj_pick(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "objects.pick(obj, keys) expects an object and a list");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigList *keys = args[1].as.list;
    FigObject *result = fig_object_new();
    for (int i = 0; i < keys->count; i++) {
        if (keys->items[i].type != VAL_STRING) continue;
        FigValue *val = fig_object_get(src, keys->items[i].as.string);
        if (val) {
            fig_object_set(result, keys->items[i].as.string, fig_value_copy(*val));
        }
    }
    return fig_object(result);
}

/* objects.omit(obj, keysList) → new object */
static FigValue obj_omit(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "objects.omit(obj, keys) expects an object and a list");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigList *keys = args[1].as.list;
    FigObject *result = fig_object_new();
    for (int i = 0; i < src->count; i++) {
        int skip = 0;
        for (int j = 0; j < keys->count; j++) {
            if (keys->items[j].type == VAL_STRING &&
                strcmp(src->keys[i], keys->items[j].as.string) == 0) {
                skip = 1;
                break;
            }
        }
        if (!skip) {
            fig_object_set(result, src->keys[i], fig_value_copy(src->values[i]));
        }
    }
    return fig_object(result);
}

/* objects.map(obj, fn) → new object (fn receives key, value; returns new value) */
static FigValue obj_map(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.map(obj, fn) expects an object and a function");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigFunction *fn = args[1].as.function;
    FigObject *result = fig_object_new();
    for (int i = 0; i < src->count; i++) {
        FigValue cb_args[2];
        cb_args[0] = fig_string(src->keys[i]);
        cb_args[1] = fig_value_copy(src->values[i]);
        FigValue mapped = call_callback(fn, cb_args, 2, state);
        fig_object_set(result, src->keys[i], mapped);
        fig_value_free(&cb_args[0]);
        fig_value_free(&cb_args[1]);
    }
    return fig_object(result);
}

/* objects.filter(obj, fn) → new object */
static FigValue obj_filter(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.filter(obj, fn) expects an object and a function");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigFunction *fn = args[1].as.function;
    FigObject *result = fig_object_new();
    for (int i = 0; i < src->count; i++) {
        FigValue cb_args[2];
        cb_args[0] = fig_string(src->keys[i]);
        cb_args[1] = fig_value_copy(src->values[i]);
        FigValue pred = call_callback(fn, cb_args, 2, state);
        if (fig_value_truthy(pred)) {
            fig_object_set(result, src->keys[i], fig_value_copy(src->values[i]));
        }
        fig_value_free(&pred);
        fig_value_free(&cb_args[0]);
        fig_value_free(&cb_args[1]);
    }
    return fig_object(result);
}

/* objects.forEach(obj, fn) → null */
static FigValue obj_forEach(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.forEach(obj, fn) expects an object and a function");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigFunction *fn = args[1].as.function;
    for (int i = 0; i < src->count; i++) {
        FigValue cb_args[2];
        cb_args[0] = fig_string(src->keys[i]);
        cb_args[1] = fig_value_copy(src->values[i]);
        FigValue result = call_callback(fn, cb_args, 2, state);
        fig_value_free(&result);
        fig_value_free(&cb_args[0]);
        fig_value_free(&cb_args[1]);
    }
    return fig_null();
}

/* objects.reduce(obj, fn, initial) → value */
static FigValue obj_reduce(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[0].type != VAL_OBJECT || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.reduce(obj, fn, initial) expects an object, a function, and an initial value");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigFunction *fn = args[1].as.function;
    FigValue acc = fig_value_copy(args[2]);
    for (int i = 0; i < src->count; i++) {
        FigValue cb_args[3];
        cb_args[0] = acc;
        cb_args[1] = fig_string(src->keys[i]);
        cb_args[2] = fig_value_copy(src->values[i]);
        acc = call_callback(fn, cb_args, 3, state);
        fig_value_free(&cb_args[0]);
        fig_value_free(&cb_args[1]);
        fig_value_free(&cb_args[2]);
    }
    return acc;
}

/* objects.mapKeys(obj, fn) → new object */
static FigValue obj_mapKeys(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.mapKeys(obj, fn) expects an object and a function");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigFunction *fn = args[1].as.function;
    FigObject *result = fig_object_new();
    for (int i = 0; i < src->count; i++) {
        FigValue cb_args[1];
        cb_args[0] = fig_string(src->keys[i]);
        FigValue new_key = call_callback(fn, cb_args, 1, state);
        if (new_key.type == VAL_STRING) {
            fig_object_set(result, new_key.as.string, fig_value_copy(src->values[i]));
        }
        fig_value_free(&new_key);
        fig_value_free(&cb_args[0]);
    }
    return fig_object(result);
}

/* ================================================================
** Conversão
** ================================================================ */

/* objects.fromEntries(list) → object */
static FigValue obj_fromEntries(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "objects.fromEntries(entries) expects a list of [key, value] pairs");
        return fig_null();
    }
    FigList *entries = args[0].as.list;
    FigObject *result = fig_object_new();
    for (int i = 0; i < entries->count; i++) {
        if (entries->items[i].type != VAL_LIST) continue;
        FigList *pair = entries->items[i].as.list;
        if (pair->count < 2 || pair->items[0].type != VAL_STRING) continue;
        fig_object_set(result, pair->items[0].as.string, fig_value_copy(pair->items[1]));
    }
    return fig_object(result);
}

/* objects.toList(obj) → list of [key, value]  (alias of entries) */
static FigValue obj_toList(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    return obj_entries(args, argc, state, udata);
}

/* objects.toString(obj) → string */
static FigValue obj_toString(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.toString(obj) expects an object");
        return fig_null();
    }
    char *str = fig_value_tostring(args[0]);
    FigValue result = fig_string(str);
    free(str);
    return result;
}

/* ================================================================
** Comparação e Teste
** ================================================================ */

/* objects.equals(a, b) → bool  (deep equality) */
static FigValue obj_equals(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.equals(a, b) expects two objects");
        return fig_null();
    }
    FigObject *a = args[0].as.object;
    FigObject *b = args[1].as.object;
    if (a->count != b->count) return fig_bool(0);
    for (int i = 0; i < a->count; i++) {
        FigValue *bval = fig_object_get(b, a->keys[i]);
        if (!bval) return fig_bool(0);
        if (!fig_values_equal(&a->values[i], bval)) return fig_bool(0);
    }
    return fig_bool(1);
}

/* objects.contains(obj, value) → bool */
static FigValue obj_contains(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.contains(obj, value) expects an object and a value");
        return fig_null();
    }
    FigObject *obj = args[0].as.object;
    for (int i = 0; i < obj->count; i++) {
        if (fig_values_equal(&obj->values[i], &args[1])) return fig_bool(1);
    }
    return fig_bool(0);
}

/* objects.isObject(value) → bool */
static FigValue obj_isObject(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_bool(0);
    return fig_bool(args[0].type == VAL_OBJECT);
}

/* ================================================================
** Cópia
** ================================================================ */

/* objects.copy(obj) → shallow copy */
static FigValue obj_copy(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.copy(obj) expects an object");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigObject *result = fig_object_new();
    for (int i = 0; i < src->count; i++) {
        fig_object_set(result, src->keys[i], fig_value_copy(src->values[i]));
    }
    return fig_object(result);
}

/* objects.deepCopy(obj) → deep copy */
static FigValue obj_deepCopy(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.deepCopy(obj) expects an object");
        return fig_null();
    }
    return fig_value_copy(args[0]);
}

/* ================================================================
** Iteração Avançada
** ================================================================ */

/* objects.find(obj, fn) → [key, value] | null */
static FigValue obj_find(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.find(obj, fn) expects an object and a function");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigFunction *fn = args[1].as.function;
    for (int i = 0; i < src->count; i++) {
        FigValue cb_args[2];
        cb_args[0] = fig_string(src->keys[i]);
        cb_args[1] = fig_value_copy(src->values[i]);
        FigValue pred = call_callback(fn, cb_args, 2, state);
        int truthy = fig_value_truthy(pred);
        fig_value_free(&pred);
        if (truthy) {
            FigList *pair = fig_list_new();
            fig_list_push(pair, cb_args[0]);
            fig_list_push(pair, cb_args[1]);
            return fig_list(pair);
        }
        fig_value_free(&cb_args[0]);
        fig_value_free(&cb_args[1]);
    }
    return fig_null();
}

/* objects.every(obj, fn) → bool */
static FigValue obj_every(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.every(obj, fn) expects an object and a function");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigFunction *fn = args[1].as.function;
    for (int i = 0; i < src->count; i++) {
        FigValue cb_args[2];
        cb_args[0] = fig_string(src->keys[i]);
        cb_args[1] = fig_value_copy(src->values[i]);
        FigValue pred = call_callback(fn, cb_args, 2, state);
        int truthy = fig_value_truthy(pred);
        fig_value_free(&pred);
        fig_value_free(&cb_args[0]);
        fig_value_free(&cb_args[1]);
        if (!truthy) return fig_bool(0);
    }
    return fig_bool(1);
}

/* objects.some(obj, fn) → bool */
static FigValue obj_some(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.some(obj, fn) expects an object and a function");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigFunction *fn = args[1].as.function;
    for (int i = 0; i < src->count; i++) {
        FigValue cb_args[2];
        cb_args[0] = fig_string(src->keys[i]);
        cb_args[1] = fig_value_copy(src->values[i]);
        FigValue pred = call_callback(fn, cb_args, 2, state);
        int truthy = fig_value_truthy(pred);
        fig_value_free(&pred);
        fig_value_free(&cb_args[0]);
        fig_value_free(&cb_args[1]);
        if (truthy) return fig_bool(1);
    }
    return fig_bool(0);
}

/* objects.count(obj, fn) → int */
static FigValue obj_count(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.count(obj, fn) expects an object and a function");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigFunction *fn = args[1].as.function;
    int n = 0;
    for (int i = 0; i < src->count; i++) {
        FigValue cb_args[2];
        cb_args[0] = fig_string(src->keys[i]);
        cb_args[1] = fig_value_copy(src->values[i]);
        FigValue pred = call_callback(fn, cb_args, 2, state);
        if (fig_value_truthy(pred)) n++;
        fig_value_free(&pred);
        fig_value_free(&cb_args[0]);
        fig_value_free(&cb_args[1]);
    }
    return fig_int(n);
}

/* ================================================================
** Utilitários
** ================================================================ */

/* objects.freeze(obj) → deep copy */
static FigValue obj_freeze(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    return obj_deepCopy(args, argc, state, udata);
}

/* objects.assign(target, ...sources) → new object */
static FigValue obj_assign(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.assign(target, ...sources) expects objects");
        return fig_null();
    }
    FigObject *result = fig_object_new();
    for (int a = 0; a < argc; a++) {
        if (args[a].type != VAL_OBJECT) continue;
        FigObject *src = args[a].as.object;
        for (int i = 0; i < src->count; i++) {
            fig_object_set(result, src->keys[i], fig_value_copy(src->values[i]));
        }
    }
    return fig_object(result);
}

/* objects.defaults(obj, defaults) → new object */
static FigValue obj_defaults(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_OBJECT || args[1].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.defaults(obj, defaults) expects two objects");
        return fig_null();
    }
    FigObject *obj = args[0].as.object;
    FigObject *defs = args[1].as.object;
    FigObject *result = fig_object_new();
    /* Copy all from defaults first */
    for (int i = 0; i < defs->count; i++) {
        fig_object_set(result, defs->keys[i], fig_value_copy(defs->values[i]));
    }
    /* Then override with obj (obj takes precedence) */
    for (int i = 0; i < obj->count; i++) {
        fig_object_set(result, obj->keys[i], fig_value_copy(obj->values[i]));
    }
    return fig_object(result);
}

/* objects.invert(obj) → new object (swap keys ↔ values) */
static FigValue obj_invert(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "objects.invert(obj) expects an object");
        return fig_null();
    }
    FigObject *src = args[0].as.object;
    FigObject *result = fig_object_new();
    for (int i = 0; i < src->count; i++) {
        char *key_str = fig_value_tostring(src->values[i]);
        fig_object_set(result, key_str, fig_string(src->keys[i]));
        free(key_str);
    }
    return fig_object(result);
}

/* objects.groupBy(list, fn) → object */
static FigValue obj_groupBy(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "objects.groupBy(list, fn) expects a list and a function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    FigObject *result = fig_object_new();
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[1];
        cb_args[0] = fig_value_copy(list->items[i]);
        FigValue key_val = call_callback(fn, cb_args, 1, state);
        char *key_str = fig_value_tostring(key_val);
        FigValue *existing = fig_object_get(result, key_str);
        if (existing && existing->type == VAL_LIST) {
            fig_list_push(existing->as.list, fig_value_copy(list->items[i]));
        } else {
            FigList *group = fig_list_new();
            fig_list_push(group, fig_value_copy(list->items[i]));
            fig_object_set(result, key_str, fig_list(group));
        }
        free(key_str);
        fig_value_free(&key_val);
        fig_value_free(&cb_args[0]);
    }
    return fig_object(result);
}

/* objects.zip(keys, values) → object */
static FigValue obj_zip(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "objects.zip(keys, values) expects two lists");
        return fig_null();
    }
    FigList *keys = args[0].as.list;
    FigList *vals = args[1].as.list;
    int len = keys->count < vals->count ? keys->count : vals->count;
    FigObject *result = fig_object_new();
    for (int i = 0; i < len; i++) {
        if (keys->items[i].type != VAL_STRING) continue;
        fig_object_set(result, keys->items[i].as.string, fig_value_copy(vals->items[i]));
    }
    return fig_object(result);
}

/* ================================================================
** Init — register all 37 functions
** ================================================================ */

FigValue objects_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Access & Inspection */
    fig_object_set(obj, "keys",       fig_native_fn("keys",       obj_keys,       NULL));
    fig_object_set(obj, "values",     fig_native_fn("values",     obj_values,     NULL));
    fig_object_set(obj, "entries",    fig_native_fn("entries",    obj_entries,    NULL));
    fig_object_set(obj, "len",        fig_native_fn("len",        obj_len,        NULL));
    fig_object_set(obj, "has",        fig_native_fn("has",        obj_has,        NULL));
    fig_object_set(obj, "get",        fig_native_fn("get",        obj_get,        NULL));
    fig_object_set(obj, "isEmpty",    fig_native_fn("isEmpty",    obj_isEmpty,    NULL));

    /* Addition & Removal */
    fig_object_set(obj, "set",        fig_native_fn("set",        obj_set,        NULL));
    fig_object_set(obj, "remove",     fig_native_fn("remove",     obj_remove,     NULL));
    fig_object_set(obj, "clear",      fig_native_fn("clear",      obj_clear,      NULL));

    /* Transformation */
    fig_object_set(obj, "merge",      fig_native_fn("merge",      obj_merge,      NULL));
    fig_object_set(obj, "pick",       fig_native_fn("pick",       obj_pick,       NULL));
    fig_object_set(obj, "omit",       fig_native_fn("omit",       obj_omit,       NULL));
    fig_object_set(obj, "map",        fig_native_fn("map",        obj_map,        NULL));
    fig_object_set(obj, "filter",     fig_native_fn("filter",     obj_filter,     NULL));
    fig_object_set(obj, "forEach",    fig_native_fn("forEach",    obj_forEach,    NULL));
    fig_object_set(obj, "reduce",     fig_native_fn("reduce",     obj_reduce,     NULL));
    fig_object_set(obj, "mapKeys",    fig_native_fn("mapKeys",    obj_mapKeys,    NULL));

    /* Conversion */
    fig_object_set(obj, "fromEntries", fig_native_fn("fromEntries", obj_fromEntries, NULL));
    fig_object_set(obj, "toList",     fig_native_fn("toList",     obj_toList,     NULL));
    fig_object_set(obj, "toString",   fig_native_fn("toString",   obj_toString,   NULL));

    /* Comparison & Test */
    fig_object_set(obj, "equals",     fig_native_fn("equals",     obj_equals,     NULL));
    fig_object_set(obj, "contains",   fig_native_fn("contains",   obj_contains,   NULL));
    fig_object_set(obj, "isObject",   fig_native_fn("isObject",   obj_isObject,   NULL));

    /* Copy */
    fig_object_set(obj, "copy",       fig_native_fn("copy",       obj_copy,       NULL));
    fig_object_set(obj, "deepCopy",   fig_native_fn("deepCopy",   obj_deepCopy,   NULL));

    /* Advanced Iteration */
    fig_object_set(obj, "find",       fig_native_fn("find",       obj_find,       NULL));
    fig_object_set(obj, "every",      fig_native_fn("every",      obj_every,      NULL));
    fig_object_set(obj, "some",       fig_native_fn("some",       obj_some,       NULL));
    fig_object_set(obj, "count",      fig_native_fn("count",      obj_count,      NULL));

    /* Utilities */
    fig_object_set(obj, "freeze",     fig_native_fn("freeze",     obj_freeze,     NULL));
    fig_object_set(obj, "assign",     fig_native_fn("assign",     obj_assign,     NULL));
    fig_object_set(obj, "defaults",   fig_native_fn("defaults",   obj_defaults,   NULL));
    fig_object_set(obj, "invert",     fig_native_fn("invert",     obj_invert,     NULL));
    fig_object_set(obj, "groupBy",    fig_native_fn("groupBy",    obj_groupBy,    NULL));
    fig_object_set(obj, "zip",        fig_native_fn("zip",        obj_zip,        NULL));

    return fig_object(obj);
}
