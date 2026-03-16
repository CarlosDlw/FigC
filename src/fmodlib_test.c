/*
** fmodlib_test.c — figtest builtin module for FigC
**
** Provides: test, describe, skip, only, assert, assertEq, assertNeq,
**           assertError, assertNoError, assertNear, assertContains,
**           assertType, assertLength, beforeEach, afterEach, beforeAll,
**           afterAll, summary, reset, count, passed, failed, skipped.
*/

#include "fmodlib_test.h"
#include "fvm.h"
#include "fmem.h"
#include "ferror.h"

/* ---- Module State ---- */

#define FT_MAX_TESTS 1024
#define FT_MAX_HOOKS 16

typedef enum {
    FT_PASS,
    FT_FAIL,
    FT_SKIP
} FtResult;

typedef struct {
    char *name;
    char *group;        /* describe group name, or NULL */
    FtResult result;
    char *fail_msg;     /* error message if failed */
} FtEntry;

typedef struct {
    FtEntry entries[FT_MAX_TESTS];
    int count;

    /* Hooks: stored as FigValue (VAL_FUNCTION) */
    FigValue before_each[FT_MAX_HOOKS];
    int before_each_count;
    FigValue after_each[FT_MAX_HOOKS];
    int after_each_count;
    FigValue before_all[FT_MAX_HOOKS];
    int before_all_count;
    FigValue after_all[FT_MAX_HOOKS];
    int after_all_count;

    /* Current describe group */
    char *current_group;

    /* "only" mode */
    int has_only;

    /* Deferred tests for only mode */
    struct {
        char *name;
        char *group;
        FigValue fn;
        int is_only;
    } deferred[FT_MAX_TESTS];
    int deferred_count;

    /* Guard against double summary */
    int summary_called;
} FtState;

static FtState ft_state;
static int ft_initialized = 0;
static int ft_verbose = 1;

static void ft_init_state(void) {
    if (ft_initialized) return;
    memset(&ft_state, 0, sizeof(FtState));
    ft_initialized = 1;
}

/* ---- Helpers ---- */

static void run_hook_list(FigValue *hooks, int count, FigState *state) {
    for (int i = 0; i < count; i++) {
        if (!IS_FUNCTION(hooks[i])) continue;
        FigFunction *fn = AS_FUNCTION(hooks[i]);

        fig_state_push_scope(state);
        /* Load captures */
        for (int j = 0; j < fn->capture_count; j++) {
            fig_state_declare(state, fn->captures[j].name,
                              fig_value_copy(fn->captures[j].value));
        }
        fig_value_free(&state->return_value);
        state->return_value = fig_null();
        fig_exec_statement(fn->body, state);
        fig_state_pop_scope(state);
    }
}

static void run_test_fn(FigValue *fn_val, FigState *state) {
    if (!IS_FUNCTION(*fn_val)) return;
    FigFunction *fn = AS_FUNCTION(*fn_val);

    fig_state_push_scope(state);
    for (int j = 0; j < fn->capture_count; j++) {
        fig_state_declare(state, fn->captures[j].name,
                          fig_value_copy(fn->captures[j].value));
    }
    fig_value_free(&state->return_value);
    state->return_value = fig_null();
    fig_exec_statement(fn->body, state);
    fig_state_pop_scope(state);
}

static void add_entry(const char *name, const char *group,
                       FtResult result, const char *fail_msg) {
    if (ft_state.count >= FT_MAX_TESTS) return;
    FtEntry *e = &ft_state.entries[ft_state.count++];
    e->name = fig_strdup(name);
    e->group = group ? fig_strdup(group) : NULL;
    e->result = result;
    e->fail_msg = fail_msg ? fig_strdup(fail_msg) : NULL;
}

static const char *type_name(FigValueType t) {
    switch (t) {
        case VAL_NULL:       return "null";
        case VAL_BOOL:       return "bool";
        case VAL_INT:        return "int";
        case VAL_FLOAT:      return "float";
        case VAL_STRING:     return "string";
        case VAL_LIST:       return "list";
        case VAL_OBJECT:     return "object";
        case VAL_FUNCTION:   return "function";
        case VAL_STRUCT_DEF: return "struct";
        case VAL_INSTANCE:   return "instance";
        case VAL_ENUM:       return "enum";
        case VAL_NATIVE_FN:  return "native_fn";
        case VAL_FUTURE:     return "future";
    }
    return "unknown";
}

