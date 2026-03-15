/*
** fvm.c — tree-walk interpreter for FigC
*/

#include "fvm.h"
#include "ffunc.h"
#include "fbaselib.h"
#include "fmodule.h"
#include "fmem.h"
#include "fstring.h"
#include "figconf.h"
#include "fdo.h"
#include "fcorolib.h"

static FigValue eval_binary(FigNode *node, FigState *state) {
    FigValue left = fig_eval(node->as.binary.left, state);
    FigTokenType op = node->as.binary.op;

    /* Short-circuit logical operators */
    if (op == TK_AND) {
        int lb = fig_value_truthy(left);
        fig_value_free(&left);
        if (!lb) return fig_bool(0);
        FigValue right = fig_eval(node->as.binary.right, state);
        int rb = fig_value_truthy(right);
        fig_value_free(&right);
        return fig_bool(rb);
    }
    if (op == TK_OR) {
        int lb = fig_value_truthy(left);
        fig_value_free(&left);
        if (lb) return fig_bool(1);
        FigValue right = fig_eval(node->as.binary.right, state);
        int rb = fig_value_truthy(right);
        fig_value_free(&right);
        return fig_bool(rb);
    }

    FigValue right = fig_eval(node->as.binary.right, state);

    /* String concatenation with + */
    if (op == TK_PLUS && (left.type == VAL_STRING || right.type == VAL_STRING)) {
        char *ls = fig_value_tostring(left);
        char *rs = fig_value_tostring(right);
        char *result = fig_str_concat(ls, rs);
        fig_free(ls);
        fig_free(rs);
        fig_value_free(&left);
        fig_value_free(&right);
        FigValue v = fig_string(result);
        fig_free(result);
        return v;
    }

    /* Equality: works for all types */
    if (op == TK_EQEQ || op == TK_NEQ) {
        int eq = 0;
        if (left.type != right.type) {
            eq = 0;
        } else {
            switch (left.type) {
                case VAL_NULL:  eq = 1; break;
                case VAL_BOOL:  eq = (left.as.boolean == right.as.boolean); break;
                case VAL_INT:   eq = (left.as.integer == right.as.integer); break;
                case VAL_FLOAT: eq = (left.as.number == right.as.number); break;
                case VAL_STRING: eq = (strcmp(left.as.string, right.as.string) == 0); break;
                case VAL_LIST:     eq = 0; break; /* lists compare by reference */
                case VAL_OBJECT:   eq = 0; break; /* objects compare by reference */
                case VAL_FUNCTION: eq = (left.as.function == right.as.function); break;
                case VAL_STRUCT_DEF: eq = (left.as.struct_def == right.as.struct_def); break;
                case VAL_INSTANCE: eq = (left.as.instance == right.as.instance); break;
                case VAL_ENUM: eq = (strcmp(left.as.enumval->enum_name, right.as.enumval->enum_name) == 0
                                  && strcmp(left.as.enumval->variant_name, right.as.enumval->variant_name) == 0); break;
                case VAL_NATIVE_FN: eq = (left.as.native_fn->fn == right.as.native_fn->fn); break;
                case VAL_FUTURE: eq = (left.as.future == right.as.future); break;
            }
        }
        fig_value_free(&left);
        fig_value_free(&right);
        return fig_bool(op == TK_EQEQ ? eq : !eq);
    }

    /* Numeric operations require numeric operands */
    if ((left.type != VAL_INT && left.type != VAL_FLOAT) ||
        (right.type != VAL_INT && right.type != VAL_FLOAT)) {
        fig_runtime_error(state, node->line,
                      "arithmetic requires numeric operands");
        fig_value_free(&left);
        fig_value_free(&right);
        return fig_null();
    }

    int use_float = (left.type == VAL_FLOAT || right.type == VAL_FLOAT
                     || op == TK_SLASH);

    fig_Number lf = 0, rf = 0;
    fig_Integer li = 0, ri = 0;

    if (use_float) {
        lf = (left.type == VAL_FLOAT) ? left.as.number : (fig_Number)left.as.integer;
        rf = (right.type == VAL_FLOAT) ? right.as.number : (fig_Number)right.as.integer;
    } else {
        li = (left.type == VAL_INT) ? left.as.integer : (fig_Integer)left.as.number;
        ri = (right.type == VAL_INT) ? right.as.integer : (fig_Integer)right.as.number;
    }

    fig_value_free(&left);
    fig_value_free(&right);

    switch (op) {
        case TK_PLUS:
            return use_float ? fig_float(lf + rf) : fig_int(li + ri);
        case TK_MINUS:
            return use_float ? fig_float(lf - rf) : fig_int(li - ri);
        case TK_STAR:
            return use_float ? fig_float(lf * rf) : fig_int(li * ri);
        case TK_SLASH:
            if ((use_float && rf == 0.0) || (!use_float && ri == 0)) {
                fig_runtime_error(state, node->line, "division by zero");
                return fig_null();
            }
            return fig_float(lf / rf);
        case TK_PERCENT:
            if (use_float) {
                if (rf == 0.0) {
                    fig_runtime_error(state, node->line, "modulo by zero");
                    return fig_null();
                }
                return fig_float(fmod(lf, rf));
            }
            if (ri == 0) {
                fig_runtime_error(state, node->line, "modulo by zero");
                return fig_null();
            }
            return fig_int(li % ri);
        case TK_GT:
            return use_float ? fig_bool(lf > rf) : fig_bool(li > ri);
        case TK_LT:
            return use_float ? fig_bool(lf < rf) : fig_bool(li < ri);
        case TK_GE:
            return use_float ? fig_bool(lf >= rf) : fig_bool(li >= ri);
        case TK_LE:
            return use_float ? fig_bool(lf <= rf) : fig_bool(li <= ri);
        default:
            return fig_null();
    }
}

static FigValue eval_unary(FigNode *node, FigState *state) {
    FigValue operand = fig_eval(node->as.unary.operand, state);
    switch (node->as.unary.op) {
        case TK_MINUS:
            if (operand.type == VAL_INT) return fig_int(-operand.as.integer);
            if (operand.type == VAL_FLOAT) return fig_float(-operand.as.number);
            fig_runtime_error(state, node->line, "cannot negate non-numeric value");
            fig_value_free(&operand);
            return fig_null();
        case TK_PLUS:
            if (operand.type == VAL_INT || operand.type == VAL_FLOAT) return operand;
            fig_runtime_error(state, node->line, "unary '+' requires numeric value");
            fig_value_free(&operand);
            return fig_null();
        case TK_NOT: {
            int result = !fig_value_truthy(operand);
            fig_value_free(&operand);
            return fig_bool(result);
        }
        default:
            fig_value_free(&operand);
            return fig_null();
    }
}

