/*
** fmodlib_arrays.c — arrays builtin module for FigC
**
** Provides: len, get, first, last, isEmpty,
**           push, pop, unshift, shift, insert, remove, clear,
**           indexOf, lastIndexOf, contains, find, findIndex, count,
**           map, filter, reduce, forEach, flat, flatMap,
**           sort, reverse,
**           slice, concat, join, zip, chunk,
**           every, some,
**           unique, diff, intersect,
**           clone,
**           sum, min, max.
*/

#include "fmodlib_arrays.h"
#include "fvm.h"
#include "fmem.h"
#include "ferror.h"

/* ---- Helper: call a FigFunction with arguments ---- */

static FigValue call_callback(FigFunction *fn, FigValue *args, int argc,
                               FigState *state) {
    fig_state_push_scope(state);

    /* Load captures */
    for (int i = 0; i < fn->capture_count; i++) {
        fig_state_declare(state, fn->captures[i].name,
                          fig_value_copy(fn->captures[i].value));
    }

    /* Bind parameters */
    for (int i = 0; i < fn->param_count && i < argc; i++) {
        fig_state_declare(state, fn->param_names[i], fig_value_copy(args[i]));
    }
    /* Fill missing params with null */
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

/* ---- Helper: extract numeric value as double ---- */

static int to_number(FigValue v, double *out) {
    if (v.type == VAL_INT) { *out = (double)v.as.integer; return 1; }
    if (v.type == VAL_FLOAT) { *out = v.as.number; return 1; }
    return 0;
}

/* ==== Access and Information ==== */

/* arrays.len(list) → int */
static FigValue arr_len(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.len(list) expects a list");
        return fig_null();
    }
    return fig_int(args[0].as.list->count);
}

/* arrays.get(list, index, default?) → value */
static FigValue arr_get(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "arrays.get(list, index, default?) expects list and int");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    fig_Integer idx = args[1].as.integer;
    if (idx < 0 || idx >= list->count) {
        return argc >= 3 ? fig_value_copy(args[2]) : fig_null();
    }
    return fig_value_copy(list->items[idx]);
}

/* arrays.first(list) → value */
static FigValue arr_first(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.first(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) return fig_null();
    return fig_value_copy(list->items[0]);
}

/* arrays.last(list) → value */
static FigValue arr_last(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.last(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) return fig_null();
    return fig_value_copy(list->items[list->count - 1]);
}

/* arrays.isEmpty(list) → bool */
static FigValue arr_isEmpty(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.isEmpty(list) expects a list");
        return fig_null();
    }
    return fig_bool(args[0].as.list->count == 0);
}

/* ==== Addition and Removal ==== */

/* arrays.push(list, value) → list */
static FigValue arr_push(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.push(list, value) expects a list");
        return fig_null();
    }
    fig_list_push(args[0].as.list, fig_value_copy(args[1]));
    return fig_value_copy(args[0]);
}

/* arrays.pop(list) → value */
static FigValue arr_pop(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.pop(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) return fig_null();
    FigValue val = list->items[--list->count];
    return val;
}

/* arrays.unshift(list, value) → list */
static FigValue arr_unshift(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.unshift(list, value) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    /* Ensure capacity */
    if (list->count >= list->capacity) {
        list->capacity *= 2;
        list->items = fig_realloc(list->items, sizeof(FigValue) * list->capacity);
    }
    /* Shift all elements right by one */
    for (int i = list->count; i > 0; i--) {
        list->items[i] = list->items[i - 1];
    }
    list->items[0] = fig_value_copy(args[1]);
    list->count++;
    return fig_value_copy(args[0]);
}

/* arrays.shift(list) → value */
static FigValue arr_shift(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.shift(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) return fig_null();
    FigValue val = list->items[0];
    /* Shift all elements left */
    for (int i = 0; i < list->count - 1; i++) {
        list->items[i] = list->items[i + 1];
    }
    list->count--;
    return val;
}

