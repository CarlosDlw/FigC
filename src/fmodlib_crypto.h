/*
** fmodlib_crypto.h — crypto builtin module for FigC
*/

#ifndef fmodlib_crypto_h
#define fmodlib_crypto_h

#include "fobject.h"
#include "fstate.h"

/* Initialize the crypto module. Returns a VAL_OBJECT with all functions. */
FigValue crypto_init(FigState *state);

#endif