static FigValue eval_call(FigNode *node, FigState *state) {
    /* Try built-in functions first */
    FigValue result;
    if (fig_builtin_call(node, state, &result)) {
        return result;
    }

    /* Check for user-defined function */
    FigValue *func_val = fig_state_get(state, node->as.call.name);
    if (func_val && func_val->type == VAL_FUNCTION) {
        FigFunction *fn = func_val->as.function;
        if (fn->is_async) {
            /* Async function: create future, expanding spreads */
            int raw_argc = node->as.call.arg_count;
            int capacity = raw_argc > 0 ? raw_argc * 2 : 4;
            int argc = 0;
            FigValue *args = fig_alloc(sizeof(FigValue) * capacity);
            for (int i = 0; i < raw_argc; i++) {
                if (node->as.call.args[i]->type == NODE_SPREAD) {
                    FigValue spread = fig_eval(node->as.call.args[i]->as.spread.operand, state);
                    if (spread.type != VAL_LIST) {
                        fig_runtime_error(state, node->as.call.args[i]->line,
                            "spread argument must be a list");
                        fig_value_free(&spread);
                        fig_free(args);
                        return fig_null();
                    }
                    for (int j = 0; j < spread.as.list->count; j++) {
                        if (argc >= capacity) { capacity *= 2; args = fig_realloc(args, sizeof(FigValue) * capacity); }
                        args[argc++] = fig_value_copy(spread.as.list->items[j]);
                    }
                    fig_value_free(&spread);
                } else {
                    if (argc >= capacity) { capacity *= 2; args = fig_realloc(args, sizeof(FigValue) * capacity); }
                    args[argc++] = fig_eval(node->as.call.args[i], state);
                }
            }
            FigFuture *fut = fig_future_create();
            fut->fn = fn;
            fut->args = args;
            fut->argc = argc;
            return fig_value_future(fut);
        }
        return fig_call_function(fn, node, state);
    }

    /* Check for struct instantiation */
    if (func_val && func_val->type == VAL_STRUCT_DEF) {
        FigStructDef *def = func_val->as.struct_def;
        FigInstance *inst = fig_instance_new(def);

        /* Initialize fields with defaults */
        for (int i = 0; i < def->field_count; i++) {
            FigValue fval;
            if (def->field_defaults[i]) {
                fval = fig_eval(def->field_defaults[i], state);
            } else {
                fval = fig_null();
            }
            fig_object_set(inst->fields, def->field_names[i], fval);
        }

        /* Call init method if it exists */
        for (int i = 0; i < def->method_count; i++) {
            if (strcmp(def->method_names[i], "init") == 0) {
                FigNode *method = def->method_nodes[i];
                int argc = node->as.call.arg_count;
                if (argc != method->as.fn.param_count) {
                    fig_runtime_error(state, node->line,
                        "'%s' init expects %d arguments, got %d",
                        def->name, method->as.fn.param_count, argc);
                    FigValue iv = fig_instance(inst);
                    fig_value_free(&iv);
                    return fig_null();
                }
                FigValue *args = fig_alloc(sizeof(FigValue) * (argc > 0 ? argc : 1));
                for (int j = 0; j < argc; j++) {
                    args[j] = fig_eval(node->as.call.args[j], state);
                }
                fig_state_push_scope(state);
                /* Bind this */
                inst->ref_count++;
                fig_state_declare(state, "this", fig_instance(inst));
                /* Bind parameters */
                for (int j = 0; j < method->as.fn.param_count; j++) {
                    fig_state_declare(state, method->as.fn.params[j],
                                      j < argc ? args[j] : fig_null());
                }
                fig_exec_statement(method->as.fn.body, state);
                fig_state_pop_scope(state);
                fig_free(args);
                break;
            }
        }

        return fig_instance(inst);
    }

    /* Check for native function stored in variable */
    if (func_val && func_val->type == VAL_NATIVE_FN) {
        FigNativeFunc *nf = func_val->as.native_fn;
        int raw_argc = node->as.call.arg_count;
        int capacity = raw_argc > 0 ? raw_argc * 2 : 4;
        int argc = 0;
        FigValue *args = fig_alloc(sizeof(FigValue) * capacity);
        for (int i = 0; i < raw_argc; i++) {
            if (node->as.call.args[i]->type == NODE_SPREAD) {
                FigValue spread = fig_eval(node->as.call.args[i]->as.spread.operand, state);
                if (spread.type != VAL_LIST) {
                    fig_runtime_error(state, node->as.call.args[i]->line,
                        "spread argument must be a list");
                    fig_value_free(&spread);
                    fig_free(args);
                    return fig_null();
                }
                for (int j = 0; j < spread.as.list->count; j++) {
                    if (argc >= capacity) { capacity *= 2; args = fig_realloc(args, sizeof(FigValue) * capacity); }
                    args[argc++] = fig_value_copy(spread.as.list->items[j]);
                }
                fig_value_free(&spread);
            } else {
                if (argc >= capacity) { capacity *= 2; args = fig_realloc(args, sizeof(FigValue) * capacity); }
                args[argc++] = fig_eval(node->as.call.args[i], state);
            }
        }
        FigValue result = nf->fn(args, argc, state, nf->udata);
        fig_free(args);
        return result;
    }

    fig_runtime_error(state, node->line, "undefined function '%s'", node->as.call.name);
    return fig_null();
}

/* Helper: isolates setjmp from fig_eval to avoid -Wclobbered warnings */
static FigValue eval_try_onerror(FigNode *node, FigState *state) {
    int saved_depth = state->try_depth;
    if (state->try_depth >= FIG_MAX_TRY_DEPTH) {
        fig_runtime_error(state, node->line,
            "try nesting too deep (limit %d)", FIG_MAX_TRY_DEPTH);
        return fig_null();
    }

    state->try_depth++;
    int had_error_before = state->had_error;
    state->had_error = 0;

    if (setjmp(state->try_stack[saved_depth]) == 0) {
        FigValue result;
        if (node->as.try_stmt.body->type == NODE_BLOCK) {
            fig_value_free(&state->return_value);
            state->return_value = fig_null();
            int r = fig_exec_statement(node->as.try_stmt.body, state);
            if (r == FIG_EXEC_RETURN) {
                result = state->return_value;
                state->return_value = fig_null();
            } else {
                result = fig_null();
            }
        } else {
            result = fig_eval(node->as.try_stmt.body, state);
        }
        state->try_depth = saved_depth;
        if (state->had_error) {
            state->had_error = had_error_before;
        }
        return result;
    } else {
        state->try_depth = saved_depth;
        state->had_error = had_error_before;

        if (node->as.try_stmt.is_fast) {
            return fig_null();
        }

        if (node->as.try_stmt.handler) {
            fig_state_push_scope(state);
            if (node->as.try_stmt.error_var) {
                FigObject *err_obj = fig_object_new();
                fig_object_set(err_obj, "message",
                    fig_string(state->error_message));
                fig_object_set(err_obj, "line",
                    fig_int(state->error_line));
                fig_state_declare(state,
                    node->as.try_stmt.error_var,
                    fig_object(err_obj));
            }
            fig_value_free(&state->return_value);
            state->return_value = fig_null();
            int r = fig_exec_statement(node->as.try_stmt.handler, state);
            FigValue result;
            if (r == FIG_EXEC_RETURN) {
                result = state->return_value;
                state->return_value = fig_null();
            } else {
                result = fig_null();
            }
            fig_state_pop_scope(state);
            return result;
        }
        return fig_null();
    }
}

/* Helper: isolates setjmp from fig_exec_statement to avoid -Wclobbered warnings */
static int exec_try_onerror(FigNode *node, FigState *state) {
    int saved_depth = state->try_depth;
    if (state->try_depth >= FIG_MAX_TRY_DEPTH) {
        fig_runtime_error(state, node->line,
            "try nesting too deep (limit %d)", FIG_MAX_TRY_DEPTH);
        return FIG_EXEC_ERROR;
    }

    state->try_depth++;
    int had_error_before = state->had_error;
    state->had_error = 0;

    if (setjmp(state->try_stack[saved_depth]) == 0) {
        if (node->as.try_stmt.body->type == NODE_BLOCK) {
            int r = fig_exec_statement(node->as.try_stmt.body, state);
            state->try_depth = saved_depth;
            if (state->had_error) {
                state->had_error = had_error_before;
            }
            return r;
        } else {
            FigValue val = fig_eval(node->as.try_stmt.body, state);
            state->try_depth = saved_depth;
            if (state->had_error) {
                state->had_error = had_error_before;
            }
            fig_value_free(&val);
            return FIG_EXEC_OK;
        }
    } else {
        state->try_depth = saved_depth;
        state->had_error = had_error_before;

        if (node->as.try_stmt.is_fast) {
            return FIG_EXEC_OK;
        }

        if (node->as.try_stmt.handler) {
            fig_state_push_scope(state);
            if (node->as.try_stmt.error_var) {
                FigObject *err_obj = fig_object_new();
                fig_object_set(err_obj, "message",
                    fig_string(state->error_message));
                char line_buf[32];
                snprintf(line_buf, sizeof(line_buf), "%d",
                         state->error_line);
                fig_object_set(err_obj, "line",
                    fig_int(state->error_line));
                fig_state_declare(state,
                    node->as.try_stmt.error_var,
                    fig_object(err_obj));
            }
            int r = fig_exec_statement(node->as.try_stmt.handler, state);
            fig_state_pop_scope(state);
            return r;
        }
        return FIG_EXEC_OK;
    }
}