/* arrays.insert(list, index, value) → list */
static FigValue arr_insert(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[0].type != VAL_LIST || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "arrays.insert(list, index, value) expects list, int, value");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    fig_Integer idx = args[1].as.integer;
    if (idx < 0) idx = 0;
    if (idx > list->count) idx = list->count;
    /* Ensure capacity */
    if (list->count >= list->capacity) {
        list->capacity *= 2;
        list->items = fig_realloc(list->items, sizeof(FigValue) * list->capacity);
    }
    /* Shift elements right from idx */
    for (int i = list->count; i > idx; i--) {
        list->items[i] = list->items[i - 1];
    }
    list->items[idx] = fig_value_copy(args[2]);
    list->count++;
    return fig_value_copy(args[0]);
}

/* arrays.remove(list, index) → value */
static FigValue arr_remove(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "arrays.remove(list, index) expects list and int");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    fig_Integer idx = args[1].as.integer;
    if (idx < 0 || idx >= list->count) {
        fig_runtime_error(state, 0, "arrays.remove: index %lld out of bounds", idx);
        return fig_null();
    }
    FigValue val = list->items[idx];
    /* Shift elements left */
    for (int i = (int)idx; i < list->count - 1; i++) {
        list->items[i] = list->items[i + 1];
    }
    list->count--;
    return val;
}

/* arrays.clear(list) → list */
static FigValue arr_clear(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.clear(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    for (int i = 0; i < list->count; i++) {
        fig_value_free(&list->items[i]);
    }
    list->count = 0;
    return fig_value_copy(args[0]);
}

/* ==== Search ==== */

/* arrays.indexOf(list, value) → int */
static FigValue arr_indexOf(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.indexOf(list, value) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    for (int i = 0; i < list->count; i++) {
        if (fig_values_equal(&list->items[i], &args[1])) {
            return fig_int(i);
        }
    }
    return fig_int(-1);
}

/* arrays.lastIndexOf(list, value) → int */
static FigValue arr_lastIndexOf(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.lastIndexOf(list, value) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    for (int i = list->count - 1; i >= 0; i--) {
        if (fig_values_equal(&list->items[i], &args[1])) {
            return fig_int(i);
        }
    }
    return fig_int(-1);
}

/* arrays.contains(list, value) → bool */
static FigValue arr_contains(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.contains(list, value) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    for (int i = 0; i < list->count; i++) {
        if (fig_values_equal(&list->items[i], &args[1])) {
            return fig_bool(1);
        }
    }
    return fig_bool(0);
}

/* arrays.find(list, fn) → value */
static FigValue arr_find(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.find(list, fn) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[1] = { list->items[i] };
        FigValue result = call_callback(fn, cb_args, 1, state);
        int truthy = fig_value_truthy(result);
        fig_value_free(&result);
        if (truthy) return fig_value_copy(list->items[i]);
    }
    return fig_null();
}

/* arrays.findIndex(list, fn) → int */
static FigValue arr_findIndex(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.findIndex(list, fn) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[1] = { list->items[i] };
        FigValue result = call_callback(fn, cb_args, 1, state);
        int truthy = fig_value_truthy(result);
        fig_value_free(&result);
        if (truthy) return fig_int(i);
    }
    return fig_int(-1);
}

/* arrays.count(list, fn) → int */
static FigValue arr_count(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.count(list, fn) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    int cnt = 0;
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[1] = { list->items[i] };
        FigValue result = call_callback(fn, cb_args, 1, state);
        if (fig_value_truthy(result)) cnt++;
        fig_value_free(&result);
    }
    return fig_int(cnt);
}

/* ==== Transformation ==== */

/* arrays.map(list, fn) → list */
static FigValue arr_map(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.map(list, fn) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    FigList *result = fig_list_new();
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[2] = { list->items[i], fig_int(i) };
        FigValue mapped = call_callback(fn, cb_args, fn->param_count > 1 ? 2 : 1, state);
        fig_list_push(result, mapped);
    }
    return fig_list(result);
}

/* arrays.filter(list, fn) → list */
static FigValue arr_filter(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.filter(list, fn) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    FigList *result = fig_list_new();
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[1] = { list->items[i] };
        FigValue test = call_callback(fn, cb_args, 1, state);
        if (fig_value_truthy(test)) {
            fig_list_push(result, fig_value_copy(list->items[i]));
        }
        fig_value_free(&test);
    }
    return fig_list(result);
}

