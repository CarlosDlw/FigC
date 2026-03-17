/*
** fmodlib_flex.c — lexer/parser toolkit module for FigC
**
** Three layers:
**   1. Scanner — character-level iteration with lookahead
**   2. Lexer   — token stream from user-defined rules
**   3. Parser  — Pratt parsing with prefix/infix/postfix/stmt parselets
**
** Plus pure helper functions (is_digit, is_alpha, etc.)
*/

#include "fmodlib_flex.h"
#include "fbvm.h"
#include "fmem.h"
#include "ferror.h"
#include <string.h>
#include <ctype.h>

/* ================================================================
** Helper: call a FigC callback (FigFunction or FigNativeFn)
** ================================================================ */

static FigValue call_cb(FigValue fn_val, FigValue *args, int argc,
                        FigState *state) {
    if (IS_FUNCTION(fn_val)) {
        return fig_bvm_call_function(AS_FUNCTION(fn_val), args, argc,
                                     0, state);
    }
    if (IS_NATIVE_FN(fn_val)) {
        FigNativeFunc *nf = AS_NATIVE_FN(fn_val);
        return nf->fn(args, argc, state, nf->udata);
    }
    return fig_null();
}

static int is_callable(FigValue v) {
    return IS_FUNCTION(v) || IS_NATIVE_FN(v);
}

/* ================================================================
** 1. SCANNER — character-level iteration
** ================================================================ */

typedef struct {
    char       *src;      /* owned copy of source */
    int         len;
    int         pos;
    int         line;
    int         col;
    FigObject  *obj;      /* back-reference to sync properties */
} FlexScanner;

static void scanner_sync(FlexScanner *sc) {
    fig_object_set(sc->obj, "pos",  fig_int(sc->pos));
    fig_object_set(sc->obj, "line", fig_int(sc->line));
    fig_object_set(sc->obj, "col",  fig_int(sc->col));
}

static void scanner_advance_char(FlexScanner *sc) {
    if (sc->pos < sc->len) {
        if (sc->src[sc->pos] == '\n') {
            sc->line++;
            sc->col = 1;
        } else {
            sc->col++;
        }
        sc->pos++;
    }
}

/* -- Scanner methods -- */

static FigValue sc_peek(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (sc->pos >= sc->len) return fig_string("");
    char buf[5];
    unsigned char c = (unsigned char)sc->src[sc->pos];
    if (c < 0x80) {
        buf[0] = (char)c; buf[1] = '\0';
    } else {
        buf[0] = (char)c; buf[1] = '\0';
    }
    return fig_string(buf);
}

static FigValue sc_peek_at(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 1 || !IS_INT(args[0])) return fig_string("");
    int n = (int)AS_INT(args[0]);
    int idx = sc->pos + n;
    if (idx < 0 || idx >= sc->len) return fig_string("");
    char buf[2] = { sc->src[idx], '\0' };
    return fig_string(buf);
}

static FigValue sc_advance(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (sc->pos >= sc->len) return fig_string("");
    char buf[2] = { sc->src[sc->pos], '\0' };
    scanner_advance_char(sc);
    scanner_sync(sc);
    return fig_string(buf);
}

static FigValue sc_advance_n(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 1 || !IS_INT(args[0])) return fig_string("");
    int n = (int)AS_INT(args[0]);
    int start = sc->pos;
    for (int i = 0; i < n && sc->pos < sc->len; i++)
        scanner_advance_char(sc);
    scanner_sync(sc);
    int end = sc->pos;
    if (end <= start) return fig_string("");
    char *buf = fig_alloc(end - start + 1);
    memcpy(buf, sc->src + start, end - start);
    buf[end - start] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue sc_match(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *expected = AS_STRING(args[0]);
    if (sc->pos >= sc->len) return fig_bool(0);
    if (expected[0] && sc->src[sc->pos] == expected[0]) {
        scanner_advance_char(sc);
        scanner_sync(sc);
        return fig_bool(1);
    }
    return fig_bool(0);
}

static FigValue sc_match_str(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *str = AS_STRING(args[0]);
    int slen = (int)strlen(str);
    if (sc->pos + slen > sc->len) return fig_bool(0);
    if (memcmp(sc->src + sc->pos, str, slen) != 0) return fig_bool(0);
    for (int i = 0; i < slen; i++)
        scanner_advance_char(sc);
    scanner_sync(sc);
    return fig_bool(1);
}

static FigValue sc_skip_while(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 1 || !is_callable(args[0])) return fig_int(0);
    int count = 0;
    while (sc->pos < sc->len) {
        char buf[2] = { sc->src[sc->pos], '\0' };
        FigValue cb_arg = fig_string(buf);
        FigValue result = call_cb(args[0], &cb_arg, 1, state);
        int t = fig_value_truthy(result);
        fig_value_free(&result);
        fig_value_free(&cb_arg);
        if (!t) break;
        scanner_advance_char(sc);
        count++;
    }
    scanner_sync(sc);
    return fig_int(count);
}

static FigValue sc_take_while(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 1 || !is_callable(args[0])) return fig_string("");
    int start = sc->pos;
    while (sc->pos < sc->len) {
        char buf[2] = { sc->src[sc->pos], '\0' };
        FigValue cb_arg = fig_string(buf);
        FigValue result = call_cb(args[0], &cb_arg, 1, state);
        int t = fig_value_truthy(result);
        fig_value_free(&result);
        fig_value_free(&cb_arg);
        if (!t) break;
        scanner_advance_char(sc);
    }
    scanner_sync(sc);
    int end = sc->pos;
    if (end <= start) return fig_string("");
    char *buf = fig_alloc(end - start + 1);
    memcpy(buf, sc->src + start, end - start);
    buf[end - start] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue sc_skip_until(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_int(0);
    char target = AS_STRING(args[0])[0];
    int count = 0;
    while (sc->pos < sc->len && sc->src[sc->pos] != target) {
        scanner_advance_char(sc);
        count++;
    }
    scanner_sync(sc);
    return fig_int(count);
}

static FigValue sc_take_until(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_string("");
    char target = AS_STRING(args[0])[0];
    int start = sc->pos;
    while (sc->pos < sc->len && sc->src[sc->pos] != target)
        scanner_advance_char(sc);
    scanner_sync(sc);
    int end = sc->pos;
    if (end <= start) return fig_string("");
    char *buf = fig_alloc(end - start + 1);
    memcpy(buf, sc->src + start, end - start);
    buf[end - start] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue sc_is_eof(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    return fig_bool(sc->pos >= sc->len);
}

static FigValue sc_rest(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (sc->pos >= sc->len) return fig_string("");
    int remaining = sc->len - sc->pos;
    char *buf = fig_alloc(remaining + 1);
    memcpy(buf, sc->src + sc->pos, remaining);
    buf[remaining] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue sc_slice(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 2 || !IS_INT(args[0]) || !IS_INT(args[1]))
        return fig_string("");
    int s = (int)AS_INT(args[0]);
    int e = (int)AS_INT(args[1]);
    if (s < 0) s = 0;
    if (e > sc->len) e = sc->len;
    if (e <= s) return fig_string("");
    char *buf = fig_alloc(e - s + 1);
    memcpy(buf, sc->src + s, e - s);
    buf[e - s] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue sc_mark(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    return fig_int(sc->pos);
}

static FigValue sc_since(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    if (argc < 1 || !IS_INT(args[0])) return fig_string("");
    int m = (int)AS_INT(args[0]);
    if (m < 0) m = 0;
    if (m >= sc->pos) return fig_string("");
    int span = sc->pos - m;
    char *buf = fig_alloc(span + 1);
    memcpy(buf, sc->src + m, span);
    buf[span] = '\0';
    FigValue r = fig_string(buf);
    fig_free(buf);
    return r;
}

static FigValue sc_reset(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state;
    FlexScanner *sc = (FlexScanner *)udata;
    sc->pos = 0;
    sc->line = 1;
    sc->col = 1;
    scanner_sync(sc);
    return fig_null();
}

/* -- Build a scanner object -- */

static FigObject *make_scanner_obj(FlexScanner *sc) {
    FigObject *obj = fig_object_new();
    sc->obj = obj;

    fig_object_set(obj, "src",  fig_string(sc->src));
    fig_object_set(obj, "pos",  fig_int(0));
    fig_object_set(obj, "line", fig_int(1));
    fig_object_set(obj, "col",  fig_int(1));
    fig_object_set(obj, "len",  fig_int(sc->len));

    fig_object_set(obj, "peek",       fig_native_fn("peek",       sc_peek,       sc));
    fig_object_set(obj, "peek_at",    fig_native_fn("peek_at",    sc_peek_at,    sc));
    fig_object_set(obj, "advance",    fig_native_fn("advance",    sc_advance,    sc));
    fig_object_set(obj, "advance_n",  fig_native_fn("advance_n",  sc_advance_n,  sc));
    fig_object_set(obj, "try_match",  fig_native_fn("try_match",  sc_match,      sc));
    fig_object_set(obj, "match_str",  fig_native_fn("match_str",  sc_match_str,  sc));
    fig_object_set(obj, "skip_while", fig_native_fn("skip_while", sc_skip_while, sc));
    fig_object_set(obj, "take_while", fig_native_fn("take_while", sc_take_while, sc));
    fig_object_set(obj, "skip_until", fig_native_fn("skip_until", sc_skip_until, sc));
    fig_object_set(obj, "take_until", fig_native_fn("take_until", sc_take_until, sc));
    fig_object_set(obj, "is_eof",     fig_native_fn("is_eof",     sc_is_eof,     sc));
    fig_object_set(obj, "rest",       fig_native_fn("rest",       sc_rest,       sc));
    fig_object_set(obj, "slice",      fig_native_fn("slice",      sc_slice,      sc));
    fig_object_set(obj, "mark",       fig_native_fn("mark",       sc_mark,       sc));
    fig_object_set(obj, "since",      fig_native_fn("since",      sc_since,      sc));
    fig_object_set(obj, "reset",      fig_native_fn("reset",      sc_reset,      sc));

    return obj;
}

/* flex.scanner(src) → scanner object */
static FigValue flex_scanner(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0,
            "flex.scanner(src) expects a string");
        return fig_null();
    }
    FlexScanner *sc = fig_alloc(sizeof(FlexScanner));
    sc->src  = fig_strdup(AS_STRING(args[0]));
    sc->len  = (int)strlen(sc->src);
    sc->pos  = 0;
    sc->line = 1;
    sc->col  = 1;
    sc->obj  = NULL;

    FigObject *obj = make_scanner_obj(sc);
    return fig_object(obj);
}

/* ================================================================
** 2. LEXER — tokenization from user-defined rules
** ================================================================ */

#define MAX_RULES 64
#define MAX_SKIPS 16

typedef struct {
    char    *name;      /* token type name */
    FigValue matcher;   /* string, list-of-strings, or function */
} LexRule;

typedef struct {
    FlexScanner *sc;
    FigObject   *obj;      /* the lexer object itself */
    LexRule      rules[MAX_RULES];
    int          rule_count;
    FigValue     skips[MAX_SKIPS];     /* skip callbacks */
    int          skip_count;
    FigValue     on_error_cb;          /* error handler */
    /* Token buffer for peek_at */
    FigValue     peeked;               /* next peeked token (or null) */
    int          has_peeked;
} FlexLexer;

static FigValue make_token(const char *type, const char *value,
                           int line, int col, int pos) {
    FigObject *tok = fig_object_new();
    fig_object_set(tok, "type",  fig_string(type));
    fig_object_set(tok, "value", fig_string(value));
    fig_object_set(tok, "line",  fig_int(line));
    fig_object_set(tok, "col",   fig_int(col));
    fig_object_set(tok, "pos",   fig_int(pos));
    return fig_object(tok);
}

/* Try to skip whitespace/comments using registered skip callbacks */
static void lexer_do_skips(FlexLexer *lx, FigState *state) {
    int skipped = 1;
    while (skipped && lx->sc->pos < lx->sc->len) {
        skipped = 0;
        for (int i = 0; i < lx->skip_count; i++) {
            FigValue scanner_val = fig_object(lx->sc->obj);
            FigValue result = call_cb(lx->skips[i],
                                      &scanner_val, 1, state);
            int t = fig_value_truthy(result);
            fig_value_free(&result);
            if (t) { skipped = 1; break; }
        }
    }
}

/* Try to match one token using rules in order */
static FigValue lexer_next_token(FlexLexer *lx, FigState *state) {
    lexer_do_skips(lx, state);

    if (lx->sc->pos >= lx->sc->len)
        return fig_null();

    int tok_line = lx->sc->line;
    int tok_col  = lx->sc->col;
    int tok_pos  = lx->sc->pos;

    for (int i = 0; i < lx->rule_count; i++) {
        LexRule *rule = &lx->rules[i];

        /* String literal matcher */
        if (IS_STRING(rule->matcher)) {
            const char *lit = AS_STRING(rule->matcher);
            int lit_len = (int)strlen(lit);
            if (lx->sc->pos + lit_len <= lx->sc->len &&
                memcmp(lx->sc->src + lx->sc->pos, lit, lit_len) == 0) {
                for (int j = 0; j < lit_len; j++)
                    scanner_advance_char(lx->sc);
                scanner_sync(lx->sc);
                return make_token(rule->name, lit,
                                  tok_line, tok_col, tok_pos);
            }
        }

        /* List of strings matcher (keywords with word boundary) */
        else if (IS_LIST(rule->matcher)) {
            FigList *list = AS_LIST(rule->matcher);
            for (int k = 0; k < list->count; k++) {
                if (!IS_STRING(list->items[k])) continue;
                const char *kw = AS_STRING(list->items[k]);
                int kw_len = (int)strlen(kw);
                if (lx->sc->pos + kw_len <= lx->sc->len &&
                    memcmp(lx->sc->src + lx->sc->pos, kw, kw_len) == 0) {
                    /* Word boundary: next char must not be alnum/_ */
                    int end = lx->sc->pos + kw_len;
                    if (end < lx->sc->len) {
                        char nc = lx->sc->src[end];
                        if (isalnum((unsigned char)nc) || nc == '_')
                            continue;
                    }
                    for (int j = 0; j < kw_len; j++)
                        scanner_advance_char(lx->sc);
                    scanner_sync(lx->sc);
                    return make_token(rule->name, kw,
                                      tok_line, tok_col, tok_pos);
                }
            }
        }

        /* Function matcher — receives scanner, returns string or null */
        else if (is_callable(rule->matcher)) {
            /* Save scanner state for rollback on null */
            int save_pos  = lx->sc->pos;
            int save_line = lx->sc->line;
            int save_col  = lx->sc->col;

            FigValue scanner_val = fig_object(lx->sc->obj);
            FigValue result = call_cb(rule->matcher,
                                      &scanner_val, 1, state);

            if (IS_NULL(result) || !fig_value_truthy(result)) {
                /* Rollback scanner state */
                lx->sc->pos  = save_pos;
                lx->sc->line = save_line;
                lx->sc->col  = save_col;
                scanner_sync(lx->sc);
                fig_value_free(&result);
                continue;
            }

            if (IS_STRING(result)) {
                const char *val = AS_STRING(result);
                FigValue tok = make_token(rule->name, val,
                                          tok_line, tok_col, tok_pos);
                fig_value_free(&result);
                return tok;
            }
            fig_value_free(&result);
        }
    }

    /* No rule matched */
    if (is_callable(lx->on_error_cb)) {
        FigValue scanner_val = fig_object(lx->sc->obj);
        call_cb(lx->on_error_cb, &scanner_val, 1, state);
        return fig_null();
    }

    /* Default: consume char and error */
    char bad[2] = { lx->sc->src[lx->sc->pos], '\0' };
    scanner_advance_char(lx->sc);
    scanner_sync(lx->sc);
    fig_runtime_error(state, 0,
        "flex: unexpected character '%s' at %d:%d",
        bad, tok_line, tok_col);
    return fig_null();
}

/* -- Lexer methods -- */

static FigValue lex_rule(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    FlexLexer *lx = (FlexLexer *)udata;
    if (argc < 2 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0,
            "lex.rule(type, matcher) expects string type and matcher");
        return fig_null();
    }
    if (lx->rule_count >= MAX_RULES) {
        fig_runtime_error(state, 0, "flex: too many lexer rules (max %d)",
                          MAX_RULES);
        return fig_null();
    }
    LexRule *r = &lx->rules[lx->rule_count++];
    r->name = fig_strdup(AS_STRING(args[0]));
    r->matcher = fig_value_copy(args[1]);
    return fig_null();
}

static FigValue lex_skip(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    FlexLexer *lx = (FlexLexer *)udata;
    if (argc < 1 || !is_callable(args[0])) {
        fig_runtime_error(state, 0,
            "lex.skip(fn) expects a function");
        return fig_null();
    }
    if (lx->skip_count >= MAX_SKIPS) {
        fig_runtime_error(state, 0,
            "flex: too many skip rules (max %d)", MAX_SKIPS);
        return fig_null();
    }
    lx->skips[lx->skip_count++] = fig_value_copy(args[0]);
    return fig_null();
}

static FigValue lex_on_error(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    FlexLexer *lx = (FlexLexer *)udata;
    if (argc < 1 || !is_callable(args[0])) {
        fig_runtime_error(state, 0,
            "lex.on_error(fn) expects a function");
        return fig_null();
    }
    lx->on_error_cb = fig_value_copy(args[0]);
    return fig_null();
}

static FigValue lex_next(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc;
    FlexLexer *lx = (FlexLexer *)udata;
    if (lx->has_peeked) {
        lx->has_peeked = 0;
        FigValue tok = lx->peeked;
        lx->peeked = fig_null();
        return tok;
    }
    return lexer_next_token(lx, state);
}

static FigValue lex_peek(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc;
    FlexLexer *lx = (FlexLexer *)udata;
    if (!lx->has_peeked) {
        lx->peeked = lexer_next_token(lx, state);
        lx->has_peeked = 1;
    }
    return fig_value_copy(lx->peeked);
}

static FigValue lex_expect(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    FlexLexer *lx = (FlexLexer *)udata;
    if (argc < 1 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0,
            "lex.expect(type) expects a string");
        return fig_null();
    }
    FigValue tok;
    if (lx->has_peeked) {
        lx->has_peeked = 0;
        tok = lx->peeked;
        lx->peeked = fig_null();
    } else {
        tok = lexer_next_token(lx, state);
    }
    if (IS_NULL(tok)) {
        fig_runtime_error(state, 0,
            "flex: expected '%s' but got EOF",
            AS_STRING(args[0]));
        return fig_null();
    }
    FigObject *t = AS_OBJECT(tok);
    FigValue *type_val = fig_object_get(t, "type");
    if (!type_val || !IS_STRING(*type_val) ||
        strcmp(AS_STRING(*type_val), AS_STRING(args[0])) != 0) {
        const char *got = (type_val && IS_STRING(*type_val))
            ? AS_STRING(*type_val) : "unknown";
        FigValue *val_val = fig_object_get(t, "value");
        const char *got_v = (val_val && IS_STRING(*val_val))
            ? AS_STRING(*val_val) : "";
        fig_runtime_error(state, 0,
            "flex: expected '%s' but got '%s' (\"%s\")",
            AS_STRING(args[0]), got, got_v);
        return fig_null();
    }
    return tok;
}

static FigValue lex_expect_value(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    FlexLexer *lx = (FlexLexer *)udata;
    if (argc < 2 || !IS_STRING(args[0]) || !IS_STRING(args[1])) {
        fig_runtime_error(state, 0,
            "lex.expect_value(type, val) expects two strings");
        return fig_null();
    }
    FigValue tok;
    if (lx->has_peeked) {
        lx->has_peeked = 0;
        tok = lx->peeked;
        lx->peeked = fig_null();
    } else {
        tok = lexer_next_token(lx, state);
    }
    if (IS_NULL(tok)) {
        fig_runtime_error(state, 0,
            "flex: expected '%s'/'%s' but got EOF",
            AS_STRING(args[0]), AS_STRING(args[1]));
        return fig_null();
    }
    FigObject *t = AS_OBJECT(tok);
    FigValue *tv = fig_object_get(t, "type");
    FigValue *vv = fig_object_get(t, "value");
    if (!tv || !IS_STRING(*tv) ||
        strcmp(AS_STRING(*tv), AS_STRING(args[0])) != 0 ||
        !vv || !IS_STRING(*vv) ||
        strcmp(AS_STRING(*vv), AS_STRING(args[1])) != 0) {
        fig_runtime_error(state, 0,
            "flex: expected '%s'/'%s' but got '%s'/'%s'",
            AS_STRING(args[0]), AS_STRING(args[1]),
            (tv && IS_STRING(*tv)) ? AS_STRING(*tv) : "?",
            (vv && IS_STRING(*vv)) ? AS_STRING(*vv) : "?");
        return fig_null();
    }
    return tok;
}

static FigValue lex_match(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    FlexLexer *lx = (FlexLexer *)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_null();
    /* Peek a token */
    if (!lx->has_peeked) {
        lx->peeked = lexer_next_token(lx, state);
        lx->has_peeked = 1;
    }
    if (IS_NULL(lx->peeked)) return fig_null();
    FigObject *t = AS_OBJECT(lx->peeked);
    FigValue *tv = fig_object_get(t, "type");
    if (tv && IS_STRING(*tv) &&
        strcmp(AS_STRING(*tv), AS_STRING(args[0])) == 0) {
        lx->has_peeked = 0;
        FigValue tok = lx->peeked;
        lx->peeked = fig_null();
        return tok;
    }
    return fig_null();
}

static FigValue lex_match_any(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    FlexLexer *lx = (FlexLexer *)udata;
    if (argc < 1 || !IS_LIST(args[0])) return fig_null();
    if (!lx->has_peeked) {
        lx->peeked = lexer_next_token(lx, state);
        lx->has_peeked = 1;
    }
    if (IS_NULL(lx->peeked)) return fig_null();
    FigObject *t = AS_OBJECT(lx->peeked);
    FigValue *tv = fig_object_get(t, "type");
    if (!tv || !IS_STRING(*tv)) return fig_null();
    FigList *types = AS_LIST(args[0]);
    for (int i = 0; i < types->count; i++) {
        if (IS_STRING(types->items[i]) &&
            strcmp(AS_STRING(*tv), AS_STRING(types->items[i])) == 0) {
            lx->has_peeked = 0;
            FigValue tok = lx->peeked;
            lx->peeked = fig_null();
            return tok;
        }
    }
    return fig_null();
}

static FigValue lex_is_eof(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc;
    FlexLexer *lx = (FlexLexer *)udata;
    if (!lx->has_peeked) {
        lx->peeked = lexer_next_token(lx, state);
        lx->has_peeked = 1;
    }
    return fig_bool(IS_NULL(lx->peeked));
}

static FigValue lex_all(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc;
    FlexLexer *lx = (FlexLexer *)udata;
    FigList *list = fig_list_new();
    /* Reset peek state */
    if (lx->has_peeked && !IS_NULL(lx->peeked)) {
        fig_list_push(list, lx->peeked);
        lx->has_peeked = 0;
        lx->peeked = fig_null();
    }
    while (1) {
        FigValue tok = lexer_next_token(lx, state);
        if (IS_NULL(tok)) break;
        fig_list_push(list, tok);
    }
    return fig_list(list);
}

static FigValue lex_reset(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state;
    FlexLexer *lx = (FlexLexer *)udata;
    lx->sc->pos  = 0;
    lx->sc->line = 1;
    lx->sc->col  = 1;
    scanner_sync(lx->sc);
    lx->has_peeked = 0;
    lx->peeked = fig_null();
    return fig_null();
}

/* flex.lexer(src) → lexer object */
static FigValue flex_lexer(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) {
        fig_runtime_error(state, 0,
            "flex.lexer(src) expects a string");
        return fig_null();
    }

    FlexScanner *sc = fig_alloc(sizeof(FlexScanner));
    sc->src  = fig_strdup(AS_STRING(args[0]));
    sc->len  = (int)strlen(sc->src);
    sc->pos  = 0;
    sc->line = 1;
    sc->col  = 1;
    sc->obj  = NULL;
    FigObject *sc_obj = make_scanner_obj(sc);

    FlexLexer *lx = fig_alloc(sizeof(FlexLexer));
    memset(lx, 0, sizeof(FlexLexer));
    lx->sc = sc;
    lx->on_error_cb = fig_null();
    lx->peeked = fig_null();

    FigObject *obj = fig_object_new();
    lx->obj = obj;

    fig_object_set(obj, "scanner", fig_object(sc_obj));

    fig_object_set(obj, "rule",         fig_native_fn("rule",         lex_rule,         lx));
    fig_object_set(obj, "skip",         fig_native_fn("skip",         lex_skip,         lx));
    fig_object_set(obj, "on_error",     fig_native_fn("on_error",     lex_on_error,     lx));
    fig_object_set(obj, "next",         fig_native_fn("next",         lex_next,         lx));
    fig_object_set(obj, "peek",         fig_native_fn("peek",         lex_peek,         lx));
    fig_object_set(obj, "expect",       fig_native_fn("expect",       lex_expect,       lx));
    fig_object_set(obj, "expect_value", fig_native_fn("expect_value", lex_expect_value, lx));
    fig_object_set(obj, "try_match",    fig_native_fn("try_match",    lex_match,        lx));
    fig_object_set(obj, "match_any",    fig_native_fn("match_any",    lex_match_any,    lx));
    fig_object_set(obj, "is_eof",       fig_native_fn("is_eof",       lex_is_eof,       lx));
    fig_object_set(obj, "all",          fig_native_fn("all",          lex_all,          lx));
    fig_object_set(obj, "collect",      fig_native_fn("collect",      lex_all,          lx));
    fig_object_set(obj, "reset",        fig_native_fn("reset",        lex_reset,        lx));

    return fig_object(obj);
}

/* ================================================================
** 3. PARSER — Pratt parsing
** ================================================================ */

#define MAX_PREFIX   64
#define MAX_INFIX    64
#define MAX_POSTFIX  16
#define MAX_STMT     32

typedef struct {
    char    *token_type;
    FigValue handler;       /* fn(p, token) */
} PrefixEntry;

typedef struct {
    char    *token_type;
    int      precedence;
    FigValue handler;       /* fn(p, left, token) */
} InfixEntry;

typedef struct {
    char    *token_type;
    int      precedence;
    FigValue handler;       /* fn(p, left, token) */
} PostfixEntry;

typedef struct {
    char    *token_type;
    char    *token_value;   /* optional: match by value too */
    FigValue handler;       /* fn(p) */
} StmtEntry;

typedef struct FlexParser FlexParser;
struct FlexParser {
    FlexLexer   *lx;
    FigObject   *obj;
    FigState    *state;
    PrefixEntry  prefixes[MAX_PREFIX];
    int          prefix_count;
    InfixEntry   infixes[MAX_INFIX];
    int          infix_count;
    PostfixEntry postfixes[MAX_POSTFIX];
    int          postfix_count;
    StmtEntry    stmts[MAX_STMT];
    int          stmt_count;
};

/* Forward decl */
static FigValue parser_expr(FlexParser *p, int min_prec, FigState *state);
static FigValue parser_stmt(FlexParser *p, FigState *state);

/* -- Parser methods -- */

static FigValue p_prefix(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 2 || !IS_STRING(args[0]) || !is_callable(args[1])) {
        fig_runtime_error(state, 0,
            "parser.prefix(type, fn) expects string and function");
        return fig_null();
    }
    if (p->prefix_count >= MAX_PREFIX) {
        fig_runtime_error(state, 0,
            "flex: too many prefix parselets (max %d)", MAX_PREFIX);
        return fig_null();
    }
    PrefixEntry *e = &p->prefixes[p->prefix_count++];
    e->token_type = fig_strdup(AS_STRING(args[0]));
    e->handler = fig_value_copy(args[1]);
    return fig_null();
}

static FigValue p_infix(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 3 || !IS_STRING(args[0]) || !IS_INT(args[1]) ||
        !is_callable(args[2])) {
        fig_runtime_error(state, 0,
            "parser.infix(type, prec, fn) expects string, int, function");
        return fig_null();
    }
    if (p->infix_count >= MAX_INFIX) {
        fig_runtime_error(state, 0,
            "flex: too many infix parselets (max %d)", MAX_INFIX);
        return fig_null();
    }
    InfixEntry *e = &p->infixes[p->infix_count++];
    e->token_type = fig_strdup(AS_STRING(args[0]));
    e->precedence = (int)AS_INT(args[1]);
    e->handler = fig_value_copy(args[2]);
    return fig_null();
}

static FigValue p_infix_right(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    /* Same as infix but handler should use prec-1 */
    return p_infix(args, argc, state, udata);
}

static FigValue p_postfix(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 3 || !IS_STRING(args[0]) || !IS_INT(args[1]) ||
        !is_callable(args[2])) {
        fig_runtime_error(state, 0,
            "parser.postfix(type, prec, fn) expects string, int, function");
        return fig_null();
    }
    if (p->postfix_count >= MAX_POSTFIX) {
        fig_runtime_error(state, 0,
            "flex: too many postfix parselets (max %d)", MAX_POSTFIX);
        return fig_null();
    }
    PostfixEntry *e = &p->postfixes[p->postfix_count++];
    e->token_type = fig_strdup(AS_STRING(args[0]));
    e->precedence = (int)AS_INT(args[1]);
    e->handler = fig_value_copy(args[2]);
    return fig_null();
}

static FigValue p_stmt_reg(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    /* stmt(type, value, fn)  or  stmt(type, fn) */
    if (argc < 2) {
        fig_runtime_error(state, 0,
            "parser.stmt(type, [value,] fn) requires args");
        return fig_null();
    }
    if (p->stmt_count >= MAX_STMT) {
        fig_runtime_error(state, 0,
            "flex: too many stmt parselets (max %d)", MAX_STMT);
        return fig_null();
    }
    StmtEntry *e = &p->stmts[p->stmt_count++];
    if (argc >= 3 && IS_STRING(args[0]) && IS_STRING(args[1]) &&
        is_callable(args[2])) {
        e->token_type  = fig_strdup(AS_STRING(args[0]));
        e->token_value = fig_strdup(AS_STRING(args[1]));
        e->handler     = fig_value_copy(args[2]);
    } else if (IS_STRING(args[0]) && is_callable(args[1])) {
        e->token_type  = fig_strdup(AS_STRING(args[0]));
        e->token_value = NULL;
        e->handler     = fig_value_copy(args[1]);
    } else {
        fig_runtime_error(state, 0,
            "parser.stmt: invalid arguments");
        p->stmt_count--;
        return fig_null();
    }
    return fig_null();
}

/* p.expr(min_prec) — Pratt expression parser */
static FigValue p_expr_method(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    int min_prec = 0;
    if (argc >= 1 && IS_INT(args[0]))
        min_prec = (int)AS_INT(args[0]);
    return parser_expr(p, min_prec, state);
}

/* p.stmt() */
static FigValue p_stmt_method(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)args; (void)argc;
    FlexParser *p = (FlexParser *)udata;
    return parser_stmt(p, state);
}

/* p.block() — expect {, parse stmts until }, return list */
static FigValue p_block(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc;
    FlexParser *p = (FlexParser *)udata;
    /* Expect opening brace */
    FigValue open_args[1] = { fig_string("LBRACE") };
    FigValue open_tok;
    if (p->lx->has_peeked) {
        p->lx->has_peeked = 0;
        open_tok = p->lx->peeked;
        p->lx->peeked = fig_null();
    } else {
        open_tok = lexer_next_token(p->lx, state);
    }
    if (IS_NULL(open_tok) || !IS_OBJECT(open_tok)) {
        fig_runtime_error(state, 0, "flex: expected '{' for block");
        return fig_null();
    }
    FigObject *ot = AS_OBJECT(open_tok);
    FigValue *otype = fig_object_get(ot, "type");
    if (!otype || !IS_STRING(*otype) ||
        strcmp(AS_STRING(*otype), "LBRACE") != 0) {
        fig_runtime_error(state, 0, "flex: expected '{' for block");
        return fig_null();
    }
    (void)open_args;

    FigList *stmts = fig_list_new();
    while (1) {
        /* Check for } */
        if (!p->lx->has_peeked) {
            p->lx->peeked = lexer_next_token(p->lx, state);
            p->lx->has_peeked = 1;
        }
        if (IS_NULL(p->lx->peeked)) {
            fig_runtime_error(state, 0,
                "flex: expected '}' but got EOF");
            break;
        }
        FigObject *pt = AS_OBJECT(p->lx->peeked);
        FigValue *ptype = fig_object_get(pt, "type");
        if (ptype && IS_STRING(*ptype) &&
            strcmp(AS_STRING(*ptype), "RBRACE") == 0) {
            p->lx->has_peeked = 0;
            p->lx->peeked = fig_null();
            break;
        }
        fig_list_push(stmts, parser_stmt(p, state));
    }
    return fig_list(stmts);
}

/* p.parse() — parse all until EOF */
static FigValue p_parse(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc;
    FlexParser *p = (FlexParser *)udata;
    FigList *stmts = fig_list_new();
    while (1) {
        if (!p->lx->has_peeked) {
            p->lx->peeked = lexer_next_token(p->lx, state);
            p->lx->has_peeked = 1;
        }
        if (IS_NULL(p->lx->peeked)) break;
        fig_list_push(stmts, parser_stmt(p, state));
    }
    return fig_list(stmts);
}

/* p.expect(type) */
static FigValue p_expect_method(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    FigValue lx_args[1];
    if (argc >= 1) lx_args[0] = args[0];
    else return fig_null();
    return lex_expect(lx_args, 1, state, p->lx);
}

/* p.expect_value(type, val) */
static FigValue p_expect_value_method(FigValue *args, int argc,
                                      struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 2) return fig_null();
    return lex_expect_value(args, 2, state, p->lx);
}

/* p.match(type) */
static FigValue p_match_method(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 1) return fig_null();
    return lex_match(args, 1, state, p->lx);
}

/* p.match_value(type, val) */
static FigValue p_match_value(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 2 || !IS_STRING(args[0]) || !IS_STRING(args[1]))
        return fig_null();
    if (!p->lx->has_peeked) {
        p->lx->peeked = lexer_next_token(p->lx, state);
        p->lx->has_peeked = 1;
    }
    if (IS_NULL(p->lx->peeked)) return fig_null();
    FigObject *t = AS_OBJECT(p->lx->peeked);
    FigValue *tv = fig_object_get(t, "type");
    FigValue *vv = fig_object_get(t, "value");
    if (tv && IS_STRING(*tv) &&
        strcmp(AS_STRING(*tv), AS_STRING(args[0])) == 0 &&
        vv && IS_STRING(*vv) &&
        strcmp(AS_STRING(*vv), AS_STRING(args[1])) == 0) {
        p->lx->has_peeked = 0;
        FigValue tok = p->lx->peeked;
        p->lx->peeked = fig_null();
        return tok;
    }
    return fig_null();
}

/* p.match_any(types) */
static FigValue p_match_any_method(FigValue *args, int argc,
                                   struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 1) return fig_null();
    return lex_match_any(args, 1, state, p->lx);
}

/* p.peek() */
static FigValue p_peek_method(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)args; (void)argc;
    FlexParser *p = (FlexParser *)udata;
    return lex_peek(args, 0, state, p->lx);
}

/* p.peek_is(type) */
static FigValue p_peek_is(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    if (!p->lx->has_peeked) {
        p->lx->peeked = lexer_next_token(p->lx, state);
        p->lx->has_peeked = 1;
    }
    if (IS_NULL(p->lx->peeked)) return fig_bool(0);
    FigObject *t = AS_OBJECT(p->lx->peeked);
    FigValue *tv = fig_object_get(t, "type");
    if (tv && IS_STRING(*tv) &&
        strcmp(AS_STRING(*tv), AS_STRING(args[0])) == 0)
        return fig_bool(1);
    return fig_bool(0);
}

/* p.peek_is_value(type, val) */
static FigValue p_peek_is_value(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 2 || !IS_STRING(args[0]) || !IS_STRING(args[1]))
        return fig_bool(0);
    if (!p->lx->has_peeked) {
        p->lx->peeked = lexer_next_token(p->lx, state);
        p->lx->has_peeked = 1;
    }
    if (IS_NULL(p->lx->peeked)) return fig_bool(0);
    FigObject *t = AS_OBJECT(p->lx->peeked);
    FigValue *tv = fig_object_get(t, "type");
    FigValue *vv = fig_object_get(t, "value");
    return fig_bool(
        tv && IS_STRING(*tv) &&
        strcmp(AS_STRING(*tv), AS_STRING(args[0])) == 0 &&
        vv && IS_STRING(*vv) &&
        strcmp(AS_STRING(*vv), AS_STRING(args[1])) == 0);
}

/* p.is_eof() */
static FigValue p_is_eof_method(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    return lex_is_eof(args, argc, state, p->lx);
}

/* p.error(msg) */
static FigValue p_error_method(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    const char *msg = (argc >= 1 && IS_STRING(args[0]))
        ? AS_STRING(args[0]) : "parse error";
    int line = p->lx->sc->line;
    int col  = p->lx->sc->col;
    fig_runtime_error(state, 0, "[%d:%d] %s", line, col, msg);
    return fig_null();
}

/* p.sep_by(separator_type, fn) → list */
static FigValue p_sep_by(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 2 || !IS_STRING(args[0]) || !is_callable(args[1]))
        return fig_null();
    FigList *items = fig_list_new();
    FigValue p_obj = fig_object(p->obj);
    /* Parse first item */
    FigValue first = call_cb(args[1], &p_obj, 1, state);
    if (!IS_NULL(first))
        fig_list_push(items, first);
    /* While separator, parse next */
    while (1) {
        FigValue match_args[1] = { args[0] };
        FigValue sep = lex_match(match_args, 1, state, p->lx);
        if (IS_NULL(sep)) break;
        FigValue item = call_cb(args[1], &p_obj, 1, state);
        fig_list_push(items, item);
    }
    return fig_list(items);
}

/* p.many(fn) → list */
static FigValue p_many(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 1 || !is_callable(args[0])) return fig_null();
    FigList *items = fig_list_new();
    FigValue p_obj = fig_object(p->obj);
    while (1) {
        FigValue item = call_cb(args[0], &p_obj, 1, state);
        if (IS_NULL(item)) break;
        fig_list_push(items, item);
    }
    return fig_list(items);
}

/* p.between(open_type, close_type, fn) */
static FigValue p_between(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    FlexParser *p = (FlexParser *)udata;
    if (argc < 3 || !IS_STRING(args[0]) || !IS_STRING(args[1]) ||
        !is_callable(args[2]))
        return fig_null();
    /* expect open */
    lex_expect(&args[0], 1, state, p->lx);
    /* call fn */
    FigValue p_obj = fig_object(p->obj);
    FigValue result = call_cb(args[2], &p_obj, 1, state);
    /* expect close */
    lex_expect(&args[1], 1, state, p->lx);
    return result;
}

/* -- Core Pratt parser logic -- */

static FigValue parser_expr(FlexParser *p, int min_prec, FigState *state) {
    /* Get next token */
    FigValue tok;
    if (p->lx->has_peeked) {
        p->lx->has_peeked = 0;
        tok = p->lx->peeked;
        p->lx->peeked = fig_null();
    } else {
        tok = lexer_next_token(p->lx, state);
    }
    if (IS_NULL(tok)) {
        fig_runtime_error(state, 0,
            "flex: unexpected end of input in expression");
        return fig_null();
    }

    /* Find prefix parselet */
    FigObject *tok_obj = AS_OBJECT(tok);
    FigValue *tok_type = fig_object_get(tok_obj, "type");
    if (!tok_type || !IS_STRING(*tok_type)) {
        fig_runtime_error(state, 0, "flex: invalid token in expression");
        return fig_null();
    }
    const char *type = AS_STRING(*tok_type);

    FigValue left = fig_null();
    int found_prefix = 0;
    for (int i = 0; i < p->prefix_count; i++) {
        if (strcmp(p->prefixes[i].token_type, type) == 0) {
            FigValue p_obj = fig_object(p->obj);
            FigValue cb_args[2] = { p_obj, tok };
            left = call_cb(p->prefixes[i].handler, cb_args, 2, state);
            found_prefix = 1;
            break;
        }
    }

    if (!found_prefix) {
        FigValue *tok_val = fig_object_get(tok_obj, "value");
        fig_runtime_error(state, 0,
            "flex: no prefix parselet for '%s' (\"%s\")",
            type,
            (tok_val && IS_STRING(*tok_val)) ? AS_STRING(*tok_val) : "");
        return fig_null();
    }

    /* Infix / postfix loop */
    while (1) {
        if (!p->lx->has_peeked) {
            p->lx->peeked = lexer_next_token(p->lx, state);
            p->lx->has_peeked = 1;
        }
        if (IS_NULL(p->lx->peeked)) break;

        FigObject *next_obj = AS_OBJECT(p->lx->peeked);
        FigValue *next_type = fig_object_get(next_obj, "type");
        if (!next_type || !IS_STRING(*next_type)) break;
        const char *ntype = AS_STRING(*next_type);

        /* Check postfix */
        int matched = 0;
        for (int i = 0; i < p->postfix_count; i++) {
            if (strcmp(p->postfixes[i].token_type, ntype) == 0 &&
                p->postfixes[i].precedence > min_prec) {
                p->lx->has_peeked = 0;
                FigValue op_tok = p->lx->peeked;
                p->lx->peeked = fig_null();
                FigValue p_obj = fig_object(p->obj);
                FigValue cb_args[3] = { p_obj, left, op_tok };
                left = call_cb(p->postfixes[i].handler,
                               cb_args, 3, state);
                matched = 1;
                break;
            }
        }
        if (matched) continue;

        /* Check infix */
        int got_infix = 0;
        for (int i = 0; i < p->infix_count; i++) {
            if (strcmp(p->infixes[i].token_type, ntype) == 0 &&
                p->infixes[i].precedence > min_prec) {
                p->lx->has_peeked = 0;
                FigValue op_tok = p->lx->peeked;
                p->lx->peeked = fig_null();
                FigValue p_obj = fig_object(p->obj);
                FigValue cb_args[3] = { p_obj, left, op_tok };
                left = call_cb(p->infixes[i].handler,
                               cb_args, 3, state);
                got_infix = 1;
                break;
            }
        }
        if (!got_infix) break;
    }

    return left;
}

static FigValue parser_stmt(FlexParser *p, FigState *state) {
    /* Peek to find a stmt handler */
    if (!p->lx->has_peeked) {
        p->lx->peeked = lexer_next_token(p->lx, state);
        p->lx->has_peeked = 1;
    }
    if (IS_NULL(p->lx->peeked)) return fig_null();

    FigObject *tok = AS_OBJECT(p->lx->peeked);
    FigValue *tt = fig_object_get(tok, "type");
    FigValue *tv = fig_object_get(tok, "value");
    if (!tt || !IS_STRING(*tt)) return fig_null();
    const char *type = AS_STRING(*tt);
    const char *val  = (tv && IS_STRING(*tv)) ? AS_STRING(*tv) : "";

    for (int i = 0; i < p->stmt_count; i++) {
        if (strcmp(p->stmts[i].token_type, type) == 0) {
            if (p->stmts[i].token_value &&
                strcmp(p->stmts[i].token_value, val) != 0)
                continue;
            /* Consume the token */
            p->lx->has_peeked = 0;
            p->lx->peeked = fig_null();
            FigValue p_obj = fig_object(p->obj);
            return call_cb(p->stmts[i].handler, &p_obj, 1, state);
        }
    }

    /* No stmt matched — treat as expression statement */
    return parser_expr(p, 0, state);
}

/* flex.parser(lexer) → parser object */
static FigValue flex_parser(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_OBJECT(args[0])) {
        fig_runtime_error(state, 0,
            "flex.parser(lexer) expects a lexer object");
        return fig_null();
    }

    /* Extract lexer's native fn to get the FlexLexer* from udata.
    ** We get the "next" method and extract its udata. */
    FigObject *lx_obj = AS_OBJECT(args[0]);
    FigValue *next_fn = fig_object_get(lx_obj, "next");
    if (!next_fn || !IS_NATIVE_FN(*next_fn)) {
        fig_runtime_error(state, 0,
            "flex.parser: invalid lexer (missing .next method)");
        return fig_null();
    }
    FlexLexer *lx = (FlexLexer *)AS_NATIVE_FN(*next_fn)->udata;

    FlexParser *p = fig_alloc(sizeof(FlexParser));
    memset(p, 0, sizeof(FlexParser));
    p->lx    = lx;
    p->state = state;

    FigObject *obj = fig_object_new();
    p->obj = obj;

    fig_object_set(obj, "prefix",       fig_native_fn("prefix",       p_prefix,             p));
    fig_object_set(obj, "infix",        fig_native_fn("infix",        p_infix,              p));
    fig_object_set(obj, "infix_right",  fig_native_fn("infix_right",  p_infix_right,        p));
    fig_object_set(obj, "postfix",      fig_native_fn("postfix",      p_postfix,            p));
    fig_object_set(obj, "stmt",         fig_native_fn("stmt",         p_stmt_reg,           p));
    fig_object_set(obj, "expr",         fig_native_fn("expr",         p_expr_method,        p));
    fig_object_set(obj, "parse",        fig_native_fn("parse",        p_parse,              p));
    fig_object_set(obj, "block",        fig_native_fn("block",        p_block,              p));
    fig_object_set(obj, "expect",       fig_native_fn("expect",       p_expect_method,      p));
    fig_object_set(obj, "expect_value", fig_native_fn("expect_value", p_expect_value_method,p));
    fig_object_set(obj, "try_match",    fig_native_fn("try_match",    p_match_method,       p));
    fig_object_set(obj, "match_value",  fig_native_fn("match_value",  p_match_value,        p));
    fig_object_set(obj, "match_any",    fig_native_fn("match_any",    p_match_any_method,   p));
    fig_object_set(obj, "peek",         fig_native_fn("peek",         p_peek_method,        p));
    fig_object_set(obj, "peek_is",      fig_native_fn("peek_is",      p_peek_is,            p));
    fig_object_set(obj, "peek_is_value",fig_native_fn("peek_is_value",p_peek_is_value,      p));
    fig_object_set(obj, "is_eof",       fig_native_fn("is_eof",       p_is_eof_method,      p));
    fig_object_set(obj, "error",        fig_native_fn("error",        p_error_method,       p));
    fig_object_set(obj, "sep_by",       fig_native_fn("sep_by",       p_sep_by,             p));
    fig_object_set(obj, "many",         fig_native_fn("many",         p_many,               p));
    fig_object_set(obj, "between",      fig_native_fn("between",      p_between,            p));
    /* stmt method is "stmt" via p_stmt_reg, parse stmt is p.stmt() — need
    ** separate name. We'll call the parselet registration "stmt" and the
    ** parse method "parse_stmt" to avoid collision. */
    fig_object_set(obj, "parse_stmt",   fig_native_fn("parse_stmt",   p_stmt_method,        p));

    return fig_object(obj);
}

