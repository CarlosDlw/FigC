/*
** fcompiler.h — AST to bytecode compiler
*/

#ifndef fcompiler_h
#define fcompiler_h

#include "fchunk.h"
#include "fparser.h"

/* Compile an AST program into a bytecode chunk.
** Returns 0 on success, non-zero on error. */
int fig_compile(FigNode *program, FigChunk *chunk);

/* Compile a single expression into a chunk (adds OP_HALT at end).
** Saves and restores internal compiler state so it is safe to call
** from within the VM (reentrant for sub-compilations). */
void fig_compile_expr_to_chunk(FigChunk *chunk, FigNode *node);

/* Compile a single statement / block into a chunk (adds OP_HALT at end). */
void fig_compile_body_to_chunk(FigChunk *chunk, FigNode *body);

#endif
