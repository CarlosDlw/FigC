/*
** fcompiler.c — AST to bytecode compiler
**
** Phase 1: literals, print, binary ops, unary, variables
** Phase 2: and/or, elif, scoping, for, do-while, break/continue,
**          compound assign, inc/dec
** Phase 3: fn decl, fn expr, closures, real OP_CALL
** Phase 4: lists, objects, index, dot access/assign, fstring
*/

#include "fcompiler.h"
#include "fopcode.h"
#include "fchunk.h"
#include "fobject.h"
#include "fparser.h"
#include "flex.h"
#include <stdio.h>
#include <string.h>

/* ---- forward declarations ---- */
static void compile_node(FigChunk *chunk, FigNode *node);
static void compile_expr(FigChunk *chunk, FigNode *node);
static void compile_stmt(FigChunk *chunk, FigNode *node);

/* ---- loop context for break/continue ---- */

#define MAX_LOOP_DEPTH 32
#define MAX_BREAKS_PER_LOOP 64

typedef struct {
    int loop_start;         /* ip of condition check (for backward jump) */
    int continue_target;    /* ip where continue should jump (-1 = use forward) */
    int breaks[MAX_BREAKS_PER_LOOP];
    int break_count;
    int continues[MAX_BREAKS_PER_LOOP];
    int continue_count;
    int scope_depth;        /* compiler scope depth at loop entry */
} LoopCtx;

static LoopCtx loop_stack[MAX_LOOP_DEPTH];
static int loop_depth = 0;
static int scope_depth = 0;  /* tracks nesting of OP_SCOPE_PUSH for break/continue */

static void emit_scope_push(FigChunk *chunk, int line) {
    fig_chunk_emit(chunk, OP_SCOPE_PUSH, 0, line);
    scope_depth++;
}

static void emit_scope_pop(FigChunk *chunk, int line) {
    fig_chunk_emit(chunk, OP_SCOPE_POP, 0, line);
    scope_depth--;
}

static void push_loop(int loop_start, int continue_target) {
    if (loop_depth >= MAX_LOOP_DEPTH) return;
    loop_stack[loop_depth].loop_start = loop_start;
    loop_stack[loop_depth].continue_target = continue_target;
    loop_stack[loop_depth].break_count = 0;
    loop_stack[loop_depth].continue_count = 0;
    loop_stack[loop_depth].scope_depth = scope_depth;
    loop_depth++;
}

static void pop_loop(FigChunk *chunk) {
    if (loop_depth <= 0) return;
    loop_depth--;
    LoopCtx *ctx = &loop_stack[loop_depth];
    for (int i = 0; i < ctx->break_count; i++) {
        fig_chunk_patch(chunk, ctx->breaks[i],
                        (uint32_t)(chunk->count - ctx->breaks[i] - 1));
    }
}

static void add_break(FigChunk *chunk, int jmp_idx) {
    (void)chunk;
    if (loop_depth <= 0) return;
    LoopCtx *ctx = &loop_stack[loop_depth - 1];
    if (ctx->break_count < MAX_BREAKS_PER_LOOP) {
        ctx->breaks[ctx->break_count++] = jmp_idx;
    }
}

/* ---- helpers ---- */

static int emit_const(FigChunk *chunk, FigValue val, int line) {
    int idx = fig_chunk_add_const(chunk, val);
    fig_chunk_emit(chunk, OP_CONST, (uint32_t)idx, line);
    return idx;
}

static void compiler_error(FigNode *node, const char *msg) {
    fprintf(stderr, "[compile] line %d: %s\n", node->line, msg);
}

/* ---- expression compilation ---- */

