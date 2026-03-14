/*
** fmodlib_strings.c — string manipulation module for FigC
*/

#include "fmodlib_strings.h"
#include "fmem.h"
#include "ferror.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>


/* ================================================================
** Helpers
** ================================================================ */

#define EXPECT_STR(fn, idx) do { \
    if (argc < (idx)+1 || args[idx].type != VAL_STRING) { \
        fig_runtime_error(state, 0, "strings." fn " expects a string"); \
        return fig_null(); \
    } \
} while (0)


/* ================================================================
** Case
** ================================================================ */

static FigValue str_upper(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    EXPECT_STR("upper(str)", 0);
    const char *src = args[0].as.string;
    size_t len = strlen(src);
    char *buf = fig_alloc(len + 1);
    for (size_t i = 0; i < len; i++)
        buf[i] = (char)toupper((unsigned char)src[i]);
    buf[len] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_lower(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    EXPECT_STR("lower(str)", 0);
    const char *src = args[0].as.string;
    size_t len = strlen(src);
    char *buf = fig_alloc(len + 1);
    for (size_t i = 0; i < len; i++)
        buf[i] = (char)tolower((unsigned char)src[i]);
    buf[len] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_capitalize(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    EXPECT_STR("capitalize(str)", 0);
    const char *src = args[0].as.string;
    size_t len = strlen(src);
    char *buf = fig_alloc(len + 1);
    for (size_t i = 0; i < len; i++)
        buf[i] = (char)tolower((unsigned char)src[i]);
    if (len > 0)
        buf[0] = (char)toupper((unsigned char)buf[0]);
    buf[len] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}


/* ================================================================
** Trim
** ================================================================ */

static FigValue str_trim(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    EXPECT_STR("trim(str)", 0);
    const char *s = args[0].as.string;
    size_t len = strlen(s);
    size_t start = 0, end = len;
    while (start < len && isspace((unsigned char)s[start])) start++;
    while (end > start && isspace((unsigned char)s[end - 1])) end--;
    size_t nlen = end - start;
    char *buf = fig_alloc(nlen + 1);
    memcpy(buf, s + start, nlen);
    buf[nlen] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_trimStart(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    EXPECT_STR("trimStart(str)", 0);
    const char *s = args[0].as.string;
    while (*s && isspace((unsigned char)*s)) s++;
    return fig_string(s);
}

static FigValue str_trimEnd(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    EXPECT_STR("trimEnd(str)", 0);
    const char *s = args[0].as.string;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
    char *buf = fig_alloc(len + 1);
    memcpy(buf, s, len);
    buf[len] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}


/* ================================================================
** Search
** ================================================================ */

static FigValue str_contains(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.contains(str, substr) expects two strings");
        return fig_null();
    }
    return fig_bool(strstr(args[0].as.string, args[1].as.string) != NULL);
}

static FigValue str_startsWith(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.startsWith(str, prefix) expects two strings");
        return fig_null();
    }
    size_t plen = strlen(args[1].as.string);
    return fig_bool(strncmp(args[0].as.string, args[1].as.string, plen) == 0);
}

static FigValue str_endsWith(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.endsWith(str, suffix) expects two strings");
        return fig_null();
    }
    size_t slen = strlen(args[0].as.string);
    size_t xlen = strlen(args[1].as.string);
    if (xlen > slen) return fig_bool(0);
    return fig_bool(strcmp(args[0].as.string + slen - xlen, args[1].as.string) == 0);
}

static FigValue str_indexOf(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.indexOf(str, substr) expects two strings");
        return fig_null();
    }
    const char *found = strstr(args[0].as.string, args[1].as.string);
    if (!found) return fig_int(-1);
    return fig_int((fig_Integer)(found - args[0].as.string));
}

static FigValue str_lastIndexOf(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.lastIndexOf(str, substr) expects two strings");
        return fig_null();
    }
    const char *hay = args[0].as.string;
    const char *needle = args[1].as.string;
    size_t nlen = strlen(needle);
    if (nlen == 0) return fig_int((fig_Integer)strlen(hay));
    const char *last = NULL;
    const char *p = hay;
    while ((p = strstr(p, needle)) != NULL) {
        last = p;
        p++;
    }
    if (!last) return fig_int(-1);
    return fig_int((fig_Integer)(last - hay));
}

static FigValue str_count(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.count(str, substr) expects two strings");
        return fig_null();
    }
    const char *hay = args[0].as.string;
    const char *needle = args[1].as.string;
    size_t nlen = strlen(needle);
    if (nlen == 0) return fig_int(0);
    int cnt = 0;
    const char *p = hay;
    while ((p = strstr(p, needle)) != NULL) {
        cnt++;
        p += nlen;
    }
    return fig_int(cnt);
}


/* ================================================================
** Extraction
** ================================================================ */

static FigValue str_charAt(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "strings.charAt(str, index) expects a string and an int");
        return fig_null();
    }
    const char *s = args[0].as.string;
    int len = (int)strlen(s);
    int idx = (int)args[1].as.integer;
    if (idx < 0) idx += len;
    if (idx < 0 || idx >= len) return fig_string("");
    char buf[2] = { s[idx], '\0' };
    return fig_string(buf);
}

