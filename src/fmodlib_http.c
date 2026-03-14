/*
** fmodlib_http.c — HTTP client builtin module for FigC
**
** Provides: get, post, put, patch, delete, head,
**           setTimeout, setBaseURL, setHeader, clearHeaders,
**           urlEncode, urlDecode, buildURL, parseURL, parseQuery,
**           jsonEncode, jsonDecode.
**
** Pure C — HTTP/1.1 via POSIX sockets, no external dependencies.
*/

#include "fmodlib_http.h"
#include "fmem.h"
#include "ferror.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <sys/time.h>

/* ================================================================
** Internal state
** ================================================================ */

static int    http_timeout_ms = 30000;  /* default 30s */
static char   http_base_url[1024] = "";

#define HTTP_MAX_DEFAULT_HEADERS 32

typedef struct {
    char key[128];
    char value[512];
} HttpDefaultHeader;

static HttpDefaultHeader http_default_headers[HTTP_MAX_DEFAULT_HEADERS];
static int http_default_header_count = 0;

/* ================================================================
** Dynamic buffer for building strings
** ================================================================ */

typedef struct {
    char *data;
    int   len;
    int   cap;
} DynBuf;

static void dynbuf_init(DynBuf *b) {
    b->cap = 256;
    b->data = fig_alloc(b->cap);
    b->data[0] = '\0';
    b->len = 0;
}

static void dynbuf_append(DynBuf *b, const char *s, int slen) {
    while (b->len + slen + 1 > b->cap) {
        b->cap *= 2;
        b->data = fig_realloc(b->data, b->cap);
    }
    memcpy(b->data + b->len, s, slen);
    b->len += slen;
    b->data[b->len] = '\0';
}

static void dynbuf_append_str(DynBuf *b, const char *s) {
    dynbuf_append(b, s, (int)strlen(s));
}

static void dynbuf_append_char(DynBuf *b, char c) {
    dynbuf_append(b, &c, 1);
}

static char *dynbuf_finish(DynBuf *b) {
    return b->data; /* caller owns */
}

