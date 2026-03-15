/*
** fintern.c — string interning for FigC
**
** Uses a hash table with open addressing (linear probing).
** Each interned string has an InternHeader stored immediately before
** the string data, giving O(1) ref/unref via pointer arithmetic.
*/

#include "fintern.h"
#include "fmem.h"
#include <stdint.h>

#define INTERN_INIT_CAP   256
#define INTERN_LOAD_PCT   75   /* resize when 75% full */

/* Header stored before each interned string's content */
typedef struct {
    uint32_t hash;
    int      ref_count;
} InternHeader;

/* Get header from string pointer */
#define INTERN_HDR(s)  ((InternHeader *)(void *)(s) - 1)

/* Hash table: array of pointers to interned string content */
static char **intern_tbl  = NULL;
static int    intern_cnt  = 0;
static int    intern_cap  = 0;

/* FNV-1a hash */
static uint32_t fnv1a(const char *s) {
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= *p;
        h *= 16777619u;
    }
    return h;
}

static void intern_init(void) {
    intern_cap = INTERN_INIT_CAP;
    intern_tbl = fig_alloc(sizeof(char *) * intern_cap);
    memset(intern_tbl, 0, sizeof(char *) * intern_cap);
    intern_cnt = 0;
}

static void intern_resize(void) {
    int old_cap = intern_cap;
    char **old  = intern_tbl;

    intern_cap *= 2;
    intern_tbl = fig_alloc(sizeof(char *) * intern_cap);
    memset(intern_tbl, 0, sizeof(char *) * intern_cap);

    for (int i = 0; i < old_cap; i++) {
        if (old[i]) {
            uint32_t h   = INTERN_HDR(old[i])->hash;
            uint32_t idx = h & (uint32_t)(intern_cap - 1);
            while (intern_tbl[idx])
                idx = (idx + 1) & (uint32_t)(intern_cap - 1);
            intern_tbl[idx] = old[i];
        }
    }
    fig_free(old);
}

char *fig_intern(const char *s) {
    if (!s) return NULL;
    if (!intern_tbl) intern_init();

    uint32_t h   = fnv1a(s);
    uint32_t idx = h & (uint32_t)(intern_cap - 1);

    /* Probe for existing entry */
    while (intern_tbl[idx]) {
        InternHeader *eh = INTERN_HDR(intern_tbl[idx]);
        if (eh->hash == h && strcmp(intern_tbl[idx], s) == 0) {
            eh->ref_count++;
            return intern_tbl[idx];
        }
        idx = (idx + 1) & (uint32_t)(intern_cap - 1);
    }

    /* Resize if needed before insert */
    if ((intern_cnt + 1) * 100 > intern_cap * INTERN_LOAD_PCT) {
        intern_resize();
        /* Recompute index in new table */
        idx = h & (uint32_t)(intern_cap - 1);
        while (intern_tbl[idx])
            idx = (idx + 1) & (uint32_t)(intern_cap - 1);
    }

    /* Allocate header + string content */
    size_t len = strlen(s);
    InternHeader *hdr = fig_alloc(sizeof(InternHeader) + len + 1);
    hdr->hash      = h;
    hdr->ref_count = 1;
    char *str = (char *)(hdr + 1);
    memcpy(str, s, len + 1);

    intern_tbl[idx] = str;
    intern_cnt++;
    return str;
}

void fig_intern_ref(char *s) {
    if (s) INTERN_HDR(s)->ref_count++;
}

void fig_intern_release(char *s) {
    if (s) INTERN_HDR(s)->ref_count--;
}

void fig_intern_free_all(void) {
    if (!intern_tbl) return;
    for (int i = 0; i < intern_cap; i++) {
        if (intern_tbl[i])
            fig_free(INTERN_HDR(intern_tbl[i]));
    }
    fig_free(intern_tbl);
    intern_tbl = NULL;
    intern_cnt = 0;
    intern_cap = 0;
}
