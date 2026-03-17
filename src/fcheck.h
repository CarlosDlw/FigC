/*
** fcheck.h — AST validation pass for FigC
**
** Walks the AST before execution to catch structural errors,
** semantic errors, type mismatches, and common mistakes.
** Returns the number of errors found. If > 0, do not execute.
*/

#ifndef fcheck_h
#define fcheck_h

#include "fparser.h"
#include "fctype.h"

/* --- Symbol kinds --- */
typedef enum {
    SYM_VAR,
    SYM_FN,
    SYM_STRUCT,
    SYM_ENUM,
    SYM_MODULE,
    SYM_BUILTIN,
    SYM_PARAM
} SymKind;

/* --- Symbol entry --- */
typedef struct SymEntry {
    char *name;
    SymKind kind;
    FigType type;
    int line;           /* line where declared */
    int col;            /* column where declared */
    int used;           /* was this symbol referenced? */
    int assigned;       /* was this symbol assigned after declaration? */
    int initialized;    /* does this symbol have an initial value? */
    int fn_min_argc;    /* for SYM_FN: minimum arg count */
    int fn_max_argc;    /* for SYM_FN: maximum arg count (-1 = variadic) */
    FigType return_type;      /* for SYM_FN: inferred return type */
    char *return_struct_name; /* for SYM_FN: struct name if returns instance */
    int field_count;    /* for SYM_STRUCT: number of fields */
    int fields_with_defaults; /* for SYM_STRUCT: fields that have defaults */
    char **field_names;       /* for SYM_STRUCT: field name array */
    int method_count;         /* for SYM_STRUCT: number of methods */
    char **method_names;      /* for SYM_STRUCT: method name array */
    int variant_count;        /* for SYM_ENUM: number of variants */
    char **variant_names;     /* for SYM_ENUM: variant name array */
    struct SymEntry *next;
} SymEntry;

/* --- Scope --- */
typedef struct Scope {
    SymEntry *entries;
    struct Scope *parent;
} Scope;

/* --- Symbol table --- */
typedef struct {
    Scope *current;
} SymTable;

/* --- Function signature --- */
typedef struct {
    const char *name;
    int min_argc;
    int max_argc;       /* -1 = variadic */
    FigType return_type;
    const char *params; /* e.g. "value, fallback" */
    const char *doc;    /* short description */
} FnSignature;

/* --- Module function signature --- */
typedef struct {
    const char *module;
    const char *name;
    int min_argc;
    int max_argc;       /* -1 = variadic */
    FigType return_type;
    const char *params; /* e.g. "list, fn" */
    const char *doc;    /* short description */
} ModFnSignature;

/* --- Module property --- */
typedef struct {
    const char *module;
    const char *name;
    FigType type;
} ModProperty;

/* --- Module object method (for LSP: module.fn() returns obj with these) --- */
typedef struct {
    const char *module;   /* e.g. "flex" */
    const char *function; /* e.g. "scanner" */
    const char *method;   /* e.g. "peek" */
    int is_prop;          /* 1 = property, 0 = method */
    const char *detail;   /* short description */
} ModObjMethod;

/* --- Check result --- */
typedef struct {
    int errors;
    int warnings;
} CheckResult;

/* --- LSP symbol info (flat, exported) --- */
typedef struct {
    char *name;
    SymKind kind;
    FigType type;
    FigType return_type;
    char *return_struct_name;
    int line;
    int col;
} LspSymbol;

typedef struct {
    CheckResult result;
    LspSymbol *symbols;
    int symbol_count;
} LspCheckResult;

/* Validate the AST. Returns number of errors found. */
int fig_check(FigNode *program, const char *source, const char *filename);

/* Validate and return both errors and warnings count. */
CheckResult fig_check_ex(FigNode *program, const char *source,
                         const char *filename);

/* Validate a module file (suppresses top-level unused warnings). */
CheckResult fig_check_module(FigNode *program, const char *source,
                              const char *filename);

/* Check and return type info for LSP. Caller must call fig_lsp_result_free(). */
LspCheckResult fig_check_lsp(FigNode *program, const char *source,
                              const char *filename);

/* Free LSP check result */
void fig_lsp_result_free(LspCheckResult *r);

/* Accessor functions for LSP */
const FnSignature      *fig_get_builtin_sigs(int *count);
const char *const      *fig_get_valid_modules(int *count);
const ModFnSignature   *fig_get_mod_fn_sigs(int *count);
const ModProperty      *fig_get_mod_properties(int *count);
const ModObjMethod     *fig_get_mod_obj_methods(int *count);

#endif
