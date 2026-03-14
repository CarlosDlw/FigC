/*
** fmodlib_date.h — date/time builtin module for FigC
*/

#ifndef fmodlib_date_h
#define fmodlib_date_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the date module. Returns a VAL_OBJECT with all functions. */
FigValue date_init(FigState *state);

#endif
