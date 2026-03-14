/*
** fmodlib_path.h — Path builtin module for FigC
*/

#ifndef fmodlib_path_h
#define fmodlib_path_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the path module. Returns a VAL_OBJECT with all functions. */
FigValue path_init(FigState *state);

#endif
