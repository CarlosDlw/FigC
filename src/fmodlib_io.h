/*
** fmodlib_io.h — I/O builtin module for FigC
*/

#ifndef fmodlib_io_h
#define fmodlib_io_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the io module. Returns a VAL_OBJECT with all functions. */
FigValue io_init(FigState *state);

#endif
