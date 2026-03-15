/*
** fobject.c — value types for FigC
*/

#include "fprefix.h"
#include "fobject.h"
#include "fmem.h"
#include "fstate.h"
#include "fcorolib.h"
#include "fintern.h"
#include "fpool.h"

FigValue fig_null(void) {
    return FIG_VAL_NULL;
}

FigValue fig_bool(int b) {
    return b ? FIG_VAL_TRUE : FIG_VAL_FALSE;
}

FigValue fig_int(fig_Integer n) {
    return PACK_INT(n);
}

FigValue fig_float(fig_Number n) {
    return fig_from_double(n);
}

FigValue fig_string(const char *s) {
    return PACK_STR(fig_intern(s));
}

FigValue fig_list(FigList *list) {
    return PACK_OBJ(list);
}

FigValue fig_object(FigObject *obj) {
    return PACK_OBJ(obj);
}

FigValue fig_function(FigFunction *fn) {
    return PACK_OBJ(fn);
}

FigValue fig_struct_def(FigStructDef *def) {
    return PACK_OBJ(def);
}

FigValue fig_instance(FigInstance *inst) {
    return PACK_OBJ(inst);
}

FigInstance *fig_instance_new(FigStructDef *def) {
    FigInstance *inst = fig_alloc(sizeof(FigInstance));
    inst->obj_type = OBJ_INSTANCE;
    inst->ref_count = 1;
    inst->def = def;
    inst->fields = fig_object_new();
    return inst;
}

FigValue fig_enum_val(const char *enum_name, const char *variant_name, FigValue value) {
    FigEnum *e = fig_alloc(sizeof(FigEnum));
    e->obj_type = OBJ_ENUM;
    e->enum_name = fig_strdup(enum_name);
    e->variant_name = fig_strdup(variant_name);
    e->value = value;
    return PACK_OBJ(e);
}

FigValue fig_native_fn(const char *name, FigNativeFn fn, void *udata) {
    FigNativeFunc *nf = fig_alloc(sizeof(FigNativeFunc));
    nf->obj_type = OBJ_NATIVE_FN;
    nf->name = fig_strdup(name);
    nf->fn = fn;
    nf->udata = udata;
    return PACK_OBJ(nf);
}

FigFuture *fig_future_create(void) {
    FigFuture *f = fig_alloc(sizeof(FigFuture));
    f->obj_type = OBJ_FUTURE;
    f->ref_count = 1;
    f->state = FUTURE_PENDING;
    f->value = fig_null();
    f->fn = NULL;
    f->args = NULL;
    f->argc = 0;
    f->coro = NULL;
    f->task_state = NULL;
    f->cancelled = 0;
    f->waiters = NULL;
    f->waiter_count = 0;
    f->waiter_cap = 0;
    return f;
}

FigValue fig_value_future(FigFuture *f) {
    return PACK_OBJ(f);
}

void fig_future_ref(FigFuture *f) {
    if (f) f->ref_count++;
}

void fig_future_unref(FigFuture *f) {
    if (!f) return;
    f->ref_count--;
    if (f->ref_count <= 0) {
        fig_value_free(&f->value);
        if (f->args) {
            for (int i = 0; i < f->argc; i++)
                fig_value_free(&f->args[i]);
            fig_free(f->args);
        }
        if (f->task_state) {
            fig_state_free(f->task_state);
            fig_free(f->task_state);
        }
        if (f->coro) {
            fig_coro_destroy(f->coro);
        }
        fig_free(f->waiters);
        fig_free(f);
    }
}

void fig_future_add_waiter(FigFuture *f, FigFuture *waiter) {
    if (f->waiter_count >= f->waiter_cap) {
        f->waiter_cap = f->waiter_cap ? f->waiter_cap * 2 : 4;
        f->waiters = fig_realloc(f->waiters,
                                 sizeof(FigFuture *) * f->waiter_cap);
    }
    f->waiters[f->waiter_count++] = waiter;
}

FigList *fig_list_new(void) {
    FigList *l = fig_pool_list_acquire();
    l->obj_type = OBJ_LIST;
    l->count = 0;
    l->capacity = 4;
    l->ref_count = 1;
    l->items = fig_alloc(sizeof(FigValue) * l->capacity);
    return l;
}

void fig_list_push(FigList *list, FigValue v) {
    if (list->count >= list->capacity) {
        list->capacity *= 2;
        list->items = fig_realloc(list->items, sizeof(FigValue) * list->capacity);
    }
    list->items[list->count++] = v;
}

