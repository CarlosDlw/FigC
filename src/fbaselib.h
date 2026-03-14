/*
** fbaselib.h — built-in functions for FigC
*/

#ifndef fbaselib_h
#define fbaselib_h

#include "fobject.h"
#include "fparser.h"
#include "fstate.h"

/* Try to call a built-in function by name.
** Returns 1 if handled (result is set), 0 if not a built-in. */
int fig_builtin_call(FigNode *node, FigState *state, FigValue *result);

#endif