static void dynbuf_free(DynBuf *b) {
    fig_free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

/* ================================================================
** URL helpers
** ================================================================ */

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int is_unreserved(char c) {
    return isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~';
}

/* Percent-encode a string. Caller must free. */
static char *url_encode(const char *s) {
    DynBuf buf;
    dynbuf_init(&buf);
    for (int i = 0; s[i]; i++) {
        if (is_unreserved(s[i])) {
            dynbuf_append_char(&buf, s[i]);
        } else {
            char hex[4];
            snprintf(hex, sizeof(hex), "%%%02X", (unsigned char)s[i]);
            dynbuf_append_str(&buf, hex);
        }
    }
    return dynbuf_finish(&buf);
}

/* Percent-decode a string. Caller must free. */
static char *url_decode(const char *s) {
    DynBuf buf;
    dynbuf_init(&buf);
    for (int i = 0; s[i]; i++) {
        if (s[i] == '%' && s[i+1] && s[i+2]) {
            int h = hex_digit(s[i+1]);
            int l = hex_digit(s[i+2]);
            if (h >= 0 && l >= 0) {
                dynbuf_append_char(&buf, (char)(h * 16 + l));
                i += 2;
                continue;
            }
        }
        if (s[i] == '+') {
            dynbuf_append_char(&buf, ' ');
        } else {
            dynbuf_append_char(&buf, s[i]);
        }
    }
    return dynbuf_finish(&buf);
}

/* Parse URL into components: scheme, host, port, path, query */
typedef struct {
    char scheme[16];
    char host[256];
    int  port;
    char path[1024];
    char query[1024];
} ParsedURL;

static int parse_url(const char *url, ParsedURL *out) {
    memset(out, 0, sizeof(*out));
    out->port = 80;

    /* scheme */
    const char *p = strstr(url, "://");
    if (!p) return 0;
    int slen = (int)(p - url);
    if (slen >= (int)sizeof(out->scheme)) slen = (int)sizeof(out->scheme) - 1;
    memcpy(out->scheme, url, slen);
    out->scheme[slen] = '\0';
    p += 3; /* skip :// */

    /* host (+ optional port) */
    const char *slash = strchr(p, '/');
    const char *host_end = slash ? slash : p + strlen(p);

    /* check for port */
    const char *colon = NULL;
    for (const char *c = p; c < host_end; c++) {
        if (*c == ':') { colon = c; break; }
    }
    if (colon) {
        int hlen = (int)(colon - p);
        if (hlen >= (int)sizeof(out->host)) hlen = (int)sizeof(out->host) - 1;
        memcpy(out->host, p, hlen);
        out->host[hlen] = '\0';
        out->port = atoi(colon + 1);
    } else {
        int hlen = (int)(host_end - p);
        if (hlen >= (int)sizeof(out->host)) hlen = (int)sizeof(out->host) - 1;
        memcpy(out->host, p, hlen);
        out->host[hlen] = '\0';
    }

    /* path */
    if (slash) {
        const char *qmark = strchr(slash, '?');
        if (qmark) {
            int plen = (int)(qmark - slash);
            if (plen >= (int)sizeof(out->path)) plen = (int)sizeof(out->path) - 1;
            memcpy(out->path, slash, plen);
            out->path[plen] = '\0';
            /* query */
            const char *qs = qmark + 1;
            int qlen = (int)strlen(qs);
            if (qlen >= (int)sizeof(out->query)) qlen = (int)sizeof(out->query) - 1;
            memcpy(out->query, qs, qlen);
            out->query[qlen] = '\0';
        } else {
            snprintf(out->path, sizeof(out->path), "%s", slash);
        }
    } else {
        strcpy(out->path, "/");
    }

    return 1;
}

/* ================================================================
** JSON encoder
** ================================================================ */

static void json_encode_value(DynBuf *buf, FigValue v);

static void json_encode_string(DynBuf *buf, const char *s) {
    dynbuf_append_char(buf, '"');
    for (int i = 0; s[i]; i++) {
        switch (s[i]) {
            case '"':  dynbuf_append_str(buf, "\\\""); break;
            case '\\': dynbuf_append_str(buf, "\\\\"); break;
            case '\b': dynbuf_append_str(buf, "\\b"); break;
            case '\f': dynbuf_append_str(buf, "\\f"); break;
            case '\n': dynbuf_append_str(buf, "\\n"); break;
            case '\r': dynbuf_append_str(buf, "\\r"); break;
            case '\t': dynbuf_append_str(buf, "\\t"); break;
            default:
                if ((unsigned char)s[i] < 0x20) {
                    char esc[8];
                    snprintf(esc, sizeof(esc), "\\u%04x", (unsigned char)s[i]);
                    dynbuf_append_str(buf, esc);
                } else {
                    dynbuf_append_char(buf, s[i]);
                }
        }
    }
    dynbuf_append_char(buf, '"');
}

static void json_encode_value(DynBuf *buf, FigValue v) {
    char tmp[64];
    switch (v.type) {
        case VAL_NULL:
            dynbuf_append_str(buf, "null");
            break;
        case VAL_BOOL:
            dynbuf_append_str(buf, v.as.boolean ? "true" : "false");
            break;
        case VAL_INT:
            snprintf(tmp, sizeof(tmp), "%lld", v.as.integer);
            dynbuf_append_str(buf, tmp);
            break;
        case VAL_FLOAT:
            snprintf(tmp, sizeof(tmp), "%.14g", v.as.number);
            dynbuf_append_str(buf, tmp);
            break;
        case VAL_STRING:
            json_encode_string(buf, v.as.string);
            break;
        case VAL_LIST: {
            dynbuf_append_char(buf, '[');
            for (int i = 0; i < v.as.list->count; i++) {
                if (i > 0) dynbuf_append_char(buf, ',');
                json_encode_value(buf, v.as.list->items[i]);
            }
            dynbuf_append_char(buf, ']');
            break;
        }
        case VAL_OBJECT: {
            FigObject *obj = v.as.object;
            dynbuf_append_char(buf, '{');
            for (int i = 0; i < obj->count; i++) {
                if (i > 0) dynbuf_append_char(buf, ',');
                json_encode_string(buf, obj->keys[i]);
                dynbuf_append_char(buf, ':');
                json_encode_value(buf, obj->values[i]);
            }
            dynbuf_append_char(buf, '}');
            break;
        }
        case VAL_INSTANCE: {
            FigObject *fields = v.as.instance->fields;
            dynbuf_append_char(buf, '{');
            for (int i = 0; i < fields->count; i++) {
                if (i > 0) dynbuf_append_char(buf, ',');
                json_encode_string(buf, fields->keys[i]);
                dynbuf_append_char(buf, ':');
                json_encode_value(buf, fields->values[i]);
            }
            dynbuf_append_char(buf, '}');
            break;
        }
        default:
            dynbuf_append_str(buf, "null");
            break;
    }
}

/* ================================================================
** JSON decoder
** ================================================================ */

typedef struct {
    const char *src;
    int         pos;
    int         len;
} JsonParser;

static void json_skip_ws(JsonParser *p) {
    while (p->pos < p->len && isspace((unsigned char)p->src[p->pos]))
        p->pos++;
}

static char json_peek(JsonParser *p) {
    json_skip_ws(p);
    if (p->pos >= p->len) return '\0';
    return p->src[p->pos];
}

static FigValue json_parse_value(JsonParser *p);

static FigValue json_parse_string(JsonParser *p) {
    p->pos++; /* skip opening " */
    DynBuf buf;
    dynbuf_init(&buf);
    while (p->pos < p->len && p->src[p->pos] != '"') {
        if (p->src[p->pos] == '\\' && p->pos + 1 < p->len) {
            p->pos++;
            switch (p->src[p->pos]) {
                case '"':  dynbuf_append_char(&buf, '"');  break;
                case '\\': dynbuf_append_char(&buf, '\\'); break;
                case '/':  dynbuf_append_char(&buf, '/');  break;
                case 'b':  dynbuf_append_char(&buf, '\b'); break;
                case 'f':  dynbuf_append_char(&buf, '\f'); break;
                case 'n':  dynbuf_append_char(&buf, '\n'); break;
                case 'r':  dynbuf_append_char(&buf, '\r'); break;
                case 't':  dynbuf_append_char(&buf, '\t'); break;
                case 'u': {
                    /* Basic \uXXXX — decode to ASCII if possible */
                    if (p->pos + 4 < p->len) {
                        int cp = 0;
                        for (int i = 0; i < 4; i++) {
                            p->pos++;
                            int d = hex_digit(p->src[p->pos]);
                            if (d < 0) break;
                            cp = cp * 16 + d;
                        }
                        if (cp < 128) {
                            dynbuf_append_char(&buf, (char)cp);
                        } else {
                            /* Simple UTF-8 encoding */
                            if (cp < 0x800) {
                                dynbuf_append_char(&buf, (char)(0xC0 | (cp >> 6)));
                                dynbuf_append_char(&buf, (char)(0x80 | (cp & 0x3F)));
                            } else {
                                dynbuf_append_char(&buf, (char)(0xE0 | (cp >> 12)));
                                dynbuf_append_char(&buf, (char)(0x80 | ((cp >> 6) & 0x3F)));
                                dynbuf_append_char(&buf, (char)(0x80 | (cp & 0x3F)));
                            }
                        }
                    }
                    break;
                }
                default:
                    dynbuf_append_char(&buf, p->src[p->pos]);
            }
        } else {
            dynbuf_append_char(&buf, p->src[p->pos]);
        }
        p->pos++;
    }
    if (p->pos < p->len) p->pos++; /* skip closing " */
    FigValue result = fig_string(buf.data);
    dynbuf_free(&buf);
    return result;
}

static FigValue json_parse_number(JsonParser *p) {
    int start = p->pos;
    int is_float = 0;
    if (p->src[p->pos] == '-') p->pos++;
    while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
    if (p->pos < p->len && p->src[p->pos] == '.') {
        is_float = 1;
        p->pos++;
        while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
    }
    if (p->pos < p->len && (p->src[p->pos] == 'e' || p->src[p->pos] == 'E')) {
        is_float = 1;
        p->pos++;
        if (p->pos < p->len && (p->src[p->pos] == '+' || p->src[p->pos] == '-')) p->pos++;
        while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
    }
    int len = p->pos - start;
    char *tmp = fig_alloc(len + 1);
    memcpy(tmp, p->src + start, len);
    tmp[len] = '\0';
    FigValue result;
    if (is_float) {
        result = fig_float(strtod(tmp, NULL));
    } else {
        result = fig_int((fig_Integer)strtoll(tmp, NULL, 10));
    }
    fig_free(tmp);
    return result;
}

static FigValue json_parse_value(JsonParser *p) {
    char c = json_peek(p);
    if (c == '"') {
        return json_parse_string(p);
    }
    if (c == '-' || isdigit((unsigned char)c)) {
        return json_parse_number(p);
    }
    if (c == '{') {
        p->pos++; /* skip { */
        FigObject *obj = fig_object_new();
        if (json_peek(p) == '}') { p->pos++; return fig_object(obj); }
        for (;;) {
            json_skip_ws(p);
            if (p->src[p->pos] != '"') break;
            FigValue key = json_parse_string(p);
            json_skip_ws(p);
            if (p->pos < p->len && p->src[p->pos] == ':') p->pos++;
            FigValue val = json_parse_value(p);
            fig_object_set(obj, key.as.string, val);
            fig_free(key.as.string);
            json_skip_ws(p);
            if (p->pos < p->len && p->src[p->pos] == ',') { p->pos++; continue; }
            break;
        }
        json_skip_ws(p);
        if (p->pos < p->len && p->src[p->pos] == '}') p->pos++;
        return fig_object(obj);
    }
    if (c == '[') {
        p->pos++; /* skip [ */
        FigList *list = fig_list_new();
        if (json_peek(p) == ']') { p->pos++; return fig_list(list); }
        for (;;) {
            FigValue val = json_parse_value(p);
            fig_list_push(list, val);
            json_skip_ws(p);
            if (p->pos < p->len && p->src[p->pos] == ',') { p->pos++; continue; }
            break;
        }
        json_skip_ws(p);
        if (p->pos < p->len && p->src[p->pos] == ']') p->pos++;
        return fig_list(list);
    }
    /* keywords: true, false, null */
    if (p->pos + 4 <= p->len && strncmp(p->src + p->pos, "true", 4) == 0) {
        p->pos += 4;
        return fig_bool(1);
    }
    if (p->pos + 5 <= p->len && strncmp(p->src + p->pos, "false", 5) == 0) {
        p->pos += 5;
        return fig_bool(0);
    }
    if (p->pos + 4 <= p->len && strncmp(p->src + p->pos, "null", 4) == 0) {
        p->pos += 4;
        return fig_null();
    }
    /* unknown — skip and return null */
    p->pos++;
    return fig_null();
}

/* ================================================================
** HTTP socket layer
** ================================================================ */

/* Build the full URL applying baseURL if needed. Caller must free. */
static char *resolve_url(const char *url) {
    if (strncmp(url, "http://", 7) == 0 || strncmp(url, "https://", 8) == 0) {
        return fig_strdup(url);
    }
    /* prepend base url */
    if (http_base_url[0]) {
        int blen = (int)strlen(http_base_url);
        int ulen = (int)strlen(url);
        char *full = fig_alloc(blen + ulen + 1);
        memcpy(full, http_base_url, blen);
        memcpy(full + blen, url, ulen);
        full[blen + ulen] = '\0';
        return full;
    }
    return fig_strdup(url);
}

/* Build an error response object */
static FigValue http_error_response(const char *msg) {
    FigObject *obj = fig_object_new();
    fig_object_set(obj, "status", fig_int(0));
    fig_object_set(obj, "statusText", fig_string(msg));
    fig_object_set(obj, "headers", fig_object(fig_object_new()));
    fig_object_set(obj, "body", fig_string(""));
    return fig_object(obj);
}

/* Build request headers string including defaults and custom ones.
   Caller must free. */
static char *build_headers_str(const char *host, const char *body,
                               FigValue *custom_headers) {
    DynBuf buf;
    dynbuf_init(&buf);

    /* Host header */
    dynbuf_append_str(&buf, "Host: ");
    dynbuf_append_str(&buf, host);
    dynbuf_append_str(&buf, "\r\n");

    /* Connection */
    dynbuf_append_str(&buf, "Connection: close\r\n");

    /* Content-Length if body provided */
    if (body && body[0]) {
        char cl[64];
        snprintf(cl, sizeof(cl), "Content-Length: %d\r\n", (int)strlen(body));
        dynbuf_append_str(&buf, cl);
    }

    /* Default headers */
    int has_ua = 0;
    for (int i = 0; i < http_default_header_count; i++) {
        dynbuf_append_str(&buf, http_default_headers[i].key);
        dynbuf_append_str(&buf, ": ");
        dynbuf_append_str(&buf, http_default_headers[i].value);
        dynbuf_append_str(&buf, "\r\n");
        if (strcasecmp(http_default_headers[i].key, "User-Agent") == 0)
            has_ua = 1;
    }

    /* User-Agent default */
    if (!has_ua) {
        dynbuf_append_str(&buf, "User-Agent: FigC/1.0\r\n");
    }

    /* Custom headers from FigC object */
    if (custom_headers && custom_headers->type == VAL_OBJECT) {
        FigObject *h = custom_headers->as.object;
        for (int i = 0; i < h->count; i++) {
            dynbuf_append_str(&buf, h->keys[i]);
            dynbuf_append_str(&buf, ": ");
            char *vs = fig_value_tostring(h->values[i]);
            dynbuf_append_str(&buf, vs);
            fig_free(vs);
            dynbuf_append_str(&buf, "\r\n");
        }
    }

    return dynbuf_finish(&buf);
}

/* Perform an HTTP request. Returns a response object. */
static FigValue http_request(const char *method, const char *raw_url,
                             const char *body, FigValue *custom_headers) {
    char *full_url = resolve_url(raw_url);
    ParsedURL pu;
    if (!parse_url(full_url, &pu)) {
        fig_free(full_url);
        return http_error_response("invalid URL");
    }
    fig_free(full_url);

    /* DNS resolve */
    struct hostent *he = gethostbyname(pu.host);
    if (!he) {
        return http_error_response("DNS resolution failed");
    }

    /* Create socket */
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        return http_error_response("socket creation failed");
    }

    /* Set timeout */
    struct timeval tv;
    tv.tv_sec = http_timeout_ms / 1000;
    tv.tv_usec = (http_timeout_ms % 1000) * 1000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    /* Connect */
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(pu.port);
    memcpy(&addr.sin_addr, he->h_addr_list[0], he->h_length);

    if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(sock);
        return http_error_response("connection failed");
    }

    /* Build request */
    char *path_query;
    if (pu.query[0]) {
        int plen = (int)strlen(pu.path);
        int qlen = (int)strlen(pu.query);
        path_query = fig_alloc(plen + 1 + qlen + 1);
        memcpy(path_query, pu.path, plen);
        path_query[plen] = '?';
        memcpy(path_query + plen + 1, pu.query, qlen);
        path_query[plen + 1 + qlen] = '\0';
    } else {
        path_query = fig_strdup(pu.path[0] ? pu.path : "/");
    }

    char *headers_str = build_headers_str(pu.host, body, custom_headers);

    DynBuf req;
    dynbuf_init(&req);
    dynbuf_append_str(&req, method);
    dynbuf_append_char(&req, ' ');
    dynbuf_append_str(&req, path_query);
    dynbuf_append_str(&req, " HTTP/1.1\r\n");
    dynbuf_append_str(&req, headers_str);
    dynbuf_append_str(&req, "\r\n");
    if (body && body[0]) {
        dynbuf_append_str(&req, body);
    }

    fig_free(path_query);
    fig_free(headers_str);

    /* Send */
    char *req_data = dynbuf_finish(&req);
    int req_len = req.len;
    int sent = 0;
    while (sent < req_len) {
        int n = (int)send(sock, req_data + sent, req_len - sent, 0);
        if (n <= 0) {
            fig_free(req_data);
            close(sock);
            return http_error_response("send failed");
        }
        sent += n;
    }
    fig_free(req_data);

    /* Receive full response */
    DynBuf resp;
    dynbuf_init(&resp);
    char chunk[4096];
    for (;;) {
        int n = (int)recv(sock, chunk, sizeof(chunk), 0);
        if (n <= 0) break;
        dynbuf_append(&resp, chunk, n);
    }
    close(sock);

    /* Parse response */
    char *raw = resp.data;
    int raw_len = resp.len;

    /* Status line */
    char *line_end = strstr(raw, "\r\n");
    if (!line_end) {
        dynbuf_free(&resp);
        return http_error_response("invalid response");
    }

    int status_code = 0;
    char status_text[128] = "";
    /* "HTTP/1.1 200 OK" */
    char *sp1 = strchr(raw, ' ');
    if (sp1) {
        status_code = atoi(sp1 + 1);
        char *sp2 = strchr(sp1 + 1, ' ');
        if (sp2) {
            int tlen = (int)(line_end - sp2 - 1);
            if (tlen >= (int)sizeof(status_text)) tlen = (int)sizeof(status_text) - 1;
            if (tlen > 0) memcpy(status_text, sp2 + 1, tlen);
            status_text[tlen > 0 ? tlen : 0] = '\0';
        }
    }

    /* Parse headers */
    FigObject *resp_headers = fig_object_new();
    char *hdr_start = line_end + 2;
    char *body_start = strstr(hdr_start, "\r\n\r\n");
    if (body_start) {
        /* Parse each header line */
        char *cur = hdr_start;
        while (cur < body_start) {
            char *eol = strstr(cur, "\r\n");
            if (!eol || eol > body_start) break;
            char *colon = strchr(cur, ':');
            if (colon && colon < eol) {
                /* Extract key (lowercase) */
                int klen = (int)(colon - cur);
                char *key = fig_alloc(klen + 1);
                for (int i = 0; i < klen; i++)
                    key[i] = tolower((unsigned char)cur[i]);
                key[klen] = '\0';
                /* Extract value (skip leading spaces) */
                const char *vstart = colon + 1;
                while (vstart < eol && *vstart == ' ') vstart++;
                int vlen = (int)(eol - vstart);
                char *val = fig_alloc(vlen + 1);
                memcpy(val, vstart, vlen);
                val[vlen] = '\0';
                fig_object_set(resp_headers, key, fig_string(val));
                fig_free(key);
                fig_free(val);
            }
            cur = eol + 2;
        }
        body_start += 4; /* skip \r\n\r\n */
    } else {
        body_start = raw + raw_len;
    }

    /* Body */
    int body_len = (int)(raw + raw_len - body_start);
    char *resp_body = fig_alloc(body_len + 1);
    if (body_len > 0) memcpy(resp_body, body_start, body_len);
    resp_body[body_len] = '\0';

    /* Build result object */
    FigObject *result = fig_object_new();
    fig_object_set(result, "status", fig_int(status_code));
    fig_object_set(result, "statusText", fig_string(status_text));
    fig_object_set(result, "headers", fig_object(resp_headers));
    fig_object_set(result, "body", fig_string(resp_body));

    fig_free(resp_body);
    dynbuf_free(&resp);

    return fig_object(result);
}

