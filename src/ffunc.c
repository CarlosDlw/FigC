/*
** ffunc.c — function creation and calling for FigC
*/

#include "ffunc.h"
#include "fvm.h"
#include "fmem.h"
#include <string.h>

/* ── Free variable collection ─────────────────────────────────── */

#define FV_MAX 512

typedef struct {
    const char *names[FV_MAX];
    int count;
} FreeVars;

static void fv_add(FreeVars *fv, const char *name) {
    if (!name || !name[0]) return;
    for (int i = 0; i < fv->count; i++)
        if (strcmp(fv->names[i], name) == 0) return;
    if (fv->count < FV_MAX)
        fv->names[fv->count++] = name;
}

/* Walk AST collecting all NODE_IDENT names and explicit name refs */
static void collect_idents(FigNode *node, FreeVars *fv) {
    if (!node) return;
    switch (node->type) {
        case NODE_IDENT:
            fv_add(fv, node->as.name);
            break;
        case NODE_LET:
            collect_idents(node->as.let.init, fv);
            break;
        case NODE_ASSIGN:
            fv_add(fv, node->as.assign.name);
            collect_idents(node->as.assign.value, fv);
            break;
        case NODE_INCDEC:
            collect_idents(node->as.incdec.target, fv);
            break;
        case NODE_CALL:
            fv_add(fv, node->as.call.name);
            for (int i = 0; i < node->as.call.arg_count; i++)
                collect_idents(node->as.call.args[i], fv);
            break;
        case NODE_BINARY:
            collect_idents(node->as.binary.left, fv);
            collect_idents(node->as.binary.right, fv);
            break;
        case NODE_UNARY:
            collect_idents(node->as.unary.operand, fv);
            break;
        case NODE_LIST_LIT:
            for (int i = 0; i < node->as.list.count; i++)
                collect_idents(node->as.list.elements[i], fv);
            break;
        case NODE_OBJECT_LIT:
            for (int i = 0; i < node->as.object.count; i++)
                collect_idents(node->as.object.values[i], fv);
            break;
        case NODE_INDEX:
            collect_idents(node->as.index.object, fv);
            collect_idents(node->as.index.index, fv);
            break;
        case NODE_INDEX_ASSIGN:
            collect_idents(node->as.index_assign.object, fv);
            collect_idents(node->as.index_assign.index, fv);
            collect_idents(node->as.index_assign.value, fv);
            break;
        case NODE_DOT_ACCESS:
            collect_idents(node->as.dot.object, fv);
            break;
        case NODE_DOT_ASSIGN:
            collect_idents(node->as.dot_assign.object, fv);
            collect_idents(node->as.dot_assign.value, fv);
            break;
        case NODE_PROGRAM:
            for (int i = 0; i < node->as.program.count; i++)
                collect_idents(node->as.program.stmts[i], fv);
            break;
        case NODE_BLOCK:
            for (int i = 0; i < node->as.block.count; i++)
                collect_idents(node->as.block.stmts[i], fv);
            break;
        case NODE_IF:
            collect_idents(node->as.if_stmt.condition, fv);
            collect_idents(node->as.if_stmt.then_block, fv);
            for (int i = 0; i < node->as.if_stmt.elif_count; i++) {
                collect_idents(node->as.if_stmt.elif_conditions[i], fv);
                collect_idents(node->as.if_stmt.elif_blocks[i], fv);
            }
            collect_idents(node->as.if_stmt.else_block, fv);
            break;
        case NODE_TERNARY:
            collect_idents(node->as.ternary.condition, fv);
            collect_idents(node->as.ternary.then_expr, fv);
            collect_idents(node->as.ternary.else_expr, fv);
            break;
        case NODE_WHILE:
        case NODE_DO_WHILE:
            collect_idents(node->as.while_stmt.condition, fv);
            collect_idents(node->as.while_stmt.body, fv);
            break;
        case NODE_FOR:
            collect_idents(node->as.for_stmt.init, fv);
            collect_idents(node->as.for_stmt.condition, fv);
            collect_idents(node->as.for_stmt.update, fv);
            collect_idents(node->as.for_stmt.body, fv);
            break;
        case NODE_FOR_IN:
            collect_idents(node->as.for_in_stmt.iterable, fv);
            collect_idents(node->as.for_in_stmt.body, fv);
            break;
        case NODE_MATCH:
            collect_idents(node->as.match_stmt.subject, fv);
            for (int i = 0; i < node->as.match_stmt.arm_count; i++) {
                for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count; j++)
                    collect_idents(node->as.match_stmt.arms[i].patterns[j], fv);
                collect_idents(node->as.match_stmt.arms[i].body, fv);
            }
            break;
        case NODE_FN_DECL:
        case NODE_FN_EXPR:
        case NODE_ASYNC_FN:
            /* Recurse into nested function body for transitive refs */
            collect_idents(node->as.fn.body, fv);
            for (int i = 0; i < node->as.fn.param_count; i++)
                collect_idents(node->as.fn.defaults[i], fv);
            break;
        case NODE_RETURN:
            collect_idents(node->as.return_stmt.value, fv);
            break;
        case NODE_STRUCT_DECL:
            for (int i = 0; i < node->as.struct_decl.field_count; i++)
                collect_idents(node->as.struct_decl.field_defaults[i], fv);
            for (int i = 0; i < node->as.struct_decl.method_count; i++)
                collect_idents(node->as.struct_decl.methods[i], fv);
            break;
        case NODE_METHOD_CALL:
            collect_idents(node->as.method_call.object, fv);
            for (int i = 0; i < node->as.method_call.arg_count; i++)
                collect_idents(node->as.method_call.args[i], fv);
            break;
        case NODE_ENUM_DECL:
            for (int i = 0; i < node->as.enum_decl.variant_count; i++)
                collect_idents(node->as.enum_decl.variant_values[i], fv);
            break;
        case NODE_AWAIT:
        case NODE_SPAWN:
            collect_idents(node->as.await_expr.expr, fv);
            break;
        case NODE_SELECT:
            for (int i = 0; i < node->as.select_stmt.branch_count; i++)
                collect_idents(node->as.select_stmt.branches[i].expr, fv);
            break;
        case NODE_TRY_ONERROR:
            collect_idents(node->as.try_stmt.body, fv);
            collect_idents(node->as.try_stmt.handler, fv);
            break;
        case NODE_COALESCE:
            collect_idents(node->as.coalesce.left, fv);
            collect_idents(node->as.coalesce.right, fv);
            break;
        case NODE_THROW:
            collect_idents(node->as.throw_stmt.expr, fv);
            break;
        case NODE_FSTRING:
            for (int i = 0; i < node->as.fstring.part_count; i++)
                collect_idents(node->as.fstring.parts[i], fv);
            break;
        case NODE_SPREAD:
            collect_idents(node->as.spread.operand, fv);
            break;
        case NODE_LET_DESTRUCTURE:
            collect_idents(node->as.destr_let.init, fv);
            break;
        case NODE_SLICE:
            collect_idents(node->as.slice.object, fv);
            collect_idents(node->as.slice.start, fv);
            collect_idents(node->as.slice.stop, fv);
            collect_idents(node->as.slice.step, fv);
            break;
        case NODE_LIST_COMP:
            collect_idents(node->as.list_comp.expr, fv);
            collect_idents(node->as.list_comp.iterable, fv);
            collect_idents(node->as.list_comp.condition, fv);
            break;
        default:
            break;  /* literals, break, continue, use, etc. */
    }
}

