/*
** fmodlib_csv.c — CSV module for FigC
**
** Functions:
**   csv.parse(str)                → list of lists
**   csv.parse(str, opts)          → list of lists (custom delimiter/quote)
**   csv.parseWithHeader(str)      → list of objects (first row = keys)
**   csv.parseWithHeader(str,opts) → list of objects (custom delimiter/quote)
**   csv.stringify(rows)           → string
**   csv.stringify(rows, opts)     → string (custom delimiter/quote)
**   csv.stringifyWithHeader(rows) → string (objects → CSV with header)
**   csv.stringifyWithHeader(rows, opts)
**   csv.readFile(path)            → list of lists
**   csv.readFile(path, opts)      → list of lists
**   csv.writeFile(path, rows)     → bool
**   csv.writeFile(path, rows, opts) → bool
**   csv.headers(str)              → list of strings (first row)
**   csv.count(str)                → int (number of rows)
*/

#include "fmodlib_csv.h"
#include "fmem.h"
#include "ferror.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================================================================
** Internal — dynamic string builder
** ================================================================ */

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} CsvBuf;

static void cb_init(CsvBuf *cb) {
    cb->cap = 256;
    cb->buf = fig_alloc(cb->cap);
    cb->buf[0] = '\0';
    cb->len = 0;
}

static void cb_ensure(CsvBuf *cb, size_t extra) {
    if (cb->len + extra + 1 > cb->cap) {
        while (cb->len + extra + 1 > cb->cap)
            cb->cap *= 2;
        cb->buf = fig_realloc(cb->buf, cb->cap);
    }
}

static void cb_append(CsvBuf *cb, const char *s, size_t n) {
    cb_ensure(cb, n);
    memcpy(cb->buf + cb->len, s, n);
    cb->len += n;
    cb->buf[cb->len] = '\0';
}

static void cb_append_char(CsvBuf *cb, char c) {
    cb_append(cb, &c, 1);
}

static void cb_free(CsvBuf *cb) {
    if (cb->buf) fig_free(cb->buf);
    cb->buf = NULL;
    cb->len = cb->cap = 0;
}

/* ================================================================
** Internal — extract options from opts object
** ================================================================ */

static char get_delimiter(FigValue *args, int argc, int opts_idx) {
    if (argc > opts_idx && args[opts_idx].type == VAL_OBJECT) {
        FigValue *d = fig_object_get(args[opts_idx].as.object, "delimiter");
        if (d && d->type == VAL_STRING && d->as.string[0] != '\0')
            return d->as.string[0];
    }
    return ',';
}

static char get_quote(FigValue *args, int argc, int opts_idx) {
    if (argc > opts_idx && args[opts_idx].type == VAL_OBJECT) {
        FigValue *q = fig_object_get(args[opts_idx].as.object, "quote");
        if (q && q->type == VAL_STRING && q->as.string[0] != '\0')
            return q->as.string[0];
    }
    return '"';
}

/* ================================================================
** Internal — RFC 4180 CSV parser
** ================================================================ */

/* Parse a CSV string into a list of rows (each row is a FigList).
** Handles quoted fields, escaped quotes, CRLF/LF line endings. */
static FigList *csv_parse_impl(const char *src, int len,
                                char delim, char quote) {
    FigList *rows = fig_list_new();
    FigList *row = fig_list_new();
    CsvBuf field;
    cb_init(&field);

    int i = 0;
    int in_quotes = 0;

    while (i < len) {
        char c = src[i];

        if (in_quotes) {
            if (c == quote) {
                /* Check for escaped quote (doubled) */
                if (i + 1 < len && src[i + 1] == quote) {
                    cb_append_char(&field, quote);
                    i += 2;
                } else {
                    /* End of quoted field */
                    in_quotes = 0;
                    i++;
                }
            } else {
                cb_append_char(&field, c);
                i++;
            }
        } else {
            if (c == quote) {
                in_quotes = 1;
                i++;
            } else if (c == delim) {
                /* End of field */
                fig_list_push(row, fig_string(field.buf));
                field.len = 0;
                field.buf[0] = '\0';
                i++;
            } else if (c == '\r') {
                /* End of row (CRLF) */
                fig_list_push(row, fig_string(field.buf));
                field.len = 0;
                field.buf[0] = '\0';
                fig_list_push(rows, fig_list(row));
                row = fig_list_new();
                i++;
                if (i < len && src[i] == '\n') i++;
            } else if (c == '\n') {
                /* End of row (LF) */
                fig_list_push(row, fig_string(field.buf));
                field.len = 0;
                field.buf[0] = '\0';
                fig_list_push(rows, fig_list(row));
                row = fig_list_new();
                i++;
            } else {
                cb_append_char(&field, c);
                i++;
            }
        }
    }

    /* Last field / last row (if file doesn't end with newline) */
    if (field.len > 0 || row->count > 0) {
        fig_list_push(row, fig_string(field.buf));
        fig_list_push(rows, fig_list(row));
    }

    cb_free(&field);
    return rows;
}

/* ================================================================
** Internal — CSV stringify
** ================================================================ */