/* ---- Native function implementations ---- */

/* figtest.test(name, fn) */
static FigValue ft_test(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !IS_STRING(args[0]) || !IS_FUNCTION(args[1])) {
        fig_runtime_error(state, 0, "test(name, fn) expects string and function");
        return fig_null();
    }
    const char *name = AS_STRING(args[0]);
    char *group = ft_state.current_group ? fig_strdup(ft_state.current_group) : NULL;

    /* If "only" mode, defer — this test is not "only" */
    if (ft_state.has_only) {
        if (ft_state.deferred_count < FT_MAX_TESTS) {
            int idx = ft_state.deferred_count++;
            ft_state.deferred[idx].name = fig_strdup(name);
            ft_state.deferred[idx].group = group;
            ft_state.deferred[idx].fn = fig_value_copy(args[1]);
            ft_state.deferred[idx].is_only = 0;
        }
        return fig_null();
    }

    /* Run hooks */
    run_hook_list(ft_state.before_each, ft_state.before_each_count, state);

    /* Execute test */
    int had_error_before = state->had_error;
    state->had_error = 0;
    state->suppress_errors = 1;
    run_test_fn(&args[1], state);
    state->suppress_errors = 0;
    int test_failed = state->had_error;
    state->had_error = had_error_before;

    if (test_failed) {
        add_entry(name, group ? group : ft_state.current_group, FT_FAIL, "test body raised an error");
    } else {
        add_entry(name, group ? group : ft_state.current_group, FT_PASS, NULL);
    }

    run_hook_list(ft_state.after_each, ft_state.after_each_count, state);

    if (group) fig_free(group);
    return fig_null();
}

/* figtest.describe(name, fn) */
static FigValue ft_describe(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !IS_STRING(args[0]) || !IS_FUNCTION(args[1])) {
        fig_runtime_error(state, 0, "describe(name, fn) expects string and function");
        return fig_null();
    }
    char *prev_group = ft_state.current_group;
    ft_state.current_group = fig_strdup(AS_STRING(args[0]));

    run_test_fn(&args[1], state);

    fig_free(ft_state.current_group);
    ft_state.current_group = prev_group;
    return fig_null();
}

/* figtest.skip(name, fn) */
static FigValue ft_skip(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 2 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0, "skip(name, fn) expects string and function");
        return fig_null();
    }
    add_entry(AS_STRING(args[0]), ft_state.current_group, FT_SKIP, NULL);
    return fig_null();
}

/* figtest.only(name, fn) */
static FigValue ft_only(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !IS_STRING(args[0]) || !IS_FUNCTION(args[1])) {
        fig_runtime_error(state, 0, "only(name, fn) expects string and function");
        return fig_null();
    }
    ft_state.has_only = 1;

    if (ft_state.deferred_count < FT_MAX_TESTS) {
        int idx = ft_state.deferred_count++;
        ft_state.deferred[idx].name = fig_strdup(AS_STRING(args[0]));
        ft_state.deferred[idx].group = ft_state.current_group
            ? fig_strdup(ft_state.current_group) : NULL;
        ft_state.deferred[idx].fn = fig_value_copy(args[1]);
        ft_state.deferred[idx].is_only = 1;
    }
    return fig_null();
}

/* figtest.assert(cond, msg?) */
static FigValue ft_assert(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "assert(cond, msg?) expects at least 1 argument");
        return fig_null();
    }
    if (!fig_value_truthy(args[0])) {
        const char *msg = (argc >= 2 && IS_STRING(args[1]))
            ? AS_STRING(args[1]) : "assertion failed";
        fig_runtime_error(state, 0, "%s", msg);
    }
    return fig_null();
}

/* figtest.assertEq(a, b, msg?) */
static FigValue ft_assertEq(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "assertEq(a, b, msg?) expects at least 2 arguments");
        return fig_null();
    }
    if (!fig_values_equal(&args[0], &args[1])) {
        char *sa = fig_value_tostring(args[0]);
        char *sb = fig_value_tostring(args[1]);
        if (argc >= 3 && IS_STRING(args[2])) {
            fig_runtime_error(state, 0, "%s (expected %s, got %s)",
                              AS_STRING(args[2]), sb, sa);
        } else {
            fig_runtime_error(state, 0, "assertEq failed: expected %s, got %s", sb, sa);
        }
        fig_free(sa);
        fig_free(sb);
    }
    return fig_null();
}

