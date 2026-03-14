/*
** fdo.c — event loop and scheduler for FigC async
*/

#include "fdo.h"
#include "fcorolib.h"
#include "fstate.h"
#include "fvm.h"
#include "fmem.h"

/* ---- Time ---- */

int64_t fig_time_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

/* ---- Timer min-heap ---- */

static void timer_heap_swap(FigTimer *a, FigTimer *b) {
    FigTimer tmp = *a;
    *a = *b;
    *b = tmp;
}

static void timer_heap_sift_up(FigTimer *heap, int idx) {
    while (idx > 0) {
        int parent = (idx - 1) / 2;
        if (heap[parent].deadline_ms <= heap[idx].deadline_ms) break;
        timer_heap_swap(&heap[parent], &heap[idx]);
        idx = parent;
    }
}

static void timer_heap_sift_down(FigTimer *heap, int count, int idx) {
    while (1) {
        int smallest = idx;
        int left = 2 * idx + 1;
        int right = 2 * idx + 2;
        if (left < count && heap[left].deadline_ms < heap[smallest].deadline_ms)
            smallest = left;
        if (right < count && heap[right].deadline_ms < heap[smallest].deadline_ms)
            smallest = right;
        if (smallest == idx) break;
        timer_heap_swap(&heap[smallest], &heap[idx]);
        idx = smallest;
    }
}

/* ---- Ready queue (circular buffer) ---- */

int fig_loop_has_ready(FigEventLoop *loop) {
    return loop->ready_head != loop->ready_tail;
}

void fig_loop_enqueue(FigEventLoop *loop, FigFuture *f) {
    int next = (loop->ready_tail + 1) % loop->ready_cap;
    if (next == loop->ready_head) {
        /* grow the buffer */
        int old_cap = loop->ready_cap;
        int new_cap = old_cap * 2;
        FigFuture **new_buf = fig_alloc(sizeof(FigFuture *) * new_cap);
        int count = 0;
        int i = loop->ready_head;
        while (i != loop->ready_tail) {
            new_buf[count++] = loop->ready[i];
            i = (i + 1) % old_cap;
        }
        fig_free(loop->ready);
        loop->ready = new_buf;
        loop->ready_head = 0;
        loop->ready_tail = count;
        loop->ready_cap = new_cap;
        next = (loop->ready_tail + 1) % loop->ready_cap;
    }
    loop->ready[loop->ready_tail] = f;
    loop->ready_tail = next;
}

FigFuture *fig_loop_dequeue(FigEventLoop *loop) {
    if (loop->ready_head == loop->ready_tail) return NULL;
    FigFuture *f = loop->ready[loop->ready_head];
    loop->ready_head = (loop->ready_head + 1) % loop->ready_cap;
    return f;
}

/* ---- Event loop create/destroy ---- */

FigEventLoop *fig_loop_create(void) {
    FigEventLoop *loop = fig_alloc(sizeof(FigEventLoop));
    loop->timer_count = 0;
    loop->timer_cap = 16;
    loop->timers = fig_alloc(sizeof(FigTimer) * loop->timer_cap);

    loop->ready_cap = 32;
    loop->ready_head = 0;
    loop->ready_tail = 0;
    loop->ready = fig_alloc(sizeof(FigFuture *) * loop->ready_cap);

    loop->running = 0;
    loop->task_count = 0;
    return loop;
}

void fig_loop_destroy(FigEventLoop *loop) {
    if (!loop) return;
    fig_free(loop->timers);
    fig_free(loop->ready);
    fig_free(loop);
}

/* ---- Timers ---- */

void fig_loop_add_timer(FigEventLoop *loop, int64_t ms, FigFuture *f) {
    if (loop->timer_count >= loop->timer_cap) {
        loop->timer_cap *= 2;
        loop->timers = fig_realloc(loop->timers,
                                    sizeof(FigTimer) * loop->timer_cap);
    }
    int idx = loop->timer_count++;
    loop->timers[idx].deadline_ms = fig_time_ms() + ms;
    loop->timers[idx].future = f;
    timer_heap_sift_up(loop->timers, idx);
}

/* Pop the minimum timer */
static FigFuture *timer_heap_pop(FigEventLoop *loop) {
    if (loop->timer_count == 0) return NULL;
    FigFuture *f = loop->timers[0].future;
    loop->timer_count--;
    if (loop->timer_count > 0) {
        loop->timers[0] = loop->timers[loop->timer_count];
        timer_heap_sift_down(loop->timers, loop->timer_count, 0);
    }
    return f;
}

/* ---- Coroutine entry trampoline ---- */

/*
 * We pass the FigFuture pointer to the coroutine entry via a global.
 * This is needed because makecontext only accepts int arguments on some
 * platforms, and passing pointers through ints is non-portable for 64-bit.
 * The global is safe because we only set it right before fig_coro_resume()
 * and read it immediately at the start of the entry function, before any
 * other coroutine can run (cooperative scheduling).
 */
