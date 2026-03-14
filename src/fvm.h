/*
** fvm.h — tree-walk interpreter for FigC
*/

#ifndef fvm_h
#define fvm_h

#include "fparser.h"
#include "fstate.h"
#include "fobject.h"
#include "ferror.h"

/* Execution status codes */
#define FIG_EXEC_OK       0
#define FIG_EXEC_ERROR    1
#define FIG_EXEC_BREAK    2
#define FIG_EXEC_CONTINUE 3
#define FIG_EXEC_RETURN   4
#define FIG_EXEC_SUSPEND  5

/* Execute an AST. Returns 0 on success, 1 on error. */
int fig_execute(FigNode *program, FigState *state,
                const char *source, const char *filename);

/* Evaluate an expression node, returning its value */
FigValue fig_eval(FigNode *node, FigState *state);

/* Execute a statement node, returning an exec status code */
int fig_exec_statement(FigNode *node, FigState *state);

#endif