/* arrays.reduce(list, fn, initial?) → value */
static FigValue arr_reduce(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.reduce(list, fn, initial?) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    int start = 0;
    FigValue acc;
    if (argc >= 3) {
        acc = fig_value_copy(args[2]);
    } else if (list->count > 0) {
        acc = fig_value_copy(list->items[0]);
        start = 1;
    } else {
        fig_runtime_error(state, 0, "arrays.reduce on empty list without initial value");
        return fig_null();
    }
    for (int i = start; i < list->count; i++) {
        FigValue cb_args[2] = { acc, list->items[i] };
        FigValue new_acc = call_callback(fn, cb_args, 2, state);
        fig_value_free(&acc);
        acc = new_acc;
    }
    return acc;
}

/* arrays.forEach(list, fn) → null */
static FigValue arr_forEach(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.forEach(list, fn) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[2] = { list->items[i], fig_int(i) };
        FigValue result = call_callback(fn, cb_args, fn->param_count > 1 ? 2 : 1, state);
        fig_value_free(&result);
    }
    return fig_null();
}

/* arrays.flat(list) → list */
static FigValue arr_flat(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.flat(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigList *result = fig_list_new();
    for (int i = 0; i < list->count; i++) {
        if (list->items[i].type == VAL_LIST) {
            FigList *inner = list->items[i].as.list;
            for (int j = 0; j < inner->count; j++) {
                fig_list_push(result, fig_value_copy(inner->items[j]));
            }
        } else {
            fig_list_push(result, fig_value_copy(list->items[i]));
        }
    }
    return fig_list(result);
}

/* arrays.flatMap(list, fn) → list */
static FigValue arr_flatMap(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.flatMap(list, fn) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    FigList *result = fig_list_new();
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[1] = { list->items[i] };
        FigValue mapped = call_callback(fn, cb_args, 1, state);
        if (mapped.type == VAL_LIST) {
            FigList *inner = mapped.as.list;
            for (int j = 0; j < inner->count; j++) {
                fig_list_push(result, fig_value_copy(inner->items[j]));
            }
            fig_value_free(&mapped);
        } else {
            fig_list_push(result, mapped);
        }
    }
    return fig_list(result);
}

/* ==== Sorting ==== */

/* Quicksort state for sort with comparator */
static FigFunction *sort_comparator;
static FigState *sort_state;

static int compare_default(const void *a, const void *b) {
    const FigValue *va = (const FigValue *)a;
    const FigValue *vb = (const FigValue *)b;
    double na, nb;
    if (to_number(*va, &na) && to_number(*vb, &nb)) {
        if (na < nb) return -1;
        if (na > nb) return 1;
        return 0;
    }
    /* Fallback: compare as strings */
    char *sa = fig_value_tostring(*va);
    char *sb = fig_value_tostring(*vb);
    int cmp = strcmp(sa, sb);
    fig_free(sa);
    fig_free(sb);
    return cmp;
}

static int compare_with_fn(const void *a, const void *b) {
    const FigValue *va = (const FigValue *)a;
    const FigValue *vb = (const FigValue *)b;
    FigValue cb_args[2] = { *va, *vb };
    FigValue result = call_callback(sort_comparator, cb_args, 2, sort_state);
    int cmp = 0;
    if (result.type == VAL_INT) cmp = (int)result.as.integer;
    else if (result.type == VAL_FLOAT) cmp = (int)result.as.number;
    fig_value_free(&result);
    return cmp;
}

/* arrays.sort(list, fn?) → list */
static FigValue arr_sort(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.sort(list, fn?) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count <= 1) return fig_value_copy(args[0]);

    if (argc >= 2 && args[1].type == VAL_FUNCTION) {
        sort_comparator = args[1].as.function;
        sort_state = state;
        qsort(list->items, list->count, sizeof(FigValue), compare_with_fn);
        sort_comparator = NULL;
        sort_state = NULL;
    } else {
        qsort(list->items, list->count, sizeof(FigValue), compare_default);
    }
    return fig_value_copy(args[0]);
}

