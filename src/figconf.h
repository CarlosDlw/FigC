/*
** figconf.h — configuration for FigC
*/

#ifndef figconf_h
#define figconf_h

#define FIG_VERSION_MAJOR   "0"
#define FIG_VERSION_MINOR   "1"
#define FIG_VERSION_RELEASE "0"
#define FIG_VERSION         "FigC " FIG_VERSION_MAJOR "." FIG_VERSION_MINOR
#define FIG_COPYRIGHT       "Copyright (C) 2026 Carlos"

/* Maximum length for identifiers */
#define FIG_MAX_IDENT       256

/* Maximum number of variables in scope */
#define FIG_MAX_VARS        1024

/* Maximum string length */
#define FIG_MAX_STRING      (1024 * 1024)

/* Maximum function call arguments */
#define FIG_MAX_ARGS        255

/* Maximum AST children */
#define FIG_MAX_CHILDREN    4096

/* Maximum parser recursion depth */
#define FIG_MAX_DEPTH       200

/* Maximum loop iterations (safety against infinite loops) */
#define FIG_MAX_ITERATIONS  1000000

/* Coroutine stack size (64 KB per coroutine) */
#define FIG_CORO_STACK_SIZE (64 * 1024)

#endif