FigValue fig_eval(FigNode *node, FigState *state) {
    if (state->had_error) return fig_null();
    switch (node->type) {
        case NODE_INT_LIT:
            return fig_int(node->as.int_val);
        case NODE_FLOAT_LIT:
            return fig_float(node->as.float_val);
        case NODE_STRING_LIT:
            return fig_string(node->as.string_val);
        case NODE_FSTRING: {
            char *buf = fig_strdup("");
            for (int i = 0; i < node->as.fstring.part_count; i++) {
                FigValue part = fig_eval(node->as.fstring.parts[i], state);
                char *s = fig_value_tostring(part);
                char *tmp = fig_str_concat(buf, s);
                fig_free(buf);
                fig_free(s);
                fig_value_free(&part);
                buf = tmp;
            }
            FigValue result = fig_string(buf);
            fig_free(buf);
            return result;
        }
        case NODE_BOOL_LIT:
            return fig_bool(node->as.bool_val);
        case NODE_NULL_LIT:
            return fig_null();
        case NODE_SPREAD:
            return fig_eval(node->as.spread.operand, state);
        case NODE_IDENT: {
            FigValue *val = fig_state_get(state, node->as.name);
            if (!val) {
                fig_runtime_error(state, node->line, "undefined variable '%s'", node->as.name);
                return fig_null();
            }
            return fig_value_copy(*val);
        }
        case NODE_BINARY:
            return eval_binary(node, state);
        case NODE_UNARY:
            return eval_unary(node, state);
        case NODE_CALL:
            return eval_call(node, state);
        case NODE_FN_EXPR: {
            FigFunction *fn = fig_make_closure(node, state);
            return fig_function(fn);
        }
        case NODE_LIST_LIT: {
            FigList *list = fig_list_new();
            for (int i = 0; i < node->as.list.count; i++) {
                if (node->as.list.elements[i]->type == NODE_SPREAD) {
                    FigValue spread = fig_eval(node->as.list.elements[i]->as.spread.operand, state);
                    if (spread.type != VAL_LIST) {
                        fig_runtime_error(state, node->as.list.elements[i]->line,
                            "spread operand must be a list");
                        fig_value_free(&spread);
                        return fig_list(list);
                    }
                    for (int j = 0; j < spread.as.list->count; j++) {
                        fig_list_push(list, fig_value_copy(spread.as.list->items[j]));
                    }
                    fig_value_free(&spread);
                } else {
                    FigValue elem = fig_eval(node->as.list.elements[i], state);
                    fig_list_push(list, elem);
                }
            }
            return fig_list(list);
        }
        case NODE_LIST_COMP: {
            FigValue iter = fig_eval(node->as.list_comp.iterable, state);
            if (iter.type != VAL_LIST) {
                fig_runtime_error(state, node->line,
                    "list comprehension requires a list to iterate");
                fig_value_free(&iter);
                return fig_null();
            }
            FigList *result = fig_list_new();
            for (int i = 0; i < iter.as.list->count; i++) {
                fig_state_push_scope(state);
                fig_state_declare(state, node->as.list_comp.var_name,
                                  fig_value_copy(iter.as.list->items[i]));
                if (node->as.list_comp.condition) {
                    FigValue cond = fig_eval(node->as.list_comp.condition, state);
                    int pass = fig_value_truthy(cond);
                    fig_value_free(&cond);
                    if (!pass) {
                        fig_state_pop_scope(state);
                        continue;
                    }
                }
                FigValue elem = fig_eval(node->as.list_comp.expr, state);
                fig_list_push(result, elem);
                fig_state_pop_scope(state);
            }
            fig_value_free(&iter);
            return fig_list(result);
        }
        case NODE_INDEX: {
            FigValue obj = fig_eval(node->as.index.object, state);
            FigValue idx = fig_eval(node->as.index.index, state);
            if (obj.type == VAL_LIST) {
                if (idx.type != VAL_INT) {
                    fig_runtime_error(state, node->line, "list index must be integer");
                    fig_value_free(&obj);
                    fig_value_free(&idx);
                    return fig_null();
                }
                int i = (int)idx.as.integer;
                int len = obj.as.list->count;
                if (i < 0) i += len;  /* negative index */
                if (i < 0 || i >= len) {
                    fig_runtime_error(state, node->line, "list index %d out of range (size %d)", (int)idx.as.integer, len);
                    fig_value_free(&obj);
                    return fig_null();
                }
                FigValue result = fig_value_copy(obj.as.list->items[i]);
                fig_value_free(&obj);
                return result;
            }
            if (obj.type == VAL_STRING) {
                if (idx.type != VAL_INT) {
                    fig_runtime_error(state, node->line, "string index must be integer");
                    fig_value_free(&obj);
                    fig_value_free(&idx);
                    return fig_null();
                }
                int i = (int)idx.as.integer;
                int len = (int)strlen(obj.as.string);
                if (i < 0) i += len;
                if (i < 0 || i >= len) {
                    fig_runtime_error(state, node->line, "string index %d out of range (size %d)", (int)idx.as.integer, len);
                    fig_value_free(&obj);
                    return fig_null();
                }
                char buf[2] = { obj.as.string[i], '\0' };
                FigValue result = fig_string(buf);
                fig_value_free(&obj);
                return result;
            }
            if (obj.type == VAL_OBJECT) {
                if (idx.type != VAL_STRING) {
                    fig_runtime_error(state, node->line, "object key must be string");
                    fig_value_free(&obj);
                    fig_value_free(&idx);
                    return fig_null();
                }
                FigValue *val = fig_object_get(obj.as.object, idx.as.string);
                FigValue result = val ? fig_value_copy(*val) : fig_null();
                fig_value_free(&obj);
                fig_value_free(&idx);
                return result;
            }
            fig_runtime_error(state, node->line, "cannot index this value");
            fig_value_free(&obj);
            fig_value_free(&idx);
            return fig_null();
        }
        case NODE_SLICE: {
            FigValue obj = fig_eval(node->as.slice.object, state);
            if (obj.type == VAL_LIST) {
                int len = obj.as.list->count;
                /* Evaluate start/stop/step, defaulting as Python does */
                int step = 1;
                if (node->as.slice.step) {
                    FigValue sv = fig_eval(node->as.slice.step, state);
                    if (sv.type != VAL_INT || sv.as.integer == 0) {
                        fig_runtime_error(state, node->line,
                            "slice step must be a non-zero integer");
                        fig_value_free(&sv);
                        fig_value_free(&obj);
                        return fig_null();
                    }
                    step = (int)sv.as.integer;
                }
                int start, stop;
                if (step > 0) {
                    start = 0; stop = len;
                } else {
                    start = len - 1; stop = -1;
                }
                if (node->as.slice.start) {
                    FigValue sv = fig_eval(node->as.slice.start, state);
                    if (sv.type != VAL_INT) {
                        fig_runtime_error(state, node->line,
                            "slice start must be integer");
                        fig_value_free(&sv);
                        fig_value_free(&obj);
                        return fig_null();
                    }
                    start = (int)sv.as.integer;
                    if (start < 0) start += len;
                    if (step > 0) {
                        if (start < 0) start = 0;
                        if (start > len) start = len;
                    } else {
                        if (start < -1) start = -1;
                        if (start >= len) start = len - 1;
                    }
                }
                if (node->as.slice.stop) {
                    FigValue sv = fig_eval(node->as.slice.stop, state);
                    if (sv.type != VAL_INT) {
                        fig_runtime_error(state, node->line,
                            "slice stop must be integer");
                        fig_value_free(&sv);
                        fig_value_free(&obj);
                        return fig_null();
                    }
                    stop = (int)sv.as.integer;
                    if (stop < 0) stop += len;
                    if (step > 0) {
                        if (stop < 0) stop = 0;
                        if (stop > len) stop = len;
                    } else {
                        if (stop < -1) stop = -1;
                        if (stop >= len) stop = len - 1;
                    }
                }
                FigList *result = fig_list_new();
                if (step > 0) {
                    for (int i = start; i < stop; i += step)
                        fig_list_push(result,
                                      fig_value_copy(obj.as.list->items[i]));
                } else {
                    for (int i = start; i > stop; i += step)
                        fig_list_push(result,
                                      fig_value_copy(obj.as.list->items[i]));
                }
                fig_value_free(&obj);
                return fig_list(result);
            }
            if (obj.type == VAL_STRING) {
                int len = (int)strlen(obj.as.string);
                int step = 1;
                if (node->as.slice.step) {
                    FigValue sv = fig_eval(node->as.slice.step, state);
                    if (sv.type != VAL_INT || sv.as.integer == 0) {
                        fig_runtime_error(state, node->line,
                            "slice step must be a non-zero integer");
                        fig_value_free(&sv);
                        fig_value_free(&obj);
                        return fig_null();
                    }
                    step = (int)sv.as.integer;
                }
                int start, stop;
                if (step > 0) {
                    start = 0; stop = len;
                } else {
                    start = len - 1; stop = -1;
                }
                if (node->as.slice.start) {
                    FigValue sv = fig_eval(node->as.slice.start, state);
                    if (sv.type != VAL_INT) {
                        fig_runtime_error(state, node->line,
                            "slice start must be integer");
                        fig_value_free(&sv);
                        fig_value_free(&obj);
                        return fig_null();
                    }
                    start = (int)sv.as.integer;
                    if (start < 0) start += len;
                    if (step > 0) {
                        if (start < 0) start = 0;
                        if (start > len) start = len;
                    } else {
                        if (start < -1) start = -1;
                        if (start >= len) start = len - 1;
                    }
                }
                if (node->as.slice.stop) {
                    FigValue sv = fig_eval(node->as.slice.stop, state);
                    if (sv.type != VAL_INT) {
                        fig_runtime_error(state, node->line,
                            "slice stop must be integer");
                        fig_value_free(&sv);
                        fig_value_free(&obj);
                        return fig_null();
                    }
                    stop = (int)sv.as.integer;
                    if (stop < 0) stop += len;
                    if (step > 0) {
                        if (stop < 0) stop = 0;
                        if (stop > len) stop = len;
                    } else {
                        if (stop < -1) stop = -1;
                        if (stop >= len) stop = len - 1;
                    }
                }
                /* Build result string */
                int cap = 16;
                int rlen = 0;
                char *buf = fig_alloc(cap);
                if (step > 0) {
                    for (int i = start; i < stop; i += step) {
                        if (rlen + 1 >= cap) {
                            cap *= 2;
                            buf = fig_realloc(buf, cap);
                        }
                        buf[rlen++] = obj.as.string[i];
                    }
                } else {
                    for (int i = start; i > stop; i += step) {
                        if (rlen + 1 >= cap) {
                            cap *= 2;
                            buf = fig_realloc(buf, cap);
                        }
                        buf[rlen++] = obj.as.string[i];
                    }
                }
                buf[rlen] = '\0';
                FigValue result = fig_string(buf);
                fig_free(buf);
                fig_value_free(&obj);
                return result;
            }
            fig_runtime_error(state, node->line,
                "slicing requires a list or string");
            fig_value_free(&obj);
            return fig_null();
        }
        case NODE_OBJECT_LIT: {
            FigObject *obj = fig_object_new();
            for (int i = 0; i < node->as.object.count; i++) {
                if (node->as.object.keys[i] == NULL) {
                    /* spread: ...expr */
                    FigValue spread = fig_eval(node->as.object.values[i]->as.spread.operand, state);
                    if (spread.type != VAL_OBJECT) {
                        fig_runtime_error(state, node->as.object.values[i]->line,
                            "spread operand must be an object");
                        fig_value_free(&spread);
                        return fig_object(obj);
                    }
                    for (int j = 0; j < spread.as.object->count; j++) {
                        fig_object_set(obj, spread.as.object->keys[j],
                                       fig_value_copy(spread.as.object->values[j]));
                    }
                    fig_value_free(&spread);
                } else {
                    FigValue val = fig_eval(node->as.object.values[i], state);
                    fig_object_set(obj, node->as.object.keys[i], val);
                }
            }
            return fig_object(obj);
        }
        case NODE_DOT_ACCESS: {
            FigValue obj = fig_eval(node->as.dot.object, state);
            if (obj.type == VAL_INSTANCE) {
                FigValue *val = fig_object_get(obj.as.instance->fields,
                                               node->as.dot.name);
                FigValue result = val ? fig_value_copy(*val) : fig_null();
                fig_value_free(&obj);
                return result;
            }
            if (obj.type != VAL_OBJECT) {
                fig_runtime_error(state, node->line, "cannot access property of non-object");
                fig_value_free(&obj);
                return fig_null();
            }
            FigValue *val = fig_object_get(obj.as.object, node->as.dot.name);
            FigValue result = val ? fig_value_copy(*val) : fig_null();
            fig_value_free(&obj);
            return result;
        }
        case NODE_METHOD_CALL: {
            FigValue obj = fig_eval(node->as.method_call.object, state);
            if (obj.type == VAL_OBJECT) {
                /* Look up method on object */
                FigValue *fn_val = fig_object_get(obj.as.object,
                                                   node->as.method_call.name);
                if (!fn_val) {
                    fig_runtime_error(state, node->line,
                        "undefined method '%s'",
                        node->as.method_call.name);
                    fig_value_free(&obj);
                    return fig_null();
                }
                int raw_argc = node->as.method_call.arg_count;
                int mcap = raw_argc > 0 ? raw_argc * 2 : 4;
                int argc = 0;
                FigValue *args = fig_alloc(sizeof(FigValue) * mcap);
                for (int i = 0; i < raw_argc; i++) {
                    if (node->as.method_call.args[i]->type == NODE_SPREAD) {
                        FigValue spread = fig_eval(node->as.method_call.args[i]->as.spread.operand, state);
                        if (spread.type != VAL_LIST) {
                            fig_runtime_error(state, node->as.method_call.args[i]->line,
                                "spread argument must be a list");
                            fig_value_free(&spread);
                            for (int k = 0; k < argc; k++) fig_value_free(&args[k]);
                            fig_free(args); fig_value_free(&obj);
                            return fig_null();
                        }
                        for (int j = 0; j < spread.as.list->count; j++) {
                            if (argc >= mcap) { mcap *= 2; args = fig_realloc(args, sizeof(FigValue) * mcap); }
                            args[argc++] = fig_value_copy(spread.as.list->items[j]);
                        }
                        fig_value_free(&spread);
                    } else {
                        if (argc >= mcap) { mcap *= 2; args = fig_realloc(args, sizeof(FigValue) * mcap); }
                        args[argc++] = fig_eval(node->as.method_call.args[i], state);
                    }
                }
                FigValue result;
                if (fn_val->type == VAL_NATIVE_FN) {
                    FigNativeFunc *nf = fn_val->as.native_fn;
                    result = nf->fn(args, argc, state, nf->udata);
                } else if (fn_val->type == VAL_FUNCTION) {
                    result = fig_call_function_args(fn_val->as.function,
                                                    args, argc,
                                                    node->line, state);
                } else {
                    fig_runtime_error(state, node->line,
                        "'%s' is not callable",
                        node->as.method_call.name);
                    result = fig_null();
                }
                for (int i = 0; i < argc; i++) {
                    fig_value_free(&args[i]);
                }
                fig_free(args);
                fig_value_free(&obj);
                return result;
            }
            if (obj.type != VAL_INSTANCE) {
                fig_runtime_error(state, node->line,
                    "cannot call method on non-instance");
                fig_value_free(&obj);
                return fig_null();
            }
            FigInstance *inst = obj.as.instance;
            FigStructDef *def = inst->def;
            FigNode *method = NULL;
            for (int i = 0; i < def->method_count; i++) {
                if (strcmp(def->method_names[i],
                           node->as.method_call.name) == 0) {
                    method = def->method_nodes[i];
                    break;
                }
            }
            if (!method) {
                fig_runtime_error(state, node->line,
                    "undefined method '%s' on struct '%s'",
                    node->as.method_call.name, def->name);
                fig_value_free(&obj);
                return fig_null();
            }
            int raw_argc2 = node->as.method_call.arg_count;
            int mcap2 = raw_argc2 > 0 ? raw_argc2 * 2 : 4;
            int argc = 0;
            FigValue *args = fig_alloc(sizeof(FigValue) * mcap2);
            for (int i = 0; i < raw_argc2; i++) {
                if (node->as.method_call.args[i]->type == NODE_SPREAD) {
                    FigValue spread = fig_eval(node->as.method_call.args[i]->as.spread.operand, state);
                    if (spread.type != VAL_LIST) {
                        fig_runtime_error(state, node->as.method_call.args[i]->line,
                            "spread argument must be a list");
                        fig_value_free(&spread);
                        for (int k = 0; k < argc; k++) fig_value_free(&args[k]);
                        fig_free(args); fig_value_free(&obj);
                        return fig_null();
                    }
                    for (int j = 0; j < spread.as.list->count; j++) {
                        if (argc >= mcap2) { mcap2 *= 2; args = fig_realloc(args, sizeof(FigValue) * mcap2); }
                        args[argc++] = fig_value_copy(spread.as.list->items[j]);
                    }
                    fig_value_free(&spread);
                } else {
                    if (argc >= mcap2) { mcap2 *= 2; args = fig_realloc(args, sizeof(FigValue) * mcap2); }
                    args[argc++] = fig_eval(node->as.method_call.args[i], state);
                }
            }
            if (!method->as.fn.has_rest && argc != method->as.fn.param_count) {
                fig_runtime_error(state, node->line,
                    "'%s.%s' expects %d arguments, got %d",
                    def->name, node->as.method_call.name,
                    method->as.fn.param_count, argc);
                for (int k = 0; k < argc; k++) fig_value_free(&args[k]);
                fig_free(args);
                fig_value_free(&obj);
                return fig_null();
            }
            fig_state_push_scope(state);
            /* Bind this (shared reference) */
            inst->ref_count++;
            fig_state_declare(state, "this", fig_instance(inst));
            /* Bind parameters */
            for (int i = 0; i < method->as.fn.param_count; i++) {
                fig_state_declare(state, method->as.fn.params[i],
                                  i < argc ? args[i] : fig_null());
            }
            /* Execute method body */
            fig_value_free(&state->return_value);
            state->return_value = fig_null();
            int exec_result = fig_exec_statement(method->as.fn.body, state);
            FigValue result;
            if (exec_result == FIG_EXEC_RETURN) {
                result = state->return_value;
                state->return_value = fig_null();
            } else {
                result = fig_null();
            }
            fig_state_pop_scope(state);
            fig_free(args);
            fig_value_free(&obj);
            return result;
        }
        case NODE_TERNARY: {
            FigValue cond = fig_eval(node->as.ternary.condition, state);
            int truthy = fig_value_truthy(cond);
            fig_value_free(&cond);
            if (truthy) {
                return fig_eval(node->as.ternary.then_expr, state);
            } else {
                return fig_eval(node->as.ternary.else_expr, state);
            }
        }
        case NODE_MATCH: {
            /* Validate: last arm must be wildcard */
            int ac = node->as.match_stmt.arm_count;
            if (ac == 0 || !node->as.match_stmt.arms[ac - 1].is_wildcard) {
                fig_runtime_error(state, node->line,
                    "match requires a wildcard '_' as the last arm");
                return fig_null();
            }
            /* Validate: wildcard only on last arm */
            for (int i = 0; i < ac - 1; i++) {
                if (node->as.match_stmt.arms[i].is_wildcard) {
                    fig_runtime_error(state, node->line,
                        "wildcard '_' must be the last arm in match");
                    return fig_null();
                }
            }

            FigValue subject = fig_eval(node->as.match_stmt.subject, state);

            /* Pre-evaluate all patterns and check for duplicates */
            int total_patterns = 0;
            for (int i = 0; i < ac; i++)
                total_patterns += node->as.match_stmt.arms[i].pattern_count;
            FigValue *all_pats = fig_alloc(sizeof(FigValue) * (total_patterns > 0 ? total_patterns : 1));
            int pidx = 0;
            for (int i = 0; i < ac; i++) {
                for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count; j++) {
                    all_pats[pidx] = fig_eval(node->as.match_stmt.arms[i].patterns[j], state);
                    /* Check for duplicates */
                    for (int k = 0; k < pidx; k++) {
                        if (fig_values_equal(&all_pats[k], &all_pats[pidx])) {
                            fig_runtime_error(state, node->line,
                                "duplicate pattern in match");
                            for (int f = 0; f <= pidx; f++) fig_value_free(&all_pats[f]);
                            fig_free(all_pats);
                            fig_value_free(&subject);
                            return fig_null();
                        }
                    }
                    pidx++;
                }
            }

            /* Match against patterns */
            FigValue result = fig_null();
            pidx = 0;
            for (int i = 0; i < ac; i++) {
                if (node->as.match_stmt.arms[i].is_wildcard) {
                    result = fig_eval(node->as.match_stmt.arms[i].body, state);
                    break;
                }
                int matched = 0;
                for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count; j++) {
                    if (fig_values_equal(&subject, &all_pats[pidx + j])) {
                        matched = 1;
                        break;
                    }
                }
                pidx += node->as.match_stmt.arms[i].pattern_count;
                if (matched) {
                    result = fig_eval(node->as.match_stmt.arms[i].body, state);
                    break;
                }
            }

            for (int i = 0; i < total_patterns; i++) fig_value_free(&all_pats[i]);
            fig_free(all_pats);
            fig_value_free(&subject);
            return result;
        }
        case NODE_AWAIT: {
            FigValue operand = fig_eval(node->as.await_expr.expr, state);
            if (operand.type != VAL_FUTURE) {
                /* Non-future: return as-is (sync interop) */
                return operand;
            }
            FigFuture *fut = operand.as.future;
            /* If already resolved, return value immediately */
            if (fut->state == FUTURE_RESOLVED) {
                FigValue result = fig_value_copy(fut->value);
                fig_value_free(&operand);
                return result;
            }
            if (fut->state == FUTURE_REJECTED) {
                fig_runtime_error(state, node->line, "awaited future was rejected");
                fig_value_free(&operand);
                return fig_null();
            }
            if (fut->state == FUTURE_CANCELLED) {
                fig_runtime_error(state, node->line, "awaited future was cancelled");
                fig_value_free(&operand);
                return fig_null();
            }
            /* Ensure event loop exists */
            if (!state->loop) {
                state->loop = fig_loop_create();
            }
            /* Start the future if still pending */
            if (fut->state == FUTURE_PENDING) {
                fig_future_start(state->loop, fut, state);
            }
            if (state->current_coro) {
                /* Inside a coroutine: suspend and wait */
                fig_future_add_waiter(fut, state->current_coro->future);
                fig_coro_yield(state->current_coro);
                /* Resumed — future should now be resolved */
            } else {
                /* Sync context: run loop until future resolves */
                while (fut->state == FUTURE_RUNNING ||
                       fut->state == FUTURE_PENDING) {
                    fig_loop_run(state->loop);
                }
            }
            if (fut->state == FUTURE_RESOLVED) {
                FigValue result = fig_value_copy(fut->value);
                fig_value_free(&operand);
                return result;
            }
            fig_runtime_error(state, node->line, "await failed");
            fig_value_free(&operand);
            return fig_null();
        }
        case NODE_SPAWN: {
            FigNode *child = node->as.await_expr.expr;
            if (child->type == NODE_BLOCK) {
                /* spawn { block } — create anonymous async task */
                FigFunction *fn = fig_alloc(sizeof(FigFunction));
                fn->name = NULL;
                fn->param_count = 0;
                fn->param_names = NULL;
                fn->defaults = NULL;
                fn->optional = NULL;
                fn->body = child;
                fn->is_async = 1;
                fn->capture_count = state->var_count;
                fn->captures = fig_alloc(sizeof(*fn->captures) *
                                         (state->var_count > 0 ? state->var_count : 1));
                for (int i = 0; i < state->var_count; i++) {
                    fn->captures[i].name = fig_strdup(state->vars[i].name);
                    fn->captures[i].value = fig_value_copy(state->vars[i].value);
                }
                FigFuture *fut = fig_future_create();
                fut->fn = fn;
                fut->args = NULL;
                fut->argc = 0;
                if (!state->loop) {
                    state->loop = fig_loop_create();
                }
                fig_future_start(state->loop, fut, state);
                return fig_value_future(fut);
            }
            /* spawn expr — evaluate and start if it returns a future */
            FigValue val = fig_eval(child, state);
            if (val.type == VAL_FUTURE) {
                FigFuture *fut = val.as.future;
                if (fut->state == FUTURE_PENDING) {
                    if (!state->loop) {
                        state->loop = fig_loop_create();
                    }
                    fig_future_start(state->loop, fut, state);
                }
            }
            return val;
        }
        case NODE_COALESCE: {
            FigValue left = fig_eval(node->as.coalesce.left, state);
            if (left.type != VAL_NULL) return left;
            fig_value_free(&left);
            return fig_eval(node->as.coalesce.right, state);
        }
        case NODE_TRY_ONERROR:
            return eval_try_onerror(node, state);
        case NODE_THROW: {
            FigValue val = fig_eval(node->as.throw_stmt.expr, state);
            char *msg = fig_value_tostring(val);
            fig_runtime_error(state, node->line, "%s", msg);
            fig_free(msg);
            fig_value_free(&val);
            return fig_null();
        }
        default:
            return fig_null();
    }
}