static void compile_expr(FigChunk *chunk, FigNode *node) {
    switch (node->type) {

    case NODE_INT_LIT:
        emit_const(chunk, fig_int(node->as.int_val), node->line);
        break;

    case NODE_FLOAT_LIT:
        emit_const(chunk, fig_float(node->as.float_val), node->line);
        break;

    case NODE_STRING_LIT:
        emit_const(chunk, fig_string(node->as.string_val), node->line);
        break;

    case NODE_BOOL_LIT:
        fig_chunk_emit(chunk,
                       node->as.bool_val ? OP_TRUE : OP_FALSE,
                       0, node->line);
        break;

    case NODE_NULL_LIT:
        fig_chunk_emit(chunk, OP_NULL, 0, node->line);
        break;

    case NODE_IDENT: {
        int idx = fig_chunk_add_const(chunk, fig_string(node->as.name));
        fig_chunk_emit(chunk, OP_LOAD, (uint32_t)idx, node->line);
        break;
    }

    case NODE_UNARY:
        compile_expr(chunk, node->as.unary.operand);
        switch (node->as.unary.op) {
        case TK_MINUS: fig_chunk_emit(chunk, OP_NEG, 0, node->line); break;
        case TK_NOT:   fig_chunk_emit(chunk, OP_NOT, 0, node->line); break;
        default:
            compiler_error(node, "unsupported unary operator");
            break;
        }
        break;

    case NODE_BINARY:
        /* Short-circuit for && and || */
        if (node->as.binary.op == TK_AND) {
            compile_expr(chunk, node->as.binary.left);
            fig_chunk_emit(chunk, OP_DUP, 0, node->line);
            int jmp_false = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
            /* left was truthy — discard it, evaluate right */
            fig_chunk_emit(chunk, OP_POP, 0, node->line);
            compile_expr(chunk, node->as.binary.right);
            fig_chunk_patch(chunk, jmp_false,
                            (uint32_t)(chunk->count - jmp_false - 1));
            break;
        }
        if (node->as.binary.op == TK_OR) {
            compile_expr(chunk, node->as.binary.left);
            fig_chunk_emit(chunk, OP_DUP, 0, node->line);
            /* if truthy, jump past right (keep left on stack) */
            int jmp_true = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
            /* left was truthy → jump to end, keeping left value */
            int jmp_end = fig_chunk_emit(chunk, OP_JMP, 0, node->line);
            /* left was falsy → discard, eval right */
            fig_chunk_patch(chunk, jmp_true,
                            (uint32_t)(chunk->count - jmp_true - 1));
            fig_chunk_emit(chunk, OP_POP, 0, node->line);
            compile_expr(chunk, node->as.binary.right);
            fig_chunk_patch(chunk, jmp_end,
                            (uint32_t)(chunk->count - jmp_end - 1));
            break;
        }
        compile_expr(chunk, node->as.binary.left);
        compile_expr(chunk, node->as.binary.right);
        switch (node->as.binary.op) {
        case TK_PLUS:    fig_chunk_emit(chunk, OP_ADD, 0, node->line); break;
        case TK_MINUS:   fig_chunk_emit(chunk, OP_SUB, 0, node->line); break;
        case TK_STAR:    fig_chunk_emit(chunk, OP_MUL, 0, node->line); break;
        case TK_SLASH:   fig_chunk_emit(chunk, OP_DIV, 0, node->line); break;
        case TK_PERCENT: fig_chunk_emit(chunk, OP_MOD, 0, node->line); break;
        case TK_EQEQ:   fig_chunk_emit(chunk, OP_EQ,  0, node->line); break;
        case TK_NEQ:     fig_chunk_emit(chunk, OP_NEQ, 0, node->line); break;
        case TK_LT:      fig_chunk_emit(chunk, OP_LT,  0, node->line); break;
        case TK_LE:      fig_chunk_emit(chunk, OP_LE,  0, node->line); break;
        case TK_GT:      fig_chunk_emit(chunk, OP_GT,  0, node->line); break;
        case TK_GE:      fig_chunk_emit(chunk, OP_GE,  0, node->line); break;
        default:
            compiler_error(node, "unsupported binary operator");
            break;
        }
        break;

    case NODE_CALL: {
        const char *fname = node->as.call.name;
        int argc = node->as.call.arg_count;

        /* Delegate spread calls to dedicated opcode */
        for (int i = 0; i < argc; i++) {
            if (node->as.call.args[i]->type == NODE_SPREAD) {
                int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
                fig_chunk_emit(chunk, OP_SPREAD_CALL, (uint32_t)idx, node->line);
                goto call_done;
            }
        }

        /* Special-case: print() */
        if (strcmp(fname, "print") == 0) {
            for (int i = 0; i < argc; i++)
                compile_expr(chunk, node->as.call.args[i]);
            fig_chunk_emit(chunk, OP_PRINT, (uint32_t)argc, node->line);
            fig_chunk_emit(chunk, OP_NULL, 0, node->line);
            break;
        }

        /* Known builtins: compile args, emit OP_BUILTIN(name_idx<<8 | argc) */
        static const char *known_builtins[] = {
            "typeof", "len", "bool", "int", "float", "string", "str",
            "range", "enumerate", "parse_int", "parse_float",
            "parse_bool", "parse_string", "is_null", "is_int",
            "is_float", "is_string", "is_bool", "is_array",
            "is_object", "is_fn", "is_struct", "default",
            "panic", "assert", "push", "pop", "keys", "values",
            "has_key", "remove", "slice", "join", "split",
            "contains", "index_of", "sort", "reverse", "map",
            "filter", "reduce", "each", "flat", "find",
            "to_upper", "to_lower", "trim", "starts_with",
            "ends_with", "replace", "char_at", "char_code",
            "from_char_code", "repeat",
            NULL
        };
        int is_builtin = 0;
        for (int i = 0; known_builtins[i]; i++) {
            if (strcmp(fname, known_builtins[i]) == 0) {
                is_builtin = 1;
                break;
            }
        }

        if (is_builtin) {
            int name_idx = fig_chunk_add_const(chunk, fig_string(fname));
            for (int i = 0; i < argc; i++)
                compile_expr(chunk, node->as.call.args[i]);
            uint32_t encoded = ((uint32_t)name_idx << 8) | ((uint32_t)argc & 0xFF);
            fig_chunk_emit(chunk, OP_BUILTIN, encoded, node->line);
            break;
        }

        /* General function call: push function, push args, OP_CALL */
        {
            int name_idx = fig_chunk_add_const(chunk, fig_string(fname));
            fig_chunk_emit(chunk, OP_LOAD, (uint32_t)name_idx, node->line);
        }
        for (int i = 0; i < argc; i++)
            compile_expr(chunk, node->as.call.args[i]);
        fig_chunk_emit(chunk, OP_CALL, (uint32_t)argc, node->line);
    call_done:
        break;
    }

    case NODE_TERNARY: {
        compile_expr(chunk, node->as.ternary.condition);
        int jmp_false = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
        compile_expr(chunk, node->as.ternary.then_expr);
        int jmp_end = fig_chunk_emit(chunk, OP_JMP, 0, node->line);
        fig_chunk_patch(chunk, jmp_false,
                        (uint32_t)(chunk->count - jmp_false - 1));
        compile_expr(chunk, node->as.ternary.else_expr);
        fig_chunk_patch(chunk, jmp_end,
                        (uint32_t)(chunk->count - jmp_end - 1));
        break;
    }

    case NODE_COALESCE: {
        compile_expr(chunk, node->as.coalesce.left);
        /* duplicate TOS to test for null without consuming */
        fig_chunk_emit(chunk, OP_DUP, 0, node->line);
        fig_chunk_emit(chunk, OP_IS_NULL, 0, node->line);
        int jmp_not_null = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
        /* TOS is null — discard it and evaluate right */
        fig_chunk_emit(chunk, OP_POP, 0, node->line);
        compile_expr(chunk, node->as.coalesce.right);
        fig_chunk_patch(chunk, jmp_not_null,
                        (uint32_t)(chunk->count - jmp_not_null - 1));
        break;
    }

    /* ---- Phase 3: function expressions ---- */

    case NODE_FN_EXPR: {
        /* Store pointer to AST node as a raw constant */
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_CLOSURE, (uint32_t)idx, node->line);
        break;
    }

    /* ---- Phase 4: data structures ---- */

    case NODE_LIST_LIT: {
        int has_spread = 0;
        for (int i = 0; i < node->as.list.count; i++) {
            if (node->as.list.elements[i]->type == NODE_SPREAD) {
                has_spread = 1;
                break;
            }
        }
        if (has_spread) {
            int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
            fig_chunk_emit(chunk, OP_SPREAD_LIST, (uint32_t)idx, node->line);
        } else {
            for (int i = 0; i < node->as.list.count; i++) {
                compile_expr(chunk, node->as.list.elements[i]);
            }
            fig_chunk_emit(chunk, OP_LIST, (uint32_t)node->as.list.count,
                           node->line);
        }
        break;
    }

    case NODE_OBJECT_LIT: {
        int has_spread = 0;
        for (int i = 0; i < node->as.object.count; i++) {
            if (node->as.object.values[i] &&
                node->as.object.values[i]->type == NODE_SPREAD) {
                has_spread = 1;
                break;
            }
        }
        if (has_spread) {
            int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
            fig_chunk_emit(chunk, OP_SPREAD_OBJ, (uint32_t)idx, node->line);
        } else {
            for (int i = 0; i < node->as.object.count; i++) {
                emit_const(chunk, fig_string(node->as.object.keys[i]), node->line);
                compile_expr(chunk, node->as.object.values[i]);
            }
            fig_chunk_emit(chunk, OP_OBJECT, (uint32_t)node->as.object.count,
                           node->line);
        }
        break;
    }

    case NODE_INDEX:
        compile_expr(chunk, node->as.index.object);
        compile_expr(chunk, node->as.index.index);
        fig_chunk_emit(chunk, OP_INDEX, 0, node->line);
        break;

    case NODE_DOT_ACCESS: {
        compile_expr(chunk, node->as.dot.object);
        int idx = fig_chunk_add_const(chunk, fig_string(node->as.dot.name));
        fig_chunk_emit(chunk, OP_DOT, (uint32_t)idx, node->line);
        break;
    }

    case NODE_FSTRING:
        for (int i = 0; i < node->as.fstring.part_count; i++) {
            compile_expr(chunk, node->as.fstring.parts[i]);
        }
        fig_chunk_emit(chunk, OP_FSTRING, (uint32_t)node->as.fstring.part_count,
                       node->line);
        break;

    case NODE_MATCH: {
        /* Match as expression: each arm body is an expression that leaves
           a value on the stack. */
        int ac = node->as.match_stmt.arm_count;
        compile_expr(chunk, node->as.match_stmt.subject);

        int end_jumps[256];
        int end_count = 0;

        for (int i = 0; i < ac; i++) {
            if (node->as.match_stmt.arms[i].is_wildcard) {
                fig_chunk_emit(chunk, OP_POP, 0, node->line);
                compile_expr(chunk, node->as.match_stmt.arms[i].body);
                break;
            }
            int pc = node->as.match_stmt.arms[i].pattern_count;
            int body_jumps[64];
            int body_jmp_count = 0;

            for (int j = 0; j < pc; j++) {
                fig_chunk_emit(chunk, OP_DUP, 0, node->line);
                compile_expr(chunk, node->as.match_stmt.arms[i].patterns[j]);
                fig_chunk_emit(chunk, OP_EQ, 0, node->line);
                if (j < pc - 1) {
                    fig_chunk_emit(chunk, OP_NOT, 0, node->line);
                    int jf = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
                    body_jumps[body_jmp_count++] = jf;
                }
            }
            int skip = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
            for (int k = 0; k < body_jmp_count; k++)
                fig_chunk_patch(chunk, body_jumps[k],
                                (uint32_t)(chunk->count - body_jumps[k] - 1));
            fig_chunk_emit(chunk, OP_POP, 0, node->line);
            compile_expr(chunk, node->as.match_stmt.arms[i].body);
            if (end_count < 256) {
                end_jumps[end_count] = fig_chunk_emit(chunk, OP_JMP, 0, node->line);
                end_count++;
            }
            fig_chunk_patch(chunk, skip,
                            (uint32_t)(chunk->count - skip - 1));
        }

        for (int i = 0; i < end_count; i++)
            fig_chunk_patch(chunk, end_jumps[i],
                            (uint32_t)(chunk->count - end_jumps[i] - 1));
        break;
    }

    case NODE_METHOD_CALL: {
        /* Delegate spread method calls to dedicated opcode */
        for (int i = 0; i < node->as.method_call.arg_count; i++) {
            if (node->as.method_call.args[i]->type == NODE_SPREAD) {
                int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
                fig_chunk_emit(chunk, OP_SPREAD_METHOD, (uint32_t)idx, node->line);
                goto method_done;
            }
        }
        compile_expr(chunk, node->as.method_call.object);
        for (int i = 0; i < node->as.method_call.arg_count; i++)
            compile_expr(chunk, node->as.method_call.args[i]);
        {
            int name_idx = fig_chunk_add_const(chunk,
                               fig_string(node->as.method_call.name));
            int argc = node->as.method_call.arg_count;
            uint32_t encoded = ((uint32_t)name_idx << 8) |
                               ((uint32_t)argc & 0xFF);
            fig_chunk_emit(chunk, OP_METHOD_CALL, encoded, node->line);
        }
    method_done:
        break;
    }

    case NODE_SLICE: {
        compile_expr(chunk, node->as.slice.object);
        uint32_t flags = 0;
        if (node->as.slice.start) {
            compile_expr(chunk, node->as.slice.start);
            flags |= 1;
        }
        if (node->as.slice.stop) {
            compile_expr(chunk, node->as.slice.stop);
            flags |= 2;
        }
        if (node->as.slice.step) {
            compile_expr(chunk, node->as.slice.step);
            flags |= 4;
        }
        fig_chunk_emit(chunk, OP_SLICE, flags, node->line);
        break;
    }

    case NODE_LIST_COMP: {
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_LIST_COMP, (uint32_t)idx, node->line);
        break;
    }

    case NODE_AWAIT: {
        compile_expr(chunk, node->as.await_expr.expr);
        fig_chunk_emit(chunk, OP_AWAIT, 0, node->line);
        break;
    }

    case NODE_SPAWN: {
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_SPAWN, (uint32_t)idx, node->line);
        break;
    }

    case NODE_SPREAD: {
        compile_expr(chunk, node->as.spread.operand);
        break;
    }

    case NODE_TRY_ONERROR: {
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_TRY_ONERROR, (uint32_t)idx, node->line);
        break;
    }

    default: {
        /* Delegate unsupported expression to tree-walk interpreter */
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_TREE_EVAL, (uint32_t)idx, node->line);
        break;
    }
    }
}

