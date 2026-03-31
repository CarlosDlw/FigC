/*
** fbvm.c — bytecode virtual machine (stack-based)
**
** Phase 1: arithmetic, comparisons, variables, print, if/while
** Phase 2: and/or, elif, scoping, for, do-while, break/continue,
**          compound assign, inc/dec, ternary, coalesce
** Phase 3: fn decl, fn expr, closures, real OP_CALL
** Phase 4: lists, objects, index, dot access/assign, fstring
*/

#include "fbvm.h"
#include "fopcode.h"
#include "fchunk.h"
#include "fobject.h"
#include "ffunc.h"
#include "fparser.h"
#include "fstate.h"
#include "ferror.h"
#include "fmem.h"
#include "fmodule.h"
#include "fcompiler.h"
#include "fdo.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <errno.h>

#define BVM_STACK_MAX 1024

/* ---- bytecode-only helpers (forward declarations) ---- */
static FigValue bvm_eval(FigNode *node, FigState *state);
static int bvm_exec(FigNode *node, FigState *state);
/* declared in fbvm.h — not static */
static int bvm_destructure(FigNode *pattern, FigValue val,
                            int line, FigState *state);

int fig_bvm_execute(FigChunk *chunk, FigState *state, FigValue *out_result) {
    FigValue stack[BVM_STACK_MAX];
    int sp = 0;       /* stack pointer (next free slot) */
    int ip = 0;       /* instruction pointer */

#define PUSH(v) do {                                    \
    if (sp >= BVM_STACK_MAX) {                          \
        fprintf(stderr, "[bvm] stack overflow\n");      \
        return 1;                                       \
    }                                                   \
    stack[sp++] = (v);                                  \
} while (0)

