/*
** fregistry.c — manage ~/.fig/registry.json
**
** Implements a minimal JSON reader/writer for the registry format.
** Only handles the specific structure defined in data.md section 2.
*/

#include "fregistry.h"
#include "fmem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>

/* ================================================================
**  Path helpers
** ================================================================ */

static char *get_home(void) {
    const char *home = getenv("HOME");
    if (!home) home = "/tmp";
    return fig_strdup(home);
}

char *fig_registry_path(void) {
    char *home = get_home();
    size_t len = strlen(home) + 32;
    char *path = fig_alloc(len);
    snprintf(path, len, "%s/.fig/registry.json", home);
    fig_free(home);
    return path;
}

int fig_registry_ensure_dirs(void) {
    char *home = get_home();
    char buf[1024];
    struct stat st;

    snprintf(buf, sizeof(buf), "%s/.fig", home);
    if (stat(buf, &st) != 0) {
        if (mkdir(buf, 0755) != 0) { fig_free(home); return -1; }
    }

    snprintf(buf, sizeof(buf), "%s/.fig/libs", home);
    if (stat(buf, &st) != 0) {
        if (mkdir(buf, 0755) != 0) { fig_free(home); return -1; }
    }

    fig_free(home);
    return 0;
}

/* ================================================================
**  Mini JSON parser (read-only, registry-specific)
** ================================================================ */

typedef struct {
    const char *src;
    int pos;
} JsonReader;

static void jr_skip_ws(JsonReader *r) {
    while (r->src[r->pos] &&
           (r->src[r->pos] == ' ' || r->src[r->pos] == '\t' ||
            r->src[r->pos] == '\n' || r->src[r->pos] == '\r'))
        r->pos++;
}

static char jr_peek(JsonReader *r) {
    jr_skip_ws(r);
    return r->src[r->pos];
}

static char jr_next(JsonReader *r) {
    jr_skip_ws(r);
    return r->src[r->pos++];
}

/* Parse a JSON string (expects opening "). Returns fig_alloc'd string. */
static char *jr_parse_string(JsonReader *r) {
    jr_skip_ws(r);
    if (r->src[r->pos] != '"') return NULL;
    r->pos++; /* skip opening " */

    /* Find closing quote, handling escaped characters */
    int start = r->pos;
    while (r->src[r->pos] && r->src[r->pos] != '"') {
        if (r->src[r->pos] == '\\') r->pos++; /* skip escaped char */
        r->pos++;
    }
    if (r->src[r->pos] != '"') return NULL;

    int len = r->pos - start;
    char *val = fig_alloc(len + 1);
    memcpy(val, r->src + start, len);
    val[len] = '\0';
    r->pos++; /* skip closing " */
    return val;
}

/* Parse a JSON array of strings: ["a", "b", "c"] */
static int jr_parse_string_array(JsonReader *r, char **out, int max,
                                 int *count) {
    *count = 0;
    if (jr_next(r) != '[') return -1;

    while (jr_peek(r) != ']' && r->src[r->pos]) {
        if (*count >= max) return -1;
        char *val = jr_parse_string(r);
        if (!val) return -1;
        out[(*count)++] = val;
        if (jr_peek(r) == ',') r->pos++;
    }
    if (r->src[r->pos]) r->pos++; /* skip ] */
    return 0;
}

