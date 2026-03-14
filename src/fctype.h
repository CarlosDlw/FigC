/*
** fctype.h — type system for FigC checker
**
** Inference-based types used by the static checker.
** TYPE_UNKNOWN means the type cannot be determined statically
** and should never produce an error.
*/

#ifndef fctype_h
#define fctype_h

typedef enum {
    TYPE_UNKNOWN,       /* type not determinable statically */
    TYPE_NULL,          /* null literal */
    TYPE_BOOL,          /* true / false */
    TYPE_INT,           /* integer literal or int() result */
    TYPE_FLOAT,         /* float literal or float() result */
    TYPE_STRING,        /* string literal or string() result */
    TYPE_LIST,          /* list literal [...] */
    TYPE_OBJECT,        /* object literal {...} */
    TYPE_FUNCTION,      /* fn declaration or fn expression */
    TYPE_STRUCT_DEF,    /* struct name (the definition itself) */
    TYPE_INSTANCE,      /* instance of a struct */
    TYPE_ENUM,          /* enum definition */
    TYPE_FUTURE         /* async/spawn result */
} FigType;

/* Check if a type is numeric (int or float) */
#define fig_type_is_numeric(t)  ((t) == TYPE_INT || (t) == TYPE_FLOAT)

/* Human-readable type name */
const char *fig_type_name(FigType t);

#endif