/*
** fintern.h — string interning for FigC
*/

#ifndef fintern_h
#define fintern_h

#include "fprefix.h"

/* Intern a string. Returns pointer to the interned copy.
** If the string already exists in the table, bumps ref count
** and returns the existing pointer. Otherwise, stores a new copy. */
char *fig_intern(const char *s);

/* Increment ref count for an interned string (O(1)) */
void fig_intern_ref(char *s);

/* Decrement ref count for an interned string (O(1)) */
void fig_intern_release(char *s);

/* Free all interned strings and the table (shutdown) */
void fig_intern_free_all(void);

#endif