/* Parse a single registry entry (the value object). */
static int jr_parse_entry(JsonReader *r, FigRegEntry *e) {
    memset(e, 0, sizeof(*e));
    if (jr_next(r) != '{') return -1;

    while (jr_peek(r) != '}' && r->src[r->pos]) {
        char *field = jr_parse_string(r);
        if (!field) return -1;

        if (jr_next(r) != ':') { fig_free(field); return -1; }

        if (strcmp(field, "author") == 0) {
            e->author = jr_parse_string(r);
        } else if (strcmp(field, "name") == 0) {
            e->name = jr_parse_string(r);
        } else if (strcmp(field, "version") == 0) {
            e->version = jr_parse_string(r);
        } else if (strcmp(field, "description") == 0) {
            e->description = jr_parse_string(r);
        } else if (strcmp(field, "main") == 0) {
            e->main_file = jr_parse_string(r);
        } else if (strcmp(field, "source") == 0) {
            e->source = jr_parse_string(r);
        } else if (strcmp(field, "path") == 0) {
            e->path = jr_parse_string(r);
        } else if (strcmp(field, "deps") == 0) {
            jr_parse_string_array(r, e->deps, FIG_REG_MAX_DEPS, &e->dep_count);
        } else {
            /* skip unknown value — simple: skip string or array */
            jr_skip_ws(r);
            if (r->src[r->pos] == '"') {
                char *skip = jr_parse_string(r);
                fig_free(skip);
            } else if (r->src[r->pos] == '[') {
                char *arr[1];
                int c = 0;
                jr_parse_string_array(r, arr, 0, &c);
            }
        }

        fig_free(field);
        if (jr_peek(r) == ',') r->pos++;
    }
    if (r->src[r->pos]) r->pos++; /* skip } */
    return 0;
}

/* ================================================================
**  Registry load (JSON → struct)
** ================================================================ */

int fig_registry_load(FigRegistry *reg) {
    memset(reg, 0, sizeof(*reg));

    char *path = fig_registry_path();
    FILE *f = fopen(path, "rb");
    fig_free(path);

    if (!f) return 0; /* file doesn't exist = empty registry */

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *buf = fig_alloc(size + 1);
    size_t nread = fread(buf, 1, size, f);
    buf[nread] = '\0';
    fclose(f);

    JsonReader r = { buf, 0 };

    if (jr_peek(&r) != '{') { fig_free(buf); return -1; }
    r.pos++; /* skip { */

    while (jr_peek(&r) != '}' && r.src[r.pos]) {
        if (reg->count >= FIG_REG_MAX_ENTRIES) break;

        char *key = jr_parse_string(&r);
        if (!key) break;

        if (jr_next(&r) != ':') { fig_free(key); break; }

        FigRegEntry *e = &reg->entries[reg->count];
        if (jr_parse_entry(&r, e) == 0) {
            e->key = key;
            reg->count++;
        } else {
            fig_free(key);
        }

        if (jr_peek(&r) == ',') r.pos++;
    }

    fig_free(buf);
    return 0;
}

/* ================================================================
**  Registry save (struct → JSON)
** ================================================================ */

static void write_escaped_string(FILE *f, const char *s) {
    fputc('"', f);
    if (s) {
        for (const char *p = s; *p; p++) {
            if (*p == '"') fputs("\\\"", f);
            else if (*p == '\\') fputs("\\\\", f);
            else if (*p == '\n') fputs("\\n", f);
            else fputc(*p, f);
        }
    }
    fputc('"', f);
}

int fig_registry_save(const FigRegistry *reg) {
    if (fig_registry_ensure_dirs() != 0) return -1;

    char *path = fig_registry_path();
    FILE *f = fopen(path, "w");
    fig_free(path);

    if (!f) return -1;

    fputs("{\n", f);
    for (int i = 0; i < reg->count; i++) {
        const FigRegEntry *e = &reg->entries[i];
        fputs("  ", f);
        write_escaped_string(f, e->key);
        fputs(": {\n", f);

        fputs("    \"author\": ", f);
        write_escaped_string(f, e->author);
        fputs(",\n", f);

        fputs("    \"name\": ", f);
        write_escaped_string(f, e->name);
        fputs(",\n", f);

        fputs("    \"version\": ", f);
        write_escaped_string(f, e->version);
        fputs(",\n", f);

        fputs("    \"description\": ", f);
        write_escaped_string(f, e->description);
        fputs(",\n", f);

        fputs("    \"main\": ", f);
        write_escaped_string(f, e->main_file);
        fputs(",\n", f);

        fputs("    \"source\": ", f);
        write_escaped_string(f, e->source);
        fputs(",\n", f);

        fputs("    \"path\": ", f);
        write_escaped_string(f, e->path);
        fputs(",\n", f);

        fputs("    \"deps\": [", f);
        for (int j = 0; j < e->dep_count; j++) {
            if (j > 0) fputs(", ", f);
            write_escaped_string(f, e->deps[j]);
        }
        fputs("]\n", f);

        fputs("  }", f);
        if (i < reg->count - 1) fputc(',', f);
        fputc('\n', f);
    }
    fputs("}\n", f);

    fclose(f);
    return 0;
}