FigObject *fig_object_new(void) {
    FigObject *o = fig_pool_object_acquire();
    o->obj_type = OBJ_OBJECT;
    o->count = 0;
    o->capacity = 4;
    o->keys = fig_alloc(sizeof(char*) * o->capacity);
    o->values = fig_alloc(sizeof(FigValue) * o->capacity);
    return o;
}

void fig_object_set(FigObject *obj, const char *key, FigValue value) {
    for (int i = 0; i < obj->count; i++) {
        if (strcmp(obj->keys[i], key) == 0) {
            fig_value_free(&obj->values[i]);
            obj->values[i] = value;
            return;
        }
    }
    if (obj->count >= obj->capacity) {
        obj->capacity *= 2;
        obj->keys = fig_realloc(obj->keys, sizeof(char*) * obj->capacity);
        obj->values = fig_realloc(obj->values, sizeof(FigValue) * obj->capacity);
    }
    obj->keys[obj->count] = fig_strdup(key);
    obj->values[obj->count] = value;
    obj->count++;
}

FigValue *fig_object_get(FigObject *obj, const char *key) {
    for (int i = 0; i < obj->count; i++) {
        if (strcmp(obj->keys[i], key) == 0) {
            return &obj->values[i];
        }
    }
    return NULL;
}

char *fig_value_tostring(FigValue v) {
    char buf[64];
    switch (fig_typeof(v)) {
        case VAL_NULL:
            return fig_strdup("null");
        case VAL_BOOL:
            return fig_strdup(AS_BOOL(v) ? "true" : "false");
        case VAL_INT:
            snprintf(buf, sizeof(buf), "%lld", AS_INT(v));
            return fig_strdup(buf);
        case VAL_FLOAT: {
            double num = AS_DOUBLE(v);
            snprintf(buf, sizeof(buf), "%.14g", num);
            double check;
            sscanf(buf, "%lf", &check);
            if (check != num) {
                snprintf(buf, sizeof(buf), "%.17g", num);
            }
            return fig_strdup(buf);
        }
        case VAL_STRING:
            return fig_strdup(AS_STRING(v));
        case VAL_LIST: {
            FigList *list = AS_LIST(v);
            size_t size = 2;
            char **parts = fig_alloc(sizeof(char*) * (list->count > 0 ? list->count : 1));
            for (int i = 0; i < list->count; i++) {
                if (IS_STRING(list->items[i])) {
                    char *inner = fig_value_tostring(list->items[i]);
                    size_t ilen = strlen(inner);
                    parts[i] = fig_alloc(ilen + 3);
                    parts[i][0] = '"';
                    memcpy(parts[i] + 1, inner, ilen);
                    parts[i][ilen + 1] = '"';
                    parts[i][ilen + 2] = '\0';
                    fig_free(inner);
                } else {
                    parts[i] = fig_value_tostring(list->items[i]);
                }
                size += strlen(parts[i]);
                if (i > 0) size += 2;
            }
            char *result = fig_alloc(size + 1);
            char *p = result;
            *p++ = '[';
            for (int i = 0; i < list->count; i++) {
                if (i > 0) { *p++ = ','; *p++ = ' '; }
                size_t len = strlen(parts[i]);
                memcpy(p, parts[i], len);
                p += len;
                fig_free(parts[i]);
            }
            *p++ = ']';
            *p = '\0';
            fig_free(parts);
            return result;
        }
        case VAL_FUNCTION: {
            char buf2[128];
            FigFunction *fn = AS_FUNCTION(v);
            if (fn->name) {
                snprintf(buf2, sizeof(buf2), "<fn %s>", fn->name);
            } else {
                snprintf(buf2, sizeof(buf2), "<fn>");
            }
            return fig_strdup(buf2);
        }
        case VAL_STRUCT_DEF: {
            char buf2[128];
            snprintf(buf2, sizeof(buf2), "<struct %s>", AS_STRUCT_DEF(v)->name);
            return fig_strdup(buf2);
        }
        case VAL_INSTANCE: {
            char buf2[128];
            snprintf(buf2, sizeof(buf2), "<instance %s>", AS_INSTANCE(v)->def->name);
            return fig_strdup(buf2);
        }
        case VAL_ENUM: {
            char buf2[256];
            FigEnum *e = AS_ENUM(v);
            snprintf(buf2, sizeof(buf2), "%s.%s", e->enum_name, e->variant_name);
            return fig_strdup(buf2);
        }
        case VAL_NATIVE_FN: {
            char buf2[128];
            snprintf(buf2, sizeof(buf2), "<native fn %s>", AS_NATIVE_FN(v)->name);
            return fig_strdup(buf2);
        }
        case VAL_FUTURE: {
            char buf2[64];
            const char *sname = "pending";
            FigFuture *fut = AS_FUTURE(v);
            if (fut->state == FUTURE_RESOLVED) sname = "resolved";
            else if (fut->state == FUTURE_REJECTED) sname = "rejected";
            else if (fut->state == FUTURE_RUNNING) sname = "running";
            else if (fut->state == FUTURE_CANCELLED) sname = "cancelled";
            snprintf(buf2, sizeof(buf2), "<future %s>", sname);
            return fig_strdup(buf2);
        }
        case VAL_OBJECT: {
            FigObject *obj = AS_OBJECT(v);
            size_t size = 2;
            char **parts = fig_alloc(sizeof(char*) * (obj->count > 0 ? obj->count : 1));
            for (int i = 0; i < obj->count; i++) {
                char *vs;
                if (IS_STRING(obj->values[i])) {
                    char *inner = fig_value_tostring(obj->values[i]);
                    size_t ilen = strlen(inner);
                    vs = fig_alloc(ilen + 3);
                    vs[0] = '"';
                    memcpy(vs + 1, inner, ilen);
                    vs[ilen + 1] = '"';
                    vs[ilen + 2] = '\0';
                    fig_free(inner);
                } else {
                    vs = fig_value_tostring(obj->values[i]);
                }
                size_t klen = strlen(obj->keys[i]);
                size_t vlen = strlen(vs);
                parts[i] = fig_alloc(klen + 2 + vlen + 1); /* key: value */
                memcpy(parts[i], obj->keys[i], klen);
                parts[i][klen] = ':';
                parts[i][klen + 1] = ' ';
                memcpy(parts[i] + klen + 2, vs, vlen);
                parts[i][klen + 2 + vlen] = '\0';
                fig_free(vs);
                size += strlen(parts[i]);
                if (i > 0) size += 2; /* ", " */
            }
            char *result = fig_alloc(size + 1);
            char *p = result;
            *p++ = '{';
            for (int i = 0; i < obj->count; i++) {
                if (i > 0) { *p++ = ','; *p++ = ' '; }
                size_t len = strlen(parts[i]);
                memcpy(p, parts[i], len);
                p += len;
                fig_free(parts[i]);
            }
            *p++ = '}';
            *p = '\0';
            fig_free(parts);
            return result;
        }
    }
    return fig_strdup("null");
}