/* arrays.reverse(list) → list */
static FigValue arr_reverse(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.reverse(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    for (int i = 0, j = list->count - 1; i < j; i++, j--) {
        FigValue tmp = list->items[i];
        list->items[i] = list->items[j];
        list->items[j] = tmp;
    }
    return fig_value_copy(args[0]);
}

/* ==== Slicing and Combining ==== */

/* arrays.slice(list, start, end?) → list */
static FigValue arr_slice(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "arrays.slice(list, start, end?) expects list and int");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    int start = (int)args[1].as.integer;
    int end = list->count;
    if (argc >= 3 && args[2].type == VAL_INT) {
        end = (int)args[2].as.integer;
    }
    if (start < 0) start = 0;
    if (end > list->count) end = list->count;
    if (start > end) start = end;
    FigList *result = fig_list_new();
    for (int i = start; i < end; i++) {
        fig_list_push(result, fig_value_copy(list->items[i]));
    }
    return fig_list(result);
}

/* arrays.concat(list1, list2) → list */
static FigValue arr_concat(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.concat(list1, list2) expects two lists");
        return fig_null();
    }
    FigList *a = args[0].as.list;
    FigList *b = args[1].as.list;
    FigList *result = fig_list_new();
    for (int i = 0; i < a->count; i++) {
        fig_list_push(result, fig_value_copy(a->items[i]));
    }
    for (int i = 0; i < b->count; i++) {
        fig_list_push(result, fig_value_copy(b->items[i]));
    }
    return fig_list(result);
}

/* arrays.join(list, separator?) → string */
static FigValue arr_join(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.join(list, separator?) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    const char *sep = ",";
    if (argc >= 2 && args[1].type == VAL_STRING) {
        sep = args[1].as.string;
    }
    int sep_len = (int)strlen(sep);

    /* Build string */
    int buf_cap = 256;
    int buf_len = 0;
    char *buf = fig_alloc(buf_cap);
    buf[0] = '\0';

    for (int i = 0; i < list->count; i++) {
        if (i > 0) {
            while (buf_len + sep_len + 1 > buf_cap) {
                buf_cap *= 2;
                buf = fig_realloc(buf, buf_cap);
            }
            memcpy(buf + buf_len, sep, sep_len);
            buf_len += sep_len;
            buf[buf_len] = '\0';
        }
        char *s = fig_value_tostring(list->items[i]);
        int slen = (int)strlen(s);
        while (buf_len + slen + 1 > buf_cap) {
            buf_cap *= 2;
            buf = fig_realloc(buf, buf_cap);
        }
        memcpy(buf + buf_len, s, slen);
        buf_len += slen;
        buf[buf_len] = '\0';
        fig_free(s);
    }

    FigValue result = fig_string(buf);
    fig_free(buf);
    return result;
}

/* arrays.zip(list1, list2) → list */
static FigValue arr_zip(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.zip(list1, list2) expects two lists");
        return fig_null();
    }
    FigList *a = args[0].as.list;
    FigList *b = args[1].as.list;
    int len = a->count < b->count ? a->count : b->count;
    FigList *result = fig_list_new();
    for (int i = 0; i < len; i++) {
        FigList *pair = fig_list_new();
        fig_list_push(pair, fig_value_copy(a->items[i]));
        fig_list_push(pair, fig_value_copy(b->items[i]));
        fig_list_push(result, fig_list(pair));
    }
    return fig_list(result);
}

/* arrays.chunk(list, size) → list */
static FigValue arr_chunk(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "arrays.chunk(list, size) expects list and int");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    int size = (int)args[1].as.integer;
    if (size <= 0) {
        fig_runtime_error(state, 0, "arrays.chunk: size must be > 0");
        return fig_null();
    }
    FigList *result = fig_list_new();
    for (int i = 0; i < list->count; i += size) {
        FigList *chunk = fig_list_new();
        for (int j = i; j < i + size && j < list->count; j++) {
            fig_list_push(chunk, fig_value_copy(list->items[j]));
        }
        fig_list_push(result, fig_list(chunk));
    }
    return fig_list(result);
}

/* ==== Predicates ==== */

/* arrays.every(list, fn) → bool */
static FigValue arr_every(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.every(list, fn) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[1] = { list->items[i] };
        FigValue result = call_callback(fn, cb_args, 1, state);
        int truthy = fig_value_truthy(result);
        fig_value_free(&result);
        if (!truthy) return fig_bool(0);
    }
    return fig_bool(1);
}

/* arrays.some(list, fn) → bool */
static FigValue arr_some(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "arrays.some(list, fn) expects list and function");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigFunction *fn = args[1].as.function;
    for (int i = 0; i < list->count; i++) {
        FigValue cb_args[1] = { list->items[i] };
        FigValue result = call_callback(fn, cb_args, 1, state);
        int truthy = fig_value_truthy(result);
        fig_value_free(&result);
        if (truthy) return fig_bool(1);
    }
    return fig_bool(0);
}