/* Resolve a node to a mutable FigValue* in state (for assignment targets) */
static FigValue *resolve_mutable(FigNode *node, FigState *state, int line) {
    if (node->type == NODE_IDENT) {
        FigValue *v = fig_state_get(state, node->as.name);
        if (!v) fig_runtime_error(state, line, "undefined variable '%s'", node->as.name);
        return v;
    }
    if (node->type == NODE_DOT_ACCESS) {
        FigValue *parent = resolve_mutable(node->as.dot.object, state, line);
        if (!parent) return NULL;
        if (parent->type == VAL_INSTANCE) {
            FigValue *val = fig_object_get(parent->as.instance->fields, node->as.dot.name);
            if (!val) {
                /* Auto-create field on instance for assignment */
                fig_object_set(parent->as.instance->fields, node->as.dot.name, fig_null());
                return fig_object_get(parent->as.instance->fields, node->as.dot.name);
            }
            return val;
        }
        if (parent->type != VAL_OBJECT) {
            fig_runtime_error(state, line, "cannot access property of non-object");
            return NULL;
        }
        /* For dot assign on new property, we need to return the object pointer itself */
        return fig_object_get(parent->as.object, node->as.dot.name);
    }
    if (node->type == NODE_INDEX) {
        FigValue *parent = resolve_mutable(node->as.index.object, state, line);
        if (!parent) return NULL;
        FigValue idx = fig_eval(node->as.index.index, state);
        if (parent->type == VAL_LIST && idx.type == VAL_INT) {
            int k = (int)idx.as.integer;
            if (k < 0 || k >= parent->as.list->count) {
                fig_runtime_error(state, line, "index %d out of range", k);
                return NULL;
            }
            return &parent->as.list->items[k];
        }
        if (parent->type == VAL_OBJECT && idx.type == VAL_STRING) {
            FigValue *v = fig_object_get(parent->as.object, idx.as.string);
            fig_value_free(&idx);
            return v;
        }
        fig_runtime_error(state, line, "invalid index operation");
        fig_value_free(&idx);
        return NULL;
    }
    fig_runtime_error(state, line, "cannot resolve this expression for assignment");
    return NULL;
}

