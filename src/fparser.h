/*
** fparser.h — parser and AST for FigC
*/

#ifndef fparser_h
#define fparser_h

#include "fprefix.h"
#include "flex.h"
#include "flimits.h"

typedef enum {
    NODE_PROGRAM,       /* root: list of statements */
    NODE_LET,           /* let name = expr */
    NODE_ASSIGN,        /* name op= expr  (op can be EQ, PLUS_EQ, etc.) */
    NODE_INCDEC,        /* name++ / name-- / ++name / --name */
    NODE_CALL,          /* func(args...) */
    NODE_BINARY,        /* expr op expr */
    NODE_UNARY,         /* -expr / !expr / +expr */
    NODE_INT_LIT,       /* 42 */
    NODE_FLOAT_LIT,     /* 3.14 */
    NODE_STRING_LIT,    /* "hello" */
    NODE_BOOL_LIT,      /* true / false */
    NODE_NULL_LIT,      /* null */
    NODE_LIST_LIT,      /* [expr, ...] */
    NODE_OBJECT_LIT,    /* {key: expr, ...} */
    NODE_INDEX,         /* expr[expr] */
    NODE_INDEX_ASSIGN,  /* expr[expr] = expr */
    NODE_DOT_ACCESS,    /* expr.ident */
    NODE_DOT_ASSIGN,    /* expr.ident = expr */
    NODE_IDENT,         /* variable reference */
    NODE_IF,            /* if (cond) { block } elif ... else ... */
    NODE_BLOCK,         /* { stmts } */
    NODE_TERNARY,       /* cond ? expr : expr */
    NODE_WHILE,         /* while (cond) { block } */
    NODE_DO_WHILE,      /* do { block } while (cond) */
    NODE_BREAK,         /* break */
    NODE_CONTINUE,      /* continue */
    NODE_FOR,           /* for (init; cond; update) { block } */
    NODE_FOR_IN,        /* for name in expr { block } */
    NODE_MATCH,         /* match expr { patterns => body ... } */
    NODE_FN_DECL,       /* fn name(params) { body } */
    NODE_FN_EXPR,       /* fn(params) { body } (anonymous) */
    NODE_RETURN,        /* return [expr] */
    NODE_STRUCT_DECL,   /* struct Name { fields, methods } */
    NODE_METHOD_CALL,   /* expr.method(args...) */
    NODE_ENUM_DECL,     /* enum Name { variants } */
    NODE_USE,           /* use module */
    NODE_ASYNC_FN,      /* async fn name(params) { body } */
    NODE_AWAIT,         /* await expr */
    NODE_SPAWN,         /* spawn expr  or  spawn { block } */
    NODE_SELECT,        /* select { var = await expr ... } */
    NODE_TRY_ONERROR,   /* try expr/block onerror(e) { ... } */
    NODE_COALESCE,       /* expr ?? fallback */
    NODE_THROW,          /* throw("msg") */
    NODE_FSTRING,        /* f"hello {expr}" */
    NODE_SPREAD,         /* ...expr */
    NODE_LET_DESTRUCTURE,/* let [a,b] = expr  or  let {x,y} = expr */
    NODE_DESTR_LIST,     /* [a, b, ...rest] pattern */
    NODE_DESTR_OBJ,      /* {x, y: z, ...rest} pattern */
    NODE_SLICE,          /* expr[start:stop:step] */
    NODE_LIST_COMP       /* [expr | var in iterable | condition] */
} FigNodeType;

typedef struct FigNode FigNode;

struct FigNode {
    FigNodeType type;
    int line;
    int col;

    union {
        /* NODE_INT_LIT */
        fig_Integer int_val;

        /* NODE_FLOAT_LIT */
        fig_Number float_val;

        /* NODE_STRING_LIT */
        char *string_val;

        /* NODE_FSTRING */
        struct {
            FigNode **parts;   /* alternating string_lit / expr nodes */
            int part_count;
        } fstring;

        /* NODE_BOOL_LIT */
        int bool_val;

        /* NODE_IDENT */
        char *name;

        /* NODE_LET: name + optional init */
        struct {
            char *name;
            int name_col;       /* column of the identifier */
            FigNode *init;      /* NULL if no initializer */
            char *docstring;    /* raw ## lines, NULL if none */
        } let;