/* figtest.assertNeq(a, b, msg?) */
static FigValue ft_assertNeq(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "assertNeq(a, b, msg?) expects at least 2 arguments");
        return fig_null();
    }
    if (fig_values_equal(&args[0], &args[1])) {
        char *sa = fig_value_tostring(args[0]);
        if (argc >= 3 && IS_STRING(args[2])) {
            fig_runtime_error(state, 0, "%s (values are equal: %s)",
                              AS_STRING(args[2]), sa);
        } else {
            fig_runtime_error(state, 0, "assertNeq failed: values are equal (%s)", sa);
        }
        fig_free(sa);
    }
    return fig_null();
}

/* figtest.assertError(fn, msg?) */
static FigValue ft_assertError(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_FUNCTION(args[0])) {
        fig_runtime_error(state, 0, "assertError(fn, msg?) expects a function");
        return fig_null();
    }
    int saved = state->had_error;
    state->had_error = 0;
    state->suppress_errors = 1;
    run_test_fn(&args[0], state);
    state->suppress_errors = 0;
    int errored = state->had_error;
    state->had_error = saved;
    if (!errored) {
        const char *msg = (argc >= 2 && IS_STRING(args[1]))
            ? AS_STRING(args[1]) : "expected an error but none occurred";
        fig_runtime_error(state, 0, "%s", msg);
    }
    return fig_null();
}

/* figtest.assertNoError(fn, msg?) */
static FigValue ft_assertNoError(FigValue *args, int argc,
                                   struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_FUNCTION(args[0])) {
        fig_runtime_error(state, 0, "assertNoError(fn, msg?) expects a function");
        return fig_null();
    }
    int saved = state->had_error;
    state->had_error = 0;
    state->suppress_errors = 1;
    run_test_fn(&args[0], state);
    state->suppress_errors = 0;
    int errored = state->had_error;
    state->had_error = saved;
    if (errored) {
        const char *msg = (argc >= 2 && IS_STRING(args[1]))
            ? AS_STRING(args[1]) : "expected no error but one occurred";
        fig_runtime_error(state, 0, "%s", msg);
    }
    return fig_null();
}

/* figtest.assertNear(a, b, epsilon, msg?) */
static FigValue ft_assertNear(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3) {
        fig_runtime_error(state, 0, "assertNear(a, b, epsilon, msg?) expects 3+ arguments");
        return fig_null();
    }
    fig_Number a = (IS_DOUBLE(args[0])) ? AS_DOUBLE(args[0])
                 : (IS_INT(args[0])) ? (fig_Number)AS_INT(args[0]) : 0;
    fig_Number b = (IS_DOUBLE(args[1])) ? AS_DOUBLE(args[1])
                 : (IS_INT(args[1])) ? (fig_Number)AS_INT(args[1]) : 0;
    fig_Number eps = (IS_DOUBLE(args[2])) ? AS_DOUBLE(args[2])
                   : (IS_INT(args[2])) ? (fig_Number)AS_INT(args[2]) : 0;
    fig_Number diff = a - b;
    if (diff < 0) diff = -diff;
    if (diff > eps) {
        if (argc >= 4 && IS_STRING(args[3])) {
            fig_runtime_error(state, 0, "%s (|%.14g - %.14g| = %.14g > %.14g)",
                              AS_STRING(args[3]), a, b, diff, eps);
        } else {
            fig_runtime_error(state, 0,
                "assertNear failed: |%.14g - %.14g| = %.14g > %.14g", a, b, diff, eps);
        }
    }
    return fig_null();
}