/* Check if a field needs quoting */
static int needs_quoting(const char *s, char delim, char quote) {
    for (const char *p = s; *p; p++) {
        if (*p == delim || *p == quote || *p == '\n' || *p == '\r')
            return 1;
    }
    return 0;
}

/* Write a single field to the buffer */
static void write_field(CsvBuf *cb, const char *s, char delim, char quote) {
    if (needs_quoting(s, delim, quote)) {
        cb_append_char(cb, quote);
        for (const char *p = s; *p; p++) {
            if (*p == quote) {
                cb_append_char(cb, quote);
                cb_append_char(cb, quote);
            } else {
                cb_append_char(cb, *p);
            }
        }
        cb_append_char(cb, quote);
    } else {
        cb_append(cb, s, strlen(s));
    }
}

/* Convert a FigValue to a string representation for CSV */
static const char *value_to_str(FigValue v, char *buf, size_t bufsz) {
    switch (v.type) {
        case VAL_STRING:
            return v.as.string;
        case VAL_INT:
            snprintf(buf, bufsz, "%lld", v.as.integer);
            return buf;
        case VAL_FLOAT:
            snprintf(buf, bufsz, "%.14g", v.as.number);
            return buf;
        case VAL_BOOL:
            return v.as.boolean ? "true" : "false";
        case VAL_NULL:
            return "";
        default:
            return "";
    }
}

/* ================================================================
** csv.parse(str, opts?) → list of lists
** ================================================================ */
static FigValue csv_parse(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "csv.parse(str, opts?) expects a string");
        return fig_null();
    }
    char delim = get_delimiter(args, argc, 1);
    char quote = get_quote(args, argc, 1);
    const char *src = args[0].as.string;
    int len = (int)strlen(src);

    FigList *rows = csv_parse_impl(src, len, delim, quote);
    return fig_list(rows);
}

/* ================================================================
** csv.parseWithHeader(str, opts?) → list of objects
** ================================================================ */
static FigValue csv_parse_with_header(FigValue *args, int argc,
                                      struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "csv.parseWithHeader(str, opts?) expects a string");
        return fig_null();
    }
    char delim = get_delimiter(args, argc, 1);
    char quote = get_quote(args, argc, 1);
    const char *src = args[0].as.string;
    int len = (int)strlen(src);

    FigList *raw = csv_parse_impl(src, len, delim, quote);
    if (raw->count < 1) return fig_list(fig_list_new());

    /* First row is the header */
    FigList *header = raw->items[0].as.list;

    FigList *result = fig_list_new();
    for (int r = 1; r < raw->count; r++) {
        FigList *row = raw->items[r].as.list;
        FigObject *obj = fig_object_new();
        for (int c = 0; c < header->count; c++) {
            const char *key = header->items[c].as.string;
            FigValue val = (c < row->count) ? row->items[c] : fig_string("");
            fig_object_set(obj, key, val);
        }
        fig_list_push(result, fig_object(obj));
    }
    return fig_list(result);
}

/* ================================================================
** csv.stringify(rows, opts?) → string
** ================================================================ */
static FigValue csv_stringify(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0,
            "csv.stringify(rows, opts?) expects a list");
        return fig_null();
    }
    char delim = get_delimiter(args, argc, 1);
    char quote = get_quote(args, argc, 1);
    FigList *rows = args[0].as.list;

    CsvBuf cb;
    cb_init(&cb);
    char numbuf[64];

    for (int r = 0; r < rows->count; r++) {
        if (rows->items[r].type != VAL_LIST) continue;
        FigList *row = rows->items[r].as.list;
        for (int c = 0; c < row->count; c++) {
            if (c > 0) cb_append_char(&cb, delim);
            const char *s = value_to_str(row->items[c], numbuf, sizeof(numbuf));
            write_field(&cb, s, delim, quote);
        }
        cb_append_char(&cb, '\n');
    }

    FigValue result = fig_string(cb.buf);
    cb_free(&cb);
    return result;
}

/* ================================================================
** csv.stringifyWithHeader(rows, opts?) → string
**
** Expects a list of objects. Extracts keys from the first object
** as the header row.
** ================================================================ */
static FigValue csv_stringify_with_header(FigValue *args, int argc,
                                          struct FigState *state,
                                          void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0,
            "csv.stringifyWithHeader(rows, opts?) expects a list of objects");
        return fig_null();
    }
    char delim = get_delimiter(args, argc, 1);
    char quote = get_quote(args, argc, 1);
    FigList *rows = args[0].as.list;

    if (rows->count == 0) return fig_string("");

    /* First object determines headers */
    if (rows->items[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0,
            "csv.stringifyWithHeader: first item must be an object");
        return fig_null();
    }
    FigObject *first = rows->items[0].as.object;

    CsvBuf cb;
    cb_init(&cb);
    char numbuf[64];

    /* Write header row */
    for (int c = 0; c < first->count; c++) {
        if (c > 0) cb_append_char(&cb, delim);
        write_field(&cb, first->keys[c], delim, quote);
    }
    cb_append_char(&cb, '\n');

    /* Write data rows */
    for (int r = 0; r < rows->count; r++) {
        if (rows->items[r].type != VAL_OBJECT) continue;
        FigObject *obj = rows->items[r].as.object;
        for (int c = 0; c < first->count; c++) {
            if (c > 0) cb_append_char(&cb, delim);
            FigValue *val = fig_object_get(obj, first->keys[c]);
            const char *s = val
                ? value_to_str(*val, numbuf, sizeof(numbuf))
                : "";
            write_field(&cb, s, delim, quote);
        }
        cb_append_char(&cb, '\n');
    }

    FigValue result = fig_string(cb.buf);
    cb_free(&cb);
    return result;
}

