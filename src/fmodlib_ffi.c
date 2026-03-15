/*
** fmodlib_ffi.c — FFI builtin module for FigC
**
** Provides: open, close, func, alloc, free, offset,
**           write_int, read_int, write_double, read_double,
**           write_float, read_float, write_byte, read_byte,
**           write_string, read_string,
**           int_array, double_array, float_array, to_list,
**           struct, callback, free_callback,
**           sizeof_type, errno, nullptr,
**           cast_int, cast_double, cast_string.
**
** Requires: libffi (-lffi) and libdl (-ldl)
*/

#include "fmodlib_ffi.h"
#include "fmem.h"
#include "ferror.h"
#include "ffunc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dlfcn.h>
#include <ffi.h>
#include <stdint.h>

/* ================================================================
** Internal helpers
** ================================================================ */

/* Pre-computed type kind for fast switch dispatch in hot path */
typedef enum {
    FFI_KIND_VOID,
    FFI_KIND_INT32,
    FFI_KIND_UINT32,
    FFI_KIND_INT64,
    FFI_KIND_UINT64,
    FFI_KIND_INT16,
    FFI_KIND_UINT16,
    FFI_KIND_INT8,
    FFI_KIND_UINT8,
    FFI_KIND_FLOAT,
    FFI_KIND_DOUBLE,
    FFI_KIND_STRING,
    FFI_KIND_PTR,
    FFI_KIND_BOOL,
    FFI_KIND_SIZE_T
} FfiTypeKind;

typedef struct {
    const char  *name;
    ffi_type    *type;
    size_t       size;
    FfiTypeKind  kind;
} FfiTypeEntry;

static const FfiTypeEntry ffi_type_table[] = {
    {"void",   &ffi_type_void,    0,               FFI_KIND_VOID},
    {"int",    &ffi_type_sint32,  sizeof(int32_t),  FFI_KIND_INT32},
    {"uint",   &ffi_type_uint32,  sizeof(uint32_t), FFI_KIND_UINT32},
    {"long",   &ffi_type_sint64,  sizeof(int64_t),  FFI_KIND_INT64},
    {"ulong",  &ffi_type_uint64,  sizeof(uint64_t), FFI_KIND_UINT64},
    {"short",  &ffi_type_sint16,  sizeof(int16_t),  FFI_KIND_INT16},
    {"ushort", &ffi_type_uint16,  sizeof(uint16_t), FFI_KIND_UINT16},
    {"char",   &ffi_type_sint8,   sizeof(int8_t),   FFI_KIND_INT8},
    {"uchar",  &ffi_type_uint8,   sizeof(uint8_t),  FFI_KIND_UINT8},
    {"float",  &ffi_type_float,   sizeof(float),    FFI_KIND_FLOAT},
    {"double", &ffi_type_double,  sizeof(double),   FFI_KIND_DOUBLE},
    {"string", &ffi_type_pointer, sizeof(void *),   FFI_KIND_STRING},
    {"ptr",    &ffi_type_pointer, sizeof(void *),   FFI_KIND_PTR},
    {"bool",   &ffi_type_sint32,  sizeof(int32_t),  FFI_KIND_BOOL},
    {"size_t", &ffi_type_uint64,  sizeof(size_t),   FFI_KIND_SIZE_T},
    {NULL, NULL, 0, FFI_KIND_VOID}
};

static const FfiTypeEntry *ffi_lookup_type(const char *s) {
    for (int i = 0; ffi_type_table[i].name; i++) {
        if (strcmp(s, ffi_type_table[i].name) == 0)
            return &ffi_type_table[i];
    }
    return NULL;
}

/* Map a FigC type string to an ffi_type pointer */
static ffi_type *ffi_type_from_string(const char *s) {
    const FfiTypeEntry *e = ffi_lookup_type(s);
    return e ? e->type : NULL;
}

/* Size in bytes for a C type string */
static size_t ffi_sizeof_type(const char *s) {
    const FfiTypeEntry *e = ffi_lookup_type(s);
    return e ? e->size : 0;
}

/* Tag for native pointer stored in udata */
#define FFI_TAG_LIB       1
#define FFI_TAG_PTR       2
#define FFI_TAG_CALLBACK  3

typedef struct {
    int tag;
    union {
        void *handle;       /* dlopen handle */
        void *rawptr;       /* raw memory pointer */
        struct {
            ffi_closure *closure;
            void        *code;
            FigFunction *fn;
            FigState    *state;
            ffi_cif      cif;
            ffi_type   **arg_types;
            int          nargs;
        } cb;
    } as;
} FfiData;

/* Prepared C function call descriptor */
typedef struct {
    void        *sym;       /* dlsym result */
    ffi_cif      cif;
    ffi_type    *rtype;
    ffi_type   **atypes;
    int          nargs;
    int          is_variadic;
    int          cif_ready;
    FfiTypeKind  ret_kind;
    FfiTypeKind *arg_kinds;
} FfiFunc;

static FfiData *ffi_data_new(int tag) {
    FfiData *d = fig_alloc(sizeof(FfiData));
    memset(d, 0, sizeof(FfiData));
    d->tag = tag;
    return d;
}

/* Lightweight pointer wrap — just stores the address as an int.
   No heap allocation. unwrap_pointer already handles IS_INT. */
static FigValue wrap_pointer_light(void *ptr) {
    if (!ptr) return fig_null();
    return fig_int((fig_Integer)(uintptr_t)ptr);
}

/* Extract raw pointer from a FigValue */
static void *unwrap_pointer(FigValue v) {
    if (IS_NULL(v)) return NULL;
    if (IS_INT(v)) return (void *)(uintptr_t)AS_INT(v);
    if (IS_OBJECT(v)) {
        FigValue *p = fig_object_get(AS_OBJECT(v), "__ffi_ptr");
        if (p && IS_INT(*p))
            return (void *)(uintptr_t)AS_INT(*p);
    }
    return NULL;
}

/* ================================================================
** ffi.open(path) → ptr | null
**   Tries dlopen(path) first. If it fails and the path has no
**   recognized shared-lib extension, retries with the platform
**   extension appended (.so on Linux, .dylib on macOS, .dll on Windows).
** ================================================================ */

static int has_shared_lib_ext(const char *path) {
    size_t len = strlen(path);
    if (len >= 3 && strcmp(path + len - 3, ".so") == 0) return 1;
    if (len >= 6 && strcmp(path + len - 6, ".dylib") == 0) return 1;
    if (len >= 4 && strcmp(path + len - 4, ".dll") == 0) return 1;
    return 0;
}

#if defined(__APPLE__)
  #define FIG_SHARED_EXT ".dylib"
#elif defined(_WIN32)
  #define FIG_SHARED_EXT ".dll"
#else
  #define FIG_SHARED_EXT ".so"
#endif

static FigValue ffi_open(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0, "ffi.open(path) expects a string");
        return fig_null();
    }

    const char *path = AS_STRING(args[0]);
    void *handle = dlopen(path, RTLD_LAZY);

    /* If dlopen failed and path has no shared-lib extension, retry with one */
    if (!handle && !has_shared_lib_ext(path)) {
        char buf[4096];
        snprintf(buf, sizeof(buf), "%s%s", path, FIG_SHARED_EXT);
        handle = dlopen(buf, RTLD_LAZY);
    }

    if (!handle) return fig_null();

    FfiData *d = ffi_data_new(FFI_TAG_LIB);
    d->as.handle = handle;

    FigObject *obj = fig_object_new();
    fig_object_set(obj, "__ffi_lib", fig_int((fig_Integer)(uintptr_t)handle));
    fig_object_set(obj, "__ffi_data", fig_int((fig_Integer)(uintptr_t)d));
    return fig_object(obj);
}

