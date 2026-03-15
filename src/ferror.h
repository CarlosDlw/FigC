/*
** ferror.h — error reporting for FigC
*/

#ifndef ferror_h
#define ferror_h

#include "fprefix.h"
#include "fstate.h"

/* Report a pretty error with source line, caret, filename, etc.
** source:   full source code
** filename: path to the file (can be NULL)
** line:     1-based line number
** col:      1-based column number
** fmt, ...: printf-style error message
*/
void fig_error_report(const char *source, const char *filename,
                      int line, int col, const char *fmt, ...);

/* Report a runtime error (formats message, then calls fig_error_report) */
void fig_runtime_error(FigState *state, int line, const char *fmt, ...);

/* Report a warning with source line, caret, filename, etc.
** Same format as fig_error_report but uses yellow "warning" label.
** Warnings do not block execution.
*/
void fig_warning_report(const char *source, const char *filename,
                        int line, int col, const char *fmt, ...);

/* ---- Diagnostic collector (for LSP) ---- */

typedef struct {
    int line;
    int col;
    int severity;  /* 1=error, 2=warning */
    char message[512];
} FigDiagnostic;

typedef struct {
    FigDiagnostic *items;
    int count;
    int capacity;
} FigDiagList;

void fig_diag_init(FigDiagList *list);
void fig_diag_free(FigDiagList *list);
void fig_diag_clear(FigDiagList *list);

/* When set, errors/warnings are pushed to this list instead of stderr */
void fig_diag_set_sink(FigDiagList *sink);

#endif
