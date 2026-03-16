/*
** fbvm.h — bytecode virtual machine
*/

#ifndef fbvm_h
#define fbvm_h

#include "fprefix.h"
#include "fchunk.h"
#include "fstate.h"

/* Execute a compiled chunk.  Returns 0 on success.
** If out_result is not NULL and the stack is non-empty at OP_HALT,
** the top-of-stack value is written to *out_result.
** OP_RETURN stores its value in state->return_value. */
int fig_bvm_execute(FigChunk *chunk, FigState *state, FigValue *out_result);

/* Call a user-defined function via bytecode */
FigValue fig_bvm_call_function(FigFunction *fn, FigValue *args, int argc,
                                int line, FigState *state);

#endif