/* figtest.assertContains(container, item, msg?) */
static FigValue ft_assertContains(FigValue *args, int argc,
                                    struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "assertContains(container, item, msg?) expects 2+ arguments");
        return fig_null();
    }
    int found = 0;
    if (IS_LIST(args[0])) {
        for (int i = 0; i < AS_LIST(args[0])->count; i++) {
            if (fig_values_equal(&AS_LIST(args[0])->items[i], &args[1])) {
                found = 1;
                break;
            }
        }
    } else if (IS_STRING(args[0]) && IS_STRING(args[1])) {
        found = strstr(AS_STRING(args[0]), AS_STRING(args[1])) != NULL;
    } else {
        fig_runtime_error(state, 0, "assertContains expects list or string as container");
        return fig_null();
    }
    if (!found) {
        char *cs = fig_value_tostring(args[0]);
        char *is = fig_value_tostring(args[1]);
        if (argc >= 3 && IS_STRING(args[2])) {
            fig_runtime_error(state, 0, "%s (%s not found in %s)",
                              AS_STRING(args[2]), is, cs);
        } else {
            fig_runtime_error(state, 0, "assertContains failed: %s not found in %s", is, cs);
        }
        fig_free(cs);
        fig_free(is);
    }
    return fig_null();
}

/* figtest.assertType(val, typeName, msg?) */
static FigValue ft_assertType(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !IS_STRING(args[1])) {
        fig_runtime_error(state, 0, "assertType(val, typeName, msg?) expects value and string");
        return fig_null();
    }
    const char *actual = type_name(fig_typeof(args[0]));
    if (strcmp(actual, AS_STRING(args[1])) != 0) {
        if (argc >= 3 && IS_STRING(args[2])) {
            fig_runtime_error(state, 0, "%s (expected type '%s', got '%s')",
                              AS_STRING(args[2]), AS_STRING(args[1]), actual);
        } else {
            fig_runtime_error(state, 0,
                "assertType failed: expected '%s', got '%s'",
                AS_STRING(args[1]), actual);
        }
    }
    return fig_null();
}

/* figtest.assertLength(val, len, msg?) */
static FigValue ft_assertLength(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !IS_INT(args[1])) {
        fig_runtime_error(state, 0, "assertLength(val, len, msg?) expects value and int");
        return fig_null();
    }
    int expected = (int)AS_INT(args[1]);
    int actual = -1;
    if (IS_LIST(args[0])) {
        actual = AS_LIST(args[0])->count;
    } else if (IS_STRING(args[0])) {
        actual = (int)strlen(AS_STRING(args[0]));
    } else if (IS_OBJECT(args[0])) {
        actual = AS_OBJECT(args[0])->count;
    }
    if (actual == -1) {
        fig_runtime_error(state, 0, "assertLength: value has no length");
        return fig_null();
    }
    if (actual != expected) {
        if (argc >= 3 && IS_STRING(args[2])) {
            fig_runtime_error(state, 0, "%s (expected length %d, got %d)",
                              AS_STRING(args[2]), expected, actual);
        } else {
            fig_runtime_error(state, 0,
                "assertLength failed: expected %d, got %d", expected, actual);
        }
    }
    return fig_null();
}

/* figtest.beforeEach(fn) */
static FigValue ft_beforeEach(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_FUNCTION(args[0])) {
        fig_runtime_error(state, 0, "beforeEach(fn) expects a function");
        return fig_null();
    }
    if (ft_state.before_each_count < FT_MAX_HOOKS) {
        ft_state.before_each[ft_state.before_each_count++] = fig_value_copy(args[0]);
    }
    return fig_null();
}

/* figtest.afterEach(fn) */
static FigValue ft_afterEach(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_FUNCTION(args[0])) {
        fig_runtime_error(state, 0, "afterEach(fn) expects a function");
        return fig_null();
    }
    if (ft_state.after_each_count < FT_MAX_HOOKS) {
        ft_state.after_each[ft_state.after_each_count++] = fig_value_copy(args[0]);
    }
    return fig_null();
}

/* figtest.beforeAll(fn) */
static FigValue ft_beforeAll(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_FUNCTION(args[0])) {
        fig_runtime_error(state, 0, "beforeAll(fn) expects a function");
        return fig_null();
    }
    if (ft_state.before_all_count < FT_MAX_HOOKS) {
        ft_state.before_all[ft_state.before_all_count++] = fig_value_copy(args[0]);
    }
    return fig_null();
}

