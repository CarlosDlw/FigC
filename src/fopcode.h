/*
** fopcode.h — bytecode opcodes for FigC VM
*/

#ifndef fopcode_h
#define fopcode_h

typedef enum {
    /* ---- stack / constants ---- */
    OP_CONST,           /* push constants[arg] */
    OP_NULL,            /* push null */
    OP_TRUE,            /* push true */
    OP_FALSE,           /* push false */
    OP_POP,             /* discard TOS */
    OP_DUP,             /* duplicate TOS */

    /* ---- arithmetic ---- */
    OP_ADD,             /* TOS1 + TOS */
    OP_SUB,             /* TOS1 - TOS */
    OP_MUL,             /* TOS1 * TOS */
    OP_DIV,             /* TOS1 / TOS */
    OP_MOD,             /* TOS1 % TOS */
    OP_NEG,             /* -TOS */

    /* ---- comparison ---- */
    OP_EQ,              /* TOS1 == TOS */
    OP_NEQ,             /* TOS1 != TOS */
    OP_LT,              /* TOS1 < TOS */
    OP_LE,              /* TOS1 <= TOS */
    OP_GT,              /* TOS1 > TOS */
    OP_GE,              /* TOS1 >= TOS */

    /* ---- logic ---- */
    OP_NOT,             /* !TOS */
    OP_IS_NULL,         /* push true if TOS is null, false otherwise (pops) */

    /* ---- variables ---- */
    OP_LOAD,            /* push var by name (constants[arg] = name) */
    OP_STORE,           /* pop → var by name (constants[arg] = name) */
    OP_DECLARE,         /* declare + set var (constants[arg] = name) */

    /* ---- scope ---- */
    OP_SCOPE_PUSH,      /* push a new variable scope */
    OP_SCOPE_POP,       /* pop current variable scope */

    /* ---- control flow ---- */
    OP_JMP,             /* unconditional jump: ip += arg */
    OP_JMP_FALSE,       /* jump if TOS is falsy: ip += arg (pops) */
    OP_LOOP,            /* loop back: ip -= arg */

    /* ---- functions ---- */
    OP_CALL,            /* call function: arg = argc */
    OP_CLOSURE,         /* create closure from AST node stored as ptr constant */

    /* ---- data structures ---- */
    OP_LIST,            /* create list: arg = element count */
    OP_OBJECT,          /* create object: arg = pair count (keys+vals interleaved) */
    OP_INDEX,           /* index access: TOS1[TOS] */
    OP_INDEX_STORE,     /* index assign: TOS2[TOS1] = TOS */
    OP_DOT,             /* dot access: TOS.name (arg = name const idx) */
    OP_DOT_STORE,       /* dot assign: TOS1.name = TOS (arg = name const idx) */

    /* ---- strings ---- */
    OP_FSTRING,         /* f-string: arg = part count */

    /* ---- built-in actions ---- */
    OP_PRINT,           /* print TOS (for print() builtin) */
    OP_BUILTIN,         /* call builtin by name: arg = name const idx */

    /* ---- dedicated node opcodes ---- */
    OP_THROW,           /* pop value, trigger runtime error */
    OP_STRUCT_DECL,     /* create struct def from AST node in constants[arg] */
    OP_ENUM_DECL,       /* create enum object from AST node in constants[arg] */
    OP_USE,             /* load module from AST node in constants[arg] */
    OP_METHOD_CALL,     /* call method: arg = name_idx<<8 | argc */
    OP_SLICE,           /* slice: arg encodes which components present */
    OP_TRY_ONERROR,     /* try/onerror from AST node in constants[arg] */
    OP_LET_DESTRUCTURE, /* destructuring let from AST node in constants[arg] */
    OP_LIST_COMP,       /* list comprehension from AST node in constants[arg] */
    OP_AWAIT,           /* await future on TOS, push result */
    OP_SPAWN,           /* spawn async task from AST node in constants[arg] */
    OP_SELECT,          /* select from AST node in constants[arg] */
    OP_SPREAD_CALL,     /* call with spread args: AST node in constants[arg] */
    OP_SPREAD_LIST,     /* list literal with spread: AST node in constants[arg] */
    OP_SPREAD_OBJ,      /* object literal with spread: AST node in constants[arg] */
    OP_SPREAD_METHOD,   /* method call with spread: AST node in constants[arg] */

    /* ---- tree-walk delegation ---- */
    OP_TREE_EVAL,       /* eval AST node as expression: push result */
    OP_TREE_EXEC,       /* exec AST node as statement */

    OP_RETURN,          /* return from function */
    OP_HALT,            /* stop execution */

    OP_COUNT            /* sentinel — total opcode count */
} FigOpCode;

#endif
