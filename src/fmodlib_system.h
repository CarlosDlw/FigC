/*
** fmodlib_system.h — system utilities module for FigC
*/

#ifndef fmodlib_system_h
#define fmodlib_system_h

#include "fobject.h"
#include "fstate.h"

/* Call from main() before running any script to expose CLI args */
void system_set_args(int argc, char **argv);

FigValue system_init(FigState *state);

#endif