static FigValue str_slice(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "strings.slice(str, start, end?) expects a string and int(s)");
        return fig_null();
    }
    const char *s = args[0].as.string;
    int len = (int)strlen(s);
    int start = (int)args[1].as.integer;
    int end = len;
    if (argc >= 3 && args[2].type == VAL_INT)
        end = (int)args[2].as.integer;

    if (start < 0) start += len;
    if (end < 0) end += len;
    if (start < 0) start = 0;
    if (end > len) end = len;
    if (start >= end) return fig_string("");

    size_t nlen = (size_t)(end - start);
    char *buf = fig_alloc(nlen + 1);
    memcpy(buf, s + start, nlen);
    buf[nlen] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_len(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    EXPECT_STR("len(str)", 0);
    return fig_int((fig_Integer)strlen(args[0].as.string));
}


/* ================================================================
** Transform
** ================================================================ */

static FigValue str_replace(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING || args[2].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.replace(str, old, new) expects three strings");
        return fig_null();
    }
    const char *src = args[0].as.string;
    const char *old = args[1].as.string;
    const char *rep = args[2].as.string;
    size_t olen = strlen(old);
    if (olen == 0) return fig_string(src);

    /* first occurrence only */
    const char *found = strstr(src, old);
    if (!found) return fig_string(src);

    size_t slen = strlen(src);
    size_t rlen = strlen(rep);
    size_t nlen = slen - olen + rlen;
    char *buf = fig_alloc(nlen + 1);
    size_t prefix = (size_t)(found - src);
    memcpy(buf, src, prefix);
    memcpy(buf + prefix, rep, rlen);
    memcpy(buf + prefix + rlen, found + olen, slen - prefix - olen);
    buf[nlen] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_replaceAll(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING || args[2].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.replaceAll(str, old, new) expects three strings");
        return fig_null();
    }
    const char *src = args[0].as.string;
    const char *old = args[1].as.string;
    const char *rep = args[2].as.string;
    size_t olen = strlen(old);
    if (olen == 0) return fig_string(src);
    size_t rlen = strlen(rep);

    /* count occurrences */
    int cnt = 0;
    const char *p = src;
    while ((p = strstr(p, old)) != NULL) { cnt++; p += olen; }
    if (cnt == 0) return fig_string(src);

    size_t slen = strlen(src);
    size_t nlen = slen + (size_t)cnt * (rlen - olen);
    char *buf = fig_alloc(nlen + 1);
    char *dst = buf;
    p = src;
    const char *q;
    while ((q = strstr(p, old)) != NULL) {
        size_t chunk = (size_t)(q - p);
        memcpy(dst, p, chunk);
        dst += chunk;
        memcpy(dst, rep, rlen);
        dst += rlen;
        p = q + olen;
    }
    strcpy(dst, p);
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_repeat(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "strings.repeat(str, n) expects a string and an int");
        return fig_null();
    }
    const char *s = args[0].as.string;
    int n = (int)args[1].as.integer;
    if (n <= 0) return fig_string("");
    size_t slen = strlen(s);
    size_t nlen = slen * (size_t)n;
    char *buf = fig_alloc(nlen + 1);
    for (int i = 0; i < n; i++)
        memcpy(buf + (size_t)i * slen, s, slen);
    buf[nlen] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_reverse(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    EXPECT_STR("reverse(str)", 0);
    const char *s = args[0].as.string;
    size_t len = strlen(s);
    char *buf = fig_alloc(len + 1);
    for (size_t i = 0; i < len; i++)
        buf[i] = s[len - 1 - i];
    buf[len] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_padStart(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "strings.padStart(str, len, fill?) expects a string and an int");
        return fig_null();
    }
    const char *s = args[0].as.string;
    int target = (int)args[1].as.integer;
    char fill = ' ';
    if (argc >= 3 && args[2].type == VAL_STRING && args[2].as.string[0])
        fill = args[2].as.string[0];

    int slen = (int)strlen(s);
    if (slen >= target) return fig_string(s);

    int pad = target - slen;
    char *buf = fig_alloc((size_t)target + 1);
    memset(buf, fill, (size_t)pad);
    memcpy(buf + pad, s, (size_t)slen);
    buf[target] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_padEnd(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "strings.padEnd(str, len, fill?) expects a string and an int");
        return fig_null();
    }
    const char *s = args[0].as.string;
    int target = (int)args[1].as.integer;
    char fill = ' ';
    if (argc >= 3 && args[2].type == VAL_STRING && args[2].as.string[0])
        fill = args[2].as.string[0];

    int slen = (int)strlen(s);
    if (slen >= target) return fig_string(s);

    int pad = target - slen;
    char *buf = fig_alloc((size_t)target + 1);
    memcpy(buf, s, (size_t)slen);
    memset(buf + slen, fill, (size_t)pad);
    buf[target] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}


/* ================================================================
** Split / Join
** ================================================================ */