/* ================================================================
** ffi.close(lib) → null
** ================================================================ */
static FigValue ffi_close_lib(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.close(lib) expects a library handle");
        return fig_null();
    }
    if (IS_OBJECT(args[0])) {
        FigValue *h = fig_object_get(AS_OBJECT(args[0]), "__ffi_lib");
        if (h && IS_INT(*h)) {
            void *handle = (void *)(uintptr_t)AS_INT(*h);
            if (handle) dlclose(handle);
        }
    }
    return fig_null();
}

/* ================================================================
** ffi.func(lib, name, ret_type, [arg_types]) → callable
**
** The returned object, when called, invokes the C function.
** ================================================================ */

#define FFI_STACK_ARGS 8

/* This is the actual call handler, stored as a native fn */
static FigValue ffi_call_handler(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    FfiFunc *ff = (FfiFunc *)udata;
    if (!ff || !ff->sym) {
        fig_runtime_error(state, 0, "ffi: invalid function handle");
        return fig_null();
    }

    /* For variadic functions we need to rebuild the CIF each time */
    ffi_cif var_cif;
    int var_use_heap = 0;
    ffi_type *stack_types[FFI_STACK_ARGS];
    ffi_cif *cif_to_use = &ff->cif;
    ffi_type **all_types = ff->atypes;
    int total_args = argc;

    /* Lazy CIF preparation for non-variadic on first call */
    if (!ff->is_variadic && !ff->cif_ready) {
        ffi_status st = ffi_prep_cif(&ff->cif, FFI_DEFAULT_ABI,
                                     (unsigned int)ff->nargs, ff->rtype,
                                     ff->atypes ? ff->atypes : NULL);
        if (st != FFI_OK) {
            fig_runtime_error(state, 0, "ffi: failed to prepare CIF");
            return fig_null();
        }
        ff->cif_ready = 1;
    }

    if (ff->is_variadic) {
        total_args = argc;
        var_use_heap = total_args > FFI_STACK_ARGS;
        all_types = var_use_heap
            ? fig_alloc(sizeof(ffi_type *) * (total_args > 0 ? total_args : 1))
            : (ffi_type **)stack_types;

        /* Fixed args */
        for (int i = 0; i < ff->nargs && i < total_args; i++)
            all_types[i] = ff->atypes[i];

        /* Variadic args — infer types from FigC values */
        for (int i = ff->nargs; i < total_args; i++) {
            switch (fig_typeof(args[i])) {
                case VAL_INT:    all_types[i] = &ffi_type_sint64; break;
                case VAL_FLOAT:  all_types[i] = &ffi_type_double; break;
                case VAL_STRING: all_types[i] = &ffi_type_pointer; break;
                case VAL_BOOL:   all_types[i] = &ffi_type_sint32; break;
                default:         all_types[i] = &ffi_type_pointer; break;
            }
        }

        ffi_status st = ffi_prep_cif_var(&var_cif, FFI_DEFAULT_ABI,
                                         (unsigned int)ff->nargs,
                                         (unsigned int)total_args,
                                         ff->rtype, all_types);
        if (st != FFI_OK) {
            if (var_use_heap) fig_free(all_types);
            fig_runtime_error(state, 0, "ffi: failed to prepare variadic call");
            return fig_null();
        }
        cif_to_use = &var_cif;
    } else {
        if (argc < ff->nargs) {
            fig_runtime_error(state, 0,
                "ffi: function expects %d args, got %d", ff->nargs, argc);
            return fig_null();
        }
        total_args = ff->nargs;
    }

    /* Marshal arguments — stack-allocate for small arg counts */
    void  *stack_av[FFI_STACK_ARGS];
    int64_t stack_st[FFI_STACK_ARGS];
    int use_heap = total_args > FFI_STACK_ARGS;
    void **avalues = use_heap
        ? fig_alloc(sizeof(void *) * total_args)
        : (void **)stack_av;
    void *storage = use_heap
        ? fig_alloc(sizeof(int64_t) * total_args)
        : (void *)stack_st;

    for (int i = 0; i < total_args; i++) {
        void *slot = (char *)storage + (sizeof(int64_t) * i);
        avalues[i] = slot;

        FfiTypeKind kind;
        if (i < ff->nargs) {
            kind = ff->arg_kinds[i];
        } else {
            switch (fig_typeof(args[i])) {
                case VAL_INT:    kind = FFI_KIND_INT64;  break;
                case VAL_FLOAT:  kind = FFI_KIND_DOUBLE; break;
                case VAL_STRING: kind = FFI_KIND_PTR;    break;
                case VAL_BOOL:   kind = FFI_KIND_INT32;  break;
                default:         kind = FFI_KIND_PTR;    break;
            }
        }

        switch (kind) {
            case FFI_KIND_INT32: case FFI_KIND_UINT32: case FFI_KIND_BOOL: {
                int32_t val = 0;
                if (IS_INT(args[i])) val = (int32_t)AS_INT(args[i]);
                else if (IS_DOUBLE(args[i])) val = (int32_t)AS_DOUBLE(args[i]);
                else if (IS_BOOL(args[i])) val = AS_BOOL(args[i]);
                memcpy(slot, &val, sizeof(int32_t));
                break;
            }
            case FFI_KIND_INT64: case FFI_KIND_UINT64: case FFI_KIND_SIZE_T: {
                int64_t val = 0;
                if (IS_INT(args[i])) val = (int64_t)AS_INT(args[i]);
                else if (IS_DOUBLE(args[i])) val = (int64_t)AS_DOUBLE(args[i]);
                memcpy(slot, &val, sizeof(int64_t));
                break;
            }
            case FFI_KIND_INT16: case FFI_KIND_UINT16: {
                int16_t val = 0;
                if (IS_INT(args[i])) val = (int16_t)AS_INT(args[i]);
                memcpy(slot, &val, sizeof(int16_t));
                break;
            }
            case FFI_KIND_INT8: case FFI_KIND_UINT8: {
                int8_t val = 0;
                if (IS_INT(args[i])) val = (int8_t)AS_INT(args[i]);
                memcpy(slot, &val, sizeof(int8_t));
                break;
            }
            case FFI_KIND_FLOAT: {
                float val = 0.0f;
                if (IS_DOUBLE(args[i])) val = (float)AS_DOUBLE(args[i]);
                else if (IS_INT(args[i])) val = (float)AS_INT(args[i]);
                memcpy(slot, &val, sizeof(float));
                break;
            }
            case FFI_KIND_DOUBLE: {
                double val = 0.0;
                if (IS_DOUBLE(args[i])) val = AS_DOUBLE(args[i]);
                else if (IS_INT(args[i])) val = (double)AS_INT(args[i]);
                memcpy(slot, &val, sizeof(double));
                break;
            }
            case FFI_KIND_STRING: case FFI_KIND_PTR: default: {
                void *ptr = NULL;
                if (IS_STRING(args[i])) ptr = (void *)AS_STRING(args[i]);
                else if (!IS_NULL(args[i])) ptr = unwrap_pointer(args[i]);
                memcpy(slot, &ptr, sizeof(void *));
                break;
            }
        }
    }

    /* Call the function */
    union {
        int64_t   i64;
        int32_t   i32;
        double    d;
        float     f;
        void     *p;
        char     *s;
    } rval;
    memset(&rval, 0, sizeof(rval));

    ffi_call(cif_to_use, FFI_FN(ff->sym), &rval, avalues);

    /* Convert return value */
    FigValue result;
    switch (ff->ret_kind) {
        case FFI_KIND_VOID:
            result = fig_null();
            break;
        case FFI_KIND_INT32: case FFI_KIND_UINT32: case FFI_KIND_BOOL:
            result = fig_int((fig_Integer)rval.i32);
            break;
        case FFI_KIND_INT64: case FFI_KIND_UINT64: case FFI_KIND_SIZE_T:
            result = fig_int((fig_Integer)rval.i64);
            break;
        case FFI_KIND_INT16: case FFI_KIND_UINT16:
            result = fig_int((fig_Integer)(int16_t)rval.i32);
            break;
        case FFI_KIND_INT8: case FFI_KIND_UINT8:
            result = fig_int((fig_Integer)(int8_t)rval.i32);
            break;
        case FFI_KIND_FLOAT:
            result = fig_float((fig_Number)rval.f);
            break;
        case FFI_KIND_DOUBLE:
            result = fig_float((fig_Number)rval.d);
            break;
        case FFI_KIND_STRING:
            result = rval.s ? fig_string(rval.s) : fig_null();
            break;
        case FFI_KIND_PTR: default:
            result = rval.p ? wrap_pointer_light(rval.p) : fig_null();
            break;
    }

    /* Cleanup */
    if (use_heap) {
        fig_free(avalues);
        fig_free(storage);
    }
    if (ff->is_variadic && var_use_heap)
        fig_free(all_types);

    return result;
}