/* ================================================================
** csv.readFile(path, opts?) → list of lists
** ================================================================ */
static FigValue csv_read_file(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "csv.readFile(path, opts?) expects a string path");
        return fig_null();
    }
    char delim = get_delimiter(args, argc, 1);
    char quote = get_quote(args, argc, 1);

    FILE *fp = fopen(args[0].as.string, "r");
    if (!fp) {
        fig_runtime_error(state, 0, "csv.readFile: cannot open '%s'",
                          args[0].as.string);
        return fig_null();
    }

    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    char *content = fig_alloc((size_t)sz + 1);
    size_t nread = fread(content, 1, (size_t)sz, fp);
    content[nread] = '\0';
    fclose(fp);

    FigList *rows = csv_parse_impl(content, (int)nread, delim, quote);
    fig_free(content);
    return fig_list(rows);
}

/* ================================================================
** csv.writeFile(path, rows, opts?) → bool
** ================================================================ */
static FigValue csv_write_file(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING
                  || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0,
            "csv.writeFile(path, rows, opts?) expects (string, list)");
        return fig_bool(0);
    }
    char delim = get_delimiter(args, argc, 2);
    char quote = get_quote(args, argc, 2);
    FigList *rows = args[1].as.list;

    FILE *fp = fopen(args[0].as.string, "w");
    if (!fp) {
        fig_runtime_error(state, 0, "csv.writeFile: cannot open '%s'",
                          args[0].as.string);
        return fig_bool(0);
    }

    char numbuf[64];
    CsvBuf cb;
    cb_init(&cb);

    for (int r = 0; r < rows->count; r++) {
        if (rows->items[r].type != VAL_LIST) continue;
        FigList *row = rows->items[r].as.list;
        cb.len = 0;
        cb.buf[0] = '\0';
        for (int c = 0; c < row->count; c++) {
            if (c > 0) cb_append_char(&cb, delim);
            const char *s = value_to_str(row->items[c], numbuf, sizeof(numbuf));
            write_field(&cb, s, delim, quote);
        }
        cb_append_char(&cb, '\n');
        fwrite(cb.buf, 1, cb.len, fp);
    }

    cb_free(&cb);
    fclose(fp);
    return fig_bool(1);
}

/* ================================================================
** csv.headers(str, opts?) → list of strings
** ================================================================ */
static FigValue csv_headers(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "csv.headers(str, opts?) expects a string");
        return fig_null();
    }
    char delim = get_delimiter(args, argc, 1);
    char quote = get_quote(args, argc, 1);
    const char *src = args[0].as.string;
    int len = (int)strlen(src);

    FigList *rows = csv_parse_impl(src, len, delim, quote);
    if (rows->count < 1) return fig_list(fig_list_new());
    return rows->items[0];
}

/* ================================================================
** csv.count(str, opts?) → int
** ================================================================ */
static FigValue csv_count(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "csv.count(str, opts?) expects a string");
        return fig_int(0);
    }
    char delim = get_delimiter(args, argc, 1);
    char quote = get_quote(args, argc, 1);
    const char *src = args[0].as.string;
    int len = (int)strlen(src);

    FigList *rows = csv_parse_impl(src, len, delim, quote);
    return fig_int((fig_Integer)rows->count);
}

/* ================================================================
** Module init
** ================================================================ */

FigValue csv_init(FigState *state) {
    (void)state;
    FigObject *mod = fig_object_new();

    fig_object_set(mod, "parse",
        fig_native_fn("csv.parse", csv_parse, NULL));
    fig_object_set(mod, "parseWithHeader",
        fig_native_fn("csv.parseWithHeader", csv_parse_with_header, NULL));
    fig_object_set(mod, "stringify",
        fig_native_fn("csv.stringify", csv_stringify, NULL));
    fig_object_set(mod, "stringifyWithHeader",
        fig_native_fn("csv.stringifyWithHeader",
                      csv_stringify_with_header, NULL));
    fig_object_set(mod, "readFile",
        fig_native_fn("csv.readFile", csv_read_file, NULL));
    fig_object_set(mod, "writeFile",
        fig_native_fn("csv.writeFile", csv_write_file, NULL));
    fig_object_set(mod, "headers",
        fig_native_fn("csv.headers", csv_headers, NULL));
    fig_object_set(mod, "count",
        fig_native_fn("csv.count", csv_count, NULL));

    return fig_object(mod);
}