/* ================================================================
** Requisições
** ================================================================ */

/* http.get(url, headers?) → object */
static FigValue ht_get(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.get(url, headers?) expects a string URL");
        return fig_null();
    }
    FigValue *hdrs = (argc > 1 && args[1].type == VAL_OBJECT) ? &args[1] : NULL;
    return http_request("GET", args[0].as.string, NULL, hdrs);
}

/* http.post(url, body, headers?) → object */
static FigValue ht_post(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.post(url, body, headers?) expects string URL and body");
        return fig_null();
    }
    FigValue *hdrs = (argc > 2 && args[2].type == VAL_OBJECT) ? &args[2] : NULL;
    return http_request("POST", args[0].as.string, args[1].as.string, hdrs);
}

/* http.put(url, body, headers?) → object */
static FigValue ht_put(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.put(url, body, headers?) expects string URL and body");
        return fig_null();
    }
    FigValue *hdrs = (argc > 2 && args[2].type == VAL_OBJECT) ? &args[2] : NULL;
    return http_request("PUT", args[0].as.string, args[1].as.string, hdrs);
}

/* http.patch(url, body, headers?) → object */
static FigValue ht_patch(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.patch(url, body, headers?) expects string URL and body");
        return fig_null();
    }
    FigValue *hdrs = (argc > 2 && args[2].type == VAL_OBJECT) ? &args[2] : NULL;
    return http_request("PATCH", args[0].as.string, args[1].as.string, hdrs);
}

