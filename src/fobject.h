/*
** fobject.h — NaN-boxed value types for FigC
**
** FigValue is a 64-bit NaN-boxed representation:
**   - doubles stored as-is (IEEE 754)
**   - other types encoded in the quiet NaN space
*/

#ifndef fobject_h
#define fobject_h

#include "fprefix.h"
#include "flimits.h"
#include <stdint.h>
#include <string.h>

/* ---- Object type tags (for heap-allocated objects) ---- */

typedef enum {
    OBJ_LIST,
    OBJ_OBJECT,
    OBJ_FUNCTION,
    OBJ_STRUCT_DEF,
    OBJ_INSTANCE,
    OBJ_ENUM,
    OBJ_NATIVE_FN,
    OBJ_FUTURE
} FigObjType;

/* ---- Value type enum (kept for switch/print/type()) ---- */

typedef enum {
    VAL_NULL,
    VAL_BOOL,
    VAL_INT,
    VAL_FLOAT,
    VAL_STRING,
    VAL_LIST,
    VAL_OBJECT,
    VAL_FUNCTION,
    VAL_STRUCT_DEF,
    VAL_INSTANCE,
    VAL_ENUM,
    VAL_NATIVE_FN,
    VAL_FUTURE
} FigValueType;

typedef struct FigList FigList;
typedef struct FigObject FigObject;
typedef struct FigFunction FigFunction;
typedef struct FigStructDef FigStructDef;
typedef struct FigInstance FigInstance;
typedef struct FigEnum FigEnum;
typedef struct FigNativeFunc FigNativeFunc;
typedef struct FigFuture FigFuture;

/* ---- NaN-boxed value ---- */

typedef uint64_t FigValue;

/* ---- NaN-boxing constants ---- */

#define QNAN         ((uint64_t)0x7FFC000000000000)
#define SIGN_BIT     ((uint64_t)0x8000000000000000)
#define PAYLOAD_MASK ((uint64_t)0x0000FFFFFFFFFFFF)
#define TAG_INT_BITS ((uint64_t)0x0001000000000000)
#define TAG_STR_BITS ((uint64_t)0x0002000000000000)

/* Singleton values */
#define FIG_VAL_NULL  (QNAN | (uint64_t)1)
#define FIG_VAL_FALSE (QNAN | (uint64_t)2)
#define FIG_VAL_TRUE  (QNAN | (uint64_t)3)

/* ---- Type checks ---- */

#define IS_DOUBLE(v)  (((v) & QNAN) != QNAN)
#define IS_NULL(v)    ((v) == FIG_VAL_NULL)
#define IS_BOOL(v)    (((v) == FIG_VAL_FALSE) || ((v) == FIG_VAL_TRUE))
#define TAG_MASK      (QNAN | TAG_INT_BITS | TAG_STR_BITS | SIGN_BIT)
#define IS_INT(v)     (((v) & TAG_MASK) == (QNAN | TAG_INT_BITS))
#define IS_STRING(v)  (((v) & TAG_MASK) == (QNAN | TAG_STR_BITS))
#define IS_OBJ(v)     (((v) & (QNAN | SIGN_BIT)) == (QNAN | SIGN_BIT))

/* ---- Value extraction ---- */

static inline double fig_as_double(FigValue v) {
    double d; memcpy(&d, &v, sizeof(double)); return d;
}
static inline FigValue fig_from_double(double d) {
    FigValue v; memcpy(&v, &d, sizeof(double)); return v;
}