/* figtest.afterAll(fn) */
static FigValue ft_afterAll(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_FUNCTION(args[0])) {
        fig_runtime_error(state, 0, "afterAll(fn) expects a function");
        return fig_null();
    }
    if (ft_state.after_all_count < FT_MAX_HOOKS) {
        ft_state.after_all[ft_state.after_all_count++] = fig_value_copy(args[0]);
    }
    return fig_null();
}

/* figtest.summary() */
static FigValue ft_summary(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)udata; (void)state;

    if (ft_state.summary_called) return fig_null();
    ft_state.summary_called = 1;

    /* Process deferred tests (only mode) */
    if (ft_state.has_only) {
        for (int i = 0; i < ft_state.deferred_count; i++) {
            if (ft_state.deferred[i].is_only) {
                /* Run this test */
                run_hook_list(ft_state.before_each, ft_state.before_each_count, state);
                int saved = state->had_error;
                state->had_error = 0;
                state->suppress_errors = 1;
                run_test_fn(&ft_state.deferred[i].fn, state);
                state->suppress_errors = 0;
                int failed = state->had_error;
                state->had_error = saved;
                add_entry(ft_state.deferred[i].name,
                         ft_state.deferred[i].group,
                         failed ? FT_FAIL : FT_PASS,
                         failed ? "test body raised an error" : NULL);
                run_hook_list(ft_state.after_each, ft_state.after_each_count, state);
            } else {
                /* Skip non-only tests */
                add_entry(ft_state.deferred[i].name,
                         ft_state.deferred[i].group, FT_SKIP, NULL);
            }
        }
    }

    /* Count results */
    int pass_count = 0, fail_count = 0, skip_count = 0;
    for (int i = 0; i < ft_state.count; i++) {
        switch (ft_state.entries[i].result) {
            case FT_PASS: pass_count++; break;
            case FT_FAIL: fail_count++; break;
            case FT_SKIP: skip_count++; break;
        }
    }

    /* Print results */
    if (ft_verbose) {
        printf("\n");
        for (int i = 0; i < ft_state.count; i++) {
            FtEntry *e = &ft_state.entries[i];
            const char *icon = (e->result == FT_PASS) ? "\033[32m✓\033[0m"
                             : (e->result == FT_FAIL) ? "\033[31m✗\033[0m"
                             : "\033[33m○\033[0m";
            if (e->group) {
                printf("  %s %s > %s", icon, e->group, e->name);
            } else {
                printf("  %s %s", icon, e->name);
            }
            if (e->result == FT_FAIL && e->fail_msg) {
                printf(" \033[31m(%s)\033[0m", e->fail_msg);
            }
            printf("\n");
        }
        printf("\n");
    }

    if (ft_verbose) {
        printf("\033[1mResults:\033[0m %d total, ", ft_state.count);
    } else {
        printf("%d total, ", ft_state.count);
    }
    if (pass_count > 0) printf("\033[32m%d passed\033[0m", pass_count);
    if (pass_count > 0 && (fail_count > 0 || skip_count > 0)) printf(", ");
    if (fail_count > 0) printf("\033[31m%d failed\033[0m", fail_count);
    if (fail_count > 0 && skip_count > 0) printf(", ");
    if (skip_count > 0) printf("\033[33m%d skipped\033[0m", skip_count);
    printf("\n");
    if (ft_verbose) printf("\n");

    return fig_null();
}

/* figtest.reset() */
static FigValue ft_reset(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    figtest_cleanup();
    ft_init_state();
    return fig_null();
}

/* figtest.count() */
static FigValue ft_count(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_int(ft_state.count);
}

/* figtest.passed() */
static FigValue ft_passed(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    int n = 0;
    for (int i = 0; i < ft_state.count; i++)
        if (ft_state.entries[i].result == FT_PASS) n++;
    return fig_int(n);
}

/* figtest.failed() */
static FigValue ft_failed(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    int n = 0;
    for (int i = 0; i < ft_state.count; i++)
        if (ft_state.entries[i].result == FT_FAIL) n++;
    return fig_int(n);
}

/* figtest.skipped_count() */
static FigValue ft_skipped(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    int n = 0;
    for (int i = 0; i < ft_state.count; i++)
        if (ft_state.entries[i].result == FT_SKIP) n++;
    return fig_int(n);
}

/* ---- Module init ---- */

