/*
** fmodlib_math.h — Math builtin module for FigC
*/

#ifndef fmodlib_math_h
#define fmodlib_math_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the math module. Returns a VAL_OBJECT with all functions. */
FigValue math_mod_init(FigState *state);

#endif
