/*
** fmodlib_json.c — JSON module for FigC
**
** Functions:
**   json.parse(str)              → value
**   json.stringify(value)        → string
**   json.stringify(value, indent)→ string (pretty)
*/

#include "fmodlib_json.h"
#include "fmem.h"
#include "ferror.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <math.h>


/* ================================================================
** Internal — dynamic string builder
** ================================================================ */

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} StrBuf;

static void sb_init(StrBuf *sb) {
    sb->cap = 256;
    sb->buf = fig_alloc(sb->cap);
    sb->buf[0] = '\0';
    sb->len = 0;
}

static void sb_ensure(StrBuf *sb, size_t extra) {
    if (sb->len + extra + 1 > sb->cap) {
        while (sb->len + extra + 1 > sb->cap)
            sb->cap *= 2;
        sb->buf = fig_realloc(sb->buf, sb->cap);
    }
}

static void sb_append(StrBuf *sb, const char *s, size_t n) {
    sb_ensure(sb, n);
    memcpy(sb->buf + sb->len, s, n);
    sb->len += n;
    sb->buf[sb->len] = '\0';
}

static void sb_append_str(StrBuf *sb, const char *s) {
    sb_append(sb, s, strlen(s));
}

static void sb_append_char(StrBuf *sb, char c) {
    sb_append(sb, &c, 1);
}

static char *sb_finish(StrBuf *sb) {
    return sb->buf;
}


/* ================================================================
** Internal — JSON stringify
** ================================================================ */

static void json_stringify_value(StrBuf *sb, FigValue v,
                                 int indent, int depth);

static void json_write_indent(StrBuf *sb, int indent, int depth) {
    if (indent <= 0) return;
    sb_append_char(sb, '\n');
    for (int i = 0; i < indent * depth; i++)
        sb_append_char(sb, ' ');
}

static void json_stringify_string(StrBuf *sb, const char *s) {
    sb_append_char(sb, '"');
    for (const char *p = s; *p; p++) {
        switch (*p) {
            case '"':  sb_append_str(sb, "\\\""); break;
            case '\\': sb_append_str(sb, "\\\\"); break;
            case '\b': sb_append_str(sb, "\\b");  break;
            case '\f': sb_append_str(sb, "\\f");  break;
            case '\n': sb_append_str(sb, "\\n");  break;
            case '\r': sb_append_str(sb, "\\r");  break;
            case '\t': sb_append_str(sb, "\\t");  break;
            default:
                if ((unsigned char)*p < 0x20) {
                    char esc[8];
                    snprintf(esc, sizeof(esc), "\\u%04x",
                             (unsigned char)*p);
                    sb_append_str(sb, esc);
                } else {
                    sb_append_char(sb, *p);
                }
                break;
        }
    }
    sb_append_char(sb, '"');
}

static void json_stringify_value(StrBuf *sb, FigValue v,
                                 int indent, int depth) {
    switch (v.type) {
        case VAL_NULL:
            sb_append_str(sb, "null");
            break;
        case VAL_BOOL:
            sb_append_str(sb, v.as.boolean ? "true" : "false");
            break;
        case VAL_INT: {
            char buf[32];
            snprintf(buf, sizeof(buf), "%lld", v.as.integer);
            sb_append_str(sb, buf);
            break;
        }
        case VAL_FLOAT: {
            if (isnan(v.as.number) || isinf(v.as.number)) {
                sb_append_str(sb, "null");
            } else {
                char buf[64];
                snprintf(buf, sizeof(buf), "%.14g", v.as.number);
                sb_append_str(sb, buf);
            }
            break;
        }
        case VAL_STRING:
            json_stringify_string(sb, v.as.string);
            break;
        case VAL_LIST: {
            FigList *list = v.as.list;
            if (list->count == 0) {
                sb_append_str(sb, "[]");
                break;
            }
            sb_append_char(sb, '[');
            for (int i = 0; i < list->count; i++) {
                if (i > 0) sb_append_char(sb, ',');
                json_write_indent(sb, indent, depth + 1);
                if (indent <= 0 && i > 0) sb_append_char(sb, ' ');
                json_stringify_value(sb, list->items[i],
                                     indent, depth + 1);
            }
            json_write_indent(sb, indent, depth);
            sb_append_char(sb, ']');
            break;
        }
        case VAL_OBJECT: {
            FigObject *obj = v.as.object;
            if (obj->count == 0) {
                sb_append_str(sb, "{}");
                break;
            }
            sb_append_char(sb, '{');
            for (int i = 0; i < obj->count; i++) {
                if (i > 0) sb_append_char(sb, ',');
                json_write_indent(sb, indent, depth + 1);
                if (indent <= 0 && i > 0) sb_append_char(sb, ' ');
                json_stringify_string(sb, obj->keys[i]);
                sb_append_char(sb, ':');
                if (indent > 0) sb_append_char(sb, ' ');
                json_stringify_value(sb, obj->values[i],
                                     indent, depth + 1);
            }
            json_write_indent(sb, indent, depth);
            sb_append_char(sb, '}');
            break;
        }
        default:
            /* functions, structs, enums, etc. → null */
            sb_append_str(sb, "null");
            break;
    }
}


