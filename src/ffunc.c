/*
** ffunc.c — function creation and calling for FigC
*/

#include "ffunc.h"
#include "fvm.h"
#include "fmem.h"

FigFunction *fig_make_closure(FigNode *node, FigState *state) {
    FigFunction *fn = fig_alloc(sizeof(FigFunction));
    fn->obj_type = OBJ_FUNCTION;
    fn->name = node->as.fn.name ? fig_strdup(node->as.fn.name) : NULL;
    fn->param_count = node->as.fn.param_count;
    fn->has_rest = node->as.fn.has_rest;
    fn->param_names = node->as.fn.params;      /* borrowed */
    fn->defaults = node->as.fn.defaults;        /* borrowed */
    fn->optional = node->as.fn.optional;        /* borrowed */
    fn->body = node->as.fn.body;                /* borrowed */
    fn->is_async = (node->type == NODE_ASYNC_FN);

    /* Capture all visible variables */
    fn->capture_count = state->var_count;
    fn->captures = fig_alloc(sizeof(*fn->captures) *
                             (state->var_count > 0 ? state->var_count : 1));
    for (int i = 0; i < state->var_count; i++) {
        fn->captures[i].name = fig_strdup(state->vars[i].name);
        fn->captures[i].value = fig_value_copy(state->vars[i].value);
    }
    return fn;
}

FigValue fig_call_function(FigFunction *fn, FigNode *call_node,
                           FigState *state) {
    int raw_argc = call_node->as.call.arg_count;

    /* Evaluate arguments, expanding spreads */
    int capacity = raw_argc > 0 ? raw_argc * 2 : 4;
    int argc = 0;
    FigValue *args = fig_alloc(sizeof(FigValue) * capacity);
    for (int i = 0; i < raw_argc; i++) {
        if (call_node->as.call.args[i]->type == NODE_SPREAD) {
            FigValue spread = fig_eval(call_node->as.call.args[i]->as.spread.operand, state);
            if (!IS_LIST(spread)) {
                fig_runtime_error(state, call_node->as.call.args[i]->line,
                    "spread argument must be a list");
                fig_value_free(&spread);
                fig_free(args);
                return fig_null();
            }
            FigList *slist = AS_LIST(spread);
            for (int j = 0; j < slist->count; j++) {
                if (argc >= capacity) {
                    capacity *= 2;
                    args = fig_realloc(args, sizeof(FigValue) * capacity);
                }
                args[argc++] = fig_value_copy(slist->items[j]);
            }
            fig_value_free(&spread);
        } else {
            if (argc >= capacity) {
                capacity *= 2;
                args = fig_realloc(args, sizeof(FigValue) * capacity);
            }
            args[argc++] = fig_eval(call_node->as.call.args[i], state);
        }
    }

    /* Count required parameters (excluding rest) */
    int param_limit = fn->has_rest ? fn->param_count - 1 : fn->param_count;
    int required = 0;
    for (int i = 0; i < param_limit; i++) {
        if (!fn->optional[i] && !fn->defaults[i]) required++;
    }
    if (!fn->has_rest && (argc < required || argc > fn->param_count)) {
        fig_runtime_error(state, call_node->line,
            "'%s' expects %d to %d arguments, got %d",
            fn->name ? fn->name : "<anonymous>",
            required, fn->param_count, argc);
        for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
        fig_free(args);
        return fig_null();
    }
    if (fn->has_rest && argc < required) {
        fig_runtime_error(state, call_node->line,
            "'%s' expects at least %d arguments, got %d",
            fn->name ? fn->name : "<anonymous>",
            required, argc);
        for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
        fig_free(args);
        return fig_null();
    }

    /* Push scope for captures + params */
    int scope_mark = state->var_count;
    fig_state_push_scope(state);

    /* Load captures */
    for (int i = 0; i < fn->capture_count; i++) {
        fig_state_declare(state, fn->captures[i].name,
                          fig_value_copy(fn->captures[i].value));
    }

    /* Bind parameters */
    for (int i = 0; i < param_limit; i++) {
        FigValue param_val;
        if (i < argc) {
            param_val = args[i];
        } else if (fn->defaults[i]) {
            param_val = fig_eval(fn->defaults[i], state);
        } else {
            param_val = fig_null();
        }
        fig_state_declare(state, fn->param_names[i], param_val);
    }

    /* Bind rest parameter */
    if (fn->has_rest) {
        FigList *rest = fig_list_new();
        for (int i = param_limit; i < argc; i++) {
            fig_list_push(rest, args[i]);
        }
        fig_state_declare(state, fn->param_names[param_limit], fig_list(rest));
    }

    /* Execute body */
    fig_value_free(&state->return_value);
    state->return_value = fig_null();
    int exec_result = fig_exec_statement(fn->body, state);

    /* Get return value */
    FigValue result;
    if (exec_result == FIG_EXEC_RETURN) {
        result = state->return_value;
        state->return_value = fig_null();
    } else {
        result = fig_null();
    }

    /* Write back captures */
    if (exec_result != FIG_EXEC_ERROR) {
        for (int i = 0; i < fn->capture_count; i++) {
            fig_value_free(&fn->captures[i].value);
            fn->captures[i].value =
                fig_value_copy(state->vars[scope_mark + i].value);
        }
    }

    fig_state_pop_scope(state);
    fig_free(args);
    return result;
}

FigValue fig_call_function_args(FigFunction *fn, FigValue *args, int argc,
                                int line, FigState *state) {
    int param_limit = fn->has_rest ? fn->param_count - 1 : fn->param_count;
    int required = 0;
    for (int i = 0; i < param_limit; i++) {
        if (!fn->optional[i] && !fn->defaults[i]) required++;
    }
    if (!fn->has_rest && (argc < required || argc > fn->param_count)) {
        fig_runtime_error(state, line,
            "'%s' expects %d to %d arguments, got %d",
            fn->name ? fn->name : "<anonymous>",
            required, fn->param_count, argc);
        return fig_null();
    }
    if (fn->has_rest && argc < required) {
        fig_runtime_error(state, line,
            "'%s' expects at least %d arguments, got %d",
            fn->name ? fn->name : "<anonymous>",
            required, argc);
        return fig_null();
    }

    int scope_mark = state->var_count;
    fig_state_push_scope(state);

    for (int i = 0; i < fn->capture_count; i++) {
        fig_state_declare(state, fn->captures[i].name,
                          fig_value_copy(fn->captures[i].value));
    }

    for (int i = 0; i < param_limit; i++) {
        FigValue param_val;
        if (i < argc) {
            param_val = fig_value_copy(args[i]);
        } else if (fn->defaults[i]) {
            param_val = fig_eval(fn->defaults[i], state);
        } else {
            param_val = fig_null();
        }
        fig_state_declare(state, fn->param_names[i], param_val);
    }

    if (fn->has_rest) {
        FigList *rest = fig_list_new();
        for (int i = param_limit; i < argc; i++) {
            fig_list_push(rest, fig_value_copy(args[i]));
        }
        fig_state_declare(state, fn->param_names[param_limit], fig_list(rest));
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

    if (exec_result != FIG_EXEC_ERROR) {
        for (int i = 0; i < fn->capture_count; i++) {
            fig_value_free(&fn->captures[i].value);
            fn->captures[i].value =
                fig_value_copy(state->vars[scope_mark + i].value);
        }
    }

    fig_state_pop_scope(state);
    return result;
}
