/*
** ferror.c — error reporting for FigC
*/

#include "ferror.h"

/* Find the start of a given 1-based line in source */
static const char *find_line_start(const char *source, int line) {
    const char *p = source;
    int cur = 1;
    while (*p && cur < line) {
        if (*p == '\n') cur++;
        p++;
    }
    return p;
}

/* Find the length of a line (until \n or \0) */
static int line_length(const char *start) {
    int len = 0;
    while (start[len] && start[len] != '\n') {
        len++;
    }
    return len;
}

/* Count digits in a number */
static int digit_count(int n) {
    if (n <= 0) return 1;
    int count = 0;
    while (n > 0) { count++; n /= 10; }
    return count;
}

void fig_error_report(const char *source, const char *filename,
                      int line, int col, const char *fmt, ...) {
    /* Header: file:line:col */
    fprintf(stderr, "\n");
    if (filename) {
        fprintf(stderr, "  \033[1;31merror\033[0m in \033[1m%s:%d:%d\033[0m\n",
                filename, line, col);
    } else {
        fprintf(stderr, "  \033[1;31merror\033[0m at \033[1mline %d:%d\033[0m\n",
                line, col);
    }

    /* Show the source line */
    if (source) {
        const char *ls = find_line_start(source, line);
        int len = line_length(ls);
        int gutter = digit_count(line);

        fprintf(stderr, "  %*s |\n", gutter, "");
        fprintf(stderr, "  %d | %.*s\n", line, len, ls);
        fprintf(stderr, "  %*s | ", gutter, "");

        /* Caret: spaces up to col, then ^ */
        for (int i = 1; i < col; i++) {
            fputc(' ', stderr);
        }
        fprintf(stderr, "\033[1;31m^\033[0m\n");
    }

    /* Error message */
    fprintf(stderr, "  ");
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fprintf(stderr, "\n\n");
}

void fig_runtime_error(FigState *state, int line, const char *fmt, ...) {
    char msg[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    /* If inside a try block, store message and longjmp */
    if (state->try_depth > 0) {
        strncpy(state->error_message, msg, sizeof(state->error_message) - 1);
        state->error_message[sizeof(state->error_message) - 1] = '\0';
        state->error_line = line;
        state->had_error = 1;
        longjmp(state->try_stack[state->try_depth - 1], 1);
    }

    if (!state->suppress_errors) {
        fig_error_report(state->source, state->filename, line, 0, "%s", msg);
    }
    state->had_error = 1;
}

void fig_warning_report(const char *source, const char *filename,
                        int line, int col, const char *fmt, ...) {
    /* Header: file:line:col */
    fprintf(stderr, "\n");
    if (filename) {
        fprintf(stderr, "  \033[1;33mwarning\033[0m in \033[1m%s:%d:%d\033[0m\n",
                filename, line, col);
    } else {
        fprintf(stderr, "  \033[1;33mwarning\033[0m at \033[1mline %d:%d\033[0m\n",
                line, col);
    }

    /* Show the source line */
    if (source) {
        const char *ls = find_line_start(source, line);
        int len = line_length(ls);
        int gutter = digit_count(line);

        fprintf(stderr, "  %*s |\n", gutter, "");
        fprintf(stderr, "  %d | %.*s\n", line, len, ls);
        fprintf(stderr, "  %*s | ", gutter, "");

        /* Caret: spaces up to col, then ^ */
        for (int i = 1; i < col; i++) {
            fputc(' ', stderr);
        }
        fprintf(stderr, "\033[1;33m^\033[0m\n");
    }

    /* Warning message */
    fprintf(stderr, "  ");
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fprintf(stderr, "\n\n");
}