/* http.delete(url, headers?) → object */
static FigValue ht_delete(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.delete(url, headers?) expects a string URL");
        return fig_null();
    }
    FigValue *hdrs = (argc > 1 && args[1].type == VAL_OBJECT) ? &args[1] : NULL;
    return http_request("DELETE", args[0].as.string, NULL, hdrs);
}

/* http.head(url, headers?) → object */
static FigValue ht_head(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.head(url, headers?) expects a string URL");
        return fig_null();
    }
    FigValue *hdrs = (argc > 1 && args[1].type == VAL_OBJECT) ? &args[1] : NULL;
    return http_request("HEAD", args[0].as.string, NULL, hdrs);
}

/* ================================================================
** Configuração
** ================================================================ */

/* http.setTimeout(ms) → null */
static FigValue ht_setTimeout(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "http.setTimeout(ms) expects an int");
        return fig_null();
    }
    http_timeout_ms = (int)args[0].as.integer;
    return fig_null();
}

/* http.setBaseURL(url) → null */
static FigValue ht_setBaseURL(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.setBaseURL(url) expects a string");
        return fig_null();
    }
    snprintf(http_base_url, sizeof(http_base_url), "%s", args[0].as.string);
    return fig_null();
}

/* http.setHeader(key, value) → null */
static FigValue ht_setHeader(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.setHeader(key, value) expects two strings");
        return fig_null();
    }
    /* Check if already exists — update */
    for (int i = 0; i < http_default_header_count; i++) {
        if (strcasecmp(http_default_headers[i].key, args[0].as.string) == 0) {
            snprintf(http_default_headers[i].value,
                     sizeof(http_default_headers[i].value),
                     "%s", args[1].as.string);
            return fig_null();
        }
    }
    if (http_default_header_count >= HTTP_MAX_DEFAULT_HEADERS) {
        fig_runtime_error(state, 0, "http.setHeader: max default headers (%d) reached",
                          HTTP_MAX_DEFAULT_HEADERS);
        return fig_null();
    }
    HttpDefaultHeader *h = &http_default_headers[http_default_header_count++];
    snprintf(h->key, sizeof(h->key), "%s", args[0].as.string);
    snprintf(h->value, sizeof(h->value), "%s", args[1].as.string);
    return fig_null();
}

