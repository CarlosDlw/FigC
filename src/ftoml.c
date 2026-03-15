/*
** ftoml.c — minimal TOML parser for fig.toml
**
** Supports only the subset needed by FigC:
**   [project]  — name, version, description, main
**   [authors]  — name
**   [deps]     — "author/package" = 'version'
**   [native]   — libs = ['path', ...]
**
** Does NOT handle nested tables, arrays of tables, inline tables,
** multi-line strings, escape sequences, or other full TOML features.
*/

#include "ftoml.h"
#include "fmem.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>

/* ================================================================
**  Internal helpers
** ================================================================ */

/* Skip whitespace (space, tab). Does NOT skip newlines. */
static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

/* Skip to end of line or end of string. */
static const char *skip_to_eol(const char *p) {
    while (*p && *p != '\n') p++;
    return p;
}

/* Advance past newline (if present). */
static const char *skip_newline(const char *p) {
    if (*p == '\n') p++;
    return p;
}

/* Extract a quoted string value. p must point to the opening quote.
** Returns a fig_strdup'd copy, or NULL on error.
** Advances *end past the closing quote. */
static char *extract_quoted(const char *p, const char **end) {
    char quote = *p;
    if (quote != '\'' && quote != '"') return NULL;
    p++;
    const char *start = p;
    while (*p && *p != quote && *p != '\n') p++;
    if (*p != quote) return NULL;

    size_t len = (size_t)(p - start);
    char *val = fig_alloc(len + 1);
    memcpy(val, start, len);
    val[len] = '\0';

    *end = p + 1; /* past closing quote */
    return val;
}

/* Extract a bare key (alphanumeric, _, -). */
static char *extract_bare_key(const char *p, const char **end) {
    const char *start = p;
    while (*p && (isalnum((unsigned char)*p) || *p == '_' || *p == '-')) p++;
    if (p == start) return NULL;

    size_t len = (size_t)(p - start);
    char *val = fig_alloc(len + 1);
    memcpy(val, start, len);
    val[len] = '\0';

    *end = p;
    return val;
}

/* ================================================================
**  Section identifiers
** ================================================================ */

enum {
    SECTION_NONE,
    SECTION_PROJECT,
    SECTION_AUTHORS,
    SECTION_DEPS,
    SECTION_NATIVE,
    SECTION_TASKS,
    SECTION_UNKNOWN
};

static int identify_section(const char *name) {
    if (strcmp(name, "project") == 0)  return SECTION_PROJECT;
    if (strcmp(name, "authors") == 0)  return SECTION_AUTHORS;
    if (strcmp(name, "deps") == 0)     return SECTION_DEPS;
    if (strcmp(name, "native") == 0)   return SECTION_NATIVE;
    if (strcmp(name, "tasks") == 0)    return SECTION_TASKS;
    return SECTION_UNKNOWN;
}

/* ================================================================
**  Parse array of strings: ['a', 'b', 'c']
** ================================================================ */

static int parse_string_array(const char *p, char **out, int max, int *count,
                              const char **end) {
    p = skip_ws(p);
    if (*p != '[') return -1;
    p++;

    *count = 0;
    while (*p) {
        p = skip_ws(p);
        if (*p == ']') { *end = p + 1; return 0; }
        if (*p == ',') { p++; continue; }
        if (*p == '\n') { p++; continue; }

        /* Expect a quoted string */
        if (*p == '\'' || *p == '"') {
            if (*count >= max) return -1;
            char *val = extract_quoted(p, &p);
            if (!val) return -1;
            out[(*count)++] = val;
        } else {
            return -1;
        }
    }
    return -1; /* no closing ] */
}

/* ================================================================
**  Assign key=value to the correct field based on current section
** ================================================================ */

static void assign_field(FigToml *t, int section, const char *key,
                         char *value) {
    switch (section) {
    case SECTION_PROJECT:
        if (strcmp(key, "name") == 0) {
            fig_free(t->name);
            t->name = value;
        } else if (strcmp(key, "version") == 0) {
            fig_free(t->version);
            t->version = value;
        } else if (strcmp(key, "description") == 0) {
            fig_free(t->description);
            t->description = value;
        } else if (strcmp(key, "main") == 0) {
            fig_free(t->main);
            t->main = value;
        } else {
            fig_free(value);
        }
        break;

    case SECTION_AUTHORS:
        if (strcmp(key, "name") == 0) {
            fig_free(t->author_name);
            t->author_name = value;
        } else {
            fig_free(value);
        }
        break;

    case SECTION_DEPS:
        if (t->dep_count < FIG_TOML_MAX_DEPS) {
            t->deps[t->dep_count].key = fig_strdup(key);
            t->deps[t->dep_count].version = value;
            t->dep_count++;
        } else {
            fig_free(value);
        }
        break;

    case SECTION_TASKS:
        if (t->task_count < FIG_TOML_MAX_TASKS) {
            t->tasks[t->task_count].name = fig_strdup(key);
            t->tasks[t->task_count].command = value;
            t->task_count++;
        } else {
            fig_free(value);
        }
        break;

    default:
        fig_free(value);
        break;
    }
}

