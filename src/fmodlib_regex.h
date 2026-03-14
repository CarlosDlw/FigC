/*
** fmodlib_regex.h — Regex builtin module for FigC
*/

#ifndef fmodlib_regex_h
#define fmodlib_regex_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the regex module. Returns a VAL_OBJECT with all functions. */
FigValue regex_init(FigState *state);

#endif