/* http.clearHeaders() → null */
static FigValue ht_clearHeaders(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    http_default_header_count = 0;
    return fig_null();
}

/* ================================================================
** URL functions
** ================================================================ */

/* http.urlEncode(string) → string */
static FigValue ht_urlEncode(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.urlEncode(string) expects a string");
        return fig_null();
    }
    char *enc = url_encode(args[0].as.string);
    FigValue result = fig_string(enc);
    fig_free(enc);
    return result;
}

/* http.urlDecode(string) → string */
static FigValue ht_urlDecode(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.urlDecode(string) expects a string");
        return fig_null();
    }
    char *dec = url_decode(args[0].as.string);
    FigValue result = fig_string(dec);
    fig_free(dec);
    return result;
}

/* http.buildURL(base, params) → string */
static FigValue ht_buildURL(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "http.buildURL(base, params) expects a string and an object");
        return fig_null();
    }
    DynBuf buf;
    dynbuf_init(&buf);
    dynbuf_append_str(&buf, args[0].as.string);

    FigObject *params = args[1].as.object;
    for (int i = 0; i < params->count; i++) {
        dynbuf_append_char(&buf, i == 0 ? '?' : '&');
        char *ek = url_encode(params->keys[i]);
        dynbuf_append_str(&buf, ek);
        fig_free(ek);
        dynbuf_append_char(&buf, '=');
        char *vs = fig_value_tostring(params->values[i]);
        char *ev = url_encode(vs);
        dynbuf_append_str(&buf, ev);
        fig_free(vs);
        fig_free(ev);
    }
    FigValue result = fig_string(buf.data);
    dynbuf_free(&buf);
    return result;
}

