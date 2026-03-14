/*
** fcorolib.h — coroutine engine for FigC async
*/

#ifndef fcorolib_h
#define fcorolib_h

#include "fprefix.h"
#include "figconf.h"
#include <ucontext.h>

typedef enum {
    CORO_READY,
    CORO_RUNNING,
    CORO_SUSPENDED,
    CORO_DEAD
} FigCoroState;

/* Forward declarations */
struct FigFuture;

typedef struct FigCoroutine {
    ucontext_t     ctx;
    ucontext_t    *scheduler_ctx;  /* pointer back to scheduler context */
    char          *stack;
    FigCoroState   state;
    struct FigFuture *future;      /* owning future */
} FigCoroutine;

/* Create a coroutine with its own stack */
FigCoroutine *fig_coro_create(void (*entry)(void), struct FigFuture *future);

/* Scheduler -> coroutine (resume execution) */
void fig_coro_resume(FigCoroutine *coro, ucontext_t *scheduler);

/* Coroutine -> scheduler (suspend / yield) */
void fig_coro_yield(FigCoroutine *coro);

/* Free coroutine stack and struct */
void fig_coro_destroy(FigCoroutine *coro);

#endif
