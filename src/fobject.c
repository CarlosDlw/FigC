/*
** fobject.c — value types for FigC
*/

#include "fprefix.h"
#include "fobject.h"
#include "fmem.h"

FigValue fig_null(void) {
    FigValue v;
    v.type = VAL_NULL;
    return v;
}

FigValue fig_bool(int b) {
    FigValue v;
    v.type = VAL_BOOL;
    v.as.boolean = b ? 1 : 0;
    return v;
}

FigValue fig_int(fig_Integer n) {
    FigValue v;
    v.type = VAL_INT;
    v.as.integer = n;
    return v;
}

FigValue fig_float(fig_Number n) {
    FigValue v;
    v.type = VAL_FLOAT;
    v.as.number = n;
    return v;
}

FigValue fig_string(const char *s) {
    FigValue v;
    v.type = VAL_STRING;
    v.as.string = fig_strdup(s);
    return v;
}

FigValue fig_list(FigList *list) {
    FigValue v;
    v.type = VAL_LIST;
    v.as.list = list;
    return v;
}

FigValue fig_object(FigObject *obj) {
    FigValue v;
    v.type = VAL_OBJECT;
    v.as.object = obj;
    return v;
}

FigValue fig_function(FigFunction *fn) {
    FigValue v;
    v.type = VAL_FUNCTION;
    v.as.function = fn;
    return v;
}

FigValue fig_struct_def(FigStructDef *def) {
    FigValue v;
    v.type = VAL_STRUCT_DEF;
    v.as.struct_def = def;
    return v;
}

FigValue fig_instance(FigInstance *inst) {
    FigValue v;
    v.type = VAL_INSTANCE;
    v.as.instance = inst;
    return v;
}

FigInstance *fig_instance_new(FigStructDef *def) {
    FigInstance *inst = fig_alloc(sizeof(FigInstance));
    inst->ref_count = 1;
    inst->def = def;
    inst->fields = fig_object_new();
    return inst;
}

FigValue fig_enum_val(const char *enum_name, const char *variant_name, FigValue value) {
    FigValue v;
    v.type = VAL_ENUM;
    FigEnum *e = fig_alloc(sizeof(FigEnum));
    e->enum_name = fig_strdup(enum_name);
    e->variant_name = fig_strdup(variant_name);
    e->value = value;
    v.as.enumval = e;
    return v;
}

FigValue fig_native_fn(const char *name, FigNativeFn fn, void *udata) {
    FigValue v;
    v.type = VAL_NATIVE_FN;
    FigNativeFunc *nf = fig_alloc(sizeof(FigNativeFunc));
    nf->name = fig_strdup(name);
    nf->fn = fn;
    nf->udata = udata;
    v.as.native_fn = nf;
    return v;
}