/* ── Selective capture helper ─────────────────────────────────── */

/* Populate fn->captures from fv, looking up each name in state.
   fn->captures must be pre-allocated with fv->count slots. */
static void capture_from_state(FigFunction *fn, FreeVars *fv,
                               FigState *state) {
    fn->capture_count = 0;
    for (int i = 0; i < fv->count; i++) {
        for (int j = state->var_count - 1; j >= 0; j--) {
            if (strcmp(state->vars[j].name, fv->names[i]) == 0) {
                fn->captures[fn->capture_count].name =
                    fig_strdup(fv->names[i]);
                fn->captures[fn->capture_count].value =
                    fig_value_copy(state->vars[j].value);
                fn->capture_count++;
                break;
            }
        }
    }
}

/* ── Closure creation ─────────────────────────────────────────── */

FigFunction *fig_make_closure(FigNode *node, FigState *state) {
    FigFunction *fn = fig_alloc(sizeof(FigFunction));
    fn->obj_type = OBJ_FUNCTION;
    fn->ref_count = 1;
    fn->name = node->as.fn.name ? fig_strdup(node->as.fn.name) : NULL;
    fn->param_count = node->as.fn.param_count;
    fn->has_rest = node->as.fn.has_rest;
    fn->param_names = node->as.fn.params;      /* borrowed */
    fn->defaults = node->as.fn.defaults;        /* borrowed */
    fn->optional = node->as.fn.optional;        /* borrowed */
    fn->body = node->as.fn.body;                /* borrowed */
    fn->is_async = (node->type == NODE_ASYNC_FN);

    /* Collect identifiers referenced in body + default values */
    FreeVars fv;
    fv.count = 0;
    collect_idents(node->as.fn.body, &fv);
    for (int i = 0; i < node->as.fn.param_count; i++)
        collect_idents(node->as.fn.defaults[i], &fv);

    /* Remove parameter names — they are local, not captures */
    for (int i = 0; i < node->as.fn.param_count; i++) {
        for (int j = 0; j < fv.count; j++) {
            if (strcmp(fv.names[j], node->as.fn.params[i]) == 0) {
                fv.names[j] = fv.names[--fv.count];
                break;
            }
        }
    }

    /* Capture only referenced variables from the enclosing state */
    fn->captures = fig_alloc(sizeof(*fn->captures) *
                             (fv.count > 0 ? fv.count : 1));
    capture_from_state(fn, &fv, state);
    return fn;
}