static FigValue ffi_func(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    /* ffi.func(lib, name, ret_type, [arg_types]) */
    if (argc < 3 || !IS_OBJECT(args[0]) ||
        !IS_STRING(args[1]) || !IS_STRING(args[2])) {
        fig_runtime_error(state, 0,
            "ffi.func(lib, name, ret_type, [arg_types])");
        return fig_null();
    }

    /* Get library handle */
    FigValue *libh = fig_object_get(AS_OBJECT(args[0]), "__ffi_lib");
    if (!libh || !IS_INT(*libh)) {
        fig_runtime_error(state, 0, "ffi.func: first arg is not a library");
        return fig_null();
    }
    void *handle = (void *)(uintptr_t)AS_INT(*libh);

    /* Lookup symbol */
    const char *sym_name = AS_STRING(args[1]);
    void *sym = dlsym(handle, sym_name);
    if (!sym) {
        fig_runtime_error(state, 0,
            "ffi.func: symbol '%s' not found: %s", sym_name, dlerror());
        return fig_null();
    }

    /* Return type */
    const char *rtype_name = AS_STRING(args[2]);
    const FfiTypeEntry *rentry = ffi_lookup_type(rtype_name);
    if (!rentry) {
        fig_runtime_error(state, 0,
            "ffi.func: unknown return type '%s'", rtype_name);
        return fig_null();
    }
    ffi_type *rtype = rentry->type;
    FfiTypeKind ret_kind = rentry->kind;

    /* Argument types */
    int nargs = 0;
    int is_variadic = 0;
    ffi_type **atypes = NULL;
    FfiTypeKind *arg_kinds = NULL;

    if (argc >= 4 && IS_LIST(args[3])) {
        FigList *type_list = AS_LIST(args[3]);
        nargs = type_list->count;

        /* Check if last arg is "..." (variadic) */
        if (nargs > 0 && IS_STRING(type_list->items[nargs - 1]) &&
            strcmp(AS_STRING(type_list->items[nargs - 1]), "...") == 0) {
            is_variadic = 1;
            nargs--; /* don't include "..." in fixed args */
        }

        atypes = fig_alloc(sizeof(ffi_type *) * (nargs > 0 ? nargs : 1));
        arg_kinds = fig_alloc(sizeof(FfiTypeKind) * (nargs > 0 ? nargs : 1));

        for (int i = 0; i < nargs; i++) {
            if (!IS_STRING(type_list->items[i])) {
                fig_runtime_error(state, 0,
                    "ffi.func: arg type %d must be a string", i);
                fig_free(atypes);
                fig_free(arg_kinds);
                return fig_null();
            }
            const char *tname = AS_STRING(type_list->items[i]);
            const FfiTypeEntry *entry = ffi_lookup_type(tname);
            if (!entry) {
                fig_runtime_error(state, 0,
                    "ffi.func: unknown arg type '%s'", tname);
                fig_free(atypes);
                fig_free(arg_kinds);
                return fig_null();
            }
            atypes[i] = entry->type;
            arg_kinds[i] = entry->kind;
        }
    }

    /* Prepare CIF lazily on first call (for non-variadic) */
    FfiFunc *ff = fig_alloc(sizeof(FfiFunc));
    memset(ff, 0, sizeof(FfiFunc));
    ff->sym = sym;
    ff->rtype = rtype;
    ff->atypes = atypes;
    ff->nargs = nargs;
    ff->is_variadic = is_variadic;
    ff->cif_ready = 0;
    ff->ret_kind = ret_kind;
    ff->arg_kinds = arg_kinds;

    return fig_native_fn(sym_name, ffi_call_handler, ff);
}

/* ================================================================
** Memory operations
** ================================================================ */

/* ffi.alloc(size) → ptr */
static FigValue ffi_alloc(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_INT(args[0])) {
        fig_runtime_error(state, 0, "ffi.alloc(size) expects an integer");
        return fig_null();
    }
    size_t size = (size_t)AS_INT(args[0]);
    void *ptr = calloc(1, size);
    if (!ptr) return fig_null();
    return wrap_pointer_light(ptr);
}

/* ffi.free(ptr) → null */
static FigValue ffi_free_ptr(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_null();
    void *ptr = unwrap_pointer(args[0]);
    if (ptr) free(ptr);
    return fig_null();
}

/* ffi.offset(ptr, bytes) → ptr */
static FigValue ffi_offset(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !IS_INT(args[1])) {
        fig_runtime_error(state, 0, "ffi.offset(ptr, bytes) expects ptr and int");
        return fig_null();
    }
    void *base = unwrap_pointer(args[0]);
    if (!base) return fig_null();
    return wrap_pointer_light((char *)base + AS_INT(args[1]));
}

/* ================================================================
** Read/Write operations
** ================================================================ */

/* ffi.write_int(ptr, value) → null */
static FigValue ffi_write_int(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "ffi.write_int(ptr, value)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.write_int: null pointer"); return fig_null(); }
    int32_t val = 0;
    if (IS_INT(args[1])) val = (int32_t)AS_INT(args[1]);
    else if (IS_DOUBLE(args[1])) val = (int32_t)AS_DOUBLE(args[1]);
    memcpy(ptr, &val, sizeof(int32_t));
    return fig_null();
}

/* ffi.read_int(ptr) → int */
static FigValue ffi_read_int(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.read_int(ptr)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.read_int: null pointer"); return fig_null(); }
    int32_t val;
    memcpy(&val, ptr, sizeof(int32_t));
    return fig_int((fig_Integer)val);
}

/* ffi.write_long(ptr, value) → null */
static FigValue ffi_write_long(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "ffi.write_long(ptr, value)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.write_long: null pointer"); return fig_null(); }
    int64_t val = 0;
    if (IS_INT(args[1])) val = (int64_t)AS_INT(args[1]);
    else if (IS_DOUBLE(args[1])) val = (int64_t)AS_DOUBLE(args[1]);
    memcpy(ptr, &val, sizeof(int64_t));
    return fig_null();
}

/* ffi.read_long(ptr) → int */
static FigValue ffi_read_long(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.read_long(ptr)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.read_long: null pointer"); return fig_null(); }
    int64_t val;
    memcpy(&val, ptr, sizeof(int64_t));
    return fig_int((fig_Integer)val);
}

/* ffi.write_double(ptr, value) → null */
static FigValue ffi_write_double(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "ffi.write_double(ptr, value)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.write_double: null pointer"); return fig_null(); }
    double val = 0.0;
    if (IS_DOUBLE(args[1])) val = AS_DOUBLE(args[1]);
    else if (IS_INT(args[1])) val = (double)AS_INT(args[1]);
    memcpy(ptr, &val, sizeof(double));
    return fig_null();
}

/* ffi.read_double(ptr) → float */
static FigValue ffi_read_double(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.read_double(ptr)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.read_double: null pointer"); return fig_null(); }
    double val;
    memcpy(&val, ptr, sizeof(double));
    return fig_float((fig_Number)val);
}

