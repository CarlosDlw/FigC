/*
** fmodlib_test.h — figtest builtin module for FigC
*/

#ifndef fmodlib_test_h
#define fmodlib_test_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the figtest module. Returns a VAL_OBJECT with all functions. */
FigValue figtest_init(FigState *state);

/* Run all registered tests and print the summary. Called by `fig test`. */
void figtest_run_and_summarize(FigState *state);

/* Reset the module state (free allocated resources). */
void figtest_cleanup(void);

#endif