/* ---- statement compilation ---- */

static void compile_stmt(FigChunk *chunk, FigNode *node) {
    switch (node->type) {

    case NODE_LET: {
        if (node->as.let.init) {
            compile_expr(chunk, node->as.let.init);
        } else {
            fig_chunk_emit(chunk, OP_NULL, 0, node->line);
        }
        int idx = fig_chunk_add_const(chunk, fig_string(node->as.let.name));
        fig_chunk_emit(chunk, OP_DECLARE, (uint32_t)idx, node->line);
        break;
    }

    case NODE_ASSIGN: {
        FigTokenType op = node->as.assign.op;
        int idx = fig_chunk_add_const(chunk, fig_string(node->as.assign.name));
        if (op == TK_EQ) {
            compile_expr(chunk, node->as.assign.value);
        } else {
            /* compound assign: load current, compile rhs, apply op, store */
            fig_chunk_emit(chunk, OP_LOAD, (uint32_t)idx, node->line);
            compile_expr(chunk, node->as.assign.value);
            switch (op) {
            case TK_PLUS_EQ:    fig_chunk_emit(chunk, OP_ADD, 0, node->line); break;
            case TK_MINUS_EQ:   fig_chunk_emit(chunk, OP_SUB, 0, node->line); break;
            case TK_STAR_EQ:    fig_chunk_emit(chunk, OP_MUL, 0, node->line); break;
            case TK_SLASH_EQ:   fig_chunk_emit(chunk, OP_DIV, 0, node->line); break;
            case TK_PERCENT_EQ: fig_chunk_emit(chunk, OP_MOD, 0, node->line); break;
            default:
                compiler_error(node, "unsupported compound assignment operator");
                break;
            }
        }
        fig_chunk_emit(chunk, OP_STORE, (uint32_t)idx, node->line);
        break;
    }

    case NODE_CALL:
        /* Statement-level call: compile then pop result */
        compile_expr(chunk, node);
        fig_chunk_emit(chunk, OP_POP, 0, node->line);
        break;

    case NODE_BLOCK:
        emit_scope_push(chunk, node->line);
        for (int i = 0; i < node->as.block.count; i++) {
            compile_node(chunk, node->as.block.stmts[i]);
        }
        emit_scope_pop(chunk, node->line);
        break;

    case NODE_IF: {
        compile_expr(chunk, node->as.if_stmt.condition);
        int jmp_false = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);

        compile_node(chunk, node->as.if_stmt.then_block);

        int elif_count = node->as.if_stmt.elif_count;
        int has_else = (node->as.if_stmt.else_block != NULL);

        if (elif_count == 0 && !has_else) {
            /* simple if — no elif, no else */
            fig_chunk_patch(chunk, jmp_false,
                            (uint32_t)(chunk->count - jmp_false - 1));
        } else {
            /* collect jumps-to-end from then + each elif body */
            int end_jumps[64];
            int end_count = 0;

            /* after then_block, jump to end */
            end_jumps[end_count++] = fig_chunk_emit(chunk, OP_JMP, 0, node->line);
            /* patch the initial condition's false-jump to here (first elif or else) */
            fig_chunk_patch(chunk, jmp_false,
                            (uint32_t)(chunk->count - jmp_false - 1));

            for (int i = 0; i < elif_count; i++) {
                compile_expr(chunk, node->as.if_stmt.elif_conditions[i]);
                int elif_false = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
                compile_node(chunk, node->as.if_stmt.elif_blocks[i]);
                end_jumps[end_count++] = fig_chunk_emit(chunk, OP_JMP, 0, node->line);
                fig_chunk_patch(chunk, elif_false,
                                (uint32_t)(chunk->count - elif_false - 1));
            }

            if (has_else) {
                compile_node(chunk, node->as.if_stmt.else_block);
            }

            /* patch all end jumps */
            for (int i = 0; i < end_count; i++) {
                fig_chunk_patch(chunk, end_jumps[i],
                                (uint32_t)(chunk->count - end_jumps[i] - 1));
            }
        }
        break;
    }

    case NODE_WHILE: {
        int loop_start = chunk->count;
        push_loop(loop_start, loop_start);
        compile_expr(chunk, node->as.while_stmt.condition);
        int jmp_exit = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
        compile_node(chunk, node->as.while_stmt.body);
        fig_chunk_emit(chunk, OP_LOOP,
                       (uint32_t)(chunk->count - loop_start + 1), node->line);
        fig_chunk_patch(chunk, jmp_exit,
                        (uint32_t)(chunk->count - jmp_exit - 1));
        pop_loop(chunk);
        break;
    }

    case NODE_DO_WHILE: {
        int loop_start = chunk->count;
        push_loop(loop_start, -1);  /* continue_target set after body */
        compile_node(chunk, node->as.while_stmt.body);
        /* continue jumps here (to condition) */
        if (loop_depth > 0) {
            loop_stack[loop_depth - 1].continue_target = chunk->count;
            /* patch forward-jump continues to here */
            LoopCtx *ctx = &loop_stack[loop_depth - 1];
            for (int i = 0; i < ctx->continue_count; i++) {
                fig_chunk_patch(chunk, ctx->continues[i],
                                (uint32_t)(chunk->count - ctx->continues[i] - 1));
            }
        }
        compile_expr(chunk, node->as.while_stmt.condition);
        int jmp_false = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
        fig_chunk_emit(chunk, OP_LOOP,
                       (uint32_t)(chunk->count - loop_start + 1), node->line);
        fig_chunk_patch(chunk, jmp_false,
                        (uint32_t)(chunk->count - jmp_false - 1));
        pop_loop(chunk);
        break;
    }

    case NODE_FOR: {
        emit_scope_push(chunk, node->line);
        if (node->as.for_stmt.init) {
            compile_node(chunk, node->as.for_stmt.init);
        }
        int loop_start = chunk->count;
        /* continue_target will be set to update location */
        push_loop(loop_start, -1);

        int jmp_exit = -1;
        if (node->as.for_stmt.condition) {
            compile_expr(chunk, node->as.for_stmt.condition);
            jmp_exit = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
        }

        compile_node(chunk, node->as.for_stmt.body);

        /* continue target = update */
        int update_start = chunk->count;
        if (loop_depth > 0) {
            loop_stack[loop_depth - 1].continue_target = update_start;
            /* patch forward-jump continues to here */
            LoopCtx *ctx = &loop_stack[loop_depth - 1];
            for (int i = 0; i < ctx->continue_count; i++) {
                fig_chunk_patch(chunk, ctx->continues[i],
                                (uint32_t)(chunk->count - ctx->continues[i] - 1));
            }
        }

        if (node->as.for_stmt.update) {
            compile_node(chunk, node->as.for_stmt.update);
        }

        fig_chunk_emit(chunk, OP_LOOP,
                       (uint32_t)(chunk->count - loop_start + 1), node->line);

        if (jmp_exit >= 0) {
            fig_chunk_patch(chunk, jmp_exit,
                            (uint32_t)(chunk->count - jmp_exit - 1));
        }

        pop_loop(chunk);
        emit_scope_pop(chunk, node->line);
        break;
    }

    case NODE_FOR_IN: {
        /* Outer scope for hidden iteration vars */
        emit_scope_push(chunk, node->line);

        /* __iter__ = <iterable> */
        compile_expr(chunk, node->as.for_in_stmt.iterable);
        int iter_idx = fig_chunk_add_const(chunk, fig_string("__iter__"));
        fig_chunk_emit(chunk, OP_DECLARE, (uint32_t)iter_idx, node->line);

        /* __idx__ = 0 */
        int idx_ci = fig_chunk_add_const(chunk, fig_string("__idx__"));
        int zero_ci = fig_chunk_add_const(chunk, fig_int(0));
        fig_chunk_emit(chunk, OP_CONST, (uint32_t)zero_ci, node->line);
        fig_chunk_emit(chunk, OP_DECLARE, (uint32_t)idx_ci, node->line);

        /* __len__ = len(__iter__) */
        int len_ci = fig_chunk_add_const(chunk, fig_string("__len__"));
        int len_name_ci = fig_chunk_add_const(chunk, fig_string("len"));
        fig_chunk_emit(chunk, OP_LOAD, (uint32_t)iter_idx, node->line);
        fig_chunk_emit(chunk, OP_BUILTIN,
                       (uint32_t)((len_name_ci << 8) | 1), node->line);
        fig_chunk_emit(chunk, OP_DECLARE, (uint32_t)len_ci, node->line);

        /* loop_start: __idx__ < __len__ */
        int loop_start = chunk->count;
        push_loop(loop_start, -1);

        fig_chunk_emit(chunk, OP_LOAD, (uint32_t)idx_ci, node->line);
        fig_chunk_emit(chunk, OP_LOAD, (uint32_t)len_ci, node->line);
        fig_chunk_emit(chunk, OP_LT, 0, node->line);
        int jmp_exit = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);

        /* Inner scope: var_name = __iter__[__idx__] */
        emit_scope_push(chunk, node->line);
        fig_chunk_emit(chunk, OP_LOAD, (uint32_t)iter_idx, node->line);
        fig_chunk_emit(chunk, OP_LOAD, (uint32_t)idx_ci, node->line);
        fig_chunk_emit(chunk, OP_INDEX, 0, node->line);

        if (node->as.for_in_stmt.var_name2) {
            /* Two-variable: destructure pair [a, b] */
            int dup_ci = fig_chunk_add_const(chunk,
                             fig_string(node->as.for_in_stmt.var_name));
            int dup2_ci = fig_chunk_add_const(chunk,
                              fig_string(node->as.for_in_stmt.var_name2));
            /* TOS = pair (list). Dup it, index [0], declare var1 */
            fig_chunk_emit(chunk, OP_DUP, 0, node->line);
            int zc = fig_chunk_add_const(chunk, fig_int(0));
            fig_chunk_emit(chunk, OP_CONST, (uint32_t)zc, node->line);
            fig_chunk_emit(chunk, OP_INDEX, 0, node->line);
            fig_chunk_emit(chunk, OP_DECLARE, (uint32_t)dup_ci, node->line);
            /* TOS = pair. Index [1], declare var2 */
            int oc = fig_chunk_add_const(chunk, fig_int(1));
            fig_chunk_emit(chunk, OP_CONST, (uint32_t)oc, node->line);
            fig_chunk_emit(chunk, OP_INDEX, 0, node->line);
            fig_chunk_emit(chunk, OP_DECLARE, (uint32_t)dup2_ci, node->line);
        } else {
            int var_ci = fig_chunk_add_const(chunk,
                             fig_string(node->as.for_in_stmt.var_name));
            fig_chunk_emit(chunk, OP_DECLARE, (uint32_t)var_ci, node->line);
        }

        compile_node(chunk, node->as.for_in_stmt.body);
        emit_scope_pop(chunk, node->line);

        /* continue_target: __idx__ = __idx__ + 1 */
        int update_start = chunk->count;
        if (loop_depth > 0) {
            loop_stack[loop_depth - 1].continue_target = update_start;
            LoopCtx *ctx = &loop_stack[loop_depth - 1];
            for (int i = 0; i < ctx->continue_count; i++)
                fig_chunk_patch(chunk, ctx->continues[i],
                                (uint32_t)(chunk->count - ctx->continues[i] - 1));
        }
        fig_chunk_emit(chunk, OP_LOAD, (uint32_t)idx_ci, node->line);
        int one_ci = fig_chunk_add_const(chunk, fig_int(1));
        fig_chunk_emit(chunk, OP_CONST, (uint32_t)one_ci, node->line);
        fig_chunk_emit(chunk, OP_ADD, 0, node->line);
        fig_chunk_emit(chunk, OP_STORE, (uint32_t)idx_ci, node->line);

        fig_chunk_emit(chunk, OP_LOOP,
                       (uint32_t)(chunk->count - loop_start + 1), node->line);
        fig_chunk_patch(chunk, jmp_exit,
                        (uint32_t)(chunk->count - jmp_exit - 1));

        pop_loop(chunk);
        emit_scope_pop(chunk, node->line);
        break;
    }

    case NODE_MATCH: {
        int ac = node->as.match_stmt.arm_count;
        /* Compile subject — stays on stack for comparisons */
        compile_expr(chunk, node->as.match_stmt.subject);

        int end_jumps[256];
        int end_count = 0;

        for (int i = 0; i < ac; i++) {
            if (node->as.match_stmt.arms[i].is_wildcard) {
                /* Wildcard arm: pop subject, execute body */
                fig_chunk_emit(chunk, OP_POP, 0, node->line);
                compile_node(chunk, node->as.match_stmt.arms[i].body);
                break;
            }
            int pc = node->as.match_stmt.arms[i].pattern_count;
            int body_jumps[64];
            int body_jmp_count = 0;

            for (int j = 0; j < pc; j++) {
                fig_chunk_emit(chunk, OP_DUP, 0, node->line);
                compile_expr(chunk, node->as.match_stmt.arms[i].patterns[j]);
                fig_chunk_emit(chunk, OP_EQ, 0, node->line);
                if (j < pc - 1) {
                    /* Not last pattern: if match, jump to body */
                    fig_chunk_emit(chunk, OP_NOT, 0, node->line);
                    int jf = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);
                    body_jumps[body_jmp_count++] = jf;
                }
                /* Last pattern handled below */
            }
            /* After last pattern EQ: if false → skip to next arm */
            int skip = fig_chunk_emit(chunk, OP_JMP_FALSE, 0, node->line);

            /* Patch body_jumps to here (body start) */
            for (int k = 0; k < body_jmp_count; k++)
                fig_chunk_patch(chunk, body_jumps[k],
                                (uint32_t)(chunk->count - body_jumps[k] - 1));

            /* Pop subject, compile body, jump to end */
            fig_chunk_emit(chunk, OP_POP, 0, node->line);
            compile_node(chunk, node->as.match_stmt.arms[i].body);
            if (end_count < 256) {
                end_jumps[end_count] = fig_chunk_emit(chunk, OP_JMP, 0, node->line);
                end_count++;
            }

            /* Patch skip to here (next arm) */
            fig_chunk_patch(chunk, skip,
                            (uint32_t)(chunk->count - skip - 1));
        }

        /* Patch all end jumps */
        for (int i = 0; i < end_count; i++)
            fig_chunk_patch(chunk, end_jumps[i],
                            (uint32_t)(chunk->count - end_jumps[i] - 1));
        break;
    }

    case NODE_BREAK: {
        if (loop_depth <= 0) {
            compiler_error(node, "break outside of loop");
            break;
        }
        /* Pop scopes opened inside the loop body */
        LoopCtx *ctx = &loop_stack[loop_depth - 1];
        int pops = scope_depth - ctx->scope_depth;
        for (int i = 0; i < pops; i++)
            fig_chunk_emit(chunk, OP_SCOPE_POP, 0, node->line);
        int jmp = fig_chunk_emit(chunk, OP_JMP, 0, node->line);
        add_break(chunk, jmp);
        break;
    }

    case NODE_CONTINUE: {
        if (loop_depth <= 0) {
            compiler_error(node, "continue outside of loop");
            break;
        }
        LoopCtx *ctx = &loop_stack[loop_depth - 1];
        /* Pop scopes opened inside the loop body */
        int pops = scope_depth - ctx->scope_depth;
        for (int i = 0; i < pops; i++)
            fig_chunk_emit(chunk, OP_SCOPE_POP, 0, node->line);
        if (ctx->continue_target >= 0) {
            /* target is known (while/do-while) → backward jump */
            fig_chunk_emit(chunk, OP_LOOP,
                           (uint32_t)(chunk->count - ctx->continue_target + 1),
                           node->line);
        } else {
            /* target not yet known (for) → forward jump, patch later */
            int jmp = fig_chunk_emit(chunk, OP_JMP, 0, node->line);
            if (ctx->continue_count < MAX_BREAKS_PER_LOOP) {
                ctx->continues[ctx->continue_count++] = jmp;
            }
        }
        break;
    }

    case NODE_INCDEC: {
        FigNode *target = node->as.incdec.target;
        if (target->type == NODE_IDENT) {
            const char *name = target->as.name;
            int idx = fig_chunk_add_const(chunk, fig_string(name));
            fig_chunk_emit(chunk, OP_LOAD, (uint32_t)idx, node->line);
            emit_const(chunk, fig_int(1), node->line);
            if (node->as.incdec.op == TK_PLUSPLUS)
                fig_chunk_emit(chunk, OP_ADD, 0, node->line);
            else
                fig_chunk_emit(chunk, OP_SUB, 0, node->line);
            fig_chunk_emit(chunk, OP_STORE, (uint32_t)idx, node->line);
        } else if (target->type == NODE_DOT_ACCESS) {
            /* obj.prop++ → obj.prop = obj.prop + 1 */
            compile_expr(chunk, target->as.dot.object);  /* push obj */
            fig_chunk_emit(chunk, OP_DUP, 0, node->line); /* dup obj (for store) */
            int name_idx = fig_chunk_add_const(chunk, fig_string(target->as.dot.name));
            fig_chunk_emit(chunk, OP_DOT, (uint32_t)name_idx, node->line); /* get current val */
            emit_const(chunk, fig_int(1), node->line);
            if (node->as.incdec.op == TK_PLUSPLUS)
                fig_chunk_emit(chunk, OP_ADD, 0, node->line);
            else
                fig_chunk_emit(chunk, OP_SUB, 0, node->line);
            fig_chunk_emit(chunk, OP_DOT_STORE, (uint32_t)name_idx, node->line);
        } else if (target->type == NODE_INDEX) {
            /* arr[i]++ → arr[i] = arr[i] + 1 */
            /* We need stack as [obj, idx, new_val] for INDEX_STORE */
            /* Push obj, idx for store (they stay deep) */
            compile_expr(chunk, target->as.index.object);
            compile_expr(chunk, target->as.index.index);
            /* Now read current: push obj, idx, INDEX */
            compile_expr(chunk, target->as.index.object);
            compile_expr(chunk, target->as.index.index);
            fig_chunk_emit(chunk, OP_INDEX, 0, node->line);
            /* Compute new value */
            emit_const(chunk, fig_int(1), node->line);
            if (node->as.incdec.op == TK_PLUSPLUS)
                fig_chunk_emit(chunk, OP_ADD, 0, node->line);
            else
                fig_chunk_emit(chunk, OP_SUB, 0, node->line);
            /* stack: [obj, idx, new_val] → INDEX_STORE */
            fig_chunk_emit(chunk, OP_INDEX_STORE, 0, node->line);
        } else {
            compiler_error(node, "++/-- unsupported target in bytecode");
        }
        break;
    }

    case NODE_RETURN:
        if (node->as.return_stmt.value) {
            compile_expr(chunk, node->as.return_stmt.value);
        } else {
            fig_chunk_emit(chunk, OP_NULL, 0, node->line);
        }
        fig_chunk_emit(chunk, OP_RETURN, 0, node->line);
        break;

    case NODE_FN_DECL: {
        /* Store AST node pointer as a raw constant, emit OP_CLOSURE */
        int fn_idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_CLOSURE, (uint32_t)fn_idx, node->line);
        /* Declare the function name in current scope */
        int name_idx = fig_chunk_add_const(chunk,
                                           fig_string(node->as.fn.name));
        fig_chunk_emit(chunk, OP_DECLARE, (uint32_t)name_idx, node->line);
        break;
    }

    case NODE_INDEX_ASSIGN: {
        FigTokenType op = node->as.index_assign.op;
        if (op == TK_EQ) {
            /* obj[idx] = value */
            compile_expr(chunk, node->as.index_assign.object);
            compile_expr(chunk, node->as.index_assign.index);
            compile_expr(chunk, node->as.index_assign.value);
            fig_chunk_emit(chunk, OP_INDEX_STORE, 0, node->line);
        } else {
            /* obj[idx] += value → obj[idx] = obj[idx] + value */
            compile_expr(chunk, node->as.index_assign.object);
            compile_expr(chunk, node->as.index_assign.index);
            /* read current value */
            compile_expr(chunk, node->as.index_assign.object);
            compile_expr(chunk, node->as.index_assign.index);
            fig_chunk_emit(chunk, OP_INDEX, 0, node->line);
            /* compile rhs and apply op */
            compile_expr(chunk, node->as.index_assign.value);
            switch (op) {
            case TK_PLUS_EQ:    fig_chunk_emit(chunk, OP_ADD, 0, node->line); break;
            case TK_MINUS_EQ:   fig_chunk_emit(chunk, OP_SUB, 0, node->line); break;
            case TK_STAR_EQ:    fig_chunk_emit(chunk, OP_MUL, 0, node->line); break;
            case TK_SLASH_EQ:   fig_chunk_emit(chunk, OP_DIV, 0, node->line); break;
            case TK_PERCENT_EQ: fig_chunk_emit(chunk, OP_MOD, 0, node->line); break;
            default: compiler_error(node, "unsupported compound index assign"); break;
            }
            /* stack: [obj, idx, new_val] → INDEX_STORE */
            fig_chunk_emit(chunk, OP_INDEX_STORE, 0, node->line);
        }
        break;
    }

    case NODE_DOT_ASSIGN: {
        FigTokenType op = node->as.dot_assign.op;
        int name_idx = fig_chunk_add_const(chunk,
                                           fig_string(node->as.dot_assign.name));
        if (op == TK_EQ) {
            /* obj.name = value */
            compile_expr(chunk, node->as.dot_assign.object);
            compile_expr(chunk, node->as.dot_assign.value);
            fig_chunk_emit(chunk, OP_DOT_STORE, (uint32_t)name_idx, node->line);
        } else {
            /* obj.name += value → obj.name = obj.name + value */
            compile_expr(chunk, node->as.dot_assign.object);
            fig_chunk_emit(chunk, OP_DUP, 0, node->line);
            fig_chunk_emit(chunk, OP_DOT, (uint32_t)name_idx, node->line);
            compile_expr(chunk, node->as.dot_assign.value);
            switch (op) {
            case TK_PLUS_EQ:    fig_chunk_emit(chunk, OP_ADD, 0, node->line); break;
            case TK_MINUS_EQ:   fig_chunk_emit(chunk, OP_SUB, 0, node->line); break;
            case TK_STAR_EQ:    fig_chunk_emit(chunk, OP_MUL, 0, node->line); break;
            case TK_SLASH_EQ:   fig_chunk_emit(chunk, OP_DIV, 0, node->line); break;
            case TK_PERCENT_EQ: fig_chunk_emit(chunk, OP_MOD, 0, node->line); break;
            default: compiler_error(node, "unsupported compound dot assign"); break;
            }
            fig_chunk_emit(chunk, OP_DOT_STORE, (uint32_t)name_idx, node->line);
        }
        break;
    }

    case NODE_STRUCT_DECL: {
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_STRUCT_DECL, (uint32_t)idx, node->line);
        break;
    }

    case NODE_ENUM_DECL: {
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_ENUM_DECL, (uint32_t)idx, node->line);
        break;
    }

    case NODE_USE: {
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_USE, (uint32_t)idx, node->line);
        break;
    }

    case NODE_THROW: {
        compile_expr(chunk, node->as.throw_stmt.expr);
        fig_chunk_emit(chunk, OP_THROW, 0, node->line);
        break;
    }

    case NODE_ASYNC_FN: {
        /* Same layout as NODE_FN_DECL */
        int fn_idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_CLOSURE, (uint32_t)fn_idx, node->line);
        int name_idx = fig_chunk_add_const(chunk,
                                           fig_string(node->as.fn.name));
        fig_chunk_emit(chunk, OP_DECLARE, (uint32_t)name_idx, node->line);
        break;
    }

    case NODE_TRY_ONERROR: {
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_TRY_ONERROR, (uint32_t)idx, node->line);
        fig_chunk_emit(chunk, OP_POP, 0, node->line);
        break;
    }

    case NODE_LET_DESTRUCTURE: {
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_LET_DESTRUCTURE, (uint32_t)idx, node->line);
        break;
    }

    case NODE_SELECT: {
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_SELECT, (uint32_t)idx, node->line);
        break;
    }

    default: {
        /* Delegate unsupported statement to tree-walk interpreter */
        int idx = fig_chunk_add_const(chunk, (FigValue)(uintptr_t)node);
        fig_chunk_emit(chunk, OP_TREE_EXEC, (uint32_t)idx, node->line);
        break;
    }
    }
}