/* ==== Sets ==== */

/* arrays.unique(list) → list */
static FigValue arr_unique(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.unique(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigList *result = fig_list_new();
    for (int i = 0; i < list->count; i++) {
        int found = 0;
        for (int j = 0; j < result->count; j++) {
            if (fig_values_equal(&list->items[i], &result->items[j])) {
                found = 1;
                break;
            }
        }
        if (!found) {
            fig_list_push(result, fig_value_copy(list->items[i]));
        }
    }
    return fig_list(result);
}

/* arrays.diff(list1, list2) → list */
static FigValue arr_diff(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.diff(list1, list2) expects two lists");
        return fig_null();
    }
    FigList *a = args[0].as.list;
    FigList *b = args[1].as.list;
    FigList *result = fig_list_new();
    for (int i = 0; i < a->count; i++) {
        int found = 0;
        for (int j = 0; j < b->count; j++) {
            if (fig_values_equal(&a->items[i], &b->items[j])) {
                found = 1;
                break;
            }
        }
        if (!found) {
            fig_list_push(result, fig_value_copy(a->items[i]));
        }
    }
    return fig_list(result);
}

/* arrays.intersect(list1, list2) → list */
static FigValue arr_intersect(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.intersect(list1, list2) expects two lists");
        return fig_null();
    }
    FigList *a = args[0].as.list;
    FigList *b = args[1].as.list;
    FigList *result = fig_list_new();
    for (int i = 0; i < a->count; i++) {
        int found = 0;
        for (int j = 0; j < b->count; j++) {
            if (fig_values_equal(&a->items[i], &b->items[j])) {
                found = 1;
                break;
            }
        }
        if (found) {
            fig_list_push(result, fig_value_copy(a->items[i]));
        }
    }
    return fig_list(result);
}

/* ==== Copy ==== */