FigValue figtest_init(FigState *state) {
    (void)state;
    ft_init_state();

    FigObject *obj = fig_object_new();

    fig_object_set(obj, "test",           fig_native_fn("test",           ft_test,           NULL));
    fig_object_set(obj, "describe",       fig_native_fn("describe",       ft_describe,       NULL));
    fig_object_set(obj, "skip",           fig_native_fn("skip",           ft_skip,           NULL));
    fig_object_set(obj, "only",           fig_native_fn("only",           ft_only,           NULL));
    fig_object_set(obj, "assert",         fig_native_fn("assert",         ft_assert,         NULL));
    fig_object_set(obj, "assertEq",       fig_native_fn("assertEq",       ft_assertEq,       NULL));
    fig_object_set(obj, "assertNeq",      fig_native_fn("assertNeq",      ft_assertNeq,      NULL));
    fig_object_set(obj, "assertError",    fig_native_fn("assertError",    ft_assertError,    NULL));
    fig_object_set(obj, "assertNoError",  fig_native_fn("assertNoError",  ft_assertNoError,  NULL));
    fig_object_set(obj, "assertNear",     fig_native_fn("assertNear",     ft_assertNear,     NULL));
    fig_object_set(obj, "assertContains", fig_native_fn("assertContains", ft_assertContains, NULL));
    fig_object_set(obj, "assertType",     fig_native_fn("assertType",     ft_assertType,     NULL));
    fig_object_set(obj, "assertLength",   fig_native_fn("assertLength",   ft_assertLength,   NULL));
    fig_object_set(obj, "beforeEach",     fig_native_fn("beforeEach",     ft_beforeEach,     NULL));
    fig_object_set(obj, "afterEach",      fig_native_fn("afterEach",      ft_afterEach,      NULL));
    fig_object_set(obj, "beforeAll",      fig_native_fn("beforeAll",      ft_beforeAll,      NULL));
    fig_object_set(obj, "afterAll",       fig_native_fn("afterAll",       ft_afterAll,       NULL));
    fig_object_set(obj, "summary",        fig_native_fn("summary",        ft_summary,        NULL));
    fig_object_set(obj, "reset",          fig_native_fn("reset",          ft_reset,          NULL));
    fig_object_set(obj, "count",          fig_native_fn("count",          ft_count,          NULL));
    fig_object_set(obj, "passed",         fig_native_fn("passed",         ft_passed,         NULL));
    fig_object_set(obj, "failed",         fig_native_fn("failed",         ft_failed,         NULL));
    fig_object_set(obj, "skipped",        fig_native_fn("skipped",        ft_skipped,        NULL));

    return fig_object(obj);
}

void figtest_run_and_summarize(FigState *state) {
    /* Run beforeAll hooks */
    run_hook_list(ft_state.before_all, ft_state.before_all_count, state);

    /* The summary function handles deferred tests and output */
    ft_summary(NULL, 0, state, NULL);

    /* Run afterAll hooks */
    run_hook_list(ft_state.after_all, ft_state.after_all_count, state);
}

void figtest_set_verbose(int verbose) {
    ft_verbose = verbose;
}

void figtest_cleanup(void) {
    if (!ft_initialized) return;
    for (int i = 0; i < ft_state.count; i++) {
        fig_free(ft_state.entries[i].name);
        if (ft_state.entries[i].group) fig_free(ft_state.entries[i].group);
        if (ft_state.entries[i].fail_msg) fig_free(ft_state.entries[i].fail_msg);
    }
    for (int i = 0; i < ft_state.deferred_count; i++) {
        fig_free(ft_state.deferred[i].name);
        if (ft_state.deferred[i].group) fig_free(ft_state.deferred[i].group);
        fig_value_free(&ft_state.deferred[i].fn);
    }
    for (int i = 0; i < ft_state.before_each_count; i++)
        fig_value_free(&ft_state.before_each[i]);
    for (int i = 0; i < ft_state.after_each_count; i++)
        fig_value_free(&ft_state.after_each[i]);
    for (int i = 0; i < ft_state.before_all_count; i++)
        fig_value_free(&ft_state.before_all[i]);
    for (int i = 0; i < ft_state.after_all_count; i++)
        fig_value_free(&ft_state.after_all[i]);
    memset(&ft_state, 0, sizeof(FtState));
    ft_initialized = 0;
}
