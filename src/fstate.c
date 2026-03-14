/*
** fstate.c — interpreter state (variable storage)
*/

#include "fstate.h"
#include "fmem.h"
#include "ferror.h"
#include "figconf.h"
#include <string.h>

void fig_state_init(FigState *state) {
    state->var_count = 0;
    state->scope_depth = 0;
    state->return_value.type = VAL_NULL;
    state->had_error = 0;
    state->suppress_errors = 0;
    state->try_depth = 0;
    state->error_message[0] = '\0';
    state->error_line = 0;
    state->loop = NULL;
    state->current_coro = NULL;
}

void fig_state_free(FigState *state) {
    for (int i = 0; i < state->var_count; i++) {
        fig_free(state->vars[i].name);
        fig_value_free(&state->vars[i].value);
    }
    state->var_count = 0;
    fig_value_free(&state->return_value);
}

void fig_state_declare(FigState *state, const char *name, FigValue value) {
    /* Always creates a new variable in the current scope */
    if (state->var_count >= FIG_MAX_VARS) {
        fig_error_report(state->source, state->filename, 0, 0,
                         "too many variables (limit %d)", FIG_MAX_VARS);
        exit(EXIT_FAILURE);
    }
    if (strlen(name) > FIG_MAX_IDENT) {
        fig_error_report(state->source, state->filename, 0, 0,
                         "variable name too long (limit %d)", FIG_MAX_IDENT);
        exit(EXIT_FAILURE);
    }
    state->vars[state->var_count].name = fig_strdup(name);
    state->vars[state->var_count].value = value;
    state->var_count++;
}

void fig_state_set(FigState *state, const char *name, FigValue value) {
    /* Search backwards — inner scopes first */
    for (int i = state->var_count - 1; i >= 0; i--) {
        if (strcmp(state->vars[i].name, name) == 0) {
            fig_value_free(&state->vars[i].value);
            state->vars[i].value = value;
            return;
        }
    }
    /* Not found — create in current scope */
    fig_state_declare(state, name, value);
}

FigValue *fig_state_get(FigState *state, const char *name) {
    /* Search backwards — inner scopes shadow outer */
    for (int i = state->var_count - 1; i >= 0; i--) {
        if (strcmp(state->vars[i].name, name) == 0) {
            return &state->vars[i].value;
        }
    }
    return NULL;
}

void fig_state_push_scope(FigState *state) {
    if (state->scope_depth >= FIG_MAX_DEPTH) {
        fig_error_report(state->source, state->filename, 0, 0,
                         "scope nesting too deep (limit %d)", FIG_MAX_DEPTH);
        exit(EXIT_FAILURE);
    }
    state->scope_marks[state->scope_depth] = state->var_count;
    state->scope_depth++;
}

void fig_state_pop_scope(FigState *state) {
    if (state->scope_depth <= 0) return;
    state->scope_depth--;
    int mark = state->scope_marks[state->scope_depth];
    for (int i = state->var_count - 1; i >= mark; i--) {
        fig_free(state->vars[i].name);
        fig_value_free(&state->vars[i].value);
    }
    state->var_count = mark;
}
