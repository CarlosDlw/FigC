/*
** fctype.c — type system helpers for FigC checker
*/

#include "fctype.h"

const char *fig_type_name(FigType t) {
    switch (t) {
        case TYPE_UNKNOWN:    return "unknown";
        case TYPE_NULL:       return "null";
        case TYPE_BOOL:       return "bool";
        case TYPE_INT:        return "int";
        case TYPE_FLOAT:      return "float";
        case TYPE_STRING:     return "string";
        case TYPE_LIST:       return "list";
        case TYPE_OBJECT:     return "object";
        case TYPE_FUNCTION:   return "function";
        case TYPE_STRUCT_DEF: return "struct";
        case TYPE_INSTANCE:   return "instance";
        case TYPE_ENUM:       return "enum";
        case TYPE_FUTURE:     return "future";
    }
    return "unknown";
}