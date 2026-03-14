/*
** fmodlib_regex.c — Regex builtin module for FigC
**
** POSIX Extended Regular Expressions (ERE) via <regex.h>.
*/

#include "fmodlib_regex.h"
#include "fmem.h"
#include "ferror.h"
#include <string.h>
#include <regex.h>

/* ------------------------------------------------------------------ */
/*  Helpers                                                           */
/* ------------------------------------------------------------------ */

/* Compile a POSIX ERE pattern.  Returns 0 on success. */
static int compile_re(const char *pattern, regex_t *re,
                      FigState *state, const char *fname) {
    int rc = regcomp(re, pattern, REG_EXTENDED);
    if (rc != 0) {
        char errbuf[256];
        regerror(rc, re, errbuf, sizeof(errbuf));
        fig_runtime_error(state, 0, "%s: invalid pattern: %s", fname, errbuf);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Busca                                                             */
/* ------------------------------------------------------------------ */

/* regex.test(str, pattern) → bool */
static FigValue re_test(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.test(str, pattern) expects two strings");
        return fig_bool(0);
    }
    regex_t re;
    if (compile_re(args[1].as.string, &re, state, "regex.test") != 0)
        return fig_bool(0);

    int match = (regexec(&re, args[0].as.string, 0, NULL, 0) == 0);
    regfree(&re);
    return fig_bool(match);
}

/* regex.find(str, pattern) → string | null */
static FigValue re_find(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.find(str, pattern) expects two strings");
        return fig_null();
    }
    regex_t re;
    if (compile_re(args[1].as.string, &re, state, "regex.find") != 0)
        return fig_null();

    regmatch_t m[1];
    if (regexec(&re, args[0].as.string, 1, m, 0) != 0) {
        regfree(&re);
        return fig_null();
    }

    int len = m[0].rm_eo - m[0].rm_so;
    char *buf = fig_alloc(len + 1);
    memcpy(buf, args[0].as.string + m[0].rm_so, len);
    buf[len] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    regfree(&re);
    return result;
}

/* regex.findAll(str, pattern) → list */
static FigValue re_findAll(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.findAll(str, pattern) expects two strings");
        return fig_null();
    }
    regex_t re;
    if (compile_re(args[1].as.string, &re, state, "regex.findAll") != 0)
        return fig_null();

    FigList *list = fig_list_new();
    const char *cursor = args[0].as.string;
    regmatch_t m[1];

    while (regexec(&re, cursor, 1, m, 0) == 0) {
        int len = m[0].rm_eo - m[0].rm_so;
        if (len == 0) {
            /* Zero-length match: advance one char to avoid infinite loop */
            if (*cursor == '\0') break;
            cursor++;
            continue;
        }
        char *buf = fig_alloc(len + 1);
        memcpy(buf, cursor + m[0].rm_so, len);
        buf[len] = '\0';
        fig_list_push(list, fig_string(buf));
        fig_free(buf);
        cursor += m[0].rm_eo;
    }

    regfree(&re);
    return fig_list(list);
}

/* regex.findIndex(str, pattern) → int */
static FigValue re_findIndex(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.findIndex(str, pattern) expects two strings");
        return fig_int(-1);
    }
    regex_t re;
    if (compile_re(args[1].as.string, &re, state, "regex.findIndex") != 0)
        return fig_int(-1);

    regmatch_t m[1];
    if (regexec(&re, args[0].as.string, 1, m, 0) != 0) {
        regfree(&re);
        return fig_int(-1);
    }

    regfree(&re);
    return fig_int(m[0].rm_so);
}

/* regex.findGroups(str, pattern) → list | null */
static FigValue re_findGroups(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.findGroups(str, pattern) expects two strings");
        return fig_null();
    }
    regex_t re;
    if (compile_re(args[1].as.string, &re, state, "regex.findGroups") != 0)
        return fig_null();

    /* re_nsub = number of parenthesized subexpressions */
    int ngroups = (int)re.re_nsub + 1;
    regmatch_t *m = fig_alloc(ngroups * (int)sizeof(regmatch_t));

    if (regexec(&re, args[0].as.string, ngroups, m, 0) != 0) {
        fig_free(m);
        regfree(&re);
        return fig_null();
    }

    FigList *list = fig_list_new();
    for (int i = 0; i < ngroups; i++) {
        if (m[i].rm_so == -1) {
            fig_list_push(list, fig_null());
        } else {
            int len = m[i].rm_eo - m[i].rm_so;
            char *buf = fig_alloc(len + 1);
            memcpy(buf, args[0].as.string + m[i].rm_so, len);
            buf[len] = '\0';
            fig_list_push(list, fig_string(buf));
            fig_free(buf);
        }
    }

    fig_free(m);
    regfree(&re);
    return fig_list(list);
}

