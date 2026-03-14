/*
** fmodule.h — module registry for FigC
*/

#ifndef fmodule_h
#define fmodule_h

#include "fobject.h"
#include "fstate.h"

/* Load a builtin module by name. Returns a VAL_OBJECT with native functions.
** Returns VAL_NULL if the module is not found. */
FigValue fig_module_load(const char *name, FigState *state);

/* Check if a name is a builtin module */
int fig_module_is_builtin(const char *name);

/* Load a file module. Resolves path relative to importer_dir.
** Returns a VAL_OBJECT with exported declarations.
** Returns VAL_NULL on error (file not found, parse/check/exec error, cycle). */
FigValue fig_module_load_file(const char *rel_path, const char *importer_file,
                              FigState *state);

/* Free the global module cache (call at program exit) */
void fig_module_cache_free(void);

#endif