        /* NODE_ASSIGN: name op= expr */
        struct {
            char *name;
            FigTokenType op;    /* TK_PLUS_EQ, TK_MINUS_EQ, etc. */
            FigNode *value;
        } assign;

        /* NODE_INCDEC: ++target / target++ / --target / target-- */
        struct {
            FigNode *target;    /* NODE_IDENT, NODE_DOT_ACCESS, or NODE_INDEX */
            FigTokenType op;    /* TK_PLUSPLUS or TK_MINUSMINUS */
        } incdec;

        /* NODE_CALL: func name + args */
        struct {
            char *name;
            FigNode **args;
            int arg_count;
        } call;

        /* NODE_BINARY: left op right */
        struct {
            FigNode *left;
            FigNode *right;
            FigTokenType op;
        } binary;

        /* NODE_UNARY: op operand */
        struct {
            FigNode *operand;
            FigTokenType op;
        } unary;

        /* NODE_LIST_LIT: list of elements */
        struct {
            FigNode **elements;
            int count;
        } list;

        /* NODE_OBJECT_LIT: key-value pairs */
        struct {
            char **keys;
            FigNode **values;
            int count;
        } object;

        /* NODE_INDEX: object[index] */
        struct {
            FigNode *object;
            FigNode *index;
        } index;

        /* NODE_SLICE: object[start:stop:step] */
        struct {
            FigNode *object;
            FigNode *start;     /* NULL = from beginning */
            FigNode *stop;      /* NULL = to end */
            FigNode *step;      /* NULL = step 1 */
        } slice;

        /* NODE_LIST_COMP: [expr | var in iterable | condition] */
        struct {
            FigNode *expr;
            char *var_name;
            FigNode *iterable;
            FigNode *condition; /* NULL if no filter */
        } list_comp;

        /* NODE_INDEX_ASSIGN: object[index] op= value */
        struct {
            FigNode *object;
            FigNode *index;
            FigNode *value;
            FigTokenType op;    /* TK_EQ, TK_PLUS_EQ, etc. */
        } index_assign;

        /* NODE_DOT_ACCESS: object.name */
        struct {
            FigNode *object;
            char *name;
        } dot;

        /* NODE_DOT_ASSIGN: object.name op= value */
        struct {
            FigNode *object;
            char *name;
            FigNode *value;
            FigTokenType op;    /* TK_EQ, TK_PLUS_EQ, etc. */
        } dot_assign;

        /* NODE_PROGRAM: list of statements */
        struct {
            FigNode **stmts;
            int count;
            int capacity;
        } program;

        /* NODE_IF: if/elif/else chain */
        struct {
            FigNode *condition;
            FigNode *then_block;
            FigNode **elif_conditions;
            FigNode **elif_blocks;
            int elif_count;
            FigNode *else_block;    /* NULL if no else */
        } if_stmt;

        /* NODE_BLOCK: { stmts } */
        struct {
            FigNode **stmts;
            int count;
        } block;

        /* NODE_TERNARY: cond ? then : else */
        struct {
            FigNode *condition;
            FigNode *then_expr;
            FigNode *else_expr;
        } ternary;

        /* NODE_WHILE / NODE_DO_WHILE: condition + body */
        struct {
            FigNode *condition;
            FigNode *body;
        } while_stmt;

        /* NODE_FOR: for (init; cond; update) { body } */
        struct {
            FigNode *init;       /* NULL if omitted */
            FigNode *condition;  /* NULL if omitted (infinite) */
            FigNode *update;     /* NULL if omitted */
            FigNode *body;
        } for_stmt;

        /* NODE_FOR_IN: for name in iterable { body } */
        /* Also: for name1, name2 in iterable { body } */
        struct {
            char *var_name;
            char *var_name2;  /* NULL if single-var for-in */
            FigNode *iterable;
            FigNode *body;
        } for_in_stmt;

        /* NODE_MATCH: match subject { pattern => body ... } */
        struct {
            FigNode *subject;
            int arm_count;
            struct {
                FigNode **patterns;  /* NULL if wildcard */
                int pattern_count;   /* 0 if wildcard */
                int is_wildcard;
                FigNode *body;       /* block or expression */
            } *arms;
        } match_stmt;