void fig_value_print(FigValue v) {
    char *s = fig_value_tostring(v);
    printf("%s\n", s);
    fig_free(s);
}

void fig_value_free(FigValue *v) {
    if (IS_STRING(*v)) {
        fig_intern_release(AS_STRING(*v));
        *v = FIG_VAL_NULL;
        return;
    }
    if (IS_FUNCTION(*v)) {
        FigFunction *fn = AS_FUNCTION(*v);
        if (fn->name) fig_free(fn->name);
        for (int i = 0; i < fn->capture_count; i++) {
            fig_free(fn->captures[i].name);
            fig_value_free(&fn->captures[i].value);
        }
        fig_free(fn->captures);
        fig_free(fn);
        *v = FIG_VAL_NULL;
        return;
    }
    if (IS_STRUCT_DEF(*v)) {
        FigStructDef *def = AS_STRUCT_DEF(*v);
        for (int i = 0; i < def->field_count; i++)
            fig_free(def->field_names[i]);
        fig_free(def->field_names);
        fig_free(def->field_defaults);
        for (int i = 0; i < def->method_count; i++)
            fig_free(def->method_names[i]);
        fig_free(def->method_names);
        fig_free(def->method_nodes);
        fig_free(def->name);
        fig_free(def);
        *v = FIG_VAL_NULL;
        return;
    }
    if (IS_INSTANCE(*v)) {
        FigInstance *inst = AS_INSTANCE(*v);
        inst->ref_count--;
        if (inst->ref_count <= 0) {
            FigValue fields_val = PACK_OBJ(inst->fields);
            fig_value_free(&fields_val);
            fig_free(inst);
        }
        *v = FIG_VAL_NULL;
        return;
    }
    if (IS_ENUM(*v)) {
        FigEnum *e = AS_ENUM(*v);
        fig_free(e->enum_name);
        fig_free(e->variant_name);
        fig_value_free(&e->value);
        fig_free(e);
        *v = FIG_VAL_NULL;
        return;
    }
    if (IS_NATIVE_FN(*v)) {
        FigNativeFunc *nf = AS_NATIVE_FN(*v);
        fig_free(nf->name);
        fig_free(nf);
        *v = FIG_VAL_NULL;
        return;
    }
    if (IS_FUTURE(*v)) {
        fig_future_unref(AS_FUTURE(*v));
        *v = FIG_VAL_NULL;
        return;
    }
    if (IS_LIST(*v)) {
        FigList *list = AS_LIST(*v);
        list->ref_count--;
        if (list->ref_count > 0) {
            *v = FIG_VAL_NULL;
            return;
        }
    }
    if (!IS_LIST(*v) && !IS_OBJECT(*v)) {
        *v = FIG_VAL_NULL;
        return;
    }

    typedef struct {
        enum { SF_LIST, SF_OBJECT } tag;
        union { FigList *list; FigObject *obj; } as;
    } StackFrame;

    int stack_cap = 32;
    StackFrame *stack = fig_alloc(sizeof(StackFrame) * stack_cap);
    int stack_len = 0;

    #define FREE_PUSH(t, field, val) do { \
        if (stack_len >= stack_cap) { \
            stack_cap *= 2; \
            stack = fig_realloc(stack, sizeof(StackFrame) * stack_cap); \
        } \
        stack[stack_len].tag = (t); \
        stack[stack_len].as.field = (val); \
        stack_len++; \
    } while (0)

    if (IS_LIST(*v)) {
        FREE_PUSH(SF_LIST, list, AS_LIST(*v));
    } else {
        FREE_PUSH(SF_OBJECT, obj, AS_OBJECT(*v));
    }
    *v = FIG_VAL_NULL;

    while (stack_len > 0) {
        StackFrame frame = stack[--stack_len];
        if (frame.tag == SF_LIST) {
            FigList *list = frame.as.list;
            for (int i = 0; i < list->count; i++) {
                FigValue *item = &list->items[i];
                if (IS_STRING(*item)) {
                    fig_intern_release(AS_STRING(*item));
                } else if (IS_LIST(*item)) {
                    FigList *sub = AS_LIST(*item);
                    sub->ref_count--;
                    if (sub->ref_count <= 0) {
                        FREE_PUSH(SF_LIST, list, sub);
                    }
                } else if (IS_OBJECT(*item)) {
                    FREE_PUSH(SF_OBJECT, obj, AS_OBJECT(*item));
                } else if (IS_ENUM(*item)) {
                    FigEnum *e = AS_ENUM(*item);
                    fig_free(e->enum_name);
                    fig_free(e->variant_name);
                    fig_value_free(&e->value);
                    fig_free(e);
                } else if (IS_NATIVE_FN(*item)) {
                    FigNativeFunc *nf = AS_NATIVE_FN(*item);
                    fig_free(nf->name);
                    fig_free(nf);
                }
            }
            fig_free(list->items);
            fig_pool_list_release(list);
        } else {
            FigObject *obj = frame.as.obj;
            for (int i = 0; i < obj->count; i++) {
                fig_free(obj->keys[i]);
                FigValue *item = &obj->values[i];
                if (IS_STRING(*item)) {
                    fig_intern_release(AS_STRING(*item));
                } else if (IS_LIST(*item)) {
                    FigList *sub = AS_LIST(*item);
                    sub->ref_count--;
                    if (sub->ref_count <= 0) {
                        FREE_PUSH(SF_LIST, list, sub);
                    }
                } else if (IS_OBJECT(*item)) {
                    FREE_PUSH(SF_OBJECT, obj, AS_OBJECT(*item));
                } else if (IS_ENUM(*item)) {
                    FigEnum *e = AS_ENUM(*item);
                    fig_free(e->enum_name);
                    fig_free(e->variant_name);
                    fig_value_free(&e->value);
                    fig_free(e);
                } else if (IS_NATIVE_FN(*item)) {
                    FigNativeFunc *nf = AS_NATIVE_FN(*item);
                    fig_free(nf->name);
                    fig_free(nf);
                }
            }
            fig_free(obj->keys);
            fig_free(obj->values);
            fig_pool_object_release(obj);
        }
    }
    #undef FREE_PUSH
    fig_free(stack);
}

