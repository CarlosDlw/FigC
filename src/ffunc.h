/*
** ffunc.h — function creation and calling for FigC
*/

#ifndef ffunc_h
#define ffunc_h

#include "fobject.h"
#include "fparser.h"
#include "fstate.h"

/* Create a FigFunction (closure) from an AST fn node, capturing current state */
FigFunction *fig_make_closure(FigNode *node, FigState *state);

/* Create a FigFunction for a spawn block, capturing referenced variables */
FigFunction *fig_make_block_closure(FigNode *body, FigState *state);

/* Call a user-defined function */
FigValue fig_call_function(FigFunction *fn, FigNode *call_node,
                           FigState *state);

/* Call a user-defined function with pre-evaluated arguments */
FigValue fig_call_function_args(FigFunction *fn, FigValue *args, int argc,
                                int line, FigState *state);

#endif
