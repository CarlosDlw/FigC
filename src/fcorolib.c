/*
** fcorolib.c — coroutine engine for FigC async
*/

#include "fcorolib.h"
#include "fmem.h"

FigCoroutine *fig_coro_create(void (*entry)(void), struct FigFuture *future) {
    FigCoroutine *coro = fig_alloc(sizeof(FigCoroutine));
    coro->stack = fig_alloc(FIG_CORO_STACK_SIZE);
    coro->state = CORO_READY;
    coro->future = future;
    coro->scheduler_ctx = NULL;

    getcontext(&coro->ctx);
    coro->ctx.uc_stack.ss_sp = coro->stack;
    coro->ctx.uc_stack.ss_size = FIG_CORO_STACK_SIZE;
    coro->ctx.uc_stack.ss_flags = 0;
    coro->ctx.uc_link = NULL;  /* we handle return via swapcontext */

    makecontext(&coro->ctx, entry, 0);

    return coro;
}

void fig_coro_resume(FigCoroutine *coro, ucontext_t *scheduler) {
    coro->scheduler_ctx = scheduler;
    coro->state = CORO_RUNNING;
    swapcontext(scheduler, &coro->ctx);
    /* returns here when coroutine yields or dies */
}

void fig_coro_yield(FigCoroutine *coro) {
    coro->state = CORO_SUSPENDED;
    swapcontext(&coro->ctx, coro->scheduler_ctx);
    /* returns here when scheduler resumes us */
}

void fig_coro_destroy(FigCoroutine *coro) {
    if (!coro) return;
    fig_free(coro->stack);
    fig_free(coro);
}