/* Apply compound assignment: given current value and rhs value with an op,
   return the result value. For TK_EQ, just returns rhs unchanged. */
static FigValue apply_compound_op(FigTokenType op, FigValue *cur, FigValue rhs,
                                   FigState *state, int line) {
    if (op == TK_EQ) return rhs;

    /* String concatenation for += */
    if (op == TK_PLUS_EQ && (cur->type == VAL_STRING || rhs.type == VAL_STRING)) {
        char *ls = fig_value_tostring(*cur);
        char *rs = fig_value_tostring(rhs);
        char *result = fig_str_concat(ls, rs);
        fig_free(ls);
        fig_free(rs);
        fig_value_free(&rhs);
        FigValue sv = fig_string(result);
        fig_free(result);
        return sv;
    }

    if ((cur->type != VAL_INT && cur->type != VAL_FLOAT) ||
        (rhs.type != VAL_INT && rhs.type != VAL_FLOAT)) {
        fig_runtime_error(state, line, "compound assignment requires numeric values");
        fig_value_free(&rhs);
        return fig_null();
    }

    int use_float = (cur->type == VAL_FLOAT || rhs.type == VAL_FLOAT);
    fig_Number lf = (cur->type == VAL_FLOAT) ? cur->as.number : (fig_Number)cur->as.integer;
    fig_Number rf = (rhs.type == VAL_FLOAT) ? rhs.as.number : (fig_Number)rhs.as.integer;
    fig_Integer li = (cur->type == VAL_INT) ? cur->as.integer : (fig_Integer)cur->as.number;
    fig_Integer ri = (rhs.type == VAL_INT) ? rhs.as.integer : (fig_Integer)rhs.as.number;
    fig_value_free(&rhs);
    switch (op) {
        case TK_PLUS_EQ:
            return use_float ? fig_float(lf + rf) : fig_int(li + ri);
        case TK_MINUS_EQ:
            return use_float ? fig_float(lf - rf) : fig_int(li - ri);
        case TK_STAR_EQ:
            return use_float ? fig_float(lf * rf) : fig_int(li * ri);
        case TK_SLASH_EQ:
            return fig_float(lf / rf);
        case TK_PERCENT_EQ:
            return use_float ? fig_float(fmod(lf, rf)) : fig_int(li % ri);
        default:
            return fig_null();
    }
}