/* ffi.write_float(ptr, value) → null */
static FigValue ffi_write_float(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "ffi.write_float(ptr, value)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.write_float: null pointer"); return fig_null(); }
    float val = 0.0f;
    if (IS_DOUBLE(args[1])) val = (float)AS_DOUBLE(args[1]);
    else if (IS_INT(args[1])) val = (float)AS_INT(args[1]);
    memcpy(ptr, &val, sizeof(float));
    return fig_null();
}

/* ffi.read_float(ptr) → float */
static FigValue ffi_read_float(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.read_float(ptr)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.read_float: null pointer"); return fig_null(); }
    float val;
    memcpy(&val, ptr, sizeof(float));
    return fig_float((fig_Number)val);
}

/* ffi.write_byte(ptr, value) → null */
static FigValue ffi_write_byte(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "ffi.write_byte(ptr, value)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.write_byte: null pointer"); return fig_null(); }
    uint8_t val = 0;
    if (IS_INT(args[1])) val = (uint8_t)AS_INT(args[1]);
    memcpy(ptr, &val, sizeof(uint8_t));
    return fig_null();
}

/* ffi.read_byte(ptr) → int */
static FigValue ffi_read_byte(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.read_byte(ptr)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.read_byte: null pointer"); return fig_null(); }
    uint8_t val;
    memcpy(&val, ptr, sizeof(uint8_t));
    return fig_int((fig_Integer)val);
}

/* ffi.write_string(ptr, str) → null   (copies string to buffer) */
static FigValue ffi_write_string(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !IS_STRING(args[1])) {
        fig_runtime_error(state, 0, "ffi.write_string(ptr, str)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.write_string: null pointer"); return fig_null(); }
    size_t len = strlen(AS_STRING(args[1]));
    memcpy(ptr, AS_STRING(args[1]), len + 1);
    return fig_null();
}

/* ffi.read_string(ptr) → string */
static FigValue ffi_read_string(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.read_string(ptr)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) return fig_null();
    return fig_string((const char *)ptr);
}

/* ffi.write_ptr(ptr, target_ptr) → null   (writes a pointer value at address) */
static FigValue ffi_write_ptr(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "ffi.write_ptr(ptr, target_ptr)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) { fig_runtime_error(state, 0, "ffi.write_ptr: null pointer"); return fig_null(); }
    void *target = unwrap_pointer(args[1]);
    memcpy(ptr, &target, sizeof(void *));
    return fig_null();
}

/* ffi.read_ptr(ptr) → ptr */
static FigValue ffi_read_ptr(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.read_ptr(ptr)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) return fig_null();
    void *val;
    memcpy(&val, ptr, sizeof(void *));
    return wrap_pointer_light(val);
}

/* ================================================================
** Array operations
** ================================================================ */

/* ffi.int_array(list) → ptr */
static FigValue ffi_int_array(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_LIST(args[0])) {
        fig_runtime_error(state, 0, "ffi.int_array(list) expects a list");
        return fig_null();
    }
    FigList *list = AS_LIST(args[0]);
    int32_t *arr = (int32_t *)calloc((size_t)list->count, sizeof(int32_t));
    if (!arr) return fig_null();
    for (int i = 0; i < list->count; i++) {
        if (IS_INT(list->items[i]))
            arr[i] = (int32_t)AS_INT(list->items[i]);
        else if (IS_DOUBLE(list->items[i]))
            arr[i] = (int32_t)AS_DOUBLE(list->items[i]);
    }
    return wrap_pointer_light(arr);
}

/* ffi.double_array(list) → ptr */
static FigValue ffi_double_array(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_LIST(args[0])) {
        fig_runtime_error(state, 0, "ffi.double_array(list) expects a list");
        return fig_null();
    }
    FigList *list = AS_LIST(args[0]);
    double *arr = (double *)calloc((size_t)list->count, sizeof(double));
    if (!arr) return fig_null();
    for (int i = 0; i < list->count; i++) {
        if (IS_DOUBLE(list->items[i]))
            arr[i] = AS_DOUBLE(list->items[i]);
        else if (IS_INT(list->items[i]))
            arr[i] = (double)AS_INT(list->items[i]);
    }
    return wrap_pointer_light(arr);
}

/* ffi.float_array(list) → ptr */
static FigValue ffi_float_array(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_LIST(args[0])) {
        fig_runtime_error(state, 0, "ffi.float_array(list) expects a list");
        return fig_null();
    }
    FigList *list = AS_LIST(args[0]);
    float *arr = (float *)calloc((size_t)list->count, sizeof(float));
    if (!arr) return fig_null();
    for (int i = 0; i < list->count; i++) {
        if (IS_DOUBLE(list->items[i]))
            arr[i] = (float)AS_DOUBLE(list->items[i]);
        else if (IS_INT(list->items[i]))
            arr[i] = (float)AS_INT(list->items[i]);
    }
    return wrap_pointer_light(arr);
}

/* ffi.to_list(ptr, type, count) → list */
static FigValue ffi_to_list(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || !IS_STRING(args[1]) || !IS_INT(args[2])) {
        fig_runtime_error(state, 0, "ffi.to_list(ptr, type, count)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) return fig_null();
    const char *type = AS_STRING(args[1]);
    int count = (int)AS_INT(args[2]);

    FigList *list = fig_list_new();
    for (int i = 0; i < count; i++) {
        if (strcmp(type, "int") == 0) {
            int32_t val;
            memcpy(&val, (char *)ptr + i * (int)sizeof(int32_t), sizeof(int32_t));
            fig_list_push(list, fig_int((fig_Integer)val));
        } else if (strcmp(type, "long") == 0) {
            int64_t val;
            memcpy(&val, (char *)ptr + i * (int)sizeof(int64_t), sizeof(int64_t));
            fig_list_push(list, fig_int((fig_Integer)val));
        } else if (strcmp(type, "double") == 0) {
            double val;
            memcpy(&val, (char *)ptr + i * (int)sizeof(double), sizeof(double));
            fig_list_push(list, fig_float((fig_Number)val));
        } else if (strcmp(type, "float") == 0) {
            float val;
            memcpy(&val, (char *)ptr + i * (int)sizeof(float), sizeof(float));
            fig_list_push(list, fig_float((fig_Number)val));
        } else if (strcmp(type, "byte") == 0 || strcmp(type, "uchar") == 0) {
            uint8_t val;
            memcpy(&val, (char *)ptr + i * (int)sizeof(uint8_t), sizeof(uint8_t));
            fig_list_push(list, fig_int((fig_Integer)val));
        } else if (strcmp(type, "string") == 0) {
            char *val;
            memcpy(&val, (char *)ptr + i * (int)sizeof(char *), sizeof(char *));
            fig_list_push(list, val ? fig_string(val) : fig_null());
        } else if (strcmp(type, "ptr") == 0) {
            void *val;
            memcpy(&val, (char *)ptr + i * (int)sizeof(void *), sizeof(void *));
            fig_list_push(list, val ? wrap_pointer_light(val) : fig_null());
        } else {
            fig_runtime_error(state, 0, "ffi.to_list: unknown type '%s'", type);
            return fig_null();
        }
    }
    return fig_list(list);
}

/* ================================================================
** C Struct support
** ================================================================ */

typedef struct {
    char  *name;
    char  *type_name;
    size_t offset;
    size_t size;
} FfiStructField;

typedef struct {
    char           *name;
    FfiStructField *fields;
    int             field_count;
    size_t          total_size;
    size_t          alignment;
} FfiStructDef;

/* Struct instance wrapper */
typedef struct {
    FfiStructDef *def;
    void         *data;    /* raw memory for the struct */
} FfiStructInst;

/* Access a field of a struct instance */
static FigValue ffi_struct_get_field(FigValue *args, int argc,
                                    struct FigState *state, void *udata) {
    (void)argc;
    FfiStructInst *inst = (FfiStructInst *)udata;
    if (!inst || !inst->data || !args || argc < 1 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0, "ffi struct: get(field_name)");
        return fig_null();
    }
    const char *field_name = AS_STRING(args[0]);
    FfiStructDef *def = inst->def;

    for (int i = 0; i < def->field_count; i++) {
        if (strcmp(def->fields[i].name, field_name) == 0) {
            void *fptr = (char *)inst->data + def->fields[i].offset;
            const char *ft = def->fields[i].type_name;
            if (strcmp(ft, "int") == 0) {
                int32_t v; memcpy(&v, fptr, sizeof(int32_t));
                return fig_int((fig_Integer)v);
            } else if (strcmp(ft, "long") == 0) {
                int64_t v; memcpy(&v, fptr, sizeof(int64_t));
                return fig_int((fig_Integer)v);
            } else if (strcmp(ft, "double") == 0) {
                double v; memcpy(&v, fptr, sizeof(double));
                return fig_float((fig_Number)v);
            } else if (strcmp(ft, "float") == 0) {
                float v; memcpy(&v, fptr, sizeof(float));
                return fig_float((fig_Number)v);
            } else if (strcmp(ft, "string") == 0 || strcmp(ft, "ptr") == 0) {
                void *v; memcpy(&v, fptr, sizeof(void *));
                if (strcmp(ft, "string") == 0)
                    return v ? fig_string((const char *)v) : fig_null();
                return v ? wrap_pointer_light(v) : fig_null();
            } else if (strcmp(ft, "char") == 0 || strcmp(ft, "uchar") == 0 ||
                       strcmp(ft, "byte") == 0) {
                uint8_t v; memcpy(&v, fptr, sizeof(uint8_t));
                return fig_int((fig_Integer)v);
            } else if (strcmp(ft, "short") == 0 || strcmp(ft, "ushort") == 0) {
                int16_t v; memcpy(&v, fptr, sizeof(int16_t));
                return fig_int((fig_Integer)v);
            }
            return fig_null();
        }
    }
    fig_runtime_error(state, 0, "ffi struct: unknown field '%s'", field_name);
    return fig_null();
}

