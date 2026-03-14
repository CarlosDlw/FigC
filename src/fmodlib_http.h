/*
** fmodlib_http.h — HTTP client builtin module for FigC
*/

#ifndef fmodlib_http_h
#define fmodlib_http_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the http module. Returns a VAL_OBJECT with all functions. */
FigValue http_init(FigState *state);

#endif
