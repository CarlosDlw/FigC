/*
** fchunk.h — bytecode chunk (instruction + constant pool)
*/

#ifndef fchunk_h
#define fchunk_h

#include "fprefix.h"
#include "fobject.h"
#include "fopcode.h"

/* A single bytecode instruction: opcode + 24-bit operand */
typedef struct {
    uint8_t  op;
    uint32_t arg;
    int      line;      /* source line for error reporting */
} FigInstr;

/* A chunk of bytecode with its constant pool */
typedef struct {
    FigInstr *code;
    int       count;
    int       capacity;

    FigValue *constants;
    int       const_count;
    int       const_capacity;
} FigChunk;

void fig_chunk_init(FigChunk *chunk);
void fig_chunk_free(FigChunk *chunk);

/* Emit one instruction, returns its index */
int  fig_chunk_emit(FigChunk *chunk, uint8_t op, uint32_t arg, int line);

/* Add a constant, returns its index in the pool */
int  fig_chunk_add_const(FigChunk *chunk, FigValue value);

/* Patch the arg of a previously emitted instruction */
void fig_chunk_patch(FigChunk *chunk, int index, uint32_t arg);

#endif
