/*
** fchunk.c — bytecode chunk implementation
*/

#include "fchunk.h"
#include "fmem.h"

#define CHUNK_INIT_CAP  256
#define CONST_INIT_CAP  64

void fig_chunk_init(FigChunk *chunk) {
    chunk->code     = NULL;
    chunk->count    = 0;
    chunk->capacity = 0;

    chunk->constants     = NULL;
    chunk->const_count    = 0;
    chunk->const_capacity = 0;
}

void fig_chunk_free(FigChunk *chunk) {
    fig_free(chunk->code);
    fig_free(chunk->constants);
    fig_chunk_init(chunk);
}

int fig_chunk_emit(FigChunk *chunk, uint8_t op, uint32_t arg, int line) {
    if (chunk->count >= chunk->capacity) {
        int new_cap = chunk->capacity < CHUNK_INIT_CAP
                      ? CHUNK_INIT_CAP
                      : chunk->capacity * 2;
        chunk->code = fig_realloc(chunk->code,
                                  (size_t)new_cap * sizeof(FigInstr));
        chunk->capacity = new_cap;
    }
    int idx = chunk->count++;
    chunk->code[idx].op   = op;
    chunk->code[idx].arg  = arg;
    chunk->code[idx].line = line;
    return idx;
}

int fig_chunk_add_const(FigChunk *chunk, FigValue value) {
    if (chunk->const_count >= chunk->const_capacity) {
        int new_cap = chunk->const_capacity < CONST_INIT_CAP
                      ? CONST_INIT_CAP
                      : chunk->const_capacity * 2;
        chunk->constants = fig_realloc(chunk->constants,
                                       (size_t)new_cap * sizeof(FigValue));
        chunk->const_capacity = new_cap;
    }
    int idx = chunk->const_count++;
    chunk->constants[idx] = value;
    return idx;
}

void fig_chunk_patch(FigChunk *chunk, int index, uint32_t arg) {
    chunk->code[index].arg = arg;
}