#define AS_DOUBLE(v)     fig_as_double(v)
#define AS_BOOL(v)       ((int)((v) == FIG_VAL_TRUE))
#define AS_INT(v)        ((fig_Integer)(((int64_t)((uint64_t)(v) << 16)) >> 16))
#define AS_STRING(v)     ((char *)(uintptr_t)((v) & PAYLOAD_MASK))
#define AS_OBJ_PTR(v)    ((void *)(uintptr_t)((v) & PAYLOAD_MASK))
#define AS_LIST(v)       ((FigList *)AS_OBJ_PTR(v))
#define AS_OBJECT(v)     ((FigObject *)AS_OBJ_PTR(v))
#define AS_FUNCTION(v)   ((FigFunction *)AS_OBJ_PTR(v))
#define AS_STRUCT_DEF(v) ((FigStructDef *)AS_OBJ_PTR(v))
#define AS_INSTANCE(v)   ((FigInstance *)AS_OBJ_PTR(v))
#define AS_ENUM(v)       ((FigEnum *)AS_OBJ_PTR(v))
#define AS_NATIVE_FN(v)  ((FigNativeFunc *)AS_OBJ_PTR(v))
#define AS_FUTURE(v)     ((FigFuture *)AS_OBJ_PTR(v))

/* ---- Value packing ---- */

#define PACK_OBJ(ptr) (SIGN_BIT | QNAN | ((uint64_t)(uintptr_t)(ptr) & PAYLOAD_MASK))
#define PACK_INT(n)   (QNAN | TAG_INT_BITS | ((uint64_t)(n) & PAYLOAD_MASK))
#define PACK_STR(s)   (QNAN | TAG_STR_BITS | ((uint64_t)(uintptr_t)(s) & PAYLOAD_MASK))

/* ---- Object sub-type checks ---- */

static inline FigObjType fig_obj_type(FigValue v) {
    return *(FigObjType *)AS_OBJ_PTR(v);
}

#define IS_LIST(v)       (IS_OBJ(v) && fig_obj_type(v) == OBJ_LIST)
#define IS_OBJECT(v)     (IS_OBJ(v) && fig_obj_type(v) == OBJ_OBJECT)
#define IS_FUNCTION(v)   (IS_OBJ(v) && fig_obj_type(v) == OBJ_FUNCTION)
#define IS_STRUCT_DEF(v) (IS_OBJ(v) && fig_obj_type(v) == OBJ_STRUCT_DEF)
#define IS_INSTANCE(v)   (IS_OBJ(v) && fig_obj_type(v) == OBJ_INSTANCE)
#define IS_ENUM(v)       (IS_OBJ(v) && fig_obj_type(v) == OBJ_ENUM)
#define IS_NATIVE_FN(v)  (IS_OBJ(v) && fig_obj_type(v) == OBJ_NATIVE_FN)
#define IS_FUTURE(v)     (IS_OBJ(v) && fig_obj_type(v) == OBJ_FUTURE)

/* ---- Compatibility: get FigValueType from NaN-boxed value ---- */

static inline FigValueType fig_typeof(FigValue v) {
    if (IS_DOUBLE(v)) return VAL_FLOAT;
    if (IS_NULL(v))   return VAL_NULL;
    if (IS_BOOL(v))   return VAL_BOOL;
    if (IS_INT(v))    return VAL_INT;
    if (IS_STRING(v)) return VAL_STRING;
    switch (fig_obj_type(v)) {
        case OBJ_LIST:       return VAL_LIST;
        case OBJ_OBJECT:     return VAL_OBJECT;
        case OBJ_FUNCTION:   return VAL_FUNCTION;
        case OBJ_STRUCT_DEF: return VAL_STRUCT_DEF;
        case OBJ_INSTANCE:   return VAL_INSTANCE;
        case OBJ_ENUM:       return VAL_ENUM;
        case OBJ_NATIVE_FN:  return VAL_NATIVE_FN;
        case OBJ_FUTURE:     return VAL_FUTURE;
        default:             return VAL_NULL;
    }
}

struct FigList {
    FigObjType obj_type;
    int count;
    int capacity;
    int ref_count;
    FigValue *items;
};

struct FigObject {
    FigObjType obj_type;
    int count;
    int capacity;
    char **keys;
    FigValue *values;
};

/* Forward declare AST node for function body/defaults */
struct FigNode;

/* Forward declare interpreter state for native functions */
struct FigState;

