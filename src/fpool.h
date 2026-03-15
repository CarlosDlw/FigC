/*
** fpool.h — object pool for FigList and FigObject structs
*/

#ifndef fpool_h
#define fpool_h

#include "fprefix.h"
#include "fobject.h"

/* Acquire a FigList from the pool (or malloc if empty) */
FigList *fig_pool_list_acquire(void);

/* Release a FigList back to the pool (must have items already freed) */
void fig_pool_list_release(FigList *l);

/* Acquire a FigObject from the pool (or malloc if empty) */
FigObject *fig_pool_object_acquire(void);

/* Release a FigObject back to the pool (must have keys/values already freed) */
void fig_pool_object_release(FigObject *o);

/* Free all pooled memory (call at shutdown) */
void fig_pool_free_all(void);

#endif