/* Set a field of a struct instance */
static FigValue ffi_struct_set_field(FigValue *args, int argc,
                                    struct FigState *state, void *udata) {
    FfiStructInst *inst = (FfiStructInst *)udata;
    if (!inst || !inst->data || argc < 2 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0, "ffi struct: set(field_name, value)");
        return fig_null();
    }
    const char *field_name = AS_STRING(args[0]);
    FfiStructDef *def = inst->def;

    for (int i = 0; i < def->field_count; i++) {
        if (strcmp(def->fields[i].name, field_name) == 0) {
            void *fptr = (char *)inst->data + def->fields[i].offset;
            const char *ft = def->fields[i].type_name;
            if (strcmp(ft, "int") == 0) {
                int32_t v = 0;
                if (IS_INT(args[1])) v = (int32_t)AS_INT(args[1]);
                else if (IS_DOUBLE(args[1])) v = (int32_t)AS_DOUBLE(args[1]);
                memcpy(fptr, &v, sizeof(int32_t));
            } else if (strcmp(ft, "long") == 0) {
                int64_t v = 0;
                if (IS_INT(args[1])) v = (int64_t)AS_INT(args[1]);
                memcpy(fptr, &v, sizeof(int64_t));
            } else if (strcmp(ft, "double") == 0) {
                double v = 0.0;
                if (IS_DOUBLE(args[1])) v = AS_DOUBLE(args[1]);
                else if (IS_INT(args[1])) v = (double)AS_INT(args[1]);
                memcpy(fptr, &v, sizeof(double));
            } else if (strcmp(ft, "float") == 0) {
                float v = 0.0f;
                if (IS_DOUBLE(args[1])) v = (float)AS_DOUBLE(args[1]);
                else if (IS_INT(args[1])) v = (float)AS_INT(args[1]);
                memcpy(fptr, &v, sizeof(float));
            } else if (strcmp(ft, "string") == 0) {
                /* Store pointer to the string (user must keep it alive) */
                const char *s = NULL;
                if (IS_STRING(args[1])) s = AS_STRING(args[1]);
                memcpy(fptr, &s, sizeof(void *));
            } else if (strcmp(ft, "ptr") == 0) {
                void *p = unwrap_pointer(args[1]);
                memcpy(fptr, &p, sizeof(void *));
            } else if (strcmp(ft, "char") == 0 || strcmp(ft, "uchar") == 0 ||
                       strcmp(ft, "byte") == 0) {
                uint8_t v = 0;
                if (IS_INT(args[1])) v = (uint8_t)AS_INT(args[1]);
                memcpy(fptr, &v, sizeof(uint8_t));
            } else if (strcmp(ft, "short") == 0 || strcmp(ft, "ushort") == 0) {
                int16_t v = 0;
                if (IS_INT(args[1])) v = (int16_t)AS_INT(args[1]);
                memcpy(fptr, &v, sizeof(int16_t));
            }
            return fig_null();
        }
    }
    fig_runtime_error(state, 0, "ffi struct: unknown field '%s'", field_name);
    return fig_null();
}

/* ffi.struct_new — constructor for struct instances */
static FigValue ffi_struct_new(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    FfiStructDef *def = (FfiStructDef *)udata;
    if (!def) {
        fig_runtime_error(state, 0, "ffi.struct: invalid struct definition");
        return fig_null();
    }

    FfiStructInst *inst = fig_alloc(sizeof(FfiStructInst));
    inst->def = def;
    inst->data = calloc(1, def->total_size);

    /* Set initial values from args */
    for (int i = 0; i < argc && i < def->field_count; i++) {
        void *fptr = (char *)inst->data + def->fields[i].offset;
        const char *ft = def->fields[i].type_name;
        if (strcmp(ft, "int") == 0) {
            int32_t v = 0;
            if (IS_INT(args[i])) v = (int32_t)AS_INT(args[i]);
            else if (IS_DOUBLE(args[i])) v = (int32_t)AS_DOUBLE(args[i]);
            memcpy(fptr, &v, sizeof(int32_t));
        } else if (strcmp(ft, "long") == 0) {
            int64_t v = 0;
            if (IS_INT(args[i])) v = (int64_t)AS_INT(args[i]);
            memcpy(fptr, &v, sizeof(int64_t));
        } else if (strcmp(ft, "double") == 0) {
            double v = 0.0;
            if (IS_DOUBLE(args[i])) v = AS_DOUBLE(args[i]);
            else if (IS_INT(args[i])) v = (double)AS_INT(args[i]);
            memcpy(fptr, &v, sizeof(double));
        } else if (strcmp(ft, "float") == 0) {
            float v = 0.0f;
            if (IS_DOUBLE(args[i])) v = (float)AS_DOUBLE(args[i]);
            else if (IS_INT(args[i])) v = (float)AS_INT(args[i]);
            memcpy(fptr, &v, sizeof(float));
        } else if (strcmp(ft, "string") == 0) {
            const char *s = NULL;
            if (IS_STRING(args[i])) s = AS_STRING(args[i]);
            memcpy(fptr, &s, sizeof(void *));
        } else if (strcmp(ft, "ptr") == 0) {
            void *p = unwrap_pointer(args[i]);
            memcpy(fptr, &p, sizeof(void *));
        } else if (strcmp(ft, "char") == 0 || strcmp(ft, "uchar") == 0 ||
                   strcmp(ft, "byte") == 0) {
            uint8_t v = 0;
            if (IS_INT(args[i])) v = (uint8_t)AS_INT(args[i]);
            memcpy(fptr, &v, sizeof(uint8_t));
        } else if (strcmp(ft, "short") == 0 || strcmp(ft, "ushort") == 0) {
            int16_t v = 0;
            if (IS_INT(args[i])) v = (int16_t)AS_INT(args[i]);
            memcpy(fptr, &v, sizeof(int16_t));
        }
    }

    /* Build an object that has: get(field), set(field, val), ptr,
       and direct field access via named getters */
    FigObject *obj = fig_object_new();
    fig_object_set(obj, "__ffi_ptr", fig_int((fig_Integer)(uintptr_t)inst->data));
    fig_object_set(obj, "__ffi_struct_inst",
                   fig_int((fig_Integer)(uintptr_t)inst));
    fig_object_set(obj, "get",
                   fig_native_fn("struct.get", ffi_struct_get_field, inst));
    fig_object_set(obj, "set",
                   fig_native_fn("struct.set", ffi_struct_set_field, inst));
    fig_object_set(obj, "ptr", wrap_pointer_light(inst->data));

    /* Set initial field values as direct properties for reading */
    for (int i = 0; i < def->field_count; i++) {
        void *fptr = (char *)inst->data + def->fields[i].offset;
        const char *ft = def->fields[i].type_name;
        const char *fn = def->fields[i].name;
        if (strcmp(ft, "int") == 0) {
            int32_t v; memcpy(&v, fptr, sizeof(int32_t));
            fig_object_set(obj, fn, fig_int((fig_Integer)v));
        } else if (strcmp(ft, "long") == 0) {
            int64_t v; memcpy(&v, fptr, sizeof(int64_t));
            fig_object_set(obj, fn, fig_int((fig_Integer)v));
        } else if (strcmp(ft, "double") == 0) {
            double v; memcpy(&v, fptr, sizeof(double));
            fig_object_set(obj, fn, fig_float((fig_Number)v));
        } else if (strcmp(ft, "float") == 0) {
            float v; memcpy(&v, fptr, sizeof(float));
            fig_object_set(obj, fn, fig_float((fig_Number)v));
        } else if (strcmp(ft, "string") == 0) {
            char *v; memcpy(&v, fptr, sizeof(void *));
            fig_object_set(obj, fn, v ? fig_string(v) : fig_null());
        } else if (strcmp(ft, "ptr") == 0) {
            void *v; memcpy(&v, fptr, sizeof(void *));
            fig_object_set(obj, fn, v ? wrap_pointer_light(v) : fig_null());
        } else {
            fig_object_set(obj, fn, fig_int(0));
        }
    }

    return fig_object(obj);
}

