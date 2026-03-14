/*
** fstring.h — string operations
*/

#ifndef fstring_h
#define fstring_h

#include "fprefix.h"

/* Concatenate two strings (caller must free) */
char *fig_str_concat(const char *a, const char *b);

/* Process escape sequences in a string (caller must free) */
char *fig_str_unescape(const char *s, int len);

#endif