/* ================================================================
** Internal — JSON parser
** ================================================================ */

typedef struct {
    const char *src;
    int pos;
    int len;
    struct FigState *state;
} JsonParser;

static void jp_skip_ws(JsonParser *jp) {
    while (jp->pos < jp->len) {
        char c = jp->src[jp->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            jp->pos++;
        else
            break;
    }
}

static int jp_match(JsonParser *jp, const char *word) {
    int wlen = (int)strlen(word);
    if (jp->pos + wlen > jp->len) return 0;
    if (memcmp(jp->src + jp->pos, word, wlen) != 0) return 0;
    jp->pos += wlen;
    return 1;
}

static FigValue jp_parse_value(JsonParser *jp);

static FigValue jp_parse_string(JsonParser *jp) {
    jp->pos++; /* skip opening " */
    StrBuf sb;
    sb_init(&sb);
    while (jp->pos < jp->len) {
        char c = jp->src[jp->pos++];
        if (c == '"') {
            char *result = sb_finish(&sb);
            FigValue v = fig_string(result);
            fig_free(result);
            return v;
        }
        if (c == '\\') {
            if (jp->pos >= jp->len) break;
            char esc = jp->src[jp->pos++];
            switch (esc) {
                case '"':  sb_append_char(&sb, '"');  break;
                case '\\': sb_append_char(&sb, '\\'); break;
                case '/':  sb_append_char(&sb, '/');  break;
                case 'b':  sb_append_char(&sb, '\b'); break;
                case 'f':  sb_append_char(&sb, '\f'); break;
                case 'n':  sb_append_char(&sb, '\n'); break;
                case 'r':  sb_append_char(&sb, '\r'); break;
                case 't':  sb_append_char(&sb, '\t'); break;
                case 'u': {
                    /* \uXXXX — parse 4 hex digits, emit as UTF-8 */
                    if (jp->pos + 4 > jp->len) break;
                    char hex[5] = {0};
                    memcpy(hex, jp->src + jp->pos, 4);
                    jp->pos += 4;
                    unsigned int cp = (unsigned int)strtoul(hex, NULL, 16);
                    if (cp < 0x80) {
                        sb_append_char(&sb, (char)cp);
                    } else if (cp < 0x800) {
                        sb_append_char(&sb, (char)(0xC0 | (cp >> 6)));
                        sb_append_char(&sb, (char)(0x80 | (cp & 0x3F)));
                    } else {
                        sb_append_char(&sb, (char)(0xE0 | (cp >> 12)));
                        sb_append_char(&sb,
                            (char)(0x80 | ((cp >> 6) & 0x3F)));
                        sb_append_char(&sb, (char)(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default:
                    sb_append_char(&sb, esc);
                    break;
            }
        } else {
            sb_append_char(&sb, c);
        }
    }
    /* unterminated string */
    fig_runtime_error(jp->state, 0,
                      "json.parse: unterminated string");
    char *result = sb_finish(&sb);
    fig_free(result);
    return fig_null();
}

static FigValue jp_parse_number(JsonParser *jp) {
    int start = jp->pos;
    int is_float = 0;

    if (jp->pos < jp->len && jp->src[jp->pos] == '-')
        jp->pos++;

    while (jp->pos < jp->len && isdigit((unsigned char)jp->src[jp->pos]))
        jp->pos++;

    if (jp->pos < jp->len && jp->src[jp->pos] == '.') {
        is_float = 1;
        jp->pos++;
        while (jp->pos < jp->len &&
               isdigit((unsigned char)jp->src[jp->pos]))
            jp->pos++;
    }

    if (jp->pos < jp->len &&
        (jp->src[jp->pos] == 'e' || jp->src[jp->pos] == 'E')) {
        is_float = 1;
        jp->pos++;
        if (jp->pos < jp->len &&
            (jp->src[jp->pos] == '+' || jp->src[jp->pos] == '-'))
            jp->pos++;
        while (jp->pos < jp->len &&
               isdigit((unsigned char)jp->src[jp->pos]))
            jp->pos++;
    }

    int nlen = jp->pos - start;
    char *tmp = fig_alloc(nlen + 1);
    memcpy(tmp, jp->src + start, nlen);
    tmp[nlen] = '\0';

    FigValue v;
    if (is_float) {
        v = fig_float(strtod(tmp, NULL));
    } else {
        v = fig_int(strtoll(tmp, NULL, 10));
    }
    fig_free(tmp);
    return v;
}

static FigValue jp_parse_array(JsonParser *jp) {
    jp->pos++; /* skip [ */
    FigList *list = fig_list_new();

    jp_skip_ws(jp);
    if (jp->pos < jp->len && jp->src[jp->pos] == ']') {
        jp->pos++;
        return fig_list(list);
    }

    for (;;) {
        FigValue item = jp_parse_value(jp);
        fig_list_push(list, item);

        jp_skip_ws(jp);
        if (jp->pos >= jp->len) break;
        if (jp->src[jp->pos] == ']') { jp->pos++; break; }
        if (jp->src[jp->pos] == ',') jp->pos++;
    }
    return fig_list(list);
}

static FigValue jp_parse_object(JsonParser *jp) {
    jp->pos++; /* skip { */
    FigObject *obj = fig_object_new();

    jp_skip_ws(jp);
    if (jp->pos < jp->len && jp->src[jp->pos] == '}') {
        jp->pos++;
        return fig_object(obj);
    }

    for (;;) {
        jp_skip_ws(jp);
        if (jp->pos >= jp->len || jp->src[jp->pos] != '"') {
            fig_runtime_error(jp->state, 0,
                "json.parse: expected string key in object");
            return fig_object(obj);
        }

        FigValue key_val = jp_parse_string(jp);
        const char *key = key_val.as.string;

        jp_skip_ws(jp);
        if (jp->pos >= jp->len || jp->src[jp->pos] != ':') {
            fig_runtime_error(jp->state, 0,
                "json.parse: expected ':' after key");
            fig_free(key_val.as.string);
            return fig_object(obj);
        }
        jp->pos++; /* skip : */

        FigValue val = jp_parse_value(jp);
        fig_object_set(obj, key, val);
        fig_free(key_val.as.string);

        jp_skip_ws(jp);
        if (jp->pos >= jp->len) break;
        if (jp->src[jp->pos] == '}') { jp->pos++; break; }
        if (jp->src[jp->pos] == ',') jp->pos++;
    }
    return fig_object(obj);
}

static FigValue jp_parse_value(JsonParser *jp) {
    jp_skip_ws(jp);
    if (jp->pos >= jp->len) {
        fig_runtime_error(jp->state, 0,
            "json.parse: unexpected end of input");
        return fig_null();
    }

    char c = jp->src[jp->pos];

    if (c == '"') return jp_parse_string(jp);
    if (c == '[') return jp_parse_array(jp);
    if (c == '{') return jp_parse_object(jp);
    if (c == '-' || isdigit((unsigned char)c))
        return jp_parse_number(jp);
    if (jp_match(jp, "true"))  return fig_bool(1);
    if (jp_match(jp, "false")) return fig_bool(0);
    if (jp_match(jp, "null"))  return fig_null();

    fig_runtime_error(jp->state, 0,
        "json.parse: unexpected character '%c'", c);
    return fig_null();
}


/* ================================================================
** Public API — json.parse(str) → value
** ================================================================ */

static FigValue json_parse(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "json.parse(str) expects a string");
        return fig_null();
    }

    JsonParser jp;
    jp.src = args[0].as.string;
    jp.pos = 0;
    jp.len = (int)strlen(jp.src);
    jp.state = state;

    return jp_parse_value(&jp);
}


/* ================================================================
** Public API — json.stringify(value [, indent]) → string
** ================================================================ */

static FigValue json_do_stringify(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0,
            "json.stringify(value) expects at least 1 argument");
        return fig_null();
    }

    int indent = 0;
    if (argc >= 2 && args[1].type == VAL_INT)
        indent = (int)args[1].as.integer;

    StrBuf sb;
    sb_init(&sb);
    json_stringify_value(&sb, args[0], indent, 0);
    char *result = sb_finish(&sb);
    FigValue v = fig_string(result);
    fig_free(result);
    return v;
}


/* ================================================================
** Module init
** ================================================================ */

FigValue json_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    fig_object_set(obj, "parse",
        fig_native_fn("parse", json_parse, NULL));
    fig_object_set(obj, "stringify",
        fig_native_fn("stringify", json_do_stringify, NULL));

    return fig_object(obj);
}