/* Recursively bind destructuring pattern to a value */
static int destructure_bind(FigNode *pattern, FigValue val,
                            FigState *state, int line) {
    if (pattern->type == NODE_IDENT) {
        fig_state_declare(state, pattern->as.name, fig_value_copy(val));
        return 0;
    }
    if (pattern->type == NODE_DESTR_LIST) {
        if (val.type != VAL_LIST) {
            fig_runtime_error(state, line,
                "list destructuring requires a list value");
            return FIG_EXEC_ERROR;
        }
        FigList *list = val.as.list;
        int count = pattern->as.destr_list.count;
        for (int i = 0; i < count; i++) {
            FigValue elem = (i < list->count)
                ? fig_value_copy(list->items[i]) : fig_null();
            int r = destructure_bind(pattern->as.destr_list.elements[i],
                                     elem, state, line);
            fig_value_free(&elem);
            if (r) return r;
        }
        if (pattern->as.destr_list.rest_name) {
            FigList *rest = fig_list_new();
            for (int i = count; i < list->count; i++) {
                fig_list_push(rest, fig_value_copy(list->items[i]));
            }
            fig_state_declare(state, pattern->as.destr_list.rest_name,
                              fig_list(rest));
        }
        return 0;
    }
    if (pattern->type == NODE_DESTR_OBJ) {
        if (val.type != VAL_OBJECT && val.type != VAL_INSTANCE) {
            fig_runtime_error(state, line,
                "object destructuring requires an object or instance");
            return FIG_EXEC_ERROR;
        }
        FigObject *obj = (val.type == VAL_INSTANCE)
            ? val.as.instance->fields : val.as.object;
        int count = pattern->as.destr_obj.count;
        for (int i = 0; i < count; i++) {
            FigValue *found = fig_object_get(obj,
                                             pattern->as.destr_obj.keys[i]);
            FigValue elem = found ? fig_value_copy(*found) : fig_null();
            int r = destructure_bind(pattern->as.destr_obj.patterns[i],
                                     elem, state, line);
            fig_value_free(&elem);
            if (r) return r;
        }
        if (pattern->as.destr_obj.rest_name) {
            FigObject *rest = fig_object_new();
            for (int j = 0; j < obj->count; j++) {
                int used = 0;
                for (int k = 0; k < count; k++) {
                    if (strcmp(obj->keys[j],
                              pattern->as.destr_obj.keys[k]) == 0) {
                        used = 1;
                        break;
                    }
                }
                if (!used) {
                    fig_object_set(rest, obj->keys[j],
                                   fig_value_copy(obj->values[j]));
                }
            }
            fig_state_declare(state, pattern->as.destr_obj.rest_name,
                              fig_object(rest));
        }
        return 0;
    }
    fig_runtime_error(state, line, "invalid destructuring pattern");
    return FIG_EXEC_ERROR;
}