FigFuture *fig_future_create(void) {
    FigFuture *f = fig_alloc(sizeof(FigFuture));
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
    FigValue v;
    v.type = VAL_FUTURE;
    v.as.future = f;
    return v;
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
    FigList *l = fig_alloc(sizeof(FigList));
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
    FigObject *o = fig_alloc(sizeof(FigObject));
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
    switch (v.type) {
        case VAL_NULL:
            return fig_strdup("null");
        case VAL_BOOL:
            return fig_strdup(v.as.boolean ? "true" : "false");
        case VAL_INT:
            snprintf(buf, sizeof(buf), "%lld", v.as.integer);
            return fig_strdup(buf);
        case VAL_FLOAT: {
            /* Try shorter precision first; use full if it loses info */
            snprintf(buf, sizeof(buf), "%.14g", v.as.number);
            double check;
            sscanf(buf, "%lf", &check);
            if (check != v.as.number) {
                snprintf(buf, sizeof(buf), "%.17g", v.as.number);
            }
            return fig_strdup(buf);
        }
        case VAL_STRING:
            return fig_strdup(v.as.string);
        case VAL_LIST: {
            /* Build [item1, item2, ...] string */
            size_t size = 2; /* [] */
            char **parts = fig_alloc(sizeof(char*) * (v.as.list->count > 0 ? v.as.list->count : 1));
            for (int i = 0; i < v.as.list->count; i++) {
                if (v.as.list->items[i].type == VAL_STRING) {
                    /* Wrap strings in quotes */
                    char *inner = fig_value_tostring(v.as.list->items[i]);
                    size_t ilen = strlen(inner);
                    parts[i] = fig_alloc(ilen + 3);
                    parts[i][0] = '"';
                    memcpy(parts[i] + 1, inner, ilen);
                    parts[i][ilen + 1] = '"';
                    parts[i][ilen + 2] = '\0';
                    fig_free(inner);
                } else {
                    parts[i] = fig_value_tostring(v.as.list->items[i]);
                }
                size += strlen(parts[i]);
                if (i > 0) size += 2; /* ", " */
            }
            char *result = fig_alloc(size + 1);
            char *p = result;
            *p++ = '[';
            for (int i = 0; i < v.as.list->count; i++) {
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
            if (v.as.function->name) {
                snprintf(buf2, sizeof(buf2), "<fn %s>", v.as.function->name);
            } else {
                snprintf(buf2, sizeof(buf2), "<fn>");
            }
            return fig_strdup(buf2);
        }
        case VAL_STRUCT_DEF: {
            char buf2[128];
            snprintf(buf2, sizeof(buf2), "<struct %s>", v.as.struct_def->name);
            return fig_strdup(buf2);
        }
        case VAL_INSTANCE: {
            char buf2[128];
            snprintf(buf2, sizeof(buf2), "<instance %s>", v.as.instance->def->name);
            return fig_strdup(buf2);
        }
        case VAL_ENUM: {
            char buf2[256];
            snprintf(buf2, sizeof(buf2), "%s.%s",
                     v.as.enumval->enum_name, v.as.enumval->variant_name);
            return fig_strdup(buf2);
        }
        case VAL_NATIVE_FN: {
            char buf2[128];
            snprintf(buf2, sizeof(buf2), "<native fn %s>", v.as.native_fn->name);
            return fig_strdup(buf2);
        }
        case VAL_FUTURE: {
            char buf2[64];
            const char *sname = "pending";
            if (v.as.future->state == FUTURE_RESOLVED) sname = "resolved";
            else if (v.as.future->state == FUTURE_REJECTED) sname = "rejected";
            else if (v.as.future->state == FUTURE_RUNNING) sname = "running";
            else if (v.as.future->state == FUTURE_CANCELLED) sname = "cancelled";
            snprintf(buf2, sizeof(buf2), "<future %s>", sname);
            return fig_strdup(buf2);
        }
        case VAL_OBJECT: {
            /* Build {key: value, ...} string */
            FigObject *obj = v.as.object;
            size_t size = 2; /* {} */
            char **parts = fig_alloc(sizeof(char*) * (obj->count > 0 ? obj->count : 1));
            for (int i = 0; i < obj->count; i++) {
                char *vs;
                if (obj->values[i].type == VAL_STRING) {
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
    if (v->type == VAL_STRING) {
        fig_free(v->as.string);
        v->as.string = NULL;
        v->type = VAL_NULL;
        return;
    }
    if (v->type == VAL_FUNCTION) {
        FigFunction *fn = v->as.function;
        if (fn->name) fig_free(fn->name);
        for (int i = 0; i < fn->capture_count; i++) {
            fig_free(fn->captures[i].name);
            fig_value_free(&fn->captures[i].value);
        }
        fig_free(fn->captures);
        fig_free(fn);
        v->as.function = NULL;
        v->type = VAL_NULL;
        return;
    }
    if (v->type == VAL_STRUCT_DEF) {
        FigStructDef *def = v->as.struct_def;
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
        v->as.struct_def = NULL;
        v->type = VAL_NULL;
        return;
    }
    if (v->type == VAL_INSTANCE) {
        FigInstance *inst = v->as.instance;
        inst->ref_count--;
        if (inst->ref_count <= 0) {
            FigValue fields_val;
            fields_val.type = VAL_OBJECT;
            fields_val.as.object = inst->fields;
            fig_value_free(&fields_val);
            fig_free(inst);
        }
        v->as.instance = NULL;
        v->type = VAL_NULL;
        return;
    }
    if (v->type == VAL_ENUM) {
        FigEnum *e = v->as.enumval;
        fig_free(e->enum_name);
        fig_free(e->variant_name);
        fig_value_free(&e->value);
        fig_free(e);
        v->as.enumval = NULL;
        v->type = VAL_NULL;
        return;
    }
    if (v->type == VAL_NATIVE_FN) {
        fig_free(v->as.native_fn->name);
        fig_free(v->as.native_fn);
        v->as.native_fn = NULL;
        v->type = VAL_NULL;
        return;
    }
    if (v->type == VAL_FUTURE) {
        fig_future_unref(v->as.future);
        v->as.future = NULL;
        v->type = VAL_NULL;
        return;
    }
    if (v->type == VAL_LIST) {
        FigList *list = v->as.list;
        list->ref_count--;
        if (list->ref_count > 0) {
            v->as.list = NULL;
            v->type = VAL_NULL;
            return;
        }
        /* ref_count reached 0 — fall through to iterative free */
    }
    if (v->type != VAL_LIST && v->type != VAL_OBJECT) {
        v->type = VAL_NULL;
        return;
    }

    /* Iterative free using tagged stack to avoid stack overflow */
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

    if (v->type == VAL_LIST) {
        FREE_PUSH(SF_LIST, list, v->as.list);
        v->as.list = NULL;
    } else {
        FREE_PUSH(SF_OBJECT, obj, v->as.object);
        v->as.object = NULL;
    }
    v->type = VAL_NULL;

    while (stack_len > 0) {
        StackFrame frame = stack[--stack_len];
        if (frame.tag == SF_LIST) {
            FigList *list = frame.as.list;
            for (int i = 0; i < list->count; i++) {
                FigValue *item = &list->items[i];
                if (item->type == VAL_STRING) {
                    fig_free(item->as.string);
                } else if (item->type == VAL_LIST && item->as.list) {
                    item->as.list->ref_count--;
                    if (item->as.list->ref_count <= 0) {
                        FREE_PUSH(SF_LIST, list, item->as.list);
                    }
                } else if (item->type == VAL_OBJECT && item->as.object) {
                    FREE_PUSH(SF_OBJECT, obj, item->as.object);
                } else if (item->type == VAL_ENUM && item->as.enumval) {
                    fig_free(item->as.enumval->enum_name);
                    fig_free(item->as.enumval->variant_name);
                    fig_value_free(&item->as.enumval->value);
                    fig_free(item->as.enumval);
                } else if (item->type == VAL_NATIVE_FN && item->as.native_fn) {
                    fig_free(item->as.native_fn->name);
                    fig_free(item->as.native_fn);
                }
            }
            fig_free(list->items);
            fig_free(list);
        } else {
            FigObject *obj = frame.as.obj;
            for (int i = 0; i < obj->count; i++) {
                fig_free(obj->keys[i]);
                FigValue *item = &obj->values[i];
                if (item->type == VAL_STRING) {
                    fig_free(item->as.string);
                } else if (item->type == VAL_LIST && item->as.list) {
                    item->as.list->ref_count--;
                    if (item->as.list->ref_count <= 0) {
                        FREE_PUSH(SF_LIST, list, item->as.list);
                    }
                } else if (item->type == VAL_OBJECT && item->as.object) {
                    FREE_PUSH(SF_OBJECT, obj, item->as.object);
                } else if (item->type == VAL_ENUM && item->as.enumval) {
                    fig_free(item->as.enumval->enum_name);
                    fig_free(item->as.enumval->variant_name);
                    fig_value_free(&item->as.enumval->value);
                    fig_free(item->as.enumval);
                } else if (item->type == VAL_NATIVE_FN && item->as.native_fn) {
                    fig_free(item->as.native_fn->name);
                    fig_free(item->as.native_fn);
                }
            }
            fig_free(obj->keys);
            fig_free(obj->values);
            fig_free(obj);
        }
    }
    #undef FREE_PUSH
    fig_free(stack);
}

FigValue fig_value_copy(FigValue v) {
    if (v.type == VAL_STRING) {
        return fig_string(v.as.string);
    }
    if (v.type == VAL_FUNCTION) {
        FigFunction *src = v.as.function;
        FigFunction *dst = fig_alloc(sizeof(FigFunction));
        dst->name = src->name ? fig_strdup(src->name) : NULL;
        dst->param_count = src->param_count;
        dst->has_rest = src->has_rest;
        dst->param_names = src->param_names;   /* borrowed */
        dst->defaults = src->defaults;         /* borrowed */
        dst->optional = src->optional;         /* borrowed */
        dst->body = src->body;                 /* borrowed */
        dst->is_async = src->is_async;
        dst->capture_count = src->capture_count;
        dst->captures = fig_alloc(sizeof(*dst->captures) * (src->capture_count > 0 ? src->capture_count : 1));
        for (int i = 0; i < src->capture_count; i++) {
            dst->captures[i].name = fig_strdup(src->captures[i].name);
            dst->captures[i].value = fig_value_copy(src->captures[i].value);
        }
        return fig_function(dst);
    }
    if (v.type == VAL_STRUCT_DEF) {
        /* Struct defs are shared, just copy the pointer */
        return v;
    }
    if (v.type == VAL_INSTANCE) {
        /* Shallow copy — share the same FigInstance, bump ref_count */
        v.as.instance->ref_count++;
        return v;
    }
    if (v.type == VAL_ENUM) {
        return fig_enum_val(v.as.enumval->enum_name,
                            v.as.enumval->variant_name,
                            fig_value_copy(v.as.enumval->value));
    }
    if (v.type == VAL_NATIVE_FN) {
        return fig_native_fn(v.as.native_fn->name,
                             v.as.native_fn->fn,
                             v.as.native_fn->udata);
    }
    if (v.type == VAL_FUTURE) {
        /* Futures are shared — bump ref_count */
        fig_future_ref(v.as.future);
        return v;
    }
    if (v.type == VAL_LIST) {
        /* Lists are shared — bump ref_count */
        v.as.list->ref_count++;
        return v;
    }
    if (v.type != VAL_OBJECT) {
        return v;
    }

    /* Iterative deep copy using tagged stack */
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

    FigValue root_val;
    if (v.type == VAL_LIST) {
        FigList *root = fig_list_new();
        root_val = fig_list(root);
        CopyFrame f; f.tag = CF_LIST;
        f.as.list.src = v.as.list; f.as.list.dst = root; f.as.list.idx = 0;
        COPY_PUSH(f);
    } else {
        FigObject *root = fig_object_new();
        root_val = fig_object(root);
        CopyFrame f; f.tag = CF_OBJECT;
        f.as.obj.src = v.as.object; f.as.obj.dst = root; f.as.obj.idx = 0;
        COPY_PUSH(f);
    }

    while (stack_len > 0) {
        CopyFrame *frame = &stack[stack_len - 1];
        if (frame->tag == CF_LIST) {
            if (frame->as.list.idx >= frame->as.list.src->count) {
                stack_len--;
                continue;
            }
            FigValue *item = &frame->as.list.src->items[frame->as.list.idx];
            frame->as.list.idx++;
            if (item->type == VAL_LIST) {
                FigList *child = fig_list_new();
                fig_list_push(frame->as.list.dst, fig_list(child));
                CopyFrame f; f.tag = CF_LIST;
                f.as.list.src = item->as.list; f.as.list.dst = child; f.as.list.idx = 0;
                COPY_PUSH(f);
            } else if (item->type == VAL_OBJECT) {
                FigObject *child = fig_object_new();
                fig_list_push(frame->as.list.dst, fig_object(child));
                CopyFrame f; f.tag = CF_OBJECT;
                f.as.obj.src = item->as.object; f.as.obj.dst = child; f.as.obj.idx = 0;
                COPY_PUSH(f);
            } else if (item->type == VAL_STRING) {
                fig_list_push(frame->as.list.dst, fig_string(item->as.string));
            } else if (item->type == VAL_ENUM) {
                fig_list_push(frame->as.list.dst,
                    fig_enum_val(item->as.enumval->enum_name,
                                 item->as.enumval->variant_name,
                                 fig_value_copy(item->as.enumval->value)));
            } else if (item->type == VAL_NATIVE_FN) {
                fig_list_push(frame->as.list.dst,
                    fig_native_fn(item->as.native_fn->name,
                                  item->as.native_fn->fn,
                                  item->as.native_fn->udata));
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
            if (item->type == VAL_LIST) {
                item->as.list->ref_count++;
                fig_object_set(frame->as.obj.dst, key, *item);
            } else if (item->type == VAL_OBJECT) {
                FigObject *child = fig_object_new();
                fig_object_set(frame->as.obj.dst, key, fig_object(child));
                CopyFrame f; f.tag = CF_OBJECT;
                f.as.obj.src = item->as.object; f.as.obj.dst = child; f.as.obj.idx = 0;
                COPY_PUSH(f);
            } else if (item->type == VAL_STRING) {
                fig_object_set(frame->as.obj.dst, key, fig_string(item->as.string));
            } else if (item->type == VAL_ENUM) {
                fig_object_set(frame->as.obj.dst, key,
                    fig_enum_val(item->as.enumval->enum_name,
                                 item->as.enumval->variant_name,
                                 fig_value_copy(item->as.enumval->value)));
            } else if (item->type == VAL_NATIVE_FN) {
                fig_object_set(frame->as.obj.dst, key,
                    fig_native_fn(item->as.native_fn->name,
                                  item->as.native_fn->fn,
                                  item->as.native_fn->udata));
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
    switch (v.type) {
        case VAL_NULL:   return 0;
        case VAL_BOOL:   return v.as.boolean;
        case VAL_INT:    return v.as.integer != 0;
        case VAL_FLOAT:  return v.as.number != 0.0;
        case VAL_STRING: return v.as.string[0] != '\0';
        case VAL_LIST:     return v.as.list->count > 0;
        case VAL_OBJECT:   return v.as.object->count > 0;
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
    if (a->type != b->type) return 0;
    switch (a->type) {
        case VAL_NULL:   return 1;
        case VAL_BOOL:   return a->as.boolean == b->as.boolean;
        case VAL_INT:    return a->as.integer == b->as.integer;
        case VAL_FLOAT:  return a->as.number == b->as.number;
        case VAL_STRING: return strcmp(a->as.string, b->as.string) == 0;
        case VAL_LIST:     return 0;
        case VAL_OBJECT:   return 0;
        case VAL_FUNCTION: return a->as.function == b->as.function;
        case VAL_STRUCT_DEF: return a->as.struct_def == b->as.struct_def;
        case VAL_INSTANCE: return a->as.instance == b->as.instance;
        case VAL_ENUM:   return strcmp(a->as.enumval->enum_name, b->as.enumval->enum_name) == 0
                             && strcmp(a->as.enumval->variant_name, b->as.enumval->variant_name) == 0;
        case VAL_NATIVE_FN: return a->as.native_fn->fn == b->as.native_fn->fn;
        case VAL_FUTURE: return a->as.future == b->as.future;
    }
    return 0;
}
