/*
** fstate.h — interpreter state (variable storage)
*/

#ifndef fstate_h
#define fstate_h

#include "fobject.h"
#include "figconf.h"
#include <setjmp.h>

/* Maximum nesting depth for try/onerror blocks */
#define FIG_MAX_TRY_DEPTH 64

/* Forward declarations for async */
struct FigEventLoop;
struct FigCoroutine;

typedef struct FigVar {
    char *name;
    FigValue value;
} FigVar;

typedef struct FigState {
    FigVar vars[FIG_MAX_VARS];
    int var_count;
    int scope_marks[FIG_MAX_DEPTH];
    int scope_depth;
    const char *source;
    const char *filename;
    FigValue return_value;
    int had_error;
    int suppress_errors;
    jmp_buf try_stack[FIG_MAX_TRY_DEPTH];
    int try_depth;
    char error_message[512];
    int error_line;
    struct FigEventLoop *loop;        /* active event loop (NULL if sync) */
    struct FigCoroutine *current_coro; /* running coroutine (NULL if sync) */
} FigState;

void fig_state_init(FigState *state);
void fig_state_free(FigState *state);

/* Declare a new variable in the current scope (for 'let') */
void fig_state_declare(FigState *state, const char *name, FigValue value);

/* Set an existing variable (searches all scopes, inner first) */
void fig_state_set(FigState *state, const char *name, FigValue value);

/* Get a variable (returns pointer, or NULL if not found) */
FigValue *fig_state_get(FigState *state, const char *name);

/* Push a new scope (saves current var_count) */
void fig_state_push_scope(FigState *state);

/* Pop current scope (frees vars created in it) */
void fig_state_pop_scope(FigState *state);

#endif
