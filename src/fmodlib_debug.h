/*
** fmodlib_debug.h — debug/inspection builtin module for FigC
*/

#ifndef fmodlib_debug_h
#define fmodlib_debug_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the debug module. Returns a VAL_OBJECT with all functions. */
FigValue debug_init(FigState *state);

#endif