int fig_exec_statement(FigNode *node, FigState *state) {
    if (state->had_error) return FIG_EXEC_ERROR;
    switch (node->type) {
        case NODE_LET: {
            FigValue val;
            if (node->as.let.init) {
                val = fig_eval(node->as.let.init, state);
            } else {
                val = fig_null();
            }
            fig_state_declare(state, node->as.let.name, val);
            return 0;
        }
        case NODE_LET_DESTRUCTURE: {
            FigValue val = fig_eval(node->as.destr_let.init, state);
            int r = destructure_bind(node->as.destr_let.pattern, val,
                                     state, node->line);
            fig_value_free(&val);
            return r;
        }
        case NODE_ASSIGN: {
            FigTokenType op = node->as.assign.op;
            FigValue val = fig_eval(node->as.assign.value, state);
            if (op == TK_EQ) {
                fig_state_set(state, node->as.assign.name, val);
            } else {
                FigValue *cur = fig_state_get(state, node->as.assign.name);
                if (!cur) {
                    fig_runtime_error(state, node->line, "undefined variable '%s'", node->as.assign.name);
                    fig_value_free(&val);
                    return 0;
                }
                FigValue nv = apply_compound_op(op, cur, val, state, node->line);
                fig_state_set(state, node->as.assign.name, nv);
            }
            return 0;
        }
        case NODE_INCDEC: {
            FigValue *cur = resolve_mutable(node->as.incdec.target, state, node->line);
            if (!cur) return 0;
            if (cur->type == VAL_INT) {
                cur->as.integer += (node->as.incdec.op == TK_PLUSPLUS) ? 1 : -1;
            } else if (cur->type == VAL_FLOAT) {
                cur->as.number += (node->as.incdec.op == TK_PLUSPLUS) ? 1.0 : -1.0;
            } else {
                fig_runtime_error(state, node->line, "++/-- requires numeric value");
            }
            return 0;
        }
        case NODE_CALL: {
            FigValue result = eval_call(node, state);
            fig_value_free(&result);
            return 0;
        }
        case NODE_METHOD_CALL: {
            FigValue result = fig_eval(node, state);
            fig_value_free(&result);
            return 0;
        }
        case NODE_FN_DECL: {
            FigFunction *fn = fig_make_closure(node, state);
            fig_state_declare(state, node->as.fn.name, fig_function(fn));
            return FIG_EXEC_OK;
        }
        case NODE_STRUCT_DECL: {
            FigStructDef *def = fig_alloc(sizeof(FigStructDef));
            def->name = fig_strdup(node->as.struct_decl.name);
            def->field_count = node->as.struct_decl.field_count;
            def->field_names = fig_alloc(sizeof(char*) * (def->field_count > 0 ? def->field_count : 1));
            def->field_defaults = fig_alloc(sizeof(FigNode*) * (def->field_count > 0 ? def->field_count : 1));
            for (int i = 0; i < def->field_count; i++) {
                def->field_names[i] = fig_strdup(node->as.struct_decl.field_names[i]);
                def->field_defaults[i] = node->as.struct_decl.field_defaults[i]; /* borrowed */
            }
            def->method_count = node->as.struct_decl.method_count;
            def->method_names = fig_alloc(sizeof(char*) * (def->method_count > 0 ? def->method_count : 1));
            def->method_nodes = fig_alloc(sizeof(FigNode*) * (def->method_count > 0 ? def->method_count : 1));
            for (int i = 0; i < def->method_count; i++) {
                def->method_names[i] = fig_strdup(node->as.struct_decl.methods[i]->as.fn.name);
                def->method_nodes[i] = node->as.struct_decl.methods[i]; /* borrowed */
            }
            fig_state_declare(state, def->name, fig_struct_def(def));
            return FIG_EXEC_OK;
        }
        case NODE_ENUM_DECL: {
            FigObject *obj = fig_object_new();
            const char *enum_name = node->as.enum_decl.name;
            fig_Integer auto_val = 0;

            for (int i = 0; i < node->as.enum_decl.variant_count; i++) {
                const char *vname = node->as.enum_decl.variant_names[i];
                FigValue val;

                if (node->as.enum_decl.variant_values[i]) {
                    val = fig_eval(node->as.enum_decl.variant_values[i], state);
                    if (val.type == VAL_INT) {
                        auto_val = val.as.integer + 1;
                    }
                } else {
                    val = fig_int(auto_val);
                    auto_val++;
                }

                FigValue enum_val = fig_enum_val(enum_name, vname, val);
                fig_object_set(obj, vname, enum_val);
            }

            fig_state_declare(state, enum_name, fig_object(obj));
            return FIG_EXEC_OK;
        }
        case NODE_USE: {
            FigValue mod;
            if (node->as.use_stmt.is_file) {
                /* File module: use "./path" */
                mod = fig_module_load_file(node->as.use_stmt.path,
                                           state->filename, state);
            } else if (node->as.use_stmt.is_third_party) {
                /* Third-party: use "author/package" */
                mod = fig_module_load_third_party(node->as.use_stmt.path,
                                                  state);
            } else {
                /* Builtin module: use ident */
                mod = fig_module_load(node->as.use_stmt.name, state);
            }
            if (mod.type == VAL_NULL) {
                fig_runtime_error(state, node->line,
                    "unknown module '%s'", node->as.use_stmt.name);
                return FIG_EXEC_ERROR;
            }
            fig_state_declare(state, node->as.use_stmt.name, mod);
            return FIG_EXEC_OK;
        }
        case NODE_RETURN: {
            fig_value_free(&state->return_value);
            if (node->as.return_stmt.value) {
                state->return_value = fig_eval(node->as.return_stmt.value, state);
            } else {
                state->return_value = fig_null();
            }
            return FIG_EXEC_RETURN;
        }
        case NODE_INDEX_ASSIGN: {
            FigValue idx_val = fig_eval(node->as.index_assign.index, state);

            /* Resolve mutable target by walking the node chain */
            FigValue *target = NULL;
            if (node->as.index_assign.object->type == NODE_IDENT) {
                target = fig_state_get(state, node->as.index_assign.object->as.name);
            } else if (node->as.index_assign.object->type == NODE_DOT_ACCESS) {
                target = resolve_mutable(node->as.index_assign.object, state, node->line);
            } else if (node->as.index_assign.object->type == NODE_INDEX) {
                FigNode *chain[64];
                int depth = 0;
                FigNode *cur = node->as.index_assign.object;
                while (cur->type == NODE_INDEX || cur->type == NODE_DOT_ACCESS) {
                    chain[depth++] = cur;
                    if (cur->type == NODE_INDEX) cur = cur->as.index.object;
                    else cur = cur->as.dot.object;
                }
                if (cur->type != NODE_IDENT) {
                    fig_runtime_error(state, node->line, "cannot assign to this expression");
                    fig_value_free(&idx_val);
                    return 0;
                }
                target = fig_state_get(state, cur->as.name);
                if (!target) {
                    fig_runtime_error(state, node->line, "undefined variable '%s'", cur->as.name);
                    fig_value_free(&idx_val);
                    return 0;
                }
                for (int i = depth - 1; i >= 0; i--) {
                    if (chain[i]->type == NODE_INDEX) {
                        FigValue ci = fig_eval(chain[i]->as.index.index, state);
                        if (target->type == VAL_LIST && ci.type == VAL_INT) {
                            int k = (int)ci.as.integer;
                            if (k < 0) k += target->as.list->count;
                            if (k < 0 || k >= target->as.list->count) {
                                fig_runtime_error(state, node->line, "index %d out of range", (int)ci.as.integer);
                                fig_value_free(&idx_val);
                                return 0;
                            }
                            target = &target->as.list->items[k];
                        } else if (target->type == VAL_OBJECT && ci.type == VAL_STRING) {
                            target = fig_object_get(target->as.object, ci.as.string);
                            fig_value_free(&ci);
                            if (!target) {
                                fig_runtime_error(state, node->line, "undefined property");
                                fig_value_free(&idx_val);
                                return 0;
                            }
                        } else {
                            fig_runtime_error(state, node->line, "invalid nested index");
                            fig_value_free(&ci);
                            fig_value_free(&idx_val);
                            return 0;
                        }
                    } else { /* NODE_DOT_ACCESS */
                        if (target->type == VAL_INSTANCE) {
                            target = fig_object_get(target->as.instance->fields, chain[i]->as.dot.name);
                        } else if (target->type == VAL_OBJECT) {
                            target = fig_object_get(target->as.object, chain[i]->as.dot.name);
                        } else {
                            fig_runtime_error(state, node->line, "cannot access property of non-object");
                            fig_value_free(&idx_val);
                            return 0;
                        }
                        if (!target) {
                            fig_runtime_error(state, node->line, "undefined property '%s'", chain[i]->as.dot.name);
                            fig_value_free(&idx_val);
                            return 0;
                        }
                    }
                }
            }

            if (!target) {
                fig_runtime_error(state, node->line, "cannot assign to this expression");
                fig_value_free(&idx_val);
                return 0;
            }

            FigValue rhs_val = fig_eval(node->as.index_assign.value, state);

            if (target->type == VAL_LIST) {
                if (idx_val.type != VAL_INT) {
                    fig_runtime_error(state, node->line, "list index must be integer");
                    fig_value_free(&idx_val);
                    fig_value_free(&rhs_val);
                    return 0;
                }
                int idx = (int)idx_val.as.integer;
                if (idx < 0) idx += target->as.list->count;
                if (idx < 0 || idx >= target->as.list->count) {
                    fig_runtime_error(state, node->line, "list index %d out of range (size %d)", (int)idx_val.as.integer, target->as.list->count);
                    fig_value_free(&rhs_val);
                    return 0;
                }
                FigValue new_val = apply_compound_op(node->as.index_assign.op,
                    &target->as.list->items[idx], rhs_val, state, node->line);
                fig_value_free(&target->as.list->items[idx]);
                target->as.list->items[idx] = new_val;
            } else if (target->type == VAL_OBJECT) {
                if (idx_val.type != VAL_STRING) {
                    fig_runtime_error(state, node->line, "object key must be string");
                    fig_value_free(&idx_val);
                    fig_value_free(&rhs_val);
                    return 0;
                }
                FigValue *existing = fig_object_get(target->as.object, idx_val.as.string);
                if (node->as.index_assign.op != TK_EQ && !existing) {
                    fig_runtime_error(state, node->line, "undefined property for compound assignment");
                    fig_value_free(&idx_val);
                    fig_value_free(&rhs_val);
                    return 0;
                }
                FigValue new_val = existing ?
                    apply_compound_op(node->as.index_assign.op, existing, rhs_val, state, node->line) :
                    rhs_val;
                fig_object_set(target->as.object, idx_val.as.string, new_val);
                fig_value_free(&idx_val);
            } else {
                fig_runtime_error(state, node->line, "cannot index this value for assignment");
                fig_value_free(&idx_val);
                fig_value_free(&rhs_val);
            }
            return 0;
        }
        case NODE_DOT_ASSIGN: {
            FigValue *target = resolve_mutable(node->as.dot_assign.object, state, node->line);
            if (!target) {
                return 0;
            }
            FigObject *obj_fields = NULL;
            if (target->type == VAL_OBJECT) {
                obj_fields = target->as.object;
            } else if (target->type == VAL_INSTANCE) {
                obj_fields = target->as.instance->fields;
            } else {
                fig_runtime_error(state, node->line, "cannot set property on non-object");
                return 0;
            }
            FigValue rhs_val = fig_eval(node->as.dot_assign.value, state);
            FigValue *existing = fig_object_get(obj_fields, node->as.dot_assign.name);
            if (node->as.dot_assign.op != TK_EQ && !existing) {
                fig_runtime_error(state, node->line, "undefined property '%s' for compound assignment", node->as.dot_assign.name);
                fig_value_free(&rhs_val);
                return 0;
            }
            FigValue new_val = existing ?
                apply_compound_op(node->as.dot_assign.op, existing, rhs_val, state, node->line) :
                rhs_val;
            fig_object_set(obj_fields, node->as.dot_assign.name, new_val);
            return 0;
        }
        case NODE_BLOCK: {
            fig_state_push_scope(state);
            for (int i = 0; i < node->as.block.count; i++) {
                int r = fig_exec_statement(node->as.block.stmts[i], state);
                if (r != FIG_EXEC_OK) {
                    fig_state_pop_scope(state);
                    return r;
                }
            }
            fig_state_pop_scope(state);
            return FIG_EXEC_OK;
        }
        case NODE_IF: {
            FigValue cond = fig_eval(node->as.if_stmt.condition, state);
            int truthy = fig_value_truthy(cond);
            fig_value_free(&cond);
            if (truthy) {
                return fig_exec_statement(node->as.if_stmt.then_block, state);
            }
            for (int i = 0; i < node->as.if_stmt.elif_count; i++) {
                FigValue ec = fig_eval(node->as.if_stmt.elif_conditions[i], state);
                int et = fig_value_truthy(ec);
                fig_value_free(&ec);
                if (et) {
                    return fig_exec_statement(node->as.if_stmt.elif_blocks[i], state);
                }
            }
            if (node->as.if_stmt.else_block) {
                return fig_exec_statement(node->as.if_stmt.else_block, state);
            }
            return 0;
        }
        case NODE_WHILE: {
            int iterations = 0;
            for (;;) {
                FigValue cond = fig_eval(node->as.while_stmt.condition, state);
                int t = fig_value_truthy(cond);
                fig_value_free(&cond);
                if (!t) break;
                if (++iterations > FIG_MAX_ITERATIONS) {
                    fig_runtime_error(state, node->line, "while loop exceeded maximum iterations (limit %d)", FIG_MAX_ITERATIONS);
                    return FIG_EXEC_ERROR;
                }
                int r = fig_exec_statement(node->as.while_stmt.body, state);
                if (r == FIG_EXEC_ERROR || r == FIG_EXEC_RETURN) return r;
                if (r == FIG_EXEC_BREAK) break;
                /* FIG_EXEC_CONTINUE: just proceed to next iteration */
            }
            return FIG_EXEC_OK;
        }
        case NODE_DO_WHILE: {
            int iterations = 0;
            do {
                if (++iterations > FIG_MAX_ITERATIONS) {
                    fig_runtime_error(state, node->line, "do-while loop exceeded maximum iterations (limit %d)", FIG_MAX_ITERATIONS);
                    return FIG_EXEC_ERROR;
                }
                int r = fig_exec_statement(node->as.while_stmt.body, state);
                if (r == FIG_EXEC_ERROR || r == FIG_EXEC_RETURN) return r;
                if (r == FIG_EXEC_BREAK) break;
                /* FIG_EXEC_CONTINUE: skip rest of body, re-check condition */
                if (r != FIG_EXEC_CONTINUE) {
                    /* normal flow — do nothing extra */
                }
                FigValue cond = fig_eval(node->as.while_stmt.condition, state);
                int t = fig_value_truthy(cond);
                fig_value_free(&cond);
                if (!t) break;
            } while (1);
            return FIG_EXEC_OK;
        }
        case NODE_BREAK:
            return FIG_EXEC_BREAK;
        case NODE_CONTINUE:
            return FIG_EXEC_CONTINUE;
        case NODE_FOR: {
            fig_state_push_scope(state);
            if (node->as.for_stmt.init) {
                int r = fig_exec_statement(node->as.for_stmt.init, state);
                if (r != FIG_EXEC_OK) {
                    fig_state_pop_scope(state);
                    return r;
                }
            }
            int iterations = 0;
            for (;;) {
                if (node->as.for_stmt.condition) {
                    FigValue cond = fig_eval(node->as.for_stmt.condition, state);
                    int t = fig_value_truthy(cond);
                    fig_value_free(&cond);
                    if (!t) break;
                }
                if (++iterations > FIG_MAX_ITERATIONS) {
                    fig_runtime_error(state, node->line,
                        "for loop exceeded maximum iterations (limit %d)",
                        FIG_MAX_ITERATIONS);
                    fig_state_pop_scope(state);
                    return FIG_EXEC_ERROR;
                }
                int r = fig_exec_statement(node->as.for_stmt.body, state);
                if (r == FIG_EXEC_ERROR || r == FIG_EXEC_RETURN) {
                    fig_state_pop_scope(state);
                    return r;
                }
                if (r == FIG_EXEC_BREAK) break;
                /* CONTINUE and OK both execute the update */
                if (node->as.for_stmt.update) {
                    int ur = fig_exec_statement(node->as.for_stmt.update, state);
                    if (ur == FIG_EXEC_ERROR) {
                        fig_state_pop_scope(state);
                        return FIG_EXEC_ERROR;
                    }
                }
            }
            fig_state_pop_scope(state);
            return FIG_EXEC_OK;
        }
        case NODE_FOR_IN: {
            FigValue iter = fig_eval(node->as.for_in_stmt.iterable, state);
            if (iter.type != VAL_LIST) {
                fig_runtime_error(state, node->line, "for-in requires a list");
                fig_value_free(&iter);
                return FIG_EXEC_ERROR;
            }
            FigList *list = iter.as.list;
            int count = list->count;
            for (int i = 0; i < count; i++) {
                fig_state_push_scope(state);
                FigValue elem = fig_value_copy(list->items[i]);
                if (node->as.for_in_stmt.var_name2) {
                    /* Two-variable for-in: destructure [a, b] pairs */
                    if (elem.type != VAL_LIST || elem.as.list->count < 2) {
                        fig_runtime_error(state, node->line,
                            "for-in with two variables requires list of pairs");
                        fig_value_free(&elem);
                        fig_state_pop_scope(state);
                        fig_value_free(&iter);
                        return FIG_EXEC_ERROR;
                    }
                    FigValue v1 = fig_value_copy(elem.as.list->items[0]);
                    FigValue v2 = fig_value_copy(elem.as.list->items[1]);
                    fig_state_declare(state, node->as.for_in_stmt.var_name, v1);
                    fig_state_declare(state, node->as.for_in_stmt.var_name2, v2);
                    fig_value_free(&elem);
                } else {
                    fig_state_declare(state, node->as.for_in_stmt.var_name, elem);
                }
                int r = fig_exec_statement(node->as.for_in_stmt.body, state);
                fig_state_pop_scope(state);
                if (r == FIG_EXEC_ERROR || r == FIG_EXEC_RETURN) {
                    fig_value_free(&iter);
                    return r;
                }
                if (r == FIG_EXEC_BREAK) break;
                /* CONTINUE: proceed to next element */
            }
            fig_value_free(&iter);
            return FIG_EXEC_OK;
        }
        case NODE_MATCH: {
            /* Validate: last arm must be wildcard */
            int ac = node->as.match_stmt.arm_count;
            if (ac == 0 || !node->as.match_stmt.arms[ac - 1].is_wildcard) {
                fig_runtime_error(state, node->line,
                    "match requires a wildcard '_' as the last arm");
                return FIG_EXEC_ERROR;
            }
            /* Validate: wildcard only on last arm */
            for (int i = 0; i < ac - 1; i++) {
                if (node->as.match_stmt.arms[i].is_wildcard) {
                    fig_runtime_error(state, node->line,
                        "wildcard '_' must be the last arm in match");
                    return FIG_EXEC_ERROR;
                }
            }

            FigValue subject = fig_eval(node->as.match_stmt.subject, state);

            /* Pre-evaluate all patterns and check for duplicates */
            int total_patterns = 0;
            for (int i = 0; i < ac; i++)
                total_patterns += node->as.match_stmt.arms[i].pattern_count;
            FigValue *all_pats = fig_alloc(sizeof(FigValue) * (total_patterns > 0 ? total_patterns : 1));
            int pidx = 0;
            for (int i = 0; i < ac; i++) {
                for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count; j++) {
                    all_pats[pidx] = fig_eval(node->as.match_stmt.arms[i].patterns[j], state);
                    /* Check for duplicates */
                    for (int k = 0; k < pidx; k++) {
                        if (fig_values_equal(&all_pats[k], &all_pats[pidx])) {
                            fig_runtime_error(state, node->line,
                                "duplicate pattern in match");
                            for (int f = 0; f <= pidx; f++) fig_value_free(&all_pats[f]);
                            fig_free(all_pats);
                            fig_value_free(&subject);
                            return FIG_EXEC_ERROR;
                        }
                    }
                    pidx++;
                }
            }

            /* Match against patterns */
            int result = FIG_EXEC_OK;
            pidx = 0;
            int found = 0;
            for (int i = 0; i < ac; i++) {
                if (node->as.match_stmt.arms[i].is_wildcard) {
                    result = fig_exec_statement(node->as.match_stmt.arms[i].body, state);
                    found = 1;
                    break;
                }
                int matched = 0;
                for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count; j++) {
                    if (fig_values_equal(&subject, &all_pats[pidx + j])) {
                        matched = 1;
                        break;
                    }
                }
                pidx += node->as.match_stmt.arms[i].pattern_count;
                if (matched) {
                    result = fig_exec_statement(node->as.match_stmt.arms[i].body, state);
                    found = 1;
                    break;
                }
            }
            (void)found;

            for (int i = 0; i < total_patterns; i++) fig_value_free(&all_pats[i]);
            fig_free(all_pats);
            fig_value_free(&subject);
            return result;
        }
        case NODE_ASYNC_FN: {
            FigFunction *fn = fig_make_closure(node, state);
            fig_state_declare(state, node->as.fn.name, fig_function(fn));
            return FIG_EXEC_OK;
        }
        case NODE_SELECT: {
            int bc = node->as.select_stmt.branch_count;
            if (bc == 0) return FIG_EXEC_OK;

            if (!state->loop) {
                state->loop = fig_loop_create();
            }

            /* Evaluate and start all branch futures */
            FigFuture **futures = fig_alloc(sizeof(FigFuture *) * bc);
            for (int i = 0; i < bc; i++) {
                FigValue v = fig_eval(node->as.select_stmt.branches[i].expr, state);
                if (v.type != VAL_FUTURE) {
                    /* Already resolved: wrap in a resolved future */
                    FigFuture *f = fig_future_create();
                    f->state = FUTURE_RESOLVED;
                    f->value = v;
                    futures[i] = f;
                } else {
                    futures[i] = v.as.future;
                    fig_future_ref(futures[i]);
                    fig_value_free(&v);
                    if (futures[i]->state == FUTURE_PENDING) {
                        fig_future_start(state->loop, futures[i], state);
                    }
                }
            }

            /* Wait for the first future to resolve */
            int winner = -1;
            while (winner < 0) {
                for (int i = 0; i < bc; i++) {
                    if (futures[i]->state == FUTURE_RESOLVED ||
                        futures[i]->state == FUTURE_REJECTED) {
                        winner = i;
                        break;
                    }
                }
                if (winner < 0) {
                    if (state->current_coro) {
                        /* Inside coroutine: add self as waiter on all futures */
                        for (int i = 0; i < bc; i++) {
                            if (futures[i]->state == FUTURE_RUNNING ||
                                futures[i]->state == FUTURE_PENDING) {
                                fig_future_add_waiter(futures[i],
                                                      state->current_coro->future);
                            }
                        }
                        fig_coro_yield(state->current_coro);
                    } else {
                        fig_loop_run(state->loop);
                    }
                }
            }

            /* Cancel losers */
            for (int i = 0; i < bc; i++) {
                if (i != winner && futures[i]->state != FUTURE_RESOLVED &&
                    futures[i]->state != FUTURE_REJECTED) {
                    futures[i]->cancelled = 1;
                }
            }

            /* Bind all variables: winner gets value, losers get null */
            for (int i = 0; i < bc; i++) {
                if (i == winner && futures[i]->state == FUTURE_RESOLVED) {
                    fig_state_declare(state,
                                      node->as.select_stmt.branches[i].var_name,
                                      fig_value_copy(futures[i]->value));
                } else {
                    fig_state_declare(state,
                                      node->as.select_stmt.branches[i].var_name,
                                      fig_null());
                }
            }

            for (int i = 0; i < bc; i++) {
                fig_future_unref(futures[i]);
            }
            fig_free(futures);
            return FIG_EXEC_OK;
        }
        case NODE_TRY_ONERROR:
            return exec_try_onerror(node, state);
        case NODE_THROW: {
            FigValue val = fig_eval(node->as.throw_stmt.expr, state);
            char *msg = fig_value_tostring(val);
            fig_runtime_error(state, node->line, "%s", msg);
            fig_free(msg);
            fig_value_free(&val);
            return FIG_EXEC_ERROR;
        }
        default: {
            /* Expression statement — evaluate and discard */
            FigValue result = fig_eval(node, state);
            fig_value_free(&result);
            return 0;
        }
    }
}

int fig_execute(FigNode *program, FigState *state,
                const char *source, const char *filename) {
    state->source = source;
    state->filename = filename;
    if (program->type != NODE_PROGRAM) return 1;
    for (int i = 0; i < program->as.program.count; i++) {
        int r = fig_exec_statement(program->as.program.stmts[i], state);
        if (r == FIG_EXEC_ERROR) return 1;
        if (r == FIG_EXEC_RETURN) return 0;  /* top-level return: stop gracefully */
    }
    return 0;
}