/* ------------------------------------------------------------------ */
/*  Substituição                                                      */
/* ------------------------------------------------------------------ */

/* regex.replace(str, pattern, replacement) → string */
static FigValue re_replace(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING || args[2].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.replace(str, pattern, replacement) expects three strings");
        return fig_null();
    }
    regex_t re;
    if (compile_re(args[1].as.string, &re, state, "regex.replace") != 0)
        return fig_null();

    const char *str = args[0].as.string;
    const char *rep = args[2].as.string;
    regmatch_t m[1];

    if (regexec(&re, str, 1, m, 0) != 0) {
        regfree(&re);
        return fig_string(str);
    }

    int slen = (int)strlen(str);
    int rlen = (int)strlen(rep);
    int mlen = m[0].rm_eo - m[0].rm_so;
    int newlen = slen - mlen + rlen;

    char *buf = fig_alloc(newlen + 1);
    /* Before match */
    memcpy(buf, str, m[0].rm_so);
    /* Replacement */
    memcpy(buf + m[0].rm_so, rep, rlen);
    /* After match */
    memcpy(buf + m[0].rm_so + rlen, str + m[0].rm_eo, slen - m[0].rm_eo);
    buf[newlen] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    regfree(&re);
    return result;
}

/* regex.replaceAll(str, pattern, replacement) → string */
static FigValue re_replaceAll(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING || args[2].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.replaceAll(str, pattern, replacement) expects three strings");
        return fig_null();
    }
    regex_t re;
    if (compile_re(args[1].as.string, &re, state, "regex.replaceAll") != 0)
        return fig_null();

    const char *str = args[0].as.string;
    const char *rep = args[2].as.string;
    int rlen = (int)strlen(rep);
    regmatch_t m[1];

    /* Build result incrementally */
    int cap = (int)strlen(str) * 2 + 64;
    char *buf = fig_alloc(cap);
    int pos = 0;
    const char *cursor = str;

    while (regexec(&re, cursor, 1, m, 0) == 0) {
        int mlen = m[0].rm_eo - m[0].rm_so;

        if (mlen == 0) {
            /* Zero-length match: copy one char and advance */
            if (*cursor == '\0') break;
            /* Ensure space */
            if (pos + 1 >= cap) {
                cap *= 2;
                buf = fig_realloc(buf, cap);
            }
            buf[pos++] = *cursor;
            cursor++;
            continue;
        }

        int need = pos + m[0].rm_so + rlen + 1;
        if (need >= cap) {
            cap = need * 2;
            buf = fig_realloc(buf, cap);
        }

        /* Copy before match */
        memcpy(buf + pos, cursor, m[0].rm_so);
        pos += m[0].rm_so;
        /* Copy replacement */
        memcpy(buf + pos, rep, rlen);
        pos += rlen;
        cursor += m[0].rm_eo;
    }

    /* Copy remainder */
    int rest = (int)strlen(cursor);
    if (pos + rest >= cap) {
        cap = pos + rest + 1;
        buf = fig_realloc(buf, cap);
    }
    memcpy(buf + pos, cursor, rest);
    pos += rest;
    buf[pos] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    regfree(&re);
    return result;
}

/* ------------------------------------------------------------------ */
/*  Divisão                                                           */
/* ------------------------------------------------------------------ */

/* regex.split(str, pattern) → list */
static FigValue re_split(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.split(str, pattern) expects two strings");
        return fig_null();
    }
    regex_t re;
    if (compile_re(args[1].as.string, &re, state, "regex.split") != 0)
        return fig_null();

    FigList *list = fig_list_new();
    const char *cursor = args[0].as.string;
    regmatch_t m[1];

    while (regexec(&re, cursor, 1, m, 0) == 0) {
        int mlen = m[0].rm_eo - m[0].rm_so;
        if (mlen == 0) {
            /* Zero-length delimiter: add one char segment */
            if (*cursor == '\0') break;
            char one[2] = { *cursor, '\0' };
            fig_list_push(list, fig_string(one));
            cursor++;
            continue;
        }

        /* Segment before this match */
        int seglen = m[0].rm_so;
        char *seg = fig_alloc(seglen + 1);
        memcpy(seg, cursor, seglen);
        seg[seglen] = '\0';
        fig_list_push(list, fig_string(seg));
        fig_free(seg);
        cursor += m[0].rm_eo;
    }

    /* Remaining segment */
    if (*cursor != '\0' || cursor != args[0].as.string) {
        fig_list_push(list, fig_string(cursor));
    }

    regfree(&re);
    return fig_list(list);
}

