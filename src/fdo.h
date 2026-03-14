/*
** fdo.h — event loop and scheduler for FigC async
*/

#ifndef fdo_h
#define fdo_h

#include "fprefix.h"
#include "fobject.h"
#include "fcorolib.h"
#include <sys/time.h>
#include <time.h>

typedef struct FigTimer {
    int64_t     deadline_ms;   /* absolute timestamp */
    FigFuture  *future;
} FigTimer;

typedef struct FigEventLoop {
    /* timers (min-heap by deadline) */
    FigTimer     *timers;
    int           timer_count;
    int           timer_cap;

    /* ready queue (FIFO circular buffer) */
    FigFuture   **ready;
    int           ready_head;
    int           ready_tail;
    int           ready_cap;

    /* control */
    int           running;
    int           task_count;
    ucontext_t    scheduler_ctx;
} FigEventLoop;

/* Create/destroy event loop */
FigEventLoop *fig_loop_create(void);
void fig_loop_destroy(FigEventLoop *loop);

/* Run the event loop until all tasks finish */
void fig_loop_run(FigEventLoop *loop);

/* Add a timer (sleeps ms milliseconds, then resolves future) */
void fig_loop_add_timer(FigEventLoop *loop, int64_t ms, FigFuture *f);

/* Enqueue a future into the ready queue */
void fig_loop_enqueue(FigEventLoop *loop, FigFuture *f);

/* Check if ready queue has items */
int fig_loop_has_ready(FigEventLoop *loop);

/* Dequeue from ready queue */
FigFuture *fig_loop_dequeue(FigEventLoop *loop);

/* Start a future (create coroutine, enqueue) */
void fig_future_start(FigEventLoop *loop, FigFuture *f, struct FigState *parent);

/* Wake all futures waiting on f */
void fig_future_wake_waiters(FigEventLoop *loop, FigFuture *f);

/* Get current time in milliseconds */
int64_t fig_time_ms(void);

#endif