/* ================================================================
**  Main parser
** ================================================================ */

int fig_toml_parse(const char *content, FigToml *out) {
    memset(out, 0, sizeof(*out));

    const char *p = content;
    int section = SECTION_NONE;

    while (*p) {
        p = skip_ws(p);

        /* Empty line or end */
        if (*p == '\n' || *p == '\0') {
            p = skip_newline(p);
            continue;
        }

        /* Comment */
        if (*p == '#') {
            p = skip_to_eol(p);
            p = skip_newline(p);
            continue;
        }

        /* Section header: [name] */
        if (*p == '[') {
            p++;
            p = skip_ws(p);
            const char *sec_start = p;
            while (*p && *p != ']' && *p != '\n') p++;
            if (*p != ']') {
                p = skip_to_eol(p);
                p = skip_newline(p);
                continue;
            }
            size_t sec_len = (size_t)(p - sec_start);
            /* Trim trailing whitespace */
            while (sec_len > 0 && (sec_start[sec_len-1] == ' ' ||
                                    sec_start[sec_len-1] == '\t'))
                sec_len--;

            char sec_name[64];
            if (sec_len >= sizeof(sec_name)) sec_len = sizeof(sec_name) - 1;
            memcpy(sec_name, sec_start, sec_len);
            sec_name[sec_len] = '\0';

            section = identify_section(sec_name);
            p++; /* past ']' */
            p = skip_to_eol(p);
            p = skip_newline(p);
            continue;
        }

        /* Key = Value */
        char *key = NULL;

        /* Quoted key: "author/package" = 'version' */
        if (*p == '\'' || *p == '"') {
            key = extract_quoted(p, &p);
        } else {
            /* Bare key */
            key = extract_bare_key(p, &p);
        }

        if (!key) {
            p = skip_to_eol(p);
            p = skip_newline(p);
            continue;
        }

        p = skip_ws(p);
        if (*p != '=') {
            fig_free(key);
            p = skip_to_eol(p);
            p = skip_newline(p);
            continue;
        }
        p++; /* past '=' */
        p = skip_ws(p);

        /* [native] libs = [...] — special case: string array */
        if (section == SECTION_NATIVE && strcmp(key, "libs") == 0 && *p == '[') {
            const char *arr_end = p;
            parse_string_array(p, out->native_libs, FIG_TOML_MAX_NATIVE,
                               &out->native_count, &arr_end);
            p = arr_end;
            fig_free(key);
            p = skip_to_eol(p);
            p = skip_newline(p);
            continue;
        }

        /* Quoted value */
        if (*p == '\'' || *p == '"') {
            char *value = extract_quoted(p, &p);
            if (value) {
                assign_field(out, section, key, value);
            }
        }
        /* else: skip unrecognized value types */

        fig_free(key);
        p = skip_to_eol(p);
        p = skip_newline(p);
    }

    return 0;
}

int fig_toml_parse_file(const char *path, FigToml *out) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *buf = fig_alloc(size + 1);
    size_t nread = fread(buf, 1, size, f);
    buf[nread] = '\0';
    fclose(f);

    int result = fig_toml_parse(buf, out);
    fig_free(buf);
    return result;
}

void fig_toml_free(FigToml *t) {
    fig_free(t->name);
    fig_free(t->version);
    fig_free(t->description);
    fig_free(t->main);
    fig_free(t->author_name);
    for (int i = 0; i < t->dep_count; i++) {
        fig_free(t->deps[i].key);
        fig_free(t->deps[i].version);
    }
    for (int i = 0; i < t->native_count; i++) {
        fig_free(t->native_libs[i]);
    }
    for (int i = 0; i < t->task_count; i++) {
        fig_free(t->tasks[i].name);
        fig_free(t->tasks[i].command);
    }
    memset(t, 0, sizeof(*t));
}