FigFunction *fig_make_block_closure(FigNode *body, FigState *state) {
    FigFunction *fn = fig_alloc(sizeof(FigFunction));
    fn->obj_type = OBJ_FUNCTION;
    fn->ref_count = 1;
    fn->name = NULL;
    fn->param_count = 0;
    fn->has_rest = 0;
    fn->param_names = NULL;
    fn->defaults = NULL;
    fn->optional = NULL;
    fn->body = body;
    fn->is_async = 1;

    FreeVars fv;
    fv.count = 0;
    collect_idents(body, &fv);

    fn->captures = fig_alloc(sizeof(*fn->captures) *
                             (fv.count > 0 ? fv.count : 1));
    capture_from_state(fn, &fv, state);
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

    /* Load captures — prefer live value from enclosing scope */
    for (int i = 0; i < fn->capture_count; i++) {
        FigValue cap_val = fn->captures[i].value;
        for (int j = scope_mark - 1; j >= 0; j--) {
            if (strcmp(state->vars[j].name, fn->captures[i].name) == 0) {
                cap_val = state->vars[j].value;
                break;
            }
        }
        fig_state_declare(state, fn->captures[i].name,
                          fig_value_copy(cap_val));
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
            FigValue updated = fig_value_copy(state->vars[scope_mark + i].value);

            /* Update fn->captures for future calls */
            fig_value_free(&fn->captures[i].value);
            fn->captures[i].value = fig_value_copy(updated);

            /* Write back to original variable in enclosing scope */
            for (int j = scope_mark - 1; j >= 0; j--) {
                if (strcmp(state->vars[j].name, fn->captures[i].name) == 0) {
                    fig_value_free(&state->vars[j].value);
                    state->vars[j].value = fig_value_copy(updated);
                    break;
                }
            }

            fig_value_free(&updated);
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
