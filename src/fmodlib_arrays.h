/*
** fmodlib_arrays.h — arrays builtin module for FigC
*/

#ifndef fmodlib_arrays_h
#define fmodlib_arrays_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the arrays module. Returns a VAL_OBJECT with all functions. */
FigValue arrays_init(FigState *state);

#endif