        /* NODE_FN_DECL / NODE_FN_EXPR */
        struct {
            char *name;          /* NULL for anonymous (NODE_FN_EXPR) */
            char **params;       /* parameter names */
            FigNode **defaults;  /* NULL entry = no default */
            int *optional;       /* 1 = optional (?), 0 = required */
            int param_count;
            int has_rest;        /* 1 = last param is ...rest */
            FigNode *body;
            char *docstring;     /* raw ## lines, NULL if none */
        } fn;

        /* NODE_RETURN */
        struct {
            FigNode *value;      /* NULL for bare return */
        } return_stmt;

        /* NODE_STRUCT_DECL */
        struct {
            char *name;
            int field_count;
            char **field_names;
            FigNode **field_defaults;  /* NULL entry = default to null */
            int method_count;
            FigNode **methods;         /* each is NODE_FN_DECL */
        } struct_decl;

        /* NODE_METHOD_CALL: expr.method(args...) */
        struct {
            FigNode *object;
            char *name;
            FigNode **args;
            int arg_count;
        } method_call;

        /* NODE_ENUM_DECL: enum Name { Variant, Variant = expr, ... } */
        struct {
            char *name;
            int variant_count;
            char **variant_names;
            FigNode **variant_values;  /* NULL entry = auto */
        } enum_decl;

        /* NODE_USE: use <module_name> or use "./path" or use "author/pkg" */
        struct {
            char *name;          /* namespace name (ident or basename) */
            char *path;          /* file path or pkg key (NULL = builtin) */
            int is_file;         /* 1 = file module, 0 = builtin */
            int is_third_party;  /* 1 = third-party package */
        } use_stmt;

        /* NODE_AWAIT / NODE_SPAWN: single child expression */
        struct {
            FigNode *expr;
        } await_expr;

        /* NODE_ASYNC_FN: reuses fn struct (same layout as NODE_FN_DECL) */

        /* NODE_SELECT: select { var = await expr ... } */
        struct {
            int branch_count;
            struct {
                char *var_name;    /* variable to bind result */
                FigNode *expr;     /* the await expression */
            } *branches;
        } select_stmt;

        /* NODE_TRY_ONERROR: try expr/block onerror(e) { handler } */
        struct {
            FigNode *body;         /* the try expression or block */
            FigNode *handler;      /* the onerror block (NULL if try?) */
            char *error_var;       /* error variable name (NULL if none) */
            int is_fast;           /* 1 = try? (silent suppression) */
        } try_stmt;

        /* NODE_COALESCE: left ?? right */
        struct {
            FigNode *left;
            FigNode *right;
        } coalesce;

        /* NODE_THROW: throw(expr) */
        struct {
            FigNode *expr;
        } throw_stmt;

        /* NODE_SPREAD: ...expr */
        struct {
            FigNode *operand;
        } spread;

        /* NODE_LET_DESTRUCTURE: let [pattern] = expr */
        struct {
            FigNode *pattern;   /* NODE_DESTR_LIST or NODE_DESTR_OBJ */
            FigNode *init;      /* the expression to destructure */
        } destr_let;

        /* NODE_DESTR_LIST: [a, b, ...rest] pattern */
        struct {
            FigNode **elements; /* NODE_IDENT, NODE_DESTR_LIST, NODE_DESTR_OBJ */
            int count;
            char *rest_name;    /* NULL if no rest */
        } destr_list;

        /* NODE_DESTR_OBJ: {key: pattern, ...rest} */
        struct {
            char **keys;        /* property names */
            FigNode **patterns; /* binding patterns per key */
            int count;
            char *rest_name;    /* NULL if no rest */
        } destr_obj;
    } as;
};

typedef struct {
    FigLexer lexer;
    FigToken current;
    FigToken previous;
    const char *source;     /* full source for error reporting */
    const char *filename;   /* file path for error reporting */
    int had_error;
    int panic_mode;         /* suppress cascading errors (cleared by synchronize) */
    int depth;              /* recursion depth for expression parsing */
    char error_msg[256];
    char *pending_doc;      /* accumulated ## doc comment text */
    int pending_doc_len;
} FigParser;

/* Parse source code into AST */
FigNode *fig_parse(const char *source, const char *filename, FigParser *parser);

/* Free an AST node and all children */
void fig_node_free(FigNode *node);

#endif