/* ================================================================
**  Registry operations
** ================================================================ */

FigRegEntry *fig_registry_find(FigRegistry *reg, const char *key) {
    for (int i = 0; i < reg->count; i++) {
        if (reg->entries[i].key && strcmp(reg->entries[i].key, key) == 0)
            return &reg->entries[i];
    }
    return NULL;
}

static char *safe_strdup(const char *s) {
    return s ? fig_strdup(s) : NULL;
}

int fig_registry_add(FigRegistry *reg, const FigRegEntry *entry) {
    /* Update if already exists */
    FigRegEntry *existing = fig_registry_find(reg, entry->key);
    if (existing) {
        fig_registry_entry_free(existing);
        *existing = (FigRegEntry){0};
        existing->key = safe_strdup(entry->key);
        existing->author = safe_strdup(entry->author);
        existing->name = safe_strdup(entry->name);
        existing->version = safe_strdup(entry->version);
        existing->description = safe_strdup(entry->description);
        existing->main_file = safe_strdup(entry->main_file);
        existing->source = safe_strdup(entry->source);
        existing->path = safe_strdup(entry->path);
        existing->dep_count = 0;
        for (int i = 0; i < entry->dep_count && i < FIG_REG_MAX_DEPS; i++) {
            existing->deps[existing->dep_count++] = safe_strdup(entry->deps[i]);
        }
        return 0;
    }

    if (reg->count >= FIG_REG_MAX_ENTRIES) return -1;

    FigRegEntry *e = &reg->entries[reg->count];
    memset(e, 0, sizeof(*e));
    e->key = safe_strdup(entry->key);
    e->author = safe_strdup(entry->author);
    e->name = safe_strdup(entry->name);
    e->version = safe_strdup(entry->version);
    e->description = safe_strdup(entry->description);
    e->main_file = safe_strdup(entry->main_file);
    e->source = safe_strdup(entry->source);
    e->path = safe_strdup(entry->path);
    for (int i = 0; i < entry->dep_count && i < FIG_REG_MAX_DEPS; i++) {
        e->deps[e->dep_count++] = safe_strdup(entry->deps[i]);
    }
    reg->count++;
    return 0;
}

int fig_registry_remove(FigRegistry *reg, const char *key) {
    for (int i = 0; i < reg->count; i++) {
        if (reg->entries[i].key && strcmp(reg->entries[i].key, key) == 0) {
            fig_registry_entry_free(&reg->entries[i]);
            /* Shift remaining entries */
            for (int j = i; j < reg->count - 1; j++) {
                reg->entries[j] = reg->entries[j + 1];
            }
            reg->count--;
            memset(&reg->entries[reg->count], 0, sizeof(FigRegEntry));
            return 0;
        }
    }
    return -1;
}

void fig_registry_entry_free(FigRegEntry *e) {
    fig_free(e->key);
    fig_free(e->author);
    fig_free(e->name);
    fig_free(e->version);
    fig_free(e->description);
    fig_free(e->main_file);
    fig_free(e->source);
    fig_free(e->path);
    for (int i = 0; i < e->dep_count; i++) {
        fig_free(e->deps[i]);
    }
    memset(e, 0, sizeof(*e));
}

void fig_registry_free(FigRegistry *reg) {
    for (int i = 0; i < reg->count; i++) {
        fig_registry_entry_free(&reg->entries[i]);
    }
    reg->count = 0;
}