static FigValue str_split(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.split(str, sep) expects two strings");
        return fig_null();
    }
    const char *s = args[0].as.string;
    const char *sep = args[1].as.string;
    size_t seplen = strlen(sep);
    FigList *list = fig_list_new();

    if (seplen == 0) {
        /* split into individual characters */
        size_t slen = strlen(s);
        for (size_t i = 0; i < slen; i++) {
            char c[2] = { s[i], '\0' };
            fig_list_push(list, fig_string(c));
        }
        return fig_list(list);
    }

    const char *p = s;
    const char *q;
    while ((q = strstr(p, sep)) != NULL) {
        size_t chunk = (size_t)(q - p);
        char *part = fig_alloc(chunk + 1);
        memcpy(part, p, chunk);
        part[chunk] = '\0';
        fig_list_push(list, fig_string(part));
        fig_free(part);
        p = q + seplen;
    }
    fig_list_push(list, fig_string(p));
    return fig_list(list);
}

static FigValue str_join(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "strings.join(list, sep) expects a list and a string");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    const char *sep = args[1].as.string;
    size_t seplen = strlen(sep);

    if (list->count == 0) return fig_string("");

    /* convert all items to strings and compute total length */
    char **parts = fig_alloc(sizeof(char *) * (size_t)list->count);
    size_t total = 0;
    for (int i = 0; i < list->count; i++) {
        parts[i] = fig_value_tostring(list->items[i]);
        total += strlen(parts[i]);
    }
    total += seplen * (size_t)(list->count - 1);

    char *buf = fig_alloc(total + 1);
    char *dst = buf;
    for (int i = 0; i < list->count; i++) {
        if (i > 0) {
            memcpy(dst, sep, seplen);
            dst += seplen;
        }
        size_t plen = strlen(parts[i]);
        memcpy(dst, parts[i], plen);
        dst += plen;
        fig_free(parts[i]);
    }
    *dst = '\0';
    fig_free(parts);

    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue str_chars(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    EXPECT_STR("chars(str)", 0);
    const char *s = args[0].as.string;
    size_t len = strlen(s);
    FigList *list = fig_list_new();
    for (size_t i = 0; i < len; i++) {
        char c[2] = { s[i], '\0' };
        fig_list_push(list, fig_string(c));
    }
    return fig_list(list);
}


/* ================================================================
** Module Initialization
** ================================================================ */

FigValue strings_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Case */
    fig_object_set(obj, "upper",      fig_native_fn("upper",      str_upper,      NULL));
    fig_object_set(obj, "lower",      fig_native_fn("lower",      str_lower,      NULL));
    fig_object_set(obj, "capitalize", fig_native_fn("capitalize", str_capitalize, NULL));

    /* Trim */
    fig_object_set(obj, "trim",       fig_native_fn("trim",       str_trim,       NULL));
    fig_object_set(obj, "trimStart",  fig_native_fn("trimStart",  str_trimStart,  NULL));
    fig_object_set(obj, "trimEnd",    fig_native_fn("trimEnd",    str_trimEnd,    NULL));

    /* Search */
    fig_object_set(obj, "contains",    fig_native_fn("contains",    str_contains,    NULL));
    fig_object_set(obj, "startsWith",  fig_native_fn("startsWith",  str_startsWith,  NULL));
    fig_object_set(obj, "endsWith",    fig_native_fn("endsWith",    str_endsWith,    NULL));
    fig_object_set(obj, "indexOf",     fig_native_fn("indexOf",     str_indexOf,     NULL));
    fig_object_set(obj, "lastIndexOf", fig_native_fn("lastIndexOf", str_lastIndexOf, NULL));
    fig_object_set(obj, "count",       fig_native_fn("count",       str_count,       NULL));

    /* Extraction */
    fig_object_set(obj, "charAt",  fig_native_fn("charAt",  str_charAt,  NULL));
    fig_object_set(obj, "slice",   fig_native_fn("slice",   str_slice,   NULL));
    fig_object_set(obj, "len",     fig_native_fn("len",     str_len,     NULL));

    /* Transform */
    fig_object_set(obj, "replace",    fig_native_fn("replace",    str_replace,    NULL));
    fig_object_set(obj, "replaceAll", fig_native_fn("replaceAll", str_replaceAll, NULL));
    fig_object_set(obj, "repeat",     fig_native_fn("repeat",     str_repeat,     NULL));
    fig_object_set(obj, "reverse",    fig_native_fn("reverse",    str_reverse,    NULL));
    fig_object_set(obj, "padStart",   fig_native_fn("padStart",   str_padStart,   NULL));
    fig_object_set(obj, "padEnd",     fig_native_fn("padEnd",     str_padEnd,     NULL));

    /* Split / Join */
    fig_object_set(obj, "split",  fig_native_fn("split",  str_split,  NULL));
    fig_object_set(obj, "join",   fig_native_fn("join",   str_join,   NULL));
    fig_object_set(obj, "chars",  fig_native_fn("chars",  str_chars,  NULL));

    return fig_object(obj);
}
