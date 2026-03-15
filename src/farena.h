/*
** farena.h — bump allocator for temporary values in FigC
*/

#ifndef farena_h
#define farena_h

#include "fprefix.h"

/* Initialize the temp arena (call once at startup) */
void fig_arena_init(void);

/* Allocate from the arena (8-byte aligned, O(1) bump) */
void *fig_arena_alloc(size_t size);

/* Save the current position (for nested save/restore) */
size_t fig_arena_save(void);

/* Restore to a saved position (O(1) mass free) */
void fig_arena_restore(size_t mark);

/* Free the arena buffer (call at shutdown) */
void fig_arena_free(void);

#endif