/* arrays.clone(list) → list */
static FigValue arr_clone(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.clone(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    FigList *result = fig_list_new();
    for (int i = 0; i < list->count; i++) {
        fig_list_push(result, fig_value_copy(list->items[i]));
    }
    return fig_list(result);
}

/* ==== Math ==== */

/* arrays.sum(list) → number */
static FigValue arr_sum(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.sum(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    int has_float = 0;
    double sum = 0;
    for (int i = 0; i < list->count; i++) {
        double n;
        if (!to_number(list->items[i], &n)) {
            fig_runtime_error(state, 0, "arrays.sum: non-numeric element at index %d", i);
            return fig_null();
        }
        if (list->items[i].type == VAL_FLOAT) has_float = 1;
        sum += n;
    }
    if (has_float) return fig_float(sum);
    return fig_int((fig_Integer)sum);
}

/* arrays.min(list) → value */
static FigValue arr_min(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.min(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) return fig_null();
    int min_idx = 0;
    double min_val;
    if (!to_number(list->items[0], &min_val)) {
        fig_runtime_error(state, 0, "arrays.min: non-numeric element at index 0");
        return fig_null();
    }
    for (int i = 1; i < list->count; i++) {
        double n;
        if (!to_number(list->items[i], &n)) {
            fig_runtime_error(state, 0, "arrays.min: non-numeric element at index %d", i);
            return fig_null();
        }
        if (n < min_val) { min_val = n; min_idx = i; }
    }
    return fig_value_copy(list->items[min_idx]);
}

/* arrays.max(list) → value */
static FigValue arr_max(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "arrays.max(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) return fig_null();
    int max_idx = 0;
    double max_val;
    if (!to_number(list->items[0], &max_val)) {
        fig_runtime_error(state, 0, "arrays.max: non-numeric element at index 0");
        return fig_null();
    }
    for (int i = 1; i < list->count; i++) {
        double n;
        if (!to_number(list->items[i], &n)) {
            fig_runtime_error(state, 0, "arrays.max: non-numeric element at index %d", i);
            return fig_null();
        }
        if (n > max_val) { max_val = n; max_idx = i; }
    }
    return fig_value_copy(list->items[max_idx]);
}

/* ==== Module Initialization ==== */

FigValue arrays_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Access */
    fig_object_set(obj, "len",      fig_native_fn("len",      arr_len,      NULL));
    fig_object_set(obj, "get",      fig_native_fn("get",      arr_get,      NULL));
    fig_object_set(obj, "first",    fig_native_fn("first",    arr_first,    NULL));
    fig_object_set(obj, "last",     fig_native_fn("last",     arr_last,     NULL));
    fig_object_set(obj, "isEmpty",  fig_native_fn("isEmpty",  arr_isEmpty,  NULL));

    /* Addition / Removal */
    fig_object_set(obj, "push",     fig_native_fn("push",     arr_push,     NULL));
    fig_object_set(obj, "pop",      fig_native_fn("pop",      arr_pop,      NULL));
    fig_object_set(obj, "unshift",  fig_native_fn("unshift",  arr_unshift,  NULL));
    fig_object_set(obj, "shift",    fig_native_fn("shift",    arr_shift,    NULL));
    fig_object_set(obj, "insert",   fig_native_fn("insert",   arr_insert,   NULL));
    fig_object_set(obj, "remove",   fig_native_fn("remove",   arr_remove,   NULL));
    fig_object_set(obj, "clear",    fig_native_fn("clear",    arr_clear,    NULL));

    /* Search */
    fig_object_set(obj, "indexOf",     fig_native_fn("indexOf",     arr_indexOf,     NULL));
    fig_object_set(obj, "lastIndexOf", fig_native_fn("lastIndexOf", arr_lastIndexOf, NULL));
    fig_object_set(obj, "contains",    fig_native_fn("contains",    arr_contains,    NULL));
    fig_object_set(obj, "find",        fig_native_fn("find",        arr_find,        NULL));
    fig_object_set(obj, "findIndex",   fig_native_fn("findIndex",   arr_findIndex,   NULL));
    fig_object_set(obj, "count",       fig_native_fn("count",       arr_count,       NULL));

    /* Transformation */
    fig_object_set(obj, "map",      fig_native_fn("map",      arr_map,      NULL));
    fig_object_set(obj, "filter",   fig_native_fn("filter",   arr_filter,   NULL));
    fig_object_set(obj, "reduce",   fig_native_fn("reduce",   arr_reduce,   NULL));
    fig_object_set(obj, "forEach",  fig_native_fn("forEach",  arr_forEach,  NULL));
    fig_object_set(obj, "flat",     fig_native_fn("flat",     arr_flat,     NULL));
    fig_object_set(obj, "flatMap",  fig_native_fn("flatMap",  arr_flatMap,  NULL));

    /* Sorting */
    fig_object_set(obj, "sort",     fig_native_fn("sort",     arr_sort,     NULL));
    fig_object_set(obj, "reverse",  fig_native_fn("reverse",  arr_reverse,  NULL));

    /* Slicing */
    fig_object_set(obj, "slice",    fig_native_fn("slice",    arr_slice,    NULL));
    fig_object_set(obj, "concat",   fig_native_fn("concat",   arr_concat,   NULL));
    fig_object_set(obj, "join",     fig_native_fn("join",     arr_join,     NULL));
    fig_object_set(obj, "zip",      fig_native_fn("zip",      arr_zip,      NULL));
    fig_object_set(obj, "chunk",    fig_native_fn("chunk",    arr_chunk,    NULL));

    /* Predicates */
    fig_object_set(obj, "every",    fig_native_fn("every",    arr_every,    NULL));
    fig_object_set(obj, "some",     fig_native_fn("some",     arr_some,     NULL));

    /* Sets */
    fig_object_set(obj, "unique",    fig_native_fn("unique",    arr_unique,    NULL));
    fig_object_set(obj, "diff",      fig_native_fn("diff",      arr_diff,      NULL));
    fig_object_set(obj, "intersect", fig_native_fn("intersect", arr_intersect, NULL));

    /* Copy */
    fig_object_set(obj, "clone",    fig_native_fn("clone",    arr_clone,    NULL));

    /* Math */
    fig_object_set(obj, "sum",      fig_native_fn("sum",      arr_sum,      NULL));
    fig_object_set(obj, "min",      fig_native_fn("min",      arr_min,      NULL));
    fig_object_set(obj, "max",      fig_native_fn("max",      arr_max,      NULL));

    return fig_object(obj);
}
