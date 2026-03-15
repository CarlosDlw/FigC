/*
** farena.c — bump allocator for temporary values in FigC
**
** A simple linear allocator with save/restore marks.
** All allocations are 8-byte aligned. The buffer grows if needed
** but never shrinks until fig_arena_free().
*/

#include "farena.h"
#include <stdlib.h>
#include <string.h>

#define ARENA_INIT_SIZE  (64 * 1024)  /* 64 KB initial */

static char  *arena_buf  = NULL;
static size_t arena_used = 0;
static size_t arena_cap  = 0;

void fig_arena_init(void) {
    arena_cap  = ARENA_INIT_SIZE;
    arena_buf  = malloc(arena_cap);
    arena_used = 0;
}

void *fig_arena_alloc(size_t size) {
    /* Align to 8 bytes */
    size = (size + 7) & ~(size_t)7;

    if (arena_used + size > arena_cap) {
        while (arena_used + size > arena_cap)
            arena_cap *= 2;
        arena_buf = realloc(arena_buf, arena_cap);
    }

    void *ptr = arena_buf + arena_used;
    arena_used += size;
    return ptr;
}

size_t fig_arena_save(void) {
    return arena_used;
}

void fig_arena_restore(size_t mark) {
    arena_used = mark;
}

void fig_arena_free(void) {
    free(arena_buf);
    arena_buf  = NULL;
    arena_used = 0;
    arena_cap  = 0;
}