/* ffi.struct({field: type, ...}) → struct definition object */
static FigValue ffi_struct_def(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_OBJECT(args[0])) {
        fig_runtime_error(state, 0, "ffi.struct({field: type, ...})");
        return fig_null();
    }
    FigObject *schema = AS_OBJECT(args[0]);

    FfiStructDef *def = fig_alloc(sizeof(FfiStructDef));
    def->name = fig_strdup("ffi_struct");
    def->field_count = schema->count;
    def->fields = fig_alloc(sizeof(FfiStructField) * schema->count);

    /* Calculate offsets with alignment */
    size_t offset = 0;
    size_t max_align = 1;

    for (int i = 0; i < schema->count; i++) {
        if (!IS_STRING(schema->values[i])) {
            fig_runtime_error(state, 0,
                "ffi.struct: field '%s' type must be a string", schema->keys[i]);
            fig_free(def->fields);
            fig_free(def->name);
            fig_free(def);
            return fig_null();
        }
        const char *type_name = AS_STRING(schema->values[i]);
        size_t size = ffi_sizeof_type(type_name);
        if (size == 0) {
            fig_runtime_error(state, 0,
                "ffi.struct: unknown type '%s'", type_name);
            fig_free(def->fields);
            fig_free(def->name);
            fig_free(def);
            return fig_null();
        }

        /* Align */
        size_t align = size;
        if (align > sizeof(void *)) align = sizeof(void *);
        if (offset % align != 0)
            offset += align - (offset % align);
        if (align > max_align) max_align = align;

        def->fields[i].name = fig_strdup(schema->keys[i]);
        def->fields[i].type_name = fig_strdup(type_name);
        def->fields[i].offset = offset;
        def->fields[i].size = size;

        offset += size;
    }

    /* Pad to alignment */
    if (offset % max_align != 0)
        offset += max_align - (offset % max_align);

    def->total_size = offset;
    def->alignment = max_align;

    /* Return a struct definition object */
    FigObject *obj = fig_object_new();
    fig_object_set(obj, "new",
                   fig_native_fn("struct.new", ffi_struct_new, def));
    fig_object_set(obj, "size", fig_int((fig_Integer)def->total_size));
    fig_object_set(obj, "alignment", fig_int((fig_Integer)def->alignment));

    return fig_object(obj);
}

/* ================================================================
** Callbacks — pass FigC functions to C code
** ================================================================ */

/* Global callback registry for finding FigC fn from closure context */
#define FFI_MAX_CALLBACKS 64

typedef struct {
    FigFunction *fn;
    FigState    *state;
    int          nargs;
    ffi_type   **arg_types;
    char       **arg_type_names;
} FfiCallbackCtx;

/* The trampoline called by C — invokes the FigC function */
static void ffi_callback_trampoline(ffi_cif *cif, void *ret,
                                    void **args, void *userdata) {
    (void)cif;
    FfiCallbackCtx *ctx = (FfiCallbackCtx *)userdata;
    if (!ctx || !ctx->fn || !ctx->state) return;

    /* Convert C args to FigC values */
    FigValue *fig_args = fig_alloc(sizeof(FigValue) * (ctx->nargs > 0 ? ctx->nargs : 1));
    for (int i = 0; i < ctx->nargs; i++) {
        ffi_type *t = ctx->arg_types[i];
        if (t == &ffi_type_sint32 || t == &ffi_type_uint32) {
            int32_t v; memcpy(&v, args[i], sizeof(int32_t));
            fig_args[i] = fig_int((fig_Integer)v);
        } else if (t == &ffi_type_sint64 || t == &ffi_type_uint64) {
            int64_t v; memcpy(&v, args[i], sizeof(int64_t));
            fig_args[i] = fig_int((fig_Integer)v);
        } else if (t == &ffi_type_double) {
            double v; memcpy(&v, args[i], sizeof(double));
            fig_args[i] = fig_float((fig_Number)v);
        } else if (t == &ffi_type_float) {
            float v; memcpy(&v, args[i], sizeof(float));
            fig_args[i] = fig_float((fig_Number)v);
        } else if (t == &ffi_type_pointer) {
            void *v; memcpy(&v, args[i], sizeof(void *));
            fig_args[i] = v ? wrap_pointer_light(v) : fig_null();
        } else {
            fig_args[i] = fig_null();
        }
    }

    /* Call the FigC function */
    FigValue result = fig_call_function_args(ctx->fn, fig_args, ctx->nargs,
                                              0, ctx->state);

    /* Convert result back to C */
    ffi_type *rtype = cif->rtype;
    if (rtype == &ffi_type_sint32 || rtype == &ffi_type_uint32) {
        int32_t v = 0;
        if (IS_INT(result)) v = (int32_t)AS_INT(result);
        else if (IS_DOUBLE(result)) v = (int32_t)AS_DOUBLE(result);
        memcpy(ret, &v, sizeof(int32_t));
    } else if (rtype == &ffi_type_sint64 || rtype == &ffi_type_uint64) {
        int64_t v = 0;
        if (IS_INT(result)) v = (int64_t)AS_INT(result);
        memcpy(ret, &v, sizeof(int64_t));
    } else if (rtype == &ffi_type_double) {
        double v = 0.0;
        if (IS_DOUBLE(result)) v = AS_DOUBLE(result);
        else if (IS_INT(result)) v = (double)AS_INT(result);
        memcpy(ret, &v, sizeof(double));
    } else if (rtype == &ffi_type_float) {
        float v = 0.0f;
        if (IS_DOUBLE(result)) v = (float)AS_DOUBLE(result);
        memcpy(ret, &v, sizeof(float));
    } else if (rtype == &ffi_type_pointer) {
        void *v = unwrap_pointer(result);
        memcpy(ret, &v, sizeof(void *));
    }

    fig_value_free(&result);
    fig_free(fig_args);
}