/* ------------------------------------------------------------------ */
/*  Validação                                                         */
/* ------------------------------------------------------------------ */

/* regex.isMatch(str, pattern) → bool  (full-string match) */
static FigValue re_isMatch(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.isMatch(str, pattern) expects two strings");
        return fig_bool(0);
    }

    /* Wrap in ^(...)$ to force full match */
    const char *pat = args[1].as.string;
    int plen = (int)strlen(pat);
    int need_start = (plen == 0 || pat[0] != '^');
    int need_end   = (plen == 0 || pat[plen - 1] != '$');

    char *anchored;
    if (need_start || need_end) {
        int alen = plen + (need_start ? 1 : 0) + (need_end ? 1 : 0) + 1;
        anchored = fig_alloc(alen);
        int pos = 0;
        if (need_start) anchored[pos++] = '^';
        memcpy(anchored + pos, pat, plen);
        pos += plen;
        if (need_end) anchored[pos++] = '$';
        anchored[pos] = '\0';
    } else {
        anchored = fig_strdup(pat);
    }

    regex_t re;
    if (compile_re(anchored, &re, state, "regex.isMatch") != 0) {
        fig_free(anchored);
        return fig_bool(0);
    }

    int match = (regexec(&re, args[0].as.string, 0, NULL, 0) == 0);
    regfree(&re);
    fig_free(anchored);
    return fig_bool(match);
}

/* ------------------------------------------------------------------ */
/*  Utilitários                                                       */
/* ------------------------------------------------------------------ */

/* regex.count(str, pattern) → int */
static FigValue re_count(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.count(str, pattern) expects two strings");
        return fig_int(0);
    }
    regex_t re;
    if (compile_re(args[1].as.string, &re, state, "regex.count") != 0)
        return fig_int(0);

    const char *cursor = args[0].as.string;
    regmatch_t m[1];
    int n = 0;

    while (regexec(&re, cursor, 1, m, 0) == 0) {
        int mlen = m[0].rm_eo - m[0].rm_so;
        if (mlen == 0) {
            if (*cursor == '\0') break;
            cursor++;
            continue;
        }
        n++;
        cursor += m[0].rm_eo;
    }

    regfree(&re);
    return fig_int(n);
}

/* regex.escape(str) → string */
static FigValue re_escape(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "regex.escape(str) expects a string");
        return fig_null();
    }
    const char *src = args[0].as.string;
    int slen = (int)strlen(src);

    /* Worst case: every char is special → doubled */
    char *buf = fig_alloc(slen * 2 + 1);
    int pos = 0;

    for (int i = 0; i < slen; i++) {
        char c = src[i];
        /* POSIX ERE special characters */
        if (c == '.' || c == '*' || c == '+' || c == '?' ||
            c == '(' || c == ')' || c == '[' || c == ']' ||
            c == '{' || c == '}' || c == '|' || c == '\\' ||
            c == '^' || c == '$') {
            buf[pos++] = '\\';
        }
        buf[pos++] = c;
    }
    buf[pos] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    return result;
}

/* ------------------------------------------------------------------ */
/*  Module init                                                       */
/* ------------------------------------------------------------------ */

FigValue regex_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Busca */
    fig_object_set(obj, "test",       fig_native_fn("test",       re_test,       NULL));
    fig_object_set(obj, "find",       fig_native_fn("find",       re_find,       NULL));
    fig_object_set(obj, "findAll",    fig_native_fn("findAll",    re_findAll,    NULL));
    fig_object_set(obj, "findIndex",  fig_native_fn("findIndex",  re_findIndex,  NULL));
    fig_object_set(obj, "findGroups", fig_native_fn("findGroups", re_findGroups, NULL));

    /* Substituição */
    fig_object_set(obj, "replace",    fig_native_fn("replace",    re_replace,    NULL));
    fig_object_set(obj, "replaceAll", fig_native_fn("replaceAll", re_replaceAll, NULL));

    /* Divisão */
    fig_object_set(obj, "split",      fig_native_fn("split",      re_split,      NULL));

    /* Validação */
    fig_object_set(obj, "isMatch",    fig_native_fn("isMatch",    re_isMatch,    NULL));

    /* Utilitários */
    fig_object_set(obj, "count",      fig_native_fn("count",      re_count,      NULL));
    fig_object_set(obj, "escape",     fig_native_fn("escape",     re_escape,     NULL));

    return fig_object(obj);
}
