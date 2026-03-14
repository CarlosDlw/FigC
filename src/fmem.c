/*
** fmem.c — memory allocation wrappers
*/

#include "fmem.h"

void *fig_alloc(size_t size) {
    void *ptr = malloc(size);
    if (!ptr && size > 0) {
        fprintf(stderr, "fig: out of memory\n");
        exit(EXIT_FAILURE);
    }
    return ptr;
}

void *fig_realloc(void *ptr, size_t size) {
    void *nptr = realloc(ptr, size);
    if (!nptr && size > 0) {
        fprintf(stderr, "fig: out of memory\n");
        exit(EXIT_FAILURE);
    }
    return nptr;
}

void fig_free(void *ptr) {
    free(ptr);
}

char *fig_strdup(const char *s) {
    size_t len = strlen(s) + 1;
    char *dup = fig_alloc(len);
    memcpy(dup, s, len);
    return dup;
}