/* ================================================================
** 4. HELPER FUNCTIONS — Character classification & utilities
** ================================================================ */

static FigValue h_is_digit(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *s = AS_STRING(args[0]);
    return fig_bool(s[0] && isdigit((unsigned char)s[0]));
}

static FigValue h_is_alpha(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *s = AS_STRING(args[0]);
    return fig_bool(s[0] && isalpha((unsigned char)s[0]));
}

static FigValue h_is_alnum(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *s = AS_STRING(args[0]);
    return fig_bool(s[0] && isalnum((unsigned char)s[0]));
}

static FigValue h_is_space(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *s = AS_STRING(args[0]);
    return fig_bool(s[0] && isspace((unsigned char)s[0]));
}

static FigValue h_is_upper(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *s = AS_STRING(args[0]);
    return fig_bool(s[0] && isupper((unsigned char)s[0]));
}

static FigValue h_is_lower(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *s = AS_STRING(args[0]);
    return fig_bool(s[0] && islower((unsigned char)s[0]));
}

static FigValue h_is_hex(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *s = AS_STRING(args[0]);
    return fig_bool(s[0] && isxdigit((unsigned char)s[0]));
}

static FigValue h_is_punct(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *s = AS_STRING(args[0]);
    return fig_bool(s[0] && ispunct((unsigned char)s[0]));
}

static FigValue h_is_newline(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_bool(0);
    const char *s = AS_STRING(args[0]);
    return fig_bool(s[0] == '\n' || s[0] == '\r');
}

static FigValue h_char_code(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_STRING(args[0])) return fig_int(0);
    return fig_int((unsigned char)AS_STRING(args[0])[0]);
}

static FigValue h_from_code(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || !IS_INT(args[0])) return fig_string("");
    char buf[2] = { (char)AS_INT(args[0]), '\0' };
    return fig_string(buf);
}

static FigValue h_token(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 4 || !IS_STRING(args[0]) || !IS_STRING(args[1]) ||
        !IS_INT(args[2]) || !IS_INT(args[3]))
        return fig_null();
    return make_token(AS_STRING(args[0]), AS_STRING(args[1]),
                      (int)AS_INT(args[2]), (int)AS_INT(args[3]),
                      (argc >= 5 && IS_INT(args[4]))
                          ? (int)AS_INT(args[4]) : 0);
}

static FigValue h_error(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    const char *msg = (argc >= 1 && IS_STRING(args[0]))
        ? AS_STRING(args[0]) : "error";
    int line = (argc >= 2 && IS_INT(args[1])) ? (int)AS_INT(args[1]) : 0;
    int col  = (argc >= 3 && IS_INT(args[2])) ? (int)AS_INT(args[2]) : 0;
    fig_runtime_error(state, 0, "[%d:%d] %s", line, col, msg);
    return fig_null();
}

static FigValue h_error_unexpected(FigValue *args, int argc,
                                   struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !IS_OBJECT(args[0])) {
        fig_runtime_error(state, 0, "flex: unexpected token");
        return fig_null();
    }
    FigObject *tok = AS_OBJECT(args[0]);
    FigValue *val  = fig_object_get(tok, "value");
    FigValue *line = fig_object_get(tok, "line");
    FigValue *col  = fig_object_get(tok, "col");
    fig_runtime_error(state, 0,
        "unexpected token '%s' at %d:%d",
        (val && IS_STRING(*val)) ? AS_STRING(*val) : "?",
        (line && IS_INT(*line)) ? (int)AS_INT(*line) : 0,
        (col && IS_INT(*col)) ? (int)AS_INT(*col) : 0);
    return fig_null();
}

static FigValue h_error_expected(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2) {
        fig_runtime_error(state, 0, "flex: expected token");
        return fig_null();
    }
    const char *expected = IS_STRING(args[0]) ? AS_STRING(args[0]) : "?";
    if (IS_OBJECT(args[1])) {
        FigObject *got = AS_OBJECT(args[1]);
        FigValue *val  = fig_object_get(got, "value");
        FigValue *line = fig_object_get(got, "line");
        FigValue *col  = fig_object_get(got, "col");
        fig_runtime_error(state, 0,
            "expected '%s' but got '%s' at %d:%d",
            expected,
            (val && IS_STRING(*val)) ? AS_STRING(*val) : "?",
            (line && IS_INT(*line)) ? (int)AS_INT(*line) : 0,
            (col && IS_INT(*col)) ? (int)AS_INT(*col) : 0);
    } else {
        fig_runtime_error(state, 0,
            "expected '%s'", expected);
    }
    return fig_null();
}

/* ================================================================
** MODULE INIT
** ================================================================ */

FigValue flex_mod_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Version */
    fig_object_set(obj, "VERSION", fig_int(1));
    fig_object_set(obj, "EOF",     fig_string("EOF"));

    /* Factories */
    fig_object_set(obj, "scanner", fig_native_fn("scanner", flex_scanner, NULL));
    fig_object_set(obj, "lexer",   fig_native_fn("lexer",   flex_lexer,   NULL));
    fig_object_set(obj, "parser",  fig_native_fn("parser",  flex_parser,  NULL));

    /* Character helpers */
    fig_object_set(obj, "is_digit",   fig_native_fn("is_digit",   h_is_digit,   NULL));
    fig_object_set(obj, "is_alpha",   fig_native_fn("is_alpha",   h_is_alpha,   NULL));
    fig_object_set(obj, "is_alnum",   fig_native_fn("is_alnum",   h_is_alnum,   NULL));
    fig_object_set(obj, "is_space",   fig_native_fn("is_space",   h_is_space,   NULL));
    fig_object_set(obj, "is_upper",   fig_native_fn("is_upper",   h_is_upper,   NULL));
    fig_object_set(obj, "is_lower",   fig_native_fn("is_lower",   h_is_lower,   NULL));
    fig_object_set(obj, "is_hex",     fig_native_fn("is_hex",     h_is_hex,     NULL));
    fig_object_set(obj, "is_punct",   fig_native_fn("is_punct",   h_is_punct,   NULL));
    fig_object_set(obj, "is_newline", fig_native_fn("is_newline", h_is_newline, NULL));

    /* Utilities */
    fig_object_set(obj, "char_code", fig_native_fn("char_code", h_char_code, NULL));
    fig_object_set(obj, "from_code", fig_native_fn("from_code", h_from_code, NULL));
    fig_object_set(obj, "token",     fig_native_fn("token",     h_token,     NULL));

    /* Error helpers */
    fig_object_set(obj, "error",            fig_native_fn("error",            h_error,            NULL));
    fig_object_set(obj, "error_unexpected", fig_native_fn("error_unexpected", h_error_unexpected, NULL));
    fig_object_set(obj, "error_expected",   fig_native_fn("error_expected",   h_error_expected,   NULL));

    return fig_object(obj);
}