FigValue fig_value_copy(FigValue v) {
    if (IS_STRING(v)) {
        fig_intern_ref(AS_STRING(v));
        return v;
    }
    if (IS_FUNCTION(v)) {
        FigFunction *src = AS_FUNCTION(v);
        FigFunction *dst = fig_alloc(sizeof(FigFunction));
        dst->obj_type = OBJ_FUNCTION;
        dst->name = src->name ? fig_strdup(src->name) : NULL;
        dst->param_count = src->param_count;
        dst->has_rest = src->has_rest;
        dst->param_names = src->param_names;
        dst->defaults = src->defaults;
        dst->optional = src->optional;
        dst->body = src->body;
        dst->is_async = src->is_async;
        dst->capture_count = src->capture_count;
        dst->captures = fig_alloc(sizeof(*dst->captures) * (src->capture_count > 0 ? src->capture_count : 1));
        for (int i = 0; i < src->capture_count; i++) {
            dst->captures[i].name = fig_strdup(src->captures[i].name);
            dst->captures[i].value = fig_value_copy(src->captures[i].value);
        }
        return fig_function(dst);
    }
    if (IS_STRUCT_DEF(v)) {
        return v;
    }
    if (IS_INSTANCE(v)) {
        AS_INSTANCE(v)->ref_count++;
        return v;
    }
    if (IS_ENUM(v)) {
        FigEnum *e = AS_ENUM(v);
        return fig_enum_val(e->enum_name, e->variant_name, fig_value_copy(e->value));
    }
    if (IS_NATIVE_FN(v)) {
        FigNativeFunc *nf = AS_NATIVE_FN(v);
        return fig_native_fn(nf->name, nf->fn, nf->udata);
    }
    if (IS_FUTURE(v)) {
        fig_future_ref(AS_FUTURE(v));
        return v;
    }
    if (IS_LIST(v)) {
        AS_LIST(v)->ref_count++;
        return v;
    }
    if (!IS_OBJECT(v)) {
        return v;
    }

    typedef enum { CF_LIST, CF_OBJECT } CopyTag;
    typedef struct {
        CopyTag tag;
        union {
            struct { FigList *src; FigList *dst; int idx; } list;
            struct { FigObject *src; FigObject *dst; int idx; } obj;
        } as;
    } CopyFrame;

    int stack_cap = 32;
    CopyFrame *stack = fig_alloc(sizeof(CopyFrame) * stack_cap);
    int stack_len = 0;

    #define COPY_PUSH(frame_val) do { \
        if (stack_len >= stack_cap) { \
            stack_cap *= 2; \
            stack = fig_realloc(stack, sizeof(CopyFrame) * stack_cap); \
        } \
        stack[stack_len++] = (frame_val); \
    } while (0)

    FigObject *root = fig_object_new();
    FigValue root_val = fig_object(root);
    CopyFrame f0; f0.tag = CF_OBJECT;
    f0.as.obj.src = AS_OBJECT(v); f0.as.obj.dst = root; f0.as.obj.idx = 0;
    COPY_PUSH(f0);

    while (stack_len > 0) {
        CopyFrame *frame = &stack[stack_len - 1];
        if (frame->tag == CF_LIST) {
            if (frame->as.list.idx >= frame->as.list.src->count) {
                stack_len--;
                continue;
            }
            FigValue *item = &frame->as.list.src->items[frame->as.list.idx];
            frame->as.list.idx++;
            if (IS_LIST(*item)) {
                FigList *child = fig_list_new();
                fig_list_push(frame->as.list.dst, fig_list(child));
                CopyFrame cf; cf.tag = CF_LIST;
                cf.as.list.src = AS_LIST(*item); cf.as.list.dst = child; cf.as.list.idx = 0;
                COPY_PUSH(cf);
            } else if (IS_OBJECT(*item)) {
                FigObject *child = fig_object_new();
                fig_list_push(frame->as.list.dst, fig_object(child));
                CopyFrame cf; cf.tag = CF_OBJECT;
                cf.as.obj.src = AS_OBJECT(*item); cf.as.obj.dst = child; cf.as.obj.idx = 0;
                COPY_PUSH(cf);
            } else if (IS_STRING(*item)) {
                fig_list_push(frame->as.list.dst, fig_string(AS_STRING(*item)));
            } else if (IS_ENUM(*item)) {
                FigEnum *e = AS_ENUM(*item);
                fig_list_push(frame->as.list.dst,
                    fig_enum_val(e->enum_name, e->variant_name, fig_value_copy(e->value)));
            } else if (IS_NATIVE_FN(*item)) {
                FigNativeFunc *nf = AS_NATIVE_FN(*item);
                fig_list_push(frame->as.list.dst,
                    fig_native_fn(nf->name, nf->fn, nf->udata));
            } else {
                fig_list_push(frame->as.list.dst, *item);
            }
        } else {
            if (frame->as.obj.idx >= frame->as.obj.src->count) {
                stack_len--;
                continue;
            }
            int i = frame->as.obj.idx;
            frame->as.obj.idx++;
            FigValue *item = &frame->as.obj.src->values[i];
            const char *key = frame->as.obj.src->keys[i];
            if (IS_LIST(*item)) {
                AS_LIST(*item)->ref_count++;
                fig_object_set(frame->as.obj.dst, key, *item);
            } else if (IS_OBJECT(*item)) {
                FigObject *child = fig_object_new();
                fig_object_set(frame->as.obj.dst, key, fig_object(child));
                CopyFrame cf; cf.tag = CF_OBJECT;
                cf.as.obj.src = AS_OBJECT(*item); cf.as.obj.dst = child; cf.as.obj.idx = 0;
                COPY_PUSH(cf);
            } else if (IS_STRING(*item)) {
                fig_object_set(frame->as.obj.dst, key, fig_string(AS_STRING(*item)));
            } else if (IS_ENUM(*item)) {
                FigEnum *e = AS_ENUM(*item);
                fig_object_set(frame->as.obj.dst, key,
                    fig_enum_val(e->enum_name, e->variant_name, fig_value_copy(e->value)));
            } else if (IS_NATIVE_FN(*item)) {
                FigNativeFunc *nf = AS_NATIVE_FN(*item);
                fig_object_set(frame->as.obj.dst, key,
                    fig_native_fn(nf->name, nf->fn, nf->udata));
            } else {
                fig_object_set(frame->as.obj.dst, key, *item);
            }
        }
    }
    #undef COPY_PUSH

    fig_free(stack);
    return root_val;
}