/* http.parseURL(url) → object */
static FigValue ht_parseURL(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.parseURL(url) expects a string");
        return fig_null();
    }
    ParsedURL pu;
    if (!parse_url(args[0].as.string, &pu)) {
        fig_runtime_error(state, 0, "http.parseURL: invalid URL");
        return fig_null();
    }
    FigObject *obj = fig_object_new();
    fig_object_set(obj, "scheme", fig_string(pu.scheme));
    fig_object_set(obj, "host",   fig_string(pu.host));
    fig_object_set(obj, "port",   fig_int(pu.port));
    fig_object_set(obj, "path",   fig_string(pu.path));
    fig_object_set(obj, "query",  fig_string(pu.query));
    return fig_object(obj);
}

/* http.parseQuery(queryString) → object */
static FigValue ht_parseQuery(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.parseQuery(queryString) expects a string");
        return fig_null();
    }
    FigObject *obj = fig_object_new();
    const char *qs = args[0].as.string;
    /* Skip leading ? if present */
    if (qs[0] == '?') qs++;

    /* Split on & */
    while (*qs) {
        const char *amp = strchr(qs, '&');
        int plen = amp ? (int)(amp - qs) : (int)strlen(qs);
        /* Find = */
        const char *eq = NULL;
        for (int i = 0; i < plen; i++) {
            if (qs[i] == '=') { eq = qs + i; break; }
        }
        if (eq) {
            int klen = (int)(eq - qs);
            int vlen = plen - klen - 1;
            char *kraw = fig_alloc(klen + 1);
            memcpy(kraw, qs, klen);
            kraw[klen] = '\0';
            char *vraw = fig_alloc(vlen + 1);
            memcpy(vraw, eq + 1, vlen);
            vraw[vlen] = '\0';
            char *key = url_decode(kraw);
            char *val = url_decode(vraw);
            fig_object_set(obj, key, fig_string(val));
            fig_free(kraw);
            fig_free(vraw);
            fig_free(key);
            fig_free(val);
        }
        qs += plen;
        if (*qs == '&') qs++;
    }
    return fig_object(obj);
}