/* ffi.callback(ret_type, [arg_types], fn) → ptr */
static FigValue ffi_callback(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || !IS_STRING(args[0]) ||
        !IS_LIST(args[1]) || !IS_FUNCTION(args[2])) {
        fig_runtime_error(state, 0,
            "ffi.callback(ret_type, [arg_types], fn)");
        return fig_null();
    }

    const char *rtype_name = AS_STRING(args[0]);
    ffi_type *rtype = ffi_type_from_string(rtype_name);
    if (!rtype) {
        fig_runtime_error(state, 0,
            "ffi.callback: unknown return type '%s'", rtype_name);
        return fig_null();
    }

    FigList *type_list = AS_LIST(args[1]);
    int nargs = type_list->count;
    ffi_type **atypes = fig_alloc(sizeof(ffi_type *) * (nargs > 0 ? nargs : 1));
    char **atype_names = fig_alloc(sizeof(char *) * (nargs > 0 ? nargs : 1));

    for (int i = 0; i < nargs; i++) {
        if (!IS_STRING(type_list->items[i])) {
            fig_runtime_error(state, 0,
                "ffi.callback: arg type %d must be a string", i);
            fig_free(atypes);
            fig_free(atype_names);
            return fig_null();
        }
        atypes[i] = ffi_type_from_string(AS_STRING(type_list->items[i]));
        if (!atypes[i]) {
            fig_runtime_error(state, 0,
                "ffi.callback: unknown arg type '%s'",
                AS_STRING(type_list->items[i]));
            fig_free(atypes);
            fig_free(atype_names);
            return fig_null();
        }
        atype_names[i] = fig_strdup(AS_STRING(type_list->items[i]));
    }

    /* Create closure */
    FfiCallbackCtx *ctx = fig_alloc(sizeof(FfiCallbackCtx));
    /* Deep-copy the function so it survives after args are freed */
    FigValue fn_copy = fig_value_copy(args[2]);
    ctx->fn = AS_FUNCTION(fn_copy);
    ctx->state = state;
    ctx->nargs = nargs;
    ctx->arg_types = atypes;
    ctx->arg_type_names = atype_names;

    void *code;
    ffi_closure *closure = ffi_closure_alloc(sizeof(ffi_closure), &code);
    if (!closure) {
        fig_runtime_error(state, 0, "ffi.callback: failed to allocate closure");
        fig_free(ctx);
        fig_free(atypes);
        fig_free(atype_names);
        return fig_null();
    }

    ffi_cif *cif = fig_alloc(sizeof(ffi_cif));
    ffi_status st = ffi_prep_cif(cif, FFI_DEFAULT_ABI,
                                 (unsigned int)nargs, rtype, atypes);
    if (st != FFI_OK) {
        fig_runtime_error(state, 0, "ffi.callback: failed to prepare CIF");
        ffi_closure_free(closure);
        fig_free(cif);
        fig_free(ctx);
        fig_free(atypes);
        fig_free(atype_names);
        return fig_null();
    }

    st = ffi_prep_closure_loc(closure, cif, ffi_callback_trampoline, ctx, code);
    if (st != FFI_OK) {
        fig_runtime_error(state, 0, "ffi.callback: failed to prepare closure");
        ffi_closure_free(closure);
        fig_free(cif);
        fig_free(ctx);
        fig_free(atypes);
        fig_free(atype_names);
        return fig_null();
    }

    /* Wrap in object so we can free_callback later */
    FigObject *obj = fig_object_new();
    fig_object_set(obj, "__ffi_ptr", fig_int((fig_Integer)(uintptr_t)code));
    fig_object_set(obj, "__ffi_closure",
                   fig_int((fig_Integer)(uintptr_t)closure));
    fig_object_set(obj, "__ffi_cb_ctx",
                   fig_int((fig_Integer)(uintptr_t)ctx));
    fig_object_set(obj, "__ffi_cb_cif",
                   fig_int((fig_Integer)(uintptr_t)cif));
    return fig_object(obj);
}

/* ffi.free_callback(cb) → null */
static FigValue ffi_free_callback(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1 || !IS_OBJECT(args[0])) return fig_null();
    FigObject *obj = AS_OBJECT(args[0]);

    FigValue *closure_v = fig_object_get(obj, "__ffi_closure");
    if (closure_v && IS_INT(*closure_v)) {
        ffi_closure *closure = (ffi_closure *)(uintptr_t)AS_INT(*closure_v);
        if (closure) ffi_closure_free(closure);
    }

    FigValue *ctx_v = fig_object_get(obj, "__ffi_cb_ctx");
    if (ctx_v && IS_INT(*ctx_v)) {
        FfiCallbackCtx *ctx = (FfiCallbackCtx *)(uintptr_t)AS_INT(*ctx_v);
        if (ctx) {
            /* Free the deep-copied function */
            if (ctx->fn) {
                FigValue fn_val = fig_function(ctx->fn);
                fig_value_free(&fn_val);
            }
            for (int i = 0; i < ctx->nargs; i++)
                fig_free(ctx->arg_type_names[i]);
            fig_free(ctx->arg_type_names);
            fig_free(ctx->arg_types);
            fig_free(ctx);
        }
    }

    FigValue *cif_v = fig_object_get(obj, "__ffi_cb_cif");
    if (cif_v && IS_INT(*cif_v)) {
        ffi_cif *cif = (ffi_cif *)(uintptr_t)AS_INT(*cif_v);
        if (cif) fig_free(cif);
    }

    return fig_null();
}

/* ================================================================
** Utility functions
** ================================================================ */

/* ffi.sizeof_type(type_name) → int */
static FigValue ffi_sizeof_fn(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0, "ffi.sizeof_type(type_name)");
        return fig_null();
    }
    size_t sz = ffi_sizeof_type(AS_STRING(args[0]));
    if (sz == 0) {
        fig_runtime_error(state, 0,
            "ffi.sizeof_type: unknown type '%s'", AS_STRING(args[0]));
        return fig_null();
    }
    return fig_int((fig_Integer)sz);
}

/* ffi.errno() → int */
static FigValue ffi_errno_fn(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_int((fig_Integer)errno);
}

/* ffi.nullptr() → ptr (null pointer) */
static FigValue ffi_nullptr(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_null();
}

/* ffi.addr_of(ptr) → int (get numeric address) */
static FigValue ffi_addr_of(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.addr_of(ptr)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    return fig_int((fig_Integer)(uintptr_t)ptr);
}

/* ffi.cast_int(ptr_or_val) → int */
static FigValue ffi_cast_int(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_int(0);
    if (IS_INT(args[0])) return args[0];
    if (IS_DOUBLE(args[0])) return fig_int((fig_Integer)AS_DOUBLE(args[0]));
    void *ptr = unwrap_pointer(args[0]);
    return fig_int((fig_Integer)(uintptr_t)ptr);
}

/* ffi.cast_double(val) → double */
static FigValue ffi_cast_double(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_float(0.0);
    if (IS_DOUBLE(args[0])) return args[0];
    if (IS_INT(args[0])) return fig_float((fig_Number)AS_INT(args[0]));
    return fig_float(0.0);
}

/* ffi.cast_string(ptr) → string   (read C string from pointer) */
static FigValue ffi_cast_string(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "ffi.cast_string(ptr)");
        return fig_null();
    }
    if (IS_STRING(args[0])) return fig_string(AS_STRING(args[0]));
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) return fig_null();
    return fig_string((const char *)ptr);
}