int fig_value_truthy(FigValue v) {
    switch (fig_typeof(v)) {
        case VAL_NULL:   return 0;
        case VAL_BOOL:   return AS_BOOL(v);
        case VAL_INT:    return AS_INT(v) != 0;
        case VAL_FLOAT:  return AS_DOUBLE(v) != 0.0;
        case VAL_STRING: return AS_STRING(v)[0] != '\0';
        case VAL_LIST:     return AS_LIST(v)->count > 0;
        case VAL_OBJECT:   return AS_OBJECT(v)->count > 0;
        case VAL_FUNCTION: return 1;
        case VAL_STRUCT_DEF: return 1;
        case VAL_INSTANCE: return 1;
        case VAL_ENUM:   return 1;
        case VAL_NATIVE_FN: return 1;
        case VAL_FUTURE: return 1;
    }
    return 0;
}

int fig_values_equal(FigValue *a, FigValue *b) {
    FigValueType ta = fig_typeof(*a), tb = fig_typeof(*b);
    if (ta != tb) return 0;
    switch (ta) {
        case VAL_NULL:   return 1;
        case VAL_BOOL:   return AS_BOOL(*a) == AS_BOOL(*b);
        case VAL_INT:    return AS_INT(*a) == AS_INT(*b);
        case VAL_FLOAT:  return AS_DOUBLE(*a) == AS_DOUBLE(*b);
        case VAL_STRING: return AS_STRING(*a) == AS_STRING(*b);
        case VAL_LIST:     return 0;
        case VAL_OBJECT:   return 0;
        case VAL_FUNCTION: return AS_FUNCTION(*a) == AS_FUNCTION(*b);
        case VAL_STRUCT_DEF: return AS_STRUCT_DEF(*a) == AS_STRUCT_DEF(*b);
        case VAL_INSTANCE: return AS_INSTANCE(*a) == AS_INSTANCE(*b);
        case VAL_ENUM:   return strcmp(AS_ENUM(*a)->enum_name, AS_ENUM(*b)->enum_name) == 0
                             && strcmp(AS_ENUM(*a)->variant_name, AS_ENUM(*b)->variant_name) == 0;
        case VAL_NATIVE_FN: return AS_NATIVE_FN(*a)->fn == AS_NATIVE_FN(*b)->fn;
        case VAL_FUTURE: return AS_FUTURE(*a) == AS_FUTURE(*b);
    }
    return 0;
}