#define POP()  (stack[--sp])
#define PEEK() (stack[sp - 1])

    while (ip < chunk->count) {
        FigInstr *instr = &chunk->code[ip];
        ip++;

        switch (instr->op) {

        case OP_CONST:
            PUSH(chunk->constants[instr->arg]);
            break;

        case OP_NULL:
            PUSH(fig_null());
            break;

        case OP_TRUE:
            PUSH(fig_bool(1));
            break;

        case OP_FALSE:
            PUSH(fig_bool(0));
            break;

        case OP_POP:
            sp--;
            break;

        case OP_DUP: {
            FigValue top = stack[sp - 1];
            PUSH(top);
            break;
        }

        /* ---- arithmetic ---- */

        case OP_ADD: {
            FigValue b = POP();
            FigValue a = POP();
            /* list concatenation */
            if (IS_LIST(a) && IS_LIST(b)) {
                FigList *la = AS_LIST(a);
                FigList *lb = AS_LIST(b);
                FigList *result = fig_list_new();
                for (int i = 0; i < la->count; i++)
                    fig_list_push(result, fig_value_copy(la->items[i]));
                for (int i = 0; i < lb->count; i++)
                    fig_list_push(result, fig_value_copy(lb->items[i]));
                PUSH(fig_list(result));
            /* string concatenation */
            } else if (IS_STRING(a) || IS_STRING(b)) {
                char *ls = IS_STRING(a) ? AS_STRING(a) : fig_value_tostring(a);
                char *rs = IS_STRING(b) ? AS_STRING(b) : fig_value_tostring(b);
                size_t la = strlen(ls), ra = strlen(rs);
                char *buf = fig_alloc(la + ra + 1);
                memcpy(buf, ls, la);
                memcpy(buf + la, rs, ra);
                buf[la + ra] = '\0';
                if (!IS_STRING(a)) fig_free(ls);
                if (!IS_STRING(b)) fig_free(rs);
                PUSH(fig_string(buf));
                fig_free(buf);
            } else if (IS_DOUBLE(a) || IS_DOUBLE(b)) {
                fig_Number af = IS_DOUBLE(a) ? AS_DOUBLE(a) : (fig_Number)AS_INT(a);
                fig_Number bf = IS_DOUBLE(b) ? AS_DOUBLE(b) : (fig_Number)AS_INT(b);
                PUSH(fig_float(af + bf));
            } else {
                PUSH(fig_int(AS_INT(a) + AS_INT(b)));
            }
            break;
        }

        case OP_SUB: {
            FigValue b = POP(), a = POP();
            if (IS_DOUBLE(a) || IS_DOUBLE(b)) {
                fig_Number af = IS_DOUBLE(a) ? AS_DOUBLE(a) : (fig_Number)AS_INT(a);
                fig_Number bf = IS_DOUBLE(b) ? AS_DOUBLE(b) : (fig_Number)AS_INT(b);
                PUSH(fig_float(af - bf));
            } else {
                PUSH(fig_int(AS_INT(a) - AS_INT(b)));
            }
            break;
        }

        case OP_MUL: {
            FigValue b = POP(), a = POP();
            if (IS_DOUBLE(a) || IS_DOUBLE(b)) {
                fig_Number af = IS_DOUBLE(a) ? AS_DOUBLE(a) : (fig_Number)AS_INT(a);
                fig_Number bf = IS_DOUBLE(b) ? AS_DOUBLE(b) : (fig_Number)AS_INT(b);
                PUSH(fig_float(af * bf));
            } else {
                PUSH(fig_int(AS_INT(a) * AS_INT(b)));
            }
            break;
        }

        case OP_DIV: {
            FigValue b = POP(), a = POP();
            fig_Number af = IS_DOUBLE(a) ? AS_DOUBLE(a) : (fig_Number)AS_INT(a);
            fig_Number bf = IS_DOUBLE(b) ? AS_DOUBLE(b) : (fig_Number)AS_INT(b);
            if (bf == 0.0) {
                fig_runtime_error(state, instr->line, "division by zero");
                return 1;
            }
            PUSH(fig_float(af / bf));
            break;
        }

        case OP_MOD: {
            FigValue b = POP(), a = POP();
            if (IS_DOUBLE(a) || IS_DOUBLE(b)) {
                fig_Number af = IS_DOUBLE(a) ? AS_DOUBLE(a) : (fig_Number)AS_INT(a);
                fig_Number bf = IS_DOUBLE(b) ? AS_DOUBLE(b) : (fig_Number)AS_INT(b);
                if (bf == 0.0) {
                    fig_runtime_error(state, instr->line, "modulo by zero");
                    return 1;
                }
                PUSH(fig_float(fmod(af, bf)));
            } else {
                fig_Integer ai = AS_INT(a), bi = AS_INT(b);
                if (bi == 0) {
                    fig_runtime_error(state, instr->line, "modulo by zero");
                    return 1;
                }
                PUSH(fig_int(ai % bi));
            }
            break;
        }

        case OP_NEG: {
            FigValue v = POP();
            if (IS_INT(v))    PUSH(fig_int(-AS_INT(v)));
            else if (IS_DOUBLE(v)) PUSH(fig_float(-AS_DOUBLE(v)));
            else {
                fig_runtime_error(state, instr->line,
                                  "unary '-' requires a number");
                return 1;
            }
            break;
        }

        /* ---- comparison ---- */

        case OP_EQ: {
            FigValue b = POP(), a = POP();
            int eq = 0;
            if (fig_typeof(a) != fig_typeof(b)) {
                eq = 0;
            } else {
                switch (fig_typeof(a)) {
                case VAL_NULL:   eq = 1; break;
                case VAL_BOOL:   eq = (AS_BOOL(a) == AS_BOOL(b)); break;
                case VAL_INT:    eq = (AS_INT(a)  == AS_INT(b));  break;
                case VAL_FLOAT:  eq = (AS_DOUBLE(a) == AS_DOUBLE(b)); break;
                case VAL_STRING: eq = (strcmp(AS_STRING(a), AS_STRING(b)) == 0); break;
                case VAL_ENUM:
                    eq = (strcmp(AS_ENUM(a)->enum_name, AS_ENUM(b)->enum_name) == 0 &&
                          strcmp(AS_ENUM(a)->variant_name, AS_ENUM(b)->variant_name) == 0);
                    break;
                default:         eq = 0; break;
                }
            }
            PUSH(fig_bool(eq));
            break;
        }

        case OP_NEQ: {
            FigValue b = POP(), a = POP();
            int eq = 0;
            if (fig_typeof(a) != fig_typeof(b)) {
                eq = 0;
            } else {
                switch (fig_typeof(a)) {
                case VAL_NULL:   eq = 1; break;
                case VAL_BOOL:   eq = (AS_BOOL(a) == AS_BOOL(b)); break;
                case VAL_INT:    eq = (AS_INT(a)  == AS_INT(b));  break;
                case VAL_FLOAT:  eq = (AS_DOUBLE(a) == AS_DOUBLE(b)); break;
                case VAL_STRING: eq = (strcmp(AS_STRING(a), AS_STRING(b)) == 0); break;
                case VAL_ENUM:
                    eq = (strcmp(AS_ENUM(a)->enum_name, AS_ENUM(b)->enum_name) == 0 &&
                          strcmp(AS_ENUM(a)->variant_name, AS_ENUM(b)->variant_name) == 0);
                    break;
                default:         eq = 0; break;
                }
            }
            PUSH(fig_bool(!eq));
            break;
        }

        case OP_LT: {
            FigValue b = POP(), a = POP();
            if (IS_DOUBLE(a) || IS_DOUBLE(b)) {
                fig_Number af = IS_DOUBLE(a) ? AS_DOUBLE(a) : (fig_Number)AS_INT(a);
                fig_Number bf = IS_DOUBLE(b) ? AS_DOUBLE(b) : (fig_Number)AS_INT(b);
                PUSH(fig_bool(af < bf));
            } else {
                PUSH(fig_bool(AS_INT(a) < AS_INT(b)));
            }
            break;
        }

        case OP_LE: {
            FigValue b = POP(), a = POP();
            if (IS_DOUBLE(a) || IS_DOUBLE(b)) {
                fig_Number af = IS_DOUBLE(a) ? AS_DOUBLE(a) : (fig_Number)AS_INT(a);
                fig_Number bf = IS_DOUBLE(b) ? AS_DOUBLE(b) : (fig_Number)AS_INT(b);
                PUSH(fig_bool(af <= bf));
            } else {
                PUSH(fig_bool(AS_INT(a) <= AS_INT(b)));
            }
            break;
        }

        case OP_GT: {
            FigValue b = POP(), a = POP();
            if (IS_DOUBLE(a) || IS_DOUBLE(b)) {
                fig_Number af = IS_DOUBLE(a) ? AS_DOUBLE(a) : (fig_Number)AS_INT(a);
                fig_Number bf = IS_DOUBLE(b) ? AS_DOUBLE(b) : (fig_Number)AS_INT(b);
                PUSH(fig_bool(af > bf));
            } else {
                PUSH(fig_bool(AS_INT(a) > AS_INT(b)));
            }
            break;
        }

        case OP_GE: {
            FigValue b = POP(), a = POP();
            if (IS_DOUBLE(a) || IS_DOUBLE(b)) {
                fig_Number af = IS_DOUBLE(a) ? AS_DOUBLE(a) : (fig_Number)AS_INT(a);
                fig_Number bf = IS_DOUBLE(b) ? AS_DOUBLE(b) : (fig_Number)AS_INT(b);
                PUSH(fig_bool(af >= bf));
            } else {
                PUSH(fig_bool(AS_INT(a) >= AS_INT(b)));
            }
            break;
        }

        case OP_NOT: {
            FigValue v = POP();
            PUSH(fig_bool(!fig_value_truthy(v)));
            break;
        }

        case OP_IS_NULL: {
            FigValue v = POP();
            PUSH(fig_bool(IS_NULL(v)));
            break;
        }

        /* ---- variables ---- */

        case OP_DECLARE: {
            const char *name = AS_STRING(chunk->constants[instr->arg]);
            FigValue val = POP();
            fig_state_declare(state, name, fig_value_copy(val));
            break;
        }

        case OP_STORE: {
            const char *name = AS_STRING(chunk->constants[instr->arg]);
            FigValue val = POP();
            fig_state_set(state, name, fig_value_copy(val));
            break;
        }

        case OP_LOAD: {
            const char *name = AS_STRING(chunk->constants[instr->arg]);
            FigValue *val = fig_state_get(state, name);
            if (!val) {
                fig_runtime_error(state, instr->line,
                                  "undefined variable '%s'", name);
                return 1;
            }
            PUSH(*val);
            break;
        }

        /* ---- scope ---- */

        case OP_SCOPE_PUSH:
            fig_state_push_scope(state);
            break;

        case OP_SCOPE_POP:
            fig_state_pop_scope(state);
            break;

        /* ---- control flow ---- */

        case OP_JMP:
            ip += (int)instr->arg;
            break;

        case OP_JMP_FALSE: {
            FigValue cond = POP();
            if (!fig_value_truthy(cond)) {
                ip += (int)instr->arg;
            }
            break;
        }

        case OP_LOOP:
            ip -= (int)instr->arg;
            break;

        /* ---- print ---- */

        case OP_PRINT: {
            int argc = (int)instr->arg;
            /* args are on the stack, bottom to top */
            int base = sp - argc;
            for (int i = 0; i < argc; i++) {
                if (i > 0) printf("\t");
                char *s = fig_value_tostring(stack[base + i]);
                printf("%s", s);
                fig_free(s);
            }
            printf("\n");
            sp = base;   /* pop all args */
            break;
        }

        /* ---- call / return ---- */

        case OP_CLOSURE: {
            /* constants[arg] holds a raw FigNode* (fn decl/expr AST node) */
            FigNode *fn_node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigFunction *fn = fig_make_closure(fn_node, state);
            PUSH(PACK_OBJ(fn));
            break;
        }

        case OP_CALL: {
            int argc = (int)instr->arg;
            /* stack: [fn, arg0, arg1, ..., argN-1]  with argN-1 on top */
            FigValue *args = &stack[sp - argc];
            FigValue fn_val = stack[sp - argc - 1];
            if (IS_FUNCTION(fn_val)) {
                FigFunction *fn = AS_FUNCTION(fn_val);
                if (fn->is_async) {
                    FigFuture *fut = fig_future_create();
                    fut->fn = fn;
                    fut->args = fig_alloc(sizeof(FigValue) * (argc > 0 ? argc : 1));
                    for (int i = 0; i < argc; i++)
                        fut->args[i] = fig_value_copy(args[i]);
                    fut->argc = argc;
                    sp -= (argc + 1);
                    PUSH(fig_value_future(fut));
                } else {
                    FigValue result = fig_bvm_call_function(fn, args, argc,
                                                            instr->line, state);
                    sp -= (argc + 1);
                    PUSH(result);
                }
            } else if (IS_STRUCT_DEF(fn_val)) {
                FigStructDef *def = AS_STRUCT_DEF(fn_val);
                FigInstance *inst = fig_instance_new(def);
                for (int i = 0; i < def->field_count; i++) {
                    FigValue fval = def->field_defaults[i]
                        ? bvm_eval(def->field_defaults[i], state)
                        : fig_null();
                    fig_object_set(inst->fields, def->field_names[i], fval);
                }
                for (int i = 0; i < def->method_count; i++) {
                    if (strcmp(def->method_names[i], "init") == 0) {
                        FigNode *method = def->method_nodes[i];
                        if (argc != method->as.fn.param_count) {
                            fig_runtime_error(state, instr->line,
                                "'%s' init expects %d arguments, got %d",
                                def->name, method->as.fn.param_count, argc);
                            FigValue iv = fig_instance(inst);
                            fig_value_free(&iv);
                            sp -= (argc + 1);
                            PUSH(fig_null());
                            break;
                        }
                        fig_state_push_scope(state);
                        /* Inject struct captures (module-level vars) */
                        for (int ci = 0; ci < def->capture_count; ci++) {
                            fig_state_declare(state, def->captures[ci].name,
                                              fig_value_copy(def->captures[ci].value));
                        }
                        inst->ref_count++;
                        fig_state_declare(state, "this", fig_instance(inst));
                        for (int j = 0; j < method->as.fn.param_count; j++) {
                            fig_state_declare(state, method->as.fn.params[j],
                                              j < argc ? args[j] : fig_null());
                        }
                        bvm_exec(method->as.fn.body, state);
                        fig_state_pop_scope(state);
                        break;
                    }
                }
                sp -= (argc + 1);
                PUSH(fig_instance(inst));
            } else if (IS_NATIVE_FN(fn_val)) {
                FigNativeFunc *nf = AS_NATIVE_FN(fn_val);
                FigValue result = nf->fn(args, argc, state, nf->udata);
                sp -= (argc + 1);
                PUSH(result);
            } else {
                fig_runtime_error(state, instr->line,
                                  "attempted to call a non-function value");
                return 1;
            }
            break;
        }

        /* ---- data structures ---- */

        case OP_LIST: {
            int count = (int)instr->arg;
            FigList *list = fig_list_new();
            int base = sp - count;
            for (int i = 0; i < count; i++) {
                fig_list_push(list, stack[base + i]);
            }
            sp = base;
            PUSH(PACK_OBJ(list));
            break;
        }

        case OP_OBJECT: {
            int count = (int)instr->arg;  /* number of key-value pairs */
            FigObject *obj = fig_object_new();
            int base = sp - count * 2;
            for (int i = 0; i < count; i++) {
                FigValue key_val = stack[base + i * 2];
                FigValue val     = stack[base + i * 2 + 1];
                const char *key  = AS_STRING(key_val);
                fig_object_set(obj, key, val);
            }
            sp = base;
            PUSH(PACK_OBJ(obj));
            break;
        }

        case OP_INDEX: {
            FigValue idx = POP();
            FigValue obj = POP();
            if (IS_LIST(obj)) {
                if (!IS_INT(idx)) {
                    fig_runtime_error(state, instr->line,
                                      "list index must be an integer");
                    return 1;
                }
                FigList *list = AS_LIST(obj);
                int i = (int)AS_INT(idx);
                if (i < 0) i += list->count;
                if (i < 0 || i >= list->count) {
                    fig_runtime_error(state, instr->line,
                                      "list index out of bounds");
                    return 1;
                }
                PUSH(list->items[i]);
            } else if (IS_OBJECT(obj)) {
                if (!IS_STRING(idx)) {
                    fig_runtime_error(state, instr->line,
                                      "object key must be a string");
                    return 1;
                }
                FigValue *val = fig_object_get(AS_OBJECT(obj), AS_STRING(idx));
                PUSH(val ? *val : fig_null());
            } else if (IS_STRING(obj)) {
                if (!IS_INT(idx)) {
                    fig_runtime_error(state, instr->line,
                                      "string index must be an integer");
                    return 1;
                }
                const char *s = AS_STRING(obj);
                int len = (int)strlen(s);
                int i = (int)AS_INT(idx);
                if (i < 0) i += len;
                if (i < 0 || i >= len) {
                    fig_runtime_error(state, instr->line,
                                      "string index out of bounds");
                    return 1;
                }
                char buf[2] = { s[i], '\0' };
                PUSH(fig_string(buf));
            } else {
                fig_runtime_error(state, instr->line,
                                  "cannot index this type");
                return 1;
            }
            break;
        }

        case OP_INDEX_STORE: {
            /* stack: [obj, idx, val]  val on top */
            FigValue val = POP();
            FigValue idx = POP();
            FigValue obj = POP();
            if (IS_LIST(obj)) {
                if (!IS_INT(idx)) {
                    fig_runtime_error(state, instr->line,
                                      "list index must be an integer");
                    return 1;
                }
                FigList *list = AS_LIST(obj);
                int i = (int)AS_INT(idx);
                if (i < 0) i += list->count;
                if (i < 0 || i >= list->count) {
                    fig_runtime_error(state, instr->line,
                                      "list index out of bounds");
                    return 1;
                }
                list->items[i] = val;
            } else if (IS_OBJECT(obj)) {
                if (!IS_STRING(idx)) {
                    fig_runtime_error(state, instr->line,
                                      "object key must be a string");
                    return 1;
                }
                fig_object_set(AS_OBJECT(obj), AS_STRING(idx), val);
            } else {
                fig_runtime_error(state, instr->line,
                                  "cannot index-assign this type");
                return 1;
            }
            break;
        }

        case OP_DOT: {
            FigValue obj = POP();
            const char *name = AS_STRING(chunk->constants[instr->arg]);
            if (IS_OBJECT(obj)) {
                FigValue *val = fig_object_get(AS_OBJECT(obj), name);
                PUSH(val ? *val : fig_null());
            } else if (IS_INSTANCE(obj)) {
                FigInstance *inst = AS_INSTANCE(obj);
                FigValue *val = fig_object_get(inst->fields, name);
                PUSH(val ? *val : fig_null());
            } else {
                fig_runtime_error(state, instr->line,
                                  "cannot access property '%s' on this type",
                                  name);
                return 1;
            }
            break;
        }

        case OP_DOT_STORE: {
            /* stack: [obj, val]  val on top */
            FigValue val = POP();
            FigValue obj = POP();
            const char *name = AS_STRING(chunk->constants[instr->arg]);
            if (IS_OBJECT(obj)) {
                fig_object_set(AS_OBJECT(obj), name, val);
            } else if (IS_INSTANCE(obj)) {
                FigInstance *inst = AS_INSTANCE(obj);
                fig_object_set(inst->fields, name, val);
            } else {
                fig_runtime_error(state, instr->line,
                                  "cannot set property '%s' on this type",
                                  name);
                return 1;
            }
            break;
        }

        case OP_FSTRING: {
            int count = (int)instr->arg;
            int base = sp - count;
            /* Calculate total length */
            char **parts = fig_alloc(sizeof(char *) * count);
            size_t total = 0;
            for (int i = 0; i < count; i++) {
                if (IS_STRING(stack[base + i])) {
                    parts[i] = AS_STRING(stack[base + i]);
                } else {
                    parts[i] = fig_value_tostring(stack[base + i]);
                }
                total += strlen(parts[i]);
            }
            char *buf = fig_alloc(total + 1);
            size_t pos = 0;
            for (int i = 0; i < count; i++) {
                size_t len = strlen(parts[i]);
                memcpy(buf + pos, parts[i], len);
                pos += len;
                if (!IS_STRING(stack[base + i])) {
                    fig_free(parts[i]);
                }
            }
            buf[total] = '\0';
            fig_free(parts);
            sp = base;
            PUSH(fig_string(buf));
            fig_free(buf);
            break;
        }

        case OP_BUILTIN: {
            int name_idx = (int)(instr->arg >> 8);
            int argc = (int)(instr->arg & 0xFF);
            const char *name = AS_STRING(chunk->constants[name_idx]);
            FigValue *args = &stack[sp - argc];

            FigValue result = fig_null();
            int handled = 1;

            if (strcmp(name, "typeof") == 0 && argc == 1) {
                const char *tname;
                switch (fig_typeof(args[0])) {
                case VAL_NULL:       tname = "null";       break;
                case VAL_BOOL:       tname = "bool";       break;
                case VAL_INT:        tname = "int";        break;
                case VAL_FLOAT:      tname = "float";      break;
                case VAL_STRING:     tname = "string";     break;
                case VAL_LIST:       tname = "list";       break;
                case VAL_OBJECT:     tname = "object";     break;
                case VAL_FUNCTION:   tname = "function";   break;
                case VAL_STRUCT_DEF: tname = "struct_def"; break;
                case VAL_INSTANCE:   tname = "instance";   break;
                case VAL_ENUM:       tname = "enum";       break;
                default:             tname = "unknown";    break;
                }
                result = fig_string(tname);
            } else if (strcmp(name, "len") == 0 && argc == 1) {
                if (IS_LIST(args[0]))
                    result = fig_int(AS_LIST(args[0])->count);
                else if (IS_STRING(args[0]))
                    result = fig_int((fig_Integer)strlen(AS_STRING(args[0])));
                else if (IS_OBJECT(args[0]))
                    result = fig_int(AS_OBJECT(args[0])->count);
                else {
                    fig_runtime_error(state, instr->line,
                                      "len() requires list, string, or object");
                    return 1;
                }
            } else if ((strcmp(name, "string") == 0 || strcmp(name, "str") == 0)
                       && argc == 1) {
                if (IS_ENUM(args[0])) {
                    char *s = fig_value_tostring(AS_ENUM(args[0])->value);
                    result = fig_string(s);
                    fig_free(s);
                } else {
                    char *s = fig_value_tostring(args[0]);
                    result = fig_string(s);
                    fig_free(s);
                }
            } else if (strcmp(name, "int") == 0 && argc == 1) {
                if (IS_INT(args[0]))        result = args[0];
                else if (IS_DOUBLE(args[0])) result = fig_int((fig_Integer)AS_DOUBLE(args[0]));
                else if (IS_BOOL(args[0]))  result = fig_int(AS_BOOL(args[0]));
                else if (IS_STRING(args[0])) {
                    char *end;
                    long long n = strtoll(AS_STRING(args[0]), &end, 10);
                    if (end == AS_STRING(args[0]) || *end != '\0') {
                        fig_runtime_error(state, instr->line,
                            "int() cannot convert '%s'", AS_STRING(args[0]));
                        return 1;
                    }
                    result = fig_int(n);
                } else if (IS_ENUM(args[0])) {
                    FigValue inner = AS_ENUM(args[0])->value;
                    if (IS_INT(inner))         result = fig_int(AS_INT(inner));
                    else if (IS_DOUBLE(inner)) result = fig_int((fig_Integer)AS_DOUBLE(inner));
                    else if (IS_BOOL(inner))   result = fig_int(AS_BOOL(inner));
                    else {
                        fig_runtime_error(state, instr->line,
                            "int() cannot convert enum value");
                        return 1;
                    }
                } else {
                    fig_runtime_error(state, instr->line,
                                      "int() cannot convert this type");
                    return 1;
                }
            } else if (strcmp(name, "float") == 0 && argc == 1) {
                if (IS_DOUBLE(args[0]))     result = args[0];
                else if (IS_INT(args[0]))   result = fig_float((fig_Number)AS_INT(args[0]));
                else if (IS_BOOL(args[0]))  result = fig_float(AS_BOOL(args[0]) ? 1.0 : 0.0);
                else if (IS_STRING(args[0])) {
                    char *end;
                    double n = strtod(AS_STRING(args[0]), &end);
                    if (end == AS_STRING(args[0]) || *end != '\0') {
                        fig_runtime_error(state, instr->line,
                            "float() cannot convert '%s'", AS_STRING(args[0]));
                        return 1;
                    }
                    result = fig_float(n);
                } else if (IS_ENUM(args[0])) {
                    FigValue inner = AS_ENUM(args[0])->value;
                    if (IS_DOUBLE(inner))      result = fig_float(AS_DOUBLE(inner));
                    else if (IS_INT(inner))    result = fig_float((fig_Number)AS_INT(inner));
                    else {
                        fig_runtime_error(state, instr->line,
                            "float() cannot convert enum value");
                        return 1;
                    }
                } else {
                    fig_runtime_error(state, instr->line,
                                      "float() cannot convert this type");
                    return 1;
                }
            } else if (strcmp(name, "bool") == 0 && argc == 1) {
                if (IS_ENUM(args[0]))
                    result = fig_bool(fig_value_truthy(AS_ENUM(args[0])->value));
                else
                    result = fig_bool(fig_value_truthy(args[0]));
            } else if (strcmp(name, "range") == 0 && argc >= 1 && argc <= 3) {
                for (int i = 0; i < argc; i++) {
                    if (!IS_INT(args[i])) {
                        fig_runtime_error(state, instr->line,
                                          "range() arguments must be integers");
                        return 1;
                    }
                }
                long long start, stop, step_v;
                if (argc == 1) { start = 0; stop = AS_INT(args[0]); step_v = 1; }
                else if (argc == 2) { start = AS_INT(args[0]); stop = AS_INT(args[1]); step_v = 1; }
                else { start = AS_INT(args[0]); stop = AS_INT(args[1]); step_v = AS_INT(args[2]); }
                if (step_v == 0) {
                    fig_runtime_error(state, instr->line,
                                      "range() step cannot be zero");
                    return 1;
                }
                FigList *list = fig_list_new();
                if (step_v > 0) {
                    for (long long i = start; i < stop; i += step_v)
                        fig_list_push(list, fig_int(i));
                } else {
                    for (long long i = start; i > stop; i += step_v)
                        fig_list_push(list, fig_int(i));
                }
                result = fig_list(list);
            } else if (strcmp(name, "enumerate") == 0 && argc == 1) {
                if (!IS_LIST(args[0])) {
                    fig_runtime_error(state, instr->line,
                                      "enumerate() argument must be a list");
                    return 1;
                }
                FigList *src = AS_LIST(args[0]);
                FigList *res = fig_list_new();
                for (int i = 0; i < src->count; i++) {
                    FigList *pair = fig_list_new();
                    fig_list_push(pair, fig_int(i));
                    fig_list_push(pair, fig_value_copy(src->items[i]));
                    fig_list_push(res, fig_list(pair));
                }
                result = fig_list(res);
            } else if (strcmp(name, "is_null") == 0 && argc == 1) {
                result = fig_bool(IS_NULL(args[0]));
            } else if (strcmp(name, "is_int") == 0 && argc == 1) {
                result = fig_bool(fig_typeof(args[0]) == VAL_INT);
            } else if (strcmp(name, "is_float") == 0 && argc == 1) {
                result = fig_bool(fig_typeof(args[0]) == VAL_FLOAT);
            } else if (strcmp(name, "is_string") == 0 && argc == 1) {
                result = fig_bool(fig_typeof(args[0]) == VAL_STRING);
            } else if (strcmp(name, "is_bool") == 0 && argc == 1) {
                result = fig_bool(fig_typeof(args[0]) == VAL_BOOL);
            } else if (strcmp(name, "is_array") == 0 && argc == 1) {
                result = fig_bool(fig_typeof(args[0]) == VAL_LIST);
            } else if (strcmp(name, "is_object") == 0 && argc == 1) {
                result = fig_bool(fig_typeof(args[0]) == VAL_OBJECT);
            } else if (strcmp(name, "is_fn") == 0 && argc == 1) {
                result = fig_bool(fig_typeof(args[0]) == VAL_FUNCTION);
            } else if (strcmp(name, "is_struct") == 0 && argc == 1) {
                result = fig_bool(fig_typeof(args[0]) == VAL_INSTANCE);
            } else if (strcmp(name, "default") == 0 && argc == 2) {
                result = fig_value_truthy(args[0]) ? args[0] : args[1];
            } else if (strcmp(name, "assert") == 0 && (argc == 1 || argc == 2)) {
                if (!fig_value_truthy(args[0])) {
                    if (argc == 2) {
                        char *s = fig_value_tostring(args[1]);
                        fig_runtime_error(state, instr->line,
                                          "assertion failed: %s", s);
                        fig_free(s);
                    } else {
                        fig_runtime_error(state, instr->line,
                                          "assertion failed");
                    }
                    return 1;
                }
            } else if (strcmp(name, "panic") == 0 && argc <= 1) {
                if (argc == 1) {
                    char *s = fig_value_tostring(args[0]);
                    fig_runtime_error(state, instr->line, "panic: %s", s);
                    fig_free(s);
                } else {
                    fig_runtime_error(state, instr->line,
                                      "panic: explicit panic");
                }
                return 1;
            } else if (strcmp(name, "push") == 0 && argc == 2) {
                if (!IS_LIST(args[0])) {
                    fig_runtime_error(state, instr->line,
                                      "push() first arg must be a list");
                    return 1;
                }
                fig_list_push(AS_LIST(args[0]), args[1]);
            } else if (strcmp(name, "pop") == 0 && argc == 1) {
                if (!IS_LIST(args[0]) || AS_LIST(args[0])->count == 0) {
                    fig_runtime_error(state, instr->line,
                                      "pop() requires a non-empty list");
                    return 1;
                }
                FigList *l = AS_LIST(args[0]);
                result = l->items[--l->count];
            } else if (strcmp(name, "keys") == 0 && argc == 1) {
                if (!IS_OBJECT(args[0])) {
                    fig_runtime_error(state, instr->line,
                                      "keys() requires an object");
                    return 1;
                }
                FigObject *obj = AS_OBJECT(args[0]);
                FigList *res = fig_list_new();
                for (int i = 0; i < obj->count; i++)
                    fig_list_push(res, fig_string(obj->keys[i]));
                result = fig_list(res);
            } else if (strcmp(name, "values") == 0 && argc == 1) {
                if (!IS_OBJECT(args[0])) {
                    fig_runtime_error(state, instr->line,
                                      "values() requires an object");
                    return 1;
                }
                FigObject *obj = AS_OBJECT(args[0]);
                FigList *res = fig_list_new();
                for (int i = 0; i < obj->count; i++)
                    fig_list_push(res, fig_value_copy(obj->values[i]));
                result = fig_list(res);
            } else if (strcmp(name, "has_key") == 0 && argc == 2) {
                if (!IS_OBJECT(args[0]) || !IS_STRING(args[1])) {
                    fig_runtime_error(state, instr->line,
                                      "has_key() requires (object, string)");
                    return 1;
                }
                result = fig_bool(fig_object_get(AS_OBJECT(args[0]),
                                                 AS_STRING(args[1])) != NULL);
            } else if (strcmp(name, "parse_int") == 0 && argc == 1) {
                if (!IS_STRING(args[0])) { result = fig_null(); }
                else {
                    char *end;
                    errno = 0;
                    const char *s = AS_STRING(args[0]);
                    long long n = strtoll(s, &end, 10);
                    if (end != s && *end == '\0' && errno != ERANGE)
                        result = fig_int(n);
                    else result = fig_null();
                }
            } else if (strcmp(name, "parse_float") == 0 && argc == 1) {
                if (!IS_STRING(args[0])) { result = fig_null(); }
                else {
                    char *end;
                    errno = 0;
                    const char *s = AS_STRING(args[0]);
                    double n = strtod(s, &end);
                    if (end != s && *end == '\0' && errno != ERANGE)
                        result = fig_float(n);
                    else result = fig_null();
                }
            } else if (strcmp(name, "parse_string") == 0 && argc == 1) {
                if (IS_STRING(args[0])) result = args[0];
                else {
                    char *s = fig_value_tostring(args[0]);
                    if (strcmp(s, "null") == 0) {
                        fig_free(s);
                        result = fig_null();
                    } else {
                        result = fig_string(s);
                        fig_free(s);
                    }
                }
            } else if (strcmp(name, "parse_bool") == 0 && argc == 1) {
                if (!IS_STRING(args[0])) { result = fig_null(); }
                else {
                    const char *s = AS_STRING(args[0]);
                    if (strcmp(s, "true") == 0 || strcmp(s, "1") == 0)
                        result = fig_bool(1);
                    else if (strcmp(s, "false") == 0 || strcmp(s, "0") == 0)
                        result = fig_bool(0);
                    else result = fig_null();
                }
            } else {
                handled = 0;
            }

            if (!handled) {
                fig_runtime_error(state, instr->line,
                                  "builtin '%s' not implemented in bytecode VM "
                                  "(argc=%d)", name, argc);
                return 1;
            }

            sp -= argc;
            PUSH(result);
            break;
        }

        case OP_THROW: {
            FigValue val = POP();
            char *msg = fig_value_tostring(val);
            fig_runtime_error(state, instr->line, "%s", msg);
            fig_free(msg);
            return 1;
        }

        case OP_STRUCT_DECL: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigStructDef *def = fig_alloc(sizeof(FigStructDef));
            def->obj_type = OBJ_STRUCT_DEF;
            def->ref_count = 1;
            def->name = fig_strdup(node->as.struct_decl.name);
            def->field_count = node->as.struct_decl.field_count;
            def->field_names = fig_alloc(sizeof(char*) * (def->field_count > 0 ? def->field_count : 1));
            def->field_defaults = fig_alloc(sizeof(FigNode*) * (def->field_count > 0 ? def->field_count : 1));
            for (int i = 0; i < def->field_count; i++) {
                def->field_names[i] = fig_strdup(node->as.struct_decl.field_names[i]);
                def->field_defaults[i] = node->as.struct_decl.field_defaults[i];
            }
            def->method_count = node->as.struct_decl.method_count;
            def->method_names = fig_alloc(sizeof(char*) * (def->method_count > 0 ? def->method_count : 1));
            def->method_nodes = fig_alloc(sizeof(FigNode*) * (def->method_count > 0 ? def->method_count : 1));
            for (int i = 0; i < def->method_count; i++) {
                def->method_names[i] = fig_strdup(node->as.struct_decl.methods[i]->as.fn.name);
                def->method_nodes[i] = node->as.struct_decl.methods[i];
            }
            /* Capture free variables from method bodies (for module scope) */
            fig_struct_capture(def, def->method_nodes, def->method_count, state);
            fig_state_declare(state, def->name, fig_struct_def(def));
            break;
        }

        case OP_ENUM_DECL: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigObject *obj = fig_object_new();
            const char *enum_name = node->as.enum_decl.name;
            fig_Integer auto_val = 0;
            for (int i = 0; i < node->as.enum_decl.variant_count; i++) {
                const char *vname = node->as.enum_decl.variant_names[i];
                FigValue val;
                if (node->as.enum_decl.variant_values[i]) {
                    val = bvm_eval(node->as.enum_decl.variant_values[i], state);
                    if (IS_INT(val)) auto_val = AS_INT(val) + 1;
                } else {
                    val = fig_int(auto_val);
                    auto_val++;
                }
                FigValue enum_val = fig_enum_val(enum_name, vname, val);
                fig_object_set(obj, vname, enum_val);
            }
            fig_state_declare(state, enum_name, fig_object(obj));
            break;
        }

        case OP_USE: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigValue mod;
            if (node->as.use_stmt.is_file) {
                mod = fig_module_load_file(node->as.use_stmt.path,
                                           state->filename, state);
            } else if (node->as.use_stmt.is_third_party) {
                mod = fig_module_load_third_party(node->as.use_stmt.path,
                                                  state);
            } else {
                mod = fig_module_load(node->as.use_stmt.name, state);
            }
            if (IS_NULL(mod)) {
                fig_runtime_error(state, instr->line,
                    "unknown module '%s'", node->as.use_stmt.name);
                return 1;
            }
            fig_state_declare(state, node->as.use_stmt.name, mod);
            break;
        }

        case OP_METHOD_CALL: {
            int name_idx = (int)(instr->arg >> 8);
            int argc = (int)(instr->arg & 0xFF);
            const char *method_name = AS_STRING(chunk->constants[name_idx]);
            FigValue *args = &stack[sp - argc];
            FigValue obj = stack[sp - argc - 1];

            FigValue result = fig_null();

            if (IS_OBJECT(obj)) {
                FigValue *fn_val = fig_object_get(AS_OBJECT(obj), method_name);
                if (!fn_val) {
                    fig_runtime_error(state, instr->line,
                        "undefined method '%s'", method_name);
                    return 1;
                }
                if (IS_NATIVE_FN(*fn_val)) {
                    FigNativeFunc *nf = AS_NATIVE_FN(*fn_val);
                    result = nf->fn(args, argc, state, nf->udata);
                } else if (IS_FUNCTION(*fn_val)) {
                    result = fig_bvm_call_function(AS_FUNCTION(*fn_val),
                                                        args, argc,
                                                        instr->line, state);
                } else if (IS_STRUCT_DEF(*fn_val)) {
                    FigStructDef *def = AS_STRUCT_DEF(*fn_val);
                    FigInstance *inst = fig_instance_new(def);
                    for (int i = 0; i < def->field_count; i++) {
                        FigValue fval = def->field_defaults[i]
                            ? bvm_eval(def->field_defaults[i], state)
                            : fig_null();
                        fig_object_set(inst->fields, def->field_names[i], fval);
                    }
                    for (int i = 0; i < def->method_count; i++) {
                        if (strcmp(def->method_names[i], "init") == 0) {
                            FigNode *method_node = def->method_nodes[i];
                            if (argc != method_node->as.fn.param_count) {
                                fig_runtime_error(state, instr->line,
                                    "'%s' init expects %d arguments, got %d",
                                    def->name, method_node->as.fn.param_count, argc);
                                FigValue iv = fig_instance(inst);
                                fig_value_free(&iv);
                                result = fig_null();
                                goto method_call_done;
                            }
                            fig_state_push_scope(state);
                            /* Inject struct captures (module-level vars) */
                            for (int ci = 0; ci < def->capture_count; ci++) {
                                fig_state_declare(state, def->captures[ci].name,
                                                  fig_value_copy(def->captures[ci].value));
                            }
                            inst->ref_count++;
                            fig_state_declare(state, "this", fig_instance(inst));
                            for (int j = 0; j < method_node->as.fn.param_count; j++) {
                                fig_state_declare(state, method_node->as.fn.params[j],
                                                  j < argc ? args[j] : fig_null());
                            }
                            bvm_exec(method_node->as.fn.body, state);
                            fig_state_pop_scope(state);
                            break;
                        }
                    }
                    result = fig_instance(inst);
                } else {
                    fig_runtime_error(state, instr->line,
                        "'%s' is not callable", method_name);
                    return 1;
                }
            } else if (IS_INSTANCE(obj)) {
                FigInstance *inst = AS_INSTANCE(obj);
                FigStructDef *def = inst->def;
                FigNode *method = NULL;
                for (int i = 0; i < def->method_count; i++) {
                    if (strcmp(def->method_names[i], method_name) == 0) {
                        method = def->method_nodes[i];
                        break;
                    }
                }
                if (!method) {
                    fig_runtime_error(state, instr->line,
                        "undefined method '%s' on struct '%s'",
                        method_name, def->name);
                    return 1;
                }
                if (!method->as.fn.has_rest &&
                    argc != method->as.fn.param_count) {
                    fig_runtime_error(state, instr->line,
                        "'%s.%s' expects %d arguments, got %d",
                        def->name, method_name,
                        method->as.fn.param_count, argc);
                    return 1;
                }
                fig_state_push_scope(state);
                /* Inject struct captures (module-level vars) */
                for (int i = 0; i < def->capture_count; i++) {
                    fig_state_declare(state, def->captures[i].name,
                                      fig_value_copy(def->captures[i].value));
                }
                inst->ref_count++;
                fig_state_declare(state, "this", fig_instance(inst));
                for (int i = 0; i < method->as.fn.param_count; i++) {
                    fig_state_declare(state, method->as.fn.params[i],
                                      i < argc ? args[i] : fig_null());
                }
                fig_value_free(&state->return_value);
                state->return_value = fig_null();
                bvm_exec(method->as.fn.body, state);
                result = state->return_value;
                state->return_value = fig_null();
                fig_state_pop_scope(state);
            } else {
                fig_runtime_error(state, instr->line,
                    "cannot call method on this type");
                return 1;
            }

            method_call_done:
            sp -= (argc + 1);
            PUSH(result);
            break;
        }

        case OP_SLICE: {
            uint32_t flags = instr->arg;
            int step = 1;
            int have_step = (flags & 4) != 0;
            int have_stop = (flags & 2) != 0;
            int have_start = (flags & 1) != 0;
            FigValue step_val = fig_null(), stop_val = fig_null(), start_val = fig_null();
            if (have_step)  step_val  = POP();
            if (have_stop)  stop_val  = POP();
            if (have_start) start_val = POP();
            FigValue obj = POP();

            if (have_step) {
                if (!IS_INT(step_val) || AS_INT(step_val) == 0) {
                    fig_runtime_error(state, instr->line,
                        "slice step must be a non-zero integer");
                    return 1;
                }
                step = (int)AS_INT(step_val);
            }

            if (IS_LIST(obj)) {
                int len = AS_LIST(obj)->count;
                int start, stop;
                if (step > 0) { start = 0; stop = len; }
                else { start = len - 1; stop = -1; }
                if (have_start) {
                    if (!IS_INT(start_val)) { fig_runtime_error(state, instr->line, "slice start must be integer"); return 1; }
                    start = (int)AS_INT(start_val);
                    if (start < 0) start += len;
                    if (step > 0) { if (start < 0) start = 0; if (start > len) start = len; }
                    else { if (start < -1) start = -1; if (start >= len) start = len - 1; }
                }
                if (have_stop) {
                    if (!IS_INT(stop_val)) { fig_runtime_error(state, instr->line, "slice stop must be integer"); return 1; }
                    stop = (int)AS_INT(stop_val);
                    if (stop < 0) stop += len;
                    if (step > 0) { if (stop < 0) stop = 0; if (stop > len) stop = len; }
                    else { if (stop < -1) stop = -1; if (stop >= len) stop = len - 1; }
                }
                FigList *result = fig_list_new();
                if (step > 0) {
                    for (int i = start; i < stop; i += step)
                        fig_list_push(result, fig_value_copy(AS_LIST(obj)->items[i]));
                } else {
                    for (int i = start; i > stop; i += step)
                        fig_list_push(result, fig_value_copy(AS_LIST(obj)->items[i]));
                }
                PUSH(fig_list(result));
            } else if (IS_STRING(obj)) {
                const char *s = AS_STRING(obj);
                int len = (int)strlen(s);
                int start, stop;
                if (step > 0) { start = 0; stop = len; }
                else { start = len - 1; stop = -1; }
                if (have_start) {
                    if (!IS_INT(start_val)) { fig_runtime_error(state, instr->line, "slice start must be integer"); return 1; }
                    start = (int)AS_INT(start_val);
                    if (start < 0) start += len;
                    if (step > 0) { if (start < 0) start = 0; if (start > len) start = len; }
                    else { if (start < -1) start = -1; if (start >= len) start = len - 1; }
                }
                if (have_stop) {
                    if (!IS_INT(stop_val)) { fig_runtime_error(state, instr->line, "slice stop must be integer"); return 1; }
                    stop = (int)AS_INT(stop_val);
                    if (stop < 0) stop += len;
                    if (step > 0) { if (stop < 0) stop = 0; if (stop > len) stop = len; }
                    else { if (stop < -1) stop = -1; if (stop >= len) stop = len - 1; }
                }
                int cap = (len > 0 ? len : 1) + 1;
                char *buf = fig_alloc(cap);
                int pos = 0;
                if (step > 0) {
                    for (int i = start; i < stop; i += step) buf[pos++] = s[i];
                } else {
                    for (int i = start; i > stop; i += step) buf[pos++] = s[i];
                }
                buf[pos] = '\0';
                PUSH(fig_string(buf));
                fig_free(buf);
            } else {
                fig_runtime_error(state, instr->line, "cannot slice this type");
                return 1;
            }
            break;
        }

        case OP_TRY_ONERROR: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            int saved_depth = state->try_depth;
            if (state->try_depth >= FIG_MAX_TRY_DEPTH) {
                fig_runtime_error(state, instr->line,
                    "try nesting too deep (limit %d)", FIG_MAX_TRY_DEPTH);
                return 1;
            }
            state->try_depth++;
            int had_error_before = state->had_error;
            state->had_error = 0;
            FigValue volatile try_result_v = fig_null();
            if (setjmp(state->try_stack[saved_depth]) == 0) {
                if (node->as.try_stmt.body->type == NODE_BLOCK) {
                    fig_value_free(&state->return_value);
                    state->return_value = fig_null();
                    int r = bvm_exec(node->as.try_stmt.body, state);
                    state->try_depth = saved_depth;
                    if (state->had_error) state->had_error = had_error_before;
                    if (r != 0) return 1;
                    if (!IS_NULL(state->return_value)) {
                        try_result_v = state->return_value;
                        state->return_value = fig_null();
                    }
                } else {
                    try_result_v = bvm_eval(node->as.try_stmt.body, state);
                    state->try_depth = saved_depth;
                    if (state->had_error) state->had_error = had_error_before;
                }
            } else {
                state->try_depth = saved_depth;
                state->had_error = had_error_before;
                if (!node->as.try_stmt.is_fast && node->as.try_stmt.handler) {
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
                    int r = bvm_exec(node->as.try_stmt.handler, state);
                    fig_state_pop_scope(state);
                    if (r != 0) return 1;
                    if (!IS_NULL(state->return_value)) {
                        try_result_v = state->return_value;
                        state->return_value = fig_null();
                    }
                }
            }
            PUSH((FigValue)try_result_v);
            break;
        }

        case OP_LET_DESTRUCTURE: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigValue val = bvm_eval(node->as.destr_let.init, state);
            int r = bvm_destructure(node->as.destr_let.pattern, val,
                                     instr->line, state);
            fig_value_free(&val);
            if (r != 0) return 1;
            break;
        }

        case OP_LIST_COMP: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigValue iter = bvm_eval(node->as.list_comp.iterable, state);
            if (!IS_LIST(iter)) {
                fig_runtime_error(state, instr->line,
                    "list comprehension requires a list to iterate");
                fig_value_free(&iter);
                return 1;
            }
            FigList *result = fig_list_new();
            for (int i = 0; i < AS_LIST(iter)->count; i++) {
                fig_state_push_scope(state);
                fig_state_declare(state, node->as.list_comp.var_name,
                                  fig_value_copy(AS_LIST(iter)->items[i]));
                if (node->as.list_comp.condition) {
                    FigValue cond = bvm_eval(node->as.list_comp.condition, state);
                    int pass = fig_value_truthy(cond);
                    fig_value_free(&cond);
                    if (!pass) {
                        fig_state_pop_scope(state);
                        continue;
                    }
                }
                FigValue elem = bvm_eval(node->as.list_comp.expr, state);
                fig_list_push(result, elem);
                fig_state_pop_scope(state);
            }
            fig_value_free(&iter);
            PUSH(fig_list(result));
            break;
        }

        case OP_AWAIT: {
            FigValue operand = POP();
            if (!IS_FUTURE(operand)) {
                PUSH(operand);
                break;
            }
            FigFuture *fut = AS_FUTURE(operand);
            if (fut->state == FUTURE_RESOLVED) {
                FigValue r = fig_value_copy(fut->value);
                fig_value_free(&operand);
                PUSH(r);
                break;
            }
            if (fut->state == FUTURE_REJECTED) {
                fig_runtime_error(state, instr->line, "awaited future was rejected");
                fig_value_free(&operand);
                return 1;
            }
            if (fut->state == FUTURE_CANCELLED) {
                fig_runtime_error(state, instr->line, "awaited future was cancelled");
                fig_value_free(&operand);
                return 1;
            }
            if (!state->loop) state->loop = fig_loop_create();
            if (fut->state == FUTURE_PENDING)
                fig_future_start(state->loop, fut, state);
            if (state->current_coro) {
                fig_future_add_waiter(fut, state->current_coro->future);
                fig_coro_yield(state->current_coro);
            } else {
                while (fut->state == FUTURE_RUNNING ||
                       fut->state == FUTURE_PENDING)
                    fig_loop_run(state->loop);
            }
            if (fut->state == FUTURE_RESOLVED) {
                FigValue r = fig_value_copy(fut->value);
                fig_value_free(&operand);
                PUSH(r);
            } else {
                fig_runtime_error(state, instr->line, "await failed");
                fig_value_free(&operand);
                return 1;
            }
            break;
        }

        case OP_SPAWN: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigNode *child = node->as.await_expr.expr;
            if (child->type == NODE_BLOCK) {
                FigFunction *fn = fig_make_block_closure(child, state);
                FigFuture *fut = fig_future_create();
                fut->fn = fn;
                fut->args = NULL;
                fut->argc = 0;
                if (!state->loop) state->loop = fig_loop_create();
                fig_future_start(state->loop, fut, state);
                PUSH(fig_value_future(fut));
            } else {
                FigValue val = bvm_eval(child, state);
                if (IS_FUTURE(val)) {
                    FigFuture *fut = AS_FUTURE(val);
                    if (fut->state == FUTURE_PENDING) {
                        if (!state->loop) state->loop = fig_loop_create();
                        fig_future_start(state->loop, fut, state);
                    }
                }
                PUSH(val);
            }
            break;
        }

        case OP_SELECT: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            int bc = node->as.select_stmt.branch_count;
            if (bc == 0) break;
            if (!state->loop) state->loop = fig_loop_create();
            FigFuture **futures = fig_alloc(sizeof(FigFuture *) * bc);
            for (int i = 0; i < bc; i++) {
                FigValue v = bvm_eval(node->as.select_stmt.branches[i].expr, state);
                if (!IS_FUTURE(v)) {
                    FigFuture *f = fig_future_create();
                    f->state = FUTURE_RESOLVED;
                    f->value = v;
                    futures[i] = f;
                } else {
                    futures[i] = AS_FUTURE(v);
                    fig_future_ref(futures[i]);
                    fig_value_free(&v);
                    if (futures[i]->state == FUTURE_PENDING)
                        fig_future_start(state->loop, futures[i], state);
                }
            }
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
                        for (int i = 0; i < bc; i++) {
                            if (futures[i]->state == FUTURE_RUNNING ||
                                futures[i]->state == FUTURE_PENDING)
                                fig_future_add_waiter(futures[i],
                                                      state->current_coro->future);
                        }
                        fig_coro_yield(state->current_coro);
                    } else {
                        fig_loop_run(state->loop);
                    }
                }
            }
            for (int i = 0; i < bc; i++) {
                if (i != winner && futures[i]->state != FUTURE_RESOLVED &&
                    futures[i]->state != FUTURE_REJECTED)
                    futures[i]->cancelled = 1;
            }
            for (int i = 0; i < bc; i++) {
                if (i == winner && futures[i]->state == FUTURE_RESOLVED)
                    fig_state_declare(state,
                        node->as.select_stmt.branches[i].var_name,
                        fig_value_copy(futures[i]->value));
                else
                    fig_state_declare(state,
                        node->as.select_stmt.branches[i].var_name,
                        fig_null());
            }
            for (int i = 0; i < bc; i++)
                fig_future_unref(futures[i]);
            fig_free(futures);
            break;
        }

        case OP_SPREAD_CALL: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];

            /* Expand spread args into a flat array */
            int cap = node->as.call.arg_count * 4 + 4;
            FigValue *args = fig_alloc(sizeof(FigValue) * cap);
            int argc = 0;
            for (int i = 0; i < node->as.call.arg_count; i++) {
                FigNode *a = node->as.call.args[i];
                if (a->type == NODE_SPREAD) {
                    FigValue sv = bvm_eval(a->as.spread.operand, state);
                    if (IS_LIST(sv)) {
                        FigList *l = AS_LIST(sv);
                        while (argc + l->count > cap) {
                            cap = cap * 2 + 8;
                            args = fig_realloc(args, sizeof(FigValue) * cap);
                        }
                        for (int j = 0; j < l->count; j++)
                            args[argc++] = fig_value_copy(l->items[j]);
                    } else {
                        if (argc >= cap) { cap = cap * 2 + 8; args = fig_realloc(args, sizeof(FigValue) * cap); }
                        args[argc++] = fig_value_copy(sv);
                    }
                    fig_value_free(&sv);
                } else {
                    if (argc >= cap) { cap = cap * 2 + 8; args = fig_realloc(args, sizeof(FigValue) * cap); }
                    args[argc++] = bvm_eval(a, state);
                }
            }

            /* Special case: print(...) */
            if (strcmp(node->as.call.name, "print") == 0) {
                for (int i = 0; i < argc; i++) {
                    if (i > 0) printf("\t");
                    char *s = fig_value_tostring(args[i]);
                    printf("%s", s);
                    fig_free(s);
                }
                printf("\n");
                for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
                fig_free(args);
                PUSH(fig_null());
                break;
            }

            /* General function call */
            FigValue *fn_ptr = fig_state_get(state, node->as.call.name);
            if (!fn_ptr) {
                fig_runtime_error(state, instr->line,
                    "undefined function '%s'", node->as.call.name);
                for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
                fig_free(args);
                return 1;
            }
            FigValue fn_val = *fn_ptr;
            FigValue result;
            if (IS_FUNCTION(fn_val)) {
                result = fig_bvm_call_function(AS_FUNCTION(fn_val), args, argc, instr->line, state);
            } else if (IS_NATIVE_FN(fn_val)) {
                FigNativeFunc *nf = AS_NATIVE_FN(fn_val);
                result = nf->fn(args, argc, state, nf->udata);
            } else {
                fig_runtime_error(state, instr->line,
                    "attempted to call a non-function value");
                for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
                fig_free(args);
                return 1;
            }
            for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
            fig_free(args);
            PUSH(result);
            break;
        }

        case OP_SPREAD_LIST: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigList *result = fig_list_new();
            for (int i = 0; i < node->as.list.count; i++) {
                FigNode *el = node->as.list.elements[i];
                if (el->type == NODE_SPREAD) {
                    FigValue sv = bvm_eval(el->as.spread.operand, state);
                    if (IS_LIST(sv)) {
                        FigList *l = AS_LIST(sv);
                        for (int j = 0; j < l->count; j++)
                            fig_list_push(result, fig_value_copy(l->items[j]));
                    } else {
                        fig_list_push(result, fig_value_copy(sv));
                    }
                    fig_value_free(&sv);
                } else {
                    fig_list_push(result, bvm_eval(el, state));
                }
            }
            PUSH(fig_list(result));
            break;
        }

        case OP_SPREAD_OBJ: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigObject *result = fig_object_new();
            for (int i = 0; i < node->as.object.count; i++) {
                FigNode *val_node = node->as.object.values[i];
                if (val_node->type == NODE_SPREAD) {
                    FigValue sv = bvm_eval(val_node->as.spread.operand, state);
                    if (IS_OBJECT(sv)) {
                        FigObject *src = AS_OBJECT(sv);
                        for (int j = 0; j < src->count; j++)
                            fig_object_set(result, src->keys[j],
                                           fig_value_copy(src->values[j]));
                    }
                    fig_value_free(&sv);
                } else {
                    fig_object_set(result, node->as.object.keys[i],
                                   bvm_eval(val_node, state));
                }
            }
            PUSH(fig_object(result));
            break;
        }

        case OP_SPREAD_METHOD: {
            FigNode *node = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigValue obj_val = bvm_eval(node->as.method_call.object, state);
            const char *method_name = node->as.method_call.name;
            int cap = node->as.method_call.arg_count * 4 + 4;
            FigValue *args = fig_alloc(sizeof(FigValue) * cap);
            int argc = 0;
            for (int i = 0; i < node->as.method_call.arg_count; i++) {
                FigNode *a = node->as.method_call.args[i];
                if (a->type == NODE_SPREAD) {
                    FigValue sv = bvm_eval(a->as.spread.operand, state);
                    if (IS_LIST(sv)) {
                        FigList *l = AS_LIST(sv);
                        while (argc + l->count > cap) {
                            cap = cap * 2 + 8;
                            args = fig_realloc(args, sizeof(FigValue) * cap);
                        }
                        for (int j = 0; j < l->count; j++)
                            args[argc++] = fig_value_copy(l->items[j]);
                    } else {
                        if (argc >= cap) { cap = cap * 2 + 8; args = fig_realloc(args, sizeof(FigValue) * cap); }
                        args[argc++] = fig_value_copy(sv);
                    }
                    fig_value_free(&sv);
                } else {
                    if (argc >= cap) { cap = cap * 2 + 8; args = fig_realloc(args, sizeof(FigValue) * cap); }
                    args[argc++] = bvm_eval(a, state);
                }
            }
            FigValue result = fig_null();
            if (IS_OBJECT(obj_val)) {
                FigValue *fn_val = fig_object_get(AS_OBJECT(obj_val), method_name);
                if (fn_val && IS_FUNCTION(*fn_val))
                    result = fig_bvm_call_function(AS_FUNCTION(*fn_val), args, argc, instr->line, state);
                else if (fn_val && IS_NATIVE_FN(*fn_val)) {
                    FigNativeFunc *nf = AS_NATIVE_FN(*fn_val);
                    result = nf->fn(args, argc, state, nf->udata);
                } else {
                    fig_runtime_error(state, instr->line,
                        "undefined method '%s'", method_name);
                    for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
                    fig_free(args);
                    fig_value_free(&obj_val);
                    return 1;
                }
            } else if (IS_INSTANCE(obj_val)) {
                FigInstance *inst = AS_INSTANCE(obj_val);
                FigStructDef *def = inst->def;
                FigNode *method = NULL;
                for (int mi = 0; mi < def->method_count; mi++) {
                    if (strcmp(def->method_names[mi], method_name) == 0) {
                        method = def->method_nodes[mi]; break;
                    }
                }
                if (!method) {
                    fig_runtime_error(state, instr->line,
                        "undefined method '%s' on struct '%s'",
                        method_name, def->name);
                    for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
                    fig_free(args);
                    fig_value_free(&obj_val);
                    return 1;
                }
                fig_state_push_scope(state);
                inst->ref_count++;
                fig_state_declare(state, "this", fig_instance(inst));
                for (int i = 0; i < method->as.fn.param_count; i++)
                    fig_state_declare(state, method->as.fn.params[i],
                                      i < argc ? args[i] : fig_null());
                fig_value_free(&state->return_value);
                state->return_value = fig_null();
                bvm_exec(method->as.fn.body, state);
                result = state->return_value;
                state->return_value = fig_null();
                fig_state_pop_scope(state);
            } else {
                fig_runtime_error(state, instr->line,
                    "cannot call method on this type");
                for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
                fig_free(args);
                fig_value_free(&obj_val);
                return 1;
            }
            for (int i = 0; i < argc; i++) fig_value_free(&args[i]);
            fig_free(args);
            fig_value_free(&obj_val);
            PUSH(result);
            break;
        }

        case OP_TREE_EVAL: {
            FigNode *ast = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            FigValue result = bvm_eval(ast, state);
            PUSH(result);
            break;
        }

        case OP_TREE_EXEC: {
            FigNode *ast = (FigNode *)(uintptr_t)chunk->constants[instr->arg];
            int r = bvm_exec(ast, state);
            if (r != 0) return 1;
            break;
        }

        case OP_RETURN: {
            FigValue val = sp > 0 ? POP() : fig_null();
            fig_value_free(&state->return_value);
            state->return_value = fig_value_copy(val);
            if (out_result) *out_result = fig_value_copy(val);
            return 0;
        }

        case OP_HALT:
            if (out_result && sp > 0)
                *out_result = fig_value_copy(stack[sp - 1]);
            return 0;

        default:
            fprintf(stderr, "[bvm] unknown opcode %d at ip %d\n",
                    instr->op, ip - 1);
            return 1;
        }
    }

