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

/* Capture free variables from struct method bodies into def->captures */
void fig_struct_capture(FigStructDef *def, FigNode **method_nodes,
                        int method_count, FigState *state);

#endif