struct FigFunction {
    FigObjType obj_type;
    int ref_count;              /* reference count for shared closures */
    char *name;                 /* NULL for anonymous */
    int param_count;
    int has_rest;               /* 1 = last param is ...rest */
    char **param_names;         /* borrowed from AST */
    struct FigNode **defaults;  /* borrowed from AST (NULL entry = no default) */
    int *optional;              /* borrowed from AST (1 = optional ?) */
    struct FigNode *body;       /* borrowed from AST */
    int is_async;               /* 1 if declared with 'async fn' */
    struct {
        char *name;
        FigValue value;
    } *captures;
    int capture_count;
};

struct FigStructDef {
    FigObjType obj_type;
    int ref_count;
    char *name;
    int field_count;
    char **field_names;             /* owned */
    struct FigNode **field_defaults; /* borrowed from AST (NULL = null default) */
    int method_count;
    char **method_names;            /* owned */
    struct FigNode **method_nodes;  /* borrowed from AST (NODE_FN_DECL) */
    struct {
        char *name;
        FigValue value;
    } *captures;
    int capture_count;
};

struct FigInstance {
    FigObjType obj_type;
    int ref_count;
    FigStructDef *def;   /* NOT owned — points to def in state */
    FigObject *fields;   /* owned */
};

struct FigEnum {
    FigObjType obj_type;
    char *enum_name;
    char *variant_name;
    FigValue value;      /* associated value */
};

typedef FigValue (*FigNativeFn)(FigValue *args, int argc, struct FigState *state, void *udata);

struct FigNativeFunc {
    FigObjType obj_type;
    char *name;
    FigNativeFn fn;
    void *udata;
};

/* Forward-declare coroutine */
struct FigCoroutine;

typedef enum {
    FUTURE_PENDING,
    FUTURE_RUNNING,
    FUTURE_RESOLVED,
    FUTURE_REJECTED,
    FUTURE_CANCELLED
} FigFutureState;

struct FigFuture {
    FigObjType       obj_type;
    int              ref_count;
    FigFutureState   state;
    FigValue         value;        /* result or error */
    FigFunction     *fn;           /* async fn to execute */
    FigValue        *args;         /* captured arguments */
    int              argc;
    struct FigCoroutine *coro;     /* associated coroutine */
    struct FigState  *task_state;  /* task's own state */
    int              cancelled;
    struct FigFuture **waiters;    /* futures waiting on this one */
    int              waiter_count;
    int              waiter_cap;
};

/* Constructors */
FigValue fig_null(void);
FigValue fig_bool(int b);
FigValue fig_int(fig_Integer n);
FigValue fig_float(fig_Number n);
FigValue fig_string(const char *s);
FigValue fig_list(FigList *list);
FigList *fig_list_new(void);
void fig_list_push(FigList *list, FigValue v);

FigValue fig_object(FigObject *obj);
FigObject *fig_object_new(void);
void fig_object_set(FigObject *obj, const char *key, FigValue value);
FigValue *fig_object_get(FigObject *obj, const char *key);

FigValue fig_function(FigFunction *fn);

FigValue fig_struct_def(FigStructDef *def);
FigValue fig_instance(FigInstance *inst);
FigInstance *fig_instance_new(FigStructDef *def);
FigValue fig_enum_val(const char *enum_name, const char *variant_name, FigValue value);
FigValue fig_native_fn(const char *name, FigNativeFn fn, void *udata);

/* Future constructors and helpers */
FigFuture *fig_future_create(void);
FigValue fig_value_future(FigFuture *f);
void fig_future_ref(FigFuture *f);
void fig_future_unref(FigFuture *f);
void fig_future_add_waiter(FigFuture *f, FigFuture *waiter);

/* Conversion to string (caller must free) */
char *fig_value_tostring(FigValue v);

/* Print a value to stdout */
void fig_value_print(FigValue v);

/* Free string memory inside a value */
void fig_value_free(FigValue *v);

/* Deep copy a value */
FigValue fig_value_copy(FigValue v);

/* Truthiness test */
int fig_value_truthy(FigValue v);

/* Equality test */
int fig_values_equal(FigValue *a, FigValue *b);

#endif