#undef PUSH
#undef POP
#undef PEEK

    return 0;
}

/* ---- bytecode-only helpers (defined after fig_bvm_execute) ---- */

static FigValue bvm_eval(FigNode *node, FigState *state) {
    FigChunk mini;
    fig_chunk_init(&mini);
    fig_compile_expr_to_chunk(&mini, node);
    FigValue result = fig_null();
    fig_bvm_execute(&mini, state, &result);
    fig_chunk_free(&mini);
    return result;
}

static int bvm_exec(FigNode *node, FigState *state) {
    FigChunk mini;
    fig_chunk_init(&mini);
    fig_compile_body_to_chunk(&mini, node);
    int r = fig_bvm_execute(&mini, state, NULL);
    fig_chunk_free(&mini);
    return r;
}

FigValue fig_bvm_call_function(FigFunction *fn, FigValue *args, int argc,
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
    int saved_depth = state->scope_depth;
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

    for (int i = 0; i < param_limit; i++) {
        FigValue param_val;
        if (i < argc) {
            param_val = fig_value_copy(args[i]);
        } else if (fn->defaults[i]) {
            param_val = bvm_eval(fn->defaults[i], state);
        } else {
            param_val = fig_null();
        }
        fig_state_declare(state, fn->param_names[i], param_val);
    }

    if (fn->has_rest) {
        FigList *rest = fig_list_new();
        for (int i = param_limit; i < argc; i++)
            fig_list_push(rest, fig_value_copy(args[i]));
        fig_state_declare(state, fn->param_names[param_limit], fig_list(rest));
    }

    fig_value_free(&state->return_value);
    state->return_value = fig_null();
    int exec_result = bvm_exec(fn->body, state);

    FigValue result;
    if (exec_result == 0 &&
        !IS_NULL(state->return_value)) {
        result = state->return_value;
        state->return_value = fig_null();
    } else {
        result = fig_null();
    }

    /* Write back captures from function scope (before popping) */
    for (int i = 0; i < fn->capture_count; i++) {
        FigValue updated = fig_value_copy(state->vars[scope_mark + i].value);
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

    /* Pop all scopes (handles leaked scopes from early OP_RETURN) */
    while (state->scope_depth > saved_depth) {
        fig_state_pop_scope(state);
    }

    return result;
}

/* ---- recursive destructuring helper ---- */
static int bvm_destructure(FigNode *pattern, FigValue val,
                            int line, FigState *state) {
    if (pattern->type == NODE_IDENT) {
        fig_state_declare(state, pattern->as.name, fig_value_copy(val));
        return 0;
    }

    if (pattern->type == NODE_DESTR_LIST) {
        if (!IS_LIST(val)) {
            fig_runtime_error(state, line,
                "list destructuring requires a list value");
            return 1;
        }
        FigList *list = AS_LIST(val);
        for (int i = 0; i < pattern->as.destr_list.count; i++) {
            FigValue elem = (i < list->count) ? list->items[i] : fig_null();
            if (bvm_destructure(pattern->as.destr_list.elements[i],
                                elem, line, state) != 0)
                return 1;
        }
        if (pattern->as.destr_list.rest_name) {
            FigList *rest = fig_list_new();
            for (int i = pattern->as.destr_list.count; i < list->count; i++)
                fig_list_push(rest, fig_value_copy(list->items[i]));
            fig_state_declare(state, pattern->as.destr_list.rest_name,
                              fig_list(rest));
        }
        return 0;
    }

    if (pattern->type == NODE_DESTR_OBJ) {
        if (!IS_OBJECT(val) && !IS_INSTANCE(val)) {
            fig_runtime_error(state, line,
                "object destructuring requires an object or instance");
            return 1;
        }
        FigObject *obj = IS_INSTANCE(val)
            ? AS_INSTANCE(val)->fields : AS_OBJECT(val);
        for (int i = 0; i < pattern->as.destr_obj.count; i++) {
            FigValue *found = fig_object_get(obj, pattern->as.destr_obj.keys[i]);
            FigValue elem = found ? *found : fig_null();
            if (bvm_destructure(pattern->as.destr_obj.patterns[i],
                                elem, line, state) != 0)
                return 1;
        }
        if (pattern->as.destr_obj.rest_name) {
            FigObject *rest = fig_object_new();
            for (int j = 0; j < obj->count; j++) {
                int used = 0;
                for (int k = 0; k < pattern->as.destr_obj.count; k++) {
                    if (strcmp(obj->keys[j],
                              pattern->as.destr_obj.keys[k]) == 0) {
                        used = 1; break;
                    }
                }
                if (!used)
                    fig_object_set(rest, obj->keys[j],
                                   fig_value_copy(obj->values[j]));
            }
            fig_state_declare(state, pattern->as.destr_obj.rest_name,
                              fig_object(rest));
        }
        return 0;
    }

    fig_runtime_error(state, line, "invalid destructuring pattern");
    return 1;
}