static FigFuture *g_entry_future = NULL;

static void async_fn_entry(void) {
    FigFuture *f = g_entry_future;
    FigState *task_state = f->task_state;
    FigFunction *fn = f->fn;

    /* Push scope and bind parameters */
    fig_state_push_scope(task_state);
    for (int i = 0; i < fn->param_count; i++) {
        FigValue arg = (i < f->argc) ? fig_value_copy(f->args[i]) : fig_null();
        fig_state_declare(task_state, fn->param_names[i], arg);
    }

    /* Restore captures */
    for (int i = 0; i < fn->capture_count; i++) {
        fig_state_declare(task_state, fn->captures[i].name,
                          fig_value_copy(fn->captures[i].value));
    }

    /* Execute the function body */
    fig_value_free(&task_state->return_value);
    task_state->return_value = fig_null();
    int status = fig_exec_statement(fn->body, task_state);
    (void)status;

    if (task_state->had_error) {
        f->state = FUTURE_REJECTED;
        f->value = fig_string("async function error");
    } else {
        f->state = FUTURE_RESOLVED;
        f->value = fig_value_copy(task_state->return_value);
    }

    fig_state_pop_scope(task_state);

    /* Mark coroutine as dead and return to scheduler */
    f->coro->state = CORO_DEAD;
    swapcontext(&f->coro->ctx, f->coro->scheduler_ctx);
}

/* ---- Future start ---- */

void fig_future_start(FigEventLoop *loop, FigFuture *f, struct FigState *parent) {
    if (f->state != FUTURE_PENDING) return;

    /* Create task state (clone parent's state) */
    f->task_state = fig_alloc(sizeof(FigState));
    fig_state_init(f->task_state);
    f->task_state->source = parent->source;
    f->task_state->filename = parent->filename;
    f->task_state->loop = loop;

    /* Copy parent variables into task state (shallow ref) */
    for (int i = 0; i < parent->var_count; i++) {
        fig_state_declare(f->task_state, parent->vars[i].name,
                          fig_value_copy(parent->vars[i].value));
    }

    /* Create coroutine */
    f->coro = fig_coro_create(async_fn_entry, f);
    f->task_state->current_coro = f->coro;
    f->state = FUTURE_RUNNING;

    loop->task_count++;
    fig_loop_enqueue(loop, f);
}

/* ---- Wake waiters ---- */

void fig_future_wake_waiters(FigEventLoop *loop, FigFuture *f) {
    for (int i = 0; i < f->waiter_count; i++) {
        FigFuture *w = f->waiters[i];
        if (w->coro && w->coro->state == CORO_SUSPENDED) {
            fig_loop_enqueue(loop, w);
        }
    }
    f->waiter_count = 0;
}

/* ---- Main loop ---- */

void fig_loop_run(FigEventLoop *loop) {
    loop->running = 1;

    while (loop->task_count > 0) {
        int64_t now = fig_time_ms();

        /* 1. Process expired timers */
        while (loop->timer_count > 0 &&
               loop->timers[0].deadline_ms <= now) {
            FigFuture *f = timer_heap_pop(loop);
            if (f->cancelled) {
                f->state = FUTURE_CANCELLED;
                fig_future_wake_waiters(loop, f);
                loop->task_count--;
                continue;
            }
            f->state = FUTURE_RESOLVED;
            f->value = fig_null();
            fig_future_wake_waiters(loop, f);
            loop->task_count--;
        }

        /* 2. Run ready queue */
        int ran = 0;
        while (fig_loop_has_ready(loop)) {
            FigFuture *f = fig_loop_dequeue(loop);
            if (f->cancelled) {
                if (f->coro) f->coro->state = CORO_DEAD;
                f->state = FUTURE_CANCELLED;
                fig_future_wake_waiters(loop, f);
                loop->task_count--;
                continue;
            }
            g_entry_future = f;
            fig_coro_resume(f->coro, &loop->scheduler_ctx);
            ran = 1;

            if (f->coro->state == CORO_DEAD) {
                fig_future_wake_waiters(loop, f);
                loop->task_count--;
            }
        }

        /* 3. If no work done and timers pending, sleep until next timer */
        if (!ran && loop->timer_count > 0) {
            int64_t wait = loop->timers[0].deadline_ms - fig_time_ms();
            if (wait > 0) {
                struct timespec ts;
                ts.tv_sec = wait / 1000;
                ts.tv_nsec = (wait % 1000) * 1000000;
                nanosleep(&ts, NULL);
            }
        }

        /* 4. If nothing at all, break to avoid busy loop */
        if (!ran && loop->timer_count == 0 && !fig_loop_has_ready(loop)) {
            break;
        }
    }

    loop->running = 0;
}
