/*
** fmem.h — memory allocation wrappers
*/

#ifndef fmem_h
#define fmem_h

#include "fprefix.h"

void *fig_alloc(size_t size);
void *fig_realloc(void *ptr, size_t size);
void fig_free(void *ptr);
char *fig_strdup(const char *s);

#endif
