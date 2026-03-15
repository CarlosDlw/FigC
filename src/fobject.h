/*
** fobject.h — value types for FigC
*/

#ifndef fobject_h
#define fobject_h

#include "fprefix.h"
#include "flimits.h"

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

typedef struct {
    FigValueType type;
    union {
        int boolean;
        fig_Integer integer;
        fig_Number number;
        char *string;
        FigList *list;
        FigObject *object;
        FigFunction *function;
        FigStructDef *struct_def;
        FigInstance *instance;
        FigEnum *enumval;
        FigNativeFunc *native_fn;
        FigFuture *future;
    } as;
} FigValue;

struct FigList {
    FigValue *items;
    int count;
    int capacity;
    int ref_count;
};

struct FigObject {
    char **keys;
    FigValue *values;
    int count;
    int capacity;
};

/* Forward declare AST node for function body/defaults */
struct FigNode;

/* Forward declare interpreter state for native functions */
struct FigState;

struct FigFunction {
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
    char *name;
    int field_count;
    char **field_names;             /* owned */
    struct FigNode **field_defaults; /* borrowed from AST (NULL = null default) */
    int method_count;
    char **method_names;            /* owned */
    struct FigNode **method_nodes;  /* borrowed from AST (NODE_FN_DECL) */
};

struct FigInstance {
    int ref_count;
    FigStructDef *def;   /* NOT owned — points to def in state */
    FigObject *fields;   /* owned */
};

struct FigEnum {
    char *enum_name;
    char *variant_name;
    FigValue value;      /* associated value */
};

typedef FigValue (*FigNativeFn)(FigValue *args, int argc, struct FigState *state, void *udata);

struct FigNativeFunc {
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