/* ---- top-level dispatcher ---- */

static void compile_node(FigChunk *chunk, FigNode *node) {
    switch (node->type) {
    /*     expressions used as statements */
    case NODE_INT_LIT:
    case NODE_FLOAT_LIT:
    case NODE_STRING_LIT:
    case NODE_BOOL_LIT:
    case NODE_NULL_LIT:
    case NODE_IDENT:
    case NODE_BINARY:
    case NODE_UNARY:
    case NODE_TERNARY:
    case NODE_COALESCE:
    case NODE_FN_EXPR:
    case NODE_LIST_LIT:
    case NODE_OBJECT_LIT:
    case NODE_INDEX:
    case NODE_DOT_ACCESS:
    case NODE_FSTRING:
    case NODE_METHOD_CALL:
    case NODE_SLICE:
    case NODE_LIST_COMP:
    case NODE_AWAIT:
    case NODE_SPAWN:
        compile_expr(chunk, node);
        fig_chunk_emit(chunk, OP_POP, 0, node->line);
        break;

    /* statements */
    default:
        compile_stmt(chunk	, node);
        break;
    }
}

/* ---- public API ---- */

void fig_compile_expr_to_chunk(FigChunk *chunk, FigNode *node) {
    int saved_ld = loop_depth;
    int saved_sd = scope_depth;
    loop_depth  = 0;
    scope_depth = 0;
    compile_expr(chunk, node);
    fig_chunk_emit(chunk, OP_HALT, 0, node->line);
    loop_depth  = saved_ld;
    scope_depth = saved_sd;
}

void fig_compile_body_to_chunk(FigChunk *chunk, FigNode *body) {
    int saved_ld = loop_depth;
    int saved_sd = scope_depth;
    loop_depth  = 0;
    scope_depth = 0;
    compile_node(chunk, body);
    fig_chunk_emit(chunk, OP_HALT, 0, body->line);
    loop_depth  = saved_ld;
    scope_depth = saved_sd;
}

int fig_compile(FigNode *program, FigChunk *chunk) {
    fig_chunk_init(chunk);

    if (program->type != NODE_PROGRAM) {
        fprintf(stderr, "[compile] expected NODE_PROGRAM at root\n");
        return 1;
    }

    for (int i = 0; i < program->as.program.count; i++) {
        compile_node(chunk, program->as.program.stmts[i]);
    }

    fig_chunk_emit(chunk, OP_HALT, 0, 0);
    return 0;
}