/* ffi.memcpy(dest, src, n) → null */
static FigValue ffi_memcpy_fn(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || !IS_INT(args[2])) {
        fig_runtime_error(state, 0, "ffi.memcpy(dest, src, n)");
        return fig_null();
    }
    void *dest = unwrap_pointer(args[0]);
    void *src = unwrap_pointer(args[1]);
    if (!dest || !src) {
        fig_runtime_error(state, 0, "ffi.memcpy: null pointer");
        return fig_null();
    }
    size_t n = (size_t)AS_INT(args[2]);
    memcpy(dest, src, n);
    return fig_null();
}

/* ffi.memset(ptr, value, n) → null */
static FigValue ffi_memset_fn(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || !IS_INT(args[1]) || !IS_INT(args[2])) {
        fig_runtime_error(state, 0, "ffi.memset(ptr, value, n)");
        return fig_null();
    }
    void *ptr = unwrap_pointer(args[0]);
    if (!ptr) {
        fig_runtime_error(state, 0, "ffi.memset: null pointer");
        return fig_null();
    }
    memset(ptr, (int)AS_INT(args[1]), (size_t)AS_INT(args[2]));
    return fig_null();
}

/* ffi.is_null(val) → bool */
static FigValue ffi_is_null(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_bool(1);
    if (IS_NULL(args[0])) return fig_bool(1);
    void *ptr = unwrap_pointer(args[0]);
    return fig_bool(ptr == NULL);
}

/* ffi.string_to_ptr(str) → ptr   (get pointer to string data, no copy) */
static FigValue ffi_string_to_ptr(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0, "ffi.string_to_ptr(str) expects a string");
        return fig_null();
    }
    return wrap_pointer_light((void *)AS_STRING(args[0]));
}

/* ffi.symbol(lib, name) → ptr   (raw dlsym without type info) */
static FigValue ffi_symbol(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !IS_OBJECT(args[0]) || !IS_STRING(args[1])) {
        fig_runtime_error(state, 0, "ffi.symbol(lib, name) expects lib and string");
        return fig_null();
    }
    FigValue *libh = fig_object_get(AS_OBJECT(args[0]), "__ffi_lib");
    if (!libh || !IS_INT(*libh)) {
        fig_runtime_error(state, 0, "ffi.symbol: first arg is not a library");
        return fig_null();
    }
    void *handle = (void *)(uintptr_t)AS_INT(*libh);
    void *sym = dlsym(handle, AS_STRING(args[1]));
    if (!sym) return fig_null();
    return wrap_pointer_light(sym);
}

/* ffi.dlerror() → string | null */
static FigValue ffi_dlerror_fn(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    const char *err = dlerror();
    if (err) return fig_string(err);
    return fig_null();
}

/* ================================================================
** Module init
** ================================================================ */

FigValue ffi_init(FigState *state) {
    (void)state;
    FigObject *mod = fig_object_new();

    /* Library loading */
    fig_object_set(mod, "open",     fig_native_fn("ffi.open",     ffi_open,     NULL));
    fig_object_set(mod, "close",    fig_native_fn("ffi.close",    ffi_close_lib, NULL));
    fig_object_set(mod, "symbol",   fig_native_fn("ffi.symbol",   ffi_symbol,   NULL));
    fig_object_set(mod, "dlerror",  fig_native_fn("ffi.dlerror",  ffi_dlerror_fn, NULL));

    /* Function binding */
    fig_object_set(mod, "func",     fig_native_fn("ffi.func",     ffi_func,     NULL));

    /* Memory management */
    fig_object_set(mod, "alloc",    fig_native_fn("ffi.alloc",    ffi_alloc,    NULL));
    fig_object_set(mod, "free",     fig_native_fn("ffi.free",     ffi_free_ptr, NULL));
    fig_object_set(mod, "offset",   fig_native_fn("ffi.offset",   ffi_offset,   NULL));
    fig_object_set(mod, "memcpy",   fig_native_fn("ffi.memcpy",   ffi_memcpy_fn, NULL));
    fig_object_set(mod, "memset",   fig_native_fn("ffi.memset",   ffi_memset_fn, NULL));

    /* Read/write primitives */
    fig_object_set(mod, "write_int",    fig_native_fn("ffi.write_int",    ffi_write_int,    NULL));
    fig_object_set(mod, "read_int",     fig_native_fn("ffi.read_int",     ffi_read_int,     NULL));
    fig_object_set(mod, "write_long",   fig_native_fn("ffi.write_long",   ffi_write_long,   NULL));
    fig_object_set(mod, "read_long",    fig_native_fn("ffi.read_long",    ffi_read_long,    NULL));
    fig_object_set(mod, "write_double", fig_native_fn("ffi.write_double", ffi_write_double, NULL));
    fig_object_set(mod, "read_double",  fig_native_fn("ffi.read_double",  ffi_read_double,  NULL));
    fig_object_set(mod, "write_float",  fig_native_fn("ffi.write_float",  ffi_write_float,  NULL));
    fig_object_set(mod, "read_float",   fig_native_fn("ffi.read_float",   ffi_read_float,   NULL));
    fig_object_set(mod, "write_byte",   fig_native_fn("ffi.write_byte",   ffi_write_byte,   NULL));
    fig_object_set(mod, "read_byte",    fig_native_fn("ffi.read_byte",    ffi_read_byte,    NULL));
    fig_object_set(mod, "write_string", fig_native_fn("ffi.write_string", ffi_write_string, NULL));
    fig_object_set(mod, "read_string",  fig_native_fn("ffi.read_string",  ffi_read_string,  NULL));
    fig_object_set(mod, "write_ptr",    fig_native_fn("ffi.write_ptr",    ffi_write_ptr,    NULL));
    fig_object_set(mod, "read_ptr",     fig_native_fn("ffi.read_ptr",     ffi_read_ptr,     NULL));

    /* Array operations */
    fig_object_set(mod, "int_array",    fig_native_fn("ffi.int_array",    ffi_int_array,    NULL));
    fig_object_set(mod, "double_array", fig_native_fn("ffi.double_array", ffi_double_array, NULL));
    fig_object_set(mod, "float_array",  fig_native_fn("ffi.float_array",  ffi_float_array,  NULL));
    fig_object_set(mod, "to_list",      fig_native_fn("ffi.to_list",      ffi_to_list,      NULL));

    /* Struct support */
    fig_object_set(mod, "defstruct", fig_native_fn("ffi.defstruct", ffi_struct_def, NULL));

    /* Callbacks */
    fig_object_set(mod, "callback",      fig_native_fn("ffi.callback",      ffi_callback,      NULL));
    fig_object_set(mod, "free_callback", fig_native_fn("ffi.free_callback", ffi_free_callback, NULL));

    /* Utilities */
    fig_object_set(mod, "sizeof_type",   fig_native_fn("ffi.sizeof_type",   ffi_sizeof_fn,     NULL));
    fig_object_set(mod, "errno",         fig_native_fn("ffi.errno",         ffi_errno_fn,      NULL));
    fig_object_set(mod, "nullptr",       fig_native_fn("ffi.nullptr",       ffi_nullptr,       NULL));
    fig_object_set(mod, "addr_of",       fig_native_fn("ffi.addr_of",       ffi_addr_of,       NULL));
    fig_object_set(mod, "is_null",       fig_native_fn("ffi.is_null",       ffi_is_null,       NULL));
    fig_object_set(mod, "string_to_ptr", fig_native_fn("ffi.string_to_ptr", ffi_string_to_ptr, NULL));

    /* Type casting */
    fig_object_set(mod, "cast_int",    fig_native_fn("ffi.cast_int",    ffi_cast_int,    NULL));
    fig_object_set(mod, "cast_double", fig_native_fn("ffi.cast_double", ffi_cast_double, NULL));
    fig_object_set(mod, "cast_string", fig_native_fn("ffi.cast_string", ffi_cast_string, NULL));

    return fig_object(mod);
}
