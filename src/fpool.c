/*
** fpool.c — object pool for FigList and FigObject structs
**
** Uses intrusive free-lists: when a struct is released, its memory
** is reused to store the next-pointer. This avoids any extra allocation
** for the pool bookkeeping.
*/

#include "fpool.h"
#include "fmem.h"

typedef struct PoolNode {
    struct PoolNode *next;
} PoolNode;

static PoolNode *list_pool   = NULL;
static PoolNode *object_pool = NULL;

FigList *fig_pool_list_acquire(void) {
    if (list_pool) {
        PoolNode *node = list_pool;
        list_pool = node->next;
        return (FigList *)node;
    }
    return fig_alloc(sizeof(FigList));
}

void fig_pool_list_release(FigList *l) {
    PoolNode *node = (PoolNode *)l;
    node->next = list_pool;
    list_pool = node;
}

FigObject *fig_pool_object_acquire(void) {
    if (object_pool) {
        PoolNode *node = object_pool;
        object_pool = node->next;
        return (FigObject *)node;
    }
    return fig_alloc(sizeof(FigObject));
}

void fig_pool_object_release(FigObject *o) {
    PoolNode *node = (PoolNode *)o;
    node->next = object_pool;
    object_pool = node;
}

void fig_pool_free_all(void) {
    while (list_pool) {
        PoolNode *next = list_pool->next;
        fig_free(list_pool);
        list_pool = next;
    }
    while (object_pool) {
        PoolNode *next = object_pool->next;
        fig_free(object_pool);
        object_pool = next;
    }
}