/* ================================================================
** JSON exposed functions
** ================================================================ */

/* http.jsonEncode(value) → string */
static FigValue ht_jsonEncode(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "http.jsonEncode(value) expects 1 argument");
        return fig_null();
    }
    DynBuf buf;
    dynbuf_init(&buf);
    json_encode_value(&buf, args[0]);
    FigValue result = fig_string(buf.data);
    dynbuf_free(&buf);
    return result;
}

/* http.jsonDecode(string) → value */
static FigValue ht_jsonDecode(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "http.jsonDecode(string) expects a string");
        return fig_null();
    }
    JsonParser parser;
    parser.src = args[0].as.string;
    parser.pos = 0;
    parser.len = (int)strlen(parser.src);
    return json_parse_value(&parser);
}

/* ================================================================
** Module Initialization
** ================================================================ */

FigValue http_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Requisições */
    fig_object_set(obj, "get",    fig_native_fn("get",    ht_get,    NULL));
    fig_object_set(obj, "post",   fig_native_fn("post",   ht_post,   NULL));
    fig_object_set(obj, "put",    fig_native_fn("put",    ht_put,    NULL));
    fig_object_set(obj, "patch",  fig_native_fn("patch",  ht_patch,  NULL));
    fig_object_set(obj, "delete", fig_native_fn("delete", ht_delete, NULL));
    fig_object_set(obj, "head",   fig_native_fn("head",   ht_head,   NULL));

    /* Configuração */
    fig_object_set(obj, "setTimeout",  fig_native_fn("setTimeout",  ht_setTimeout,  NULL));
    fig_object_set(obj, "setBaseURL",  fig_native_fn("setBaseURL",  ht_setBaseURL,  NULL));
    fig_object_set(obj, "setHeader",   fig_native_fn("setHeader",   ht_setHeader,   NULL));
    fig_object_set(obj, "clearHeaders", fig_native_fn("clearHeaders", ht_clearHeaders, NULL));

    /* URL */
    fig_object_set(obj, "urlEncode",  fig_native_fn("urlEncode",  ht_urlEncode,  NULL));
    fig_object_set(obj, "urlDecode",  fig_native_fn("urlDecode",  ht_urlDecode,  NULL));
    fig_object_set(obj, "buildURL",   fig_native_fn("buildURL",   ht_buildURL,   NULL));
    fig_object_set(obj, "parseURL",   fig_native_fn("parseURL",   ht_parseURL,   NULL));
    fig_object_set(obj, "parseQuery", fig_native_fn("parseQuery", ht_parseQuery, NULL));

    /* JSON */
    fig_object_set(obj, "jsonEncode", fig_native_fn("jsonEncode", ht_jsonEncode, NULL));
    fig_object_set(obj, "jsonDecode", fig_native_fn("jsonDecode", ht_jsonDecode, NULL));

    return fig_object(obj);
}
