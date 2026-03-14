/*
** fmodlib_ffi.h — FFI builtin module for FigC
*/

#ifndef fmodlib_ffi_h
#define fmodlib_ffi_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the ffi module. Returns a VAL_OBJECT with all functions. */
FigValue ffi_init(FigState *state);

#endif
