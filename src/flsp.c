/*
** flsp.c — Language Server Protocol for FigC
**
** Implements a minimal LSP server supporting:
**   - textDocument/publishDiagnostics (errors + warnings)
**   - textDocument/completion (module fns, builtins, keywords)
**   - textDocument/hover (function signatures)
**   - textDocument/documentSymbol (fn, struct, enum, let)
**   - textDocument/definition (goto definition)
**
** Protocol: JSON-RPC 2.0 over stdin/stdout with Content-Length headers.
** Invoked via: fig lsp
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include <libgen.h>
#include <limits.h>

#include "flsp.h"
#include "fparser.h"
#include "fcheck.h"
#include "fctype.h"
#include "ferror.h"
#include "fregistry.h"

/* Forward declarations */
static const LspSymbol *lsp_sym_find(const LspCheckResult *lr,
                                      const char *name);
static char *read_file_contents(const char *path);
static char *resolve_file_module_path(FigNode *prog, const char *mod,
                                       const char *current_path);
static char *resolve_third_party_path(FigNode *prog, const char *mod);
static FigNode *load_use_module_checked(FigNode *prog, const char *mod_name,
                                         const char *cur_path, char **out_src,
                                         LspCheckResult *out_lr);
static FigNode *find_fn_return_object(FigNode *prog, const char *fn_name,
                                       int max_depth);

/* ================================================================
**  JSON Utilities
** ================================================================ */

/* Find the value position for a key in JSON.
** Returns pointer to the first non-whitespace char after the colon. */
static const char *json_find_key(const char *json, const char *key) {
    if (!json) return NULL;
    char search[128];
    snprintf(search, sizeof(search), "\"%s\"", key);
    const char *pos = strstr(json, search);
    if (!pos) return NULL;
    pos += strlen(search);
    while (*pos && (*pos == ' ' || *pos == ':' || *pos == '\t' ||
                    *pos == '\n' || *pos == '\r'))
        pos++;
    return pos;
}

/* Decode a JSON string starting at a '"'. Returns malloc'd string. */
static char *json_decode_string(const char *start, int *out_len) {
    if (!start || *start != '"') return NULL;
    start++;

    /* Find closing quote to determine max length */
    const char *end = start;
    while (*end && *end != '"') {
        if (*end == '\\') end++;
        end++;
    }
    int max_len = (int)(end - start);
    char *result = malloc(max_len + 1);
    int i = 0;
    const char *p = start;

    while (*p && *p != '"') {
        if (*p == '\\') {
            p++;
            switch (*p) {
                case '"':  result[i++] = '"';  break;
                case '\\': result[i++] = '\\'; break;
                case '/':  result[i++] = '/';  break;
                case 'n':  result[i++] = '\n'; break;
                case 'r':  result[i++] = '\r'; break;
                case 't':  result[i++] = '\t'; break;
                case 'b':  result[i++] = '\b'; break;
                case 'f':  result[i++] = '\f'; break;
                case 'u': {
                    unsigned cp = 0;
                    for (int j = 1; j <= 4; j++) {
                        cp <<= 4;
                        char h = p[j];
                        if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                    }
                    p += 4;
                    if (cp < 0x80) result[i++] = (char)cp;
                    else result[i++] = '?';
                    break;
                }
                default: result[i++] = *p; break;
            }
        } else {
            result[i++] = *p;
        }
        p++;
    }
    result[i] = '\0';
    if (out_len) *out_len = i;
    return result;
}

/* Get a string value for a key. Returns malloc'd string or NULL. */
static char *json_get_string(const char *json, const char *key) {
    const char *pos = json_find_key(json, key);
    if (!pos || *pos != '"') return NULL;
    return json_decode_string(pos, NULL);
}

/* Get an integer value for a key. Returns -1 if not found. */
static int json_get_int(const char *json, const char *key) {
    const char *pos = json_find_key(json, key);
    if (!pos) return -1;
    return atoi(pos);
}

/* ================================================================
**  Growable String Buffer
** ================================================================ */

typedef struct {
    char *data;
    int len;
    int cap;
} Buf;

static void buf_init(Buf *b) {
    b->cap = 4096;
    b->data = malloc(b->cap);
    b->len = 0;
    b->data[0] = '\0';
}

static void buf_grow(Buf *b, int extra) {
    while (b->len + extra + 1 > b->cap) {
        b->cap *= 2;
        b->data = realloc(b->data, b->cap);
    }
}

static void buf_cat(Buf *b, const char *s) {
    int slen = (int)strlen(s);
    buf_grow(b, slen);
    memcpy(b->data + b->len, s, slen + 1);
    b->len += slen;
}

static void buf_printf(Buf *b, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int needed = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    buf_grow(b, needed);
    va_start(args, fmt);
    b->len += vsnprintf(b->data + b->len, b->cap - b->len, fmt, args);
    va_end(args);
}

/* Write a JSON-escaped version of str into the buffer. */
static void buf_json_string(Buf *b, const char *str) {
    buf_cat(b, "\"");
    for (const char *p = str; *p; p++) {
        switch (*p) {
            case '"':  buf_cat(b, "\\\""); break;
            case '\\': buf_cat(b, "\\\\"); break;
            case '\n': buf_cat(b, "\\n");  break;
            case '\r': buf_cat(b, "\\r");  break;
            case '\t': buf_cat(b, "\\t");  break;
            case '\b': buf_cat(b, "\\b");  break;
            case '\f': buf_cat(b, "\\f");  break;
            default:
                if ((unsigned char)*p < 0x20) {
                    buf_printf(b, "\\u%04x", (unsigned char)*p);
                } else {
                    char c[2] = { *p, 0 };
                    buf_cat(b, c);
                }
                break;
        }
    }
    buf_cat(b, "\"");
}

static void buf_free(Buf *b) { free(b->data); }

/* ================================================================
**  LSP Message I/O
** ================================================================ */

static char *lsp_read(void) {
    int content_length = 0;
    char line[256];

    while (fgets(line, sizeof(line), stdin)) {
        if (strncmp(line, "Content-Length: ", 15) == 0)
            content_length = atoi(line + 15);
        if ((line[0] == '\r' && line[1] == '\n') || line[0] == '\n')
            break;
    }
    if (content_length <= 0) return NULL;

    char *body = malloc(content_length + 1);
    size_t rd = fread(body, 1, content_length, stdin);
    if ((int)rd != content_length) { free(body); return NULL; }
    body[content_length] = '\0';
    return body;
}

static void lsp_send(const char *json) {
    int len = (int)strlen(json);
    fprintf(stdout, "Content-Length: %d\r\n\r\n%s", len, json);
    fflush(stdout);
}

/* Send a JSON-RPC response with the given id and result body. */
static void lsp_respond(int id, const char *result) {
    Buf b;
    buf_init(&b);
    buf_printf(&b, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":%s}", id, result);
    lsp_send(b.data);
    buf_free(&b);
}

/* Send a JSON-RPC notification (no id). */
static void lsp_notify(const char *method, const char *params) {
    Buf b;
    buf_init(&b);
    buf_printf(&b, "{\"jsonrpc\":\"2.0\",\"method\":\"%s\",\"params\":%s}",
               method, params);
    lsp_send(b.data);
    buf_free(&b);
}

/* ================================================================
**  Document Store
** ================================================================ */

#define MAX_DOCS 64

typedef struct {
    char uri[512];
    char *content;
} Doc;

static Doc docs[MAX_DOCS];
static int doc_count = 0;

static Doc *doc_find(const char *uri) {
    for (int i = 0; i < doc_count; i++)
        if (strcmp(docs[i].uri, uri) == 0) return &docs[i];
    return NULL;
}

static Doc *doc_open(const char *uri, const char *text) {
    Doc *d = doc_find(uri);
    if (!d) {
        if (doc_count >= MAX_DOCS) return NULL;
        d = &docs[doc_count++];
        snprintf(d->uri, sizeof(d->uri), "%s", uri);
        d->content = NULL;
    }
    free(d->content);
    d->content = strdup(text);
    return d;
}

static void doc_close(const char *uri) {
    for (int i = 0; i < doc_count; i++) {
        if (strcmp(docs[i].uri, uri) == 0) {
            free(docs[i].content);
            docs[i] = docs[--doc_count];
            return;
        }
    }
}

/* Convert file:///path URI to file path */
static const char *uri_to_path(const char *uri) {
    if (strncmp(uri, "file://", 7) == 0) return uri + 7;
    return uri;
}

/* ================================================================
**  Diagnostics
** ================================================================ */

/* Scan text for `alias.member` patterns, collecting member names */
#define MAX_EXT_USED 256

static void collect_members_text(const char *text, const char *alias,
                                 char used[][128], int *count) {
    int alias_len = (int)strlen(alias);
    const char *p = text;

    while ((p = strstr(p, alias)) != NULL) {
        /* word boundary before alias */
        if (p > text && (isalnum((unsigned char)p[-1]) || p[-1] == '_')) {
            p++;
            continue;
        }
        /* must be followed by '.' */
        if (p[alias_len] != '.') { p++; continue; }

        const char *start = p + alias_len + 1;
        if (!isalpha((unsigned char)*start) && *start != '_') { p++; continue; }

        const char *end = start;
        while (isalnum((unsigned char)*end) || *end == '_') end++;
        int len = (int)(end - start);
        if (len >= 128) len = 127;

        char mem[128];
        memcpy(mem, start, len);
        mem[len] = '\0';

        /* deduplicate */
        int found = 0;
        for (int i = 0; i < *count; i++)
            if (strcmp(used[i], mem) == 0) { found = 1; break; }
        if (!found && *count < MAX_EXT_USED) {
            memcpy(used[*count], mem, len + 1);
            (*count)++;
        }
        p = end;
    }
}

/* Compute precise col (0-based) and length for a diagnostic.
** If col > 0, measure the token at that position.
** If col == 0, extract the quoted name from the message and search the line.
** Sets *out_col (0-based) and *out_len. */
static void diag_precise_range(const char *source, int line1, int col1,
                                const char *message,
                                int *out_col, int *out_len) {
    /* Navigate to the target line (line1 is 1-based) */
    const char *p = source;
    for (int i = 1; i < line1 && *p; i++) {
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }

    int line_len = 0;
    while (p[line_len] && p[line_len] != '\n') line_len++;

    if (col1 > 0) {
        /* col1 is 1-based, convert to 0-based */
        int c = col1 - 1;
        if (c >= line_len) c = line_len > 0 ? line_len - 1 : 0;
        *out_col = c;
        /* Measure token from that position */
        int end = c;
        while (end < line_len && (isalnum((unsigned char)p[end]) ||
               p[end] == '_' || p[end] == '"' || p[end] == '\''))
            end++;
        *out_len = end > c ? end - c : 1;
        return;
    }

    /* col == 0: try to extract quoted name from message */
    const char *sq = strchr(message, '\'');
    if (sq) {
        const char *ns = sq + 1;
        const char *ne = strchr(ns, '\'');
        if (ne && ne > ns) {
            int nlen = (int)(ne - ns);
            char name[128];
            if (nlen < (int)sizeof(name)) {
                memcpy(name, ns, nlen);
                name[nlen] = '\0';

                /* Search for the name in the line */
                for (int i = 0; i <= line_len - nlen; i++) {
                    if (strncmp(p + i, name, nlen) == 0) {
                        /* Verify word boundary */
                        int before_ok = (i == 0 || (!isalnum((unsigned char)p[i-1]) && p[i-1] != '_'));
                        int after_ok = (i + nlen >= line_len || (!isalnum((unsigned char)p[i+nlen]) && p[i+nlen] != '_'));
                        if (before_ok && after_ok) {
                            *out_col = i;
                            *out_len = nlen;
                            return;
                        }
                    }
                }
            }
        }
    }

    /* Fallback: skip leading whitespace and underline the rest of the line */
    int start = 0;
    while (start < line_len && (p[start] == ' ' || p[start] == '\t'))
        start++;
    *out_col = start;
    *out_len = line_len > start ? line_len - start : 1;
}

static void publish_diagnostics(const char *uri, const char *source) {
    FigDiagList diags;
    fig_diag_init(&diags);
    fig_diag_set_sink(&diags);

    const char *path = uri_to_path(uri);
    FigParser parser;
    FigNode *program = fig_parse(source, path, &parser);

    /* Always run checker — recovered statements are valid and worth
    ** checking even if the parser encountered errors elsewhere. */
    fig_check_ex(program, source, path);

    fig_diag_set_sink(NULL);

    /* ---- Cross-file unused analysis ----
    ** Collect member names that other open documents use from this file,
    ** so we can suppress "declared but never used" for exported symbols
    ** that ARE used elsewhere. */
    char ext_used[MAX_EXT_USED][128];
    int ext_count = 0;

    char real_current[PATH_MAX];
    int have_real = (realpath(path, real_current) != NULL);

    if (have_real) {
        for (int d = 0; d < doc_count; d++) {
            const char *other_path = uri_to_path(docs[d].uri);
            char real_other[PATH_MAX];
            if (!realpath(other_path, real_other)) continue;
            if (strcmp(real_current, real_other) == 0) continue;
            if (!docs[d].content) continue;

            FigParser mp;
            FigNode *other_prog = fig_parse(docs[d].content,
                                            other_path, &mp);
            if (!other_prog) continue;

            for (int i = 0; i < other_prog->as.program.count; i++) {
                FigNode *s = other_prog->as.program.stmts[i];
                if (!s || s->type != NODE_USE) continue;
                if (!s->as.use_stmt.is_file) continue;
                if (!s->as.use_stmt.name || !s->as.use_stmt.path) continue;

                /* Resolve import path */
                char dir_buf[PATH_MAX];
                if (strlen(other_path) >= PATH_MAX) continue;
                memcpy(dir_buf, other_path, strlen(other_path) + 1);
                char *dir = dirname(dir_buf);
                char full[PATH_MAX];
                snprintf(full, sizeof(full), "%s/%s.fig", dir,
                         s->as.use_stmt.path);

                char *real_import = realpath(full, NULL);
                if (!real_import) continue;

                if (strcmp(real_current, real_import) == 0) {
                    collect_members_text(docs[d].content,
                                        s->as.use_stmt.name,
                                        ext_used, &ext_count);
                }
                free(real_import);
            }
            fig_node_free(other_prog);
        }
    }

    /* Build JSON */
    Buf b;
    buf_init(&b);
    buf_cat(&b, "{\"uri\":");
    buf_json_string(&b, uri);
    buf_cat(&b, ",\"diagnostics\":[");

    int first_diag = 1;
    for (int i = 0; i < diags.count; i++) {
        FigDiagnostic *dg = &diags.items[i];

        /* Cross-file filter: suppress "unused" warnings for top-level
        ** symbols that are used by other open documents. */
        if (dg->severity == 2 && ext_count > 0 &&
            strstr(dg->message, "declared but never used")) {
            char *sq = strchr(dg->message, '\'');
            if (sq) {
                const char *ns = sq + 1;
                const char *ne = strchr(ns, '\'');
                if (ne && ne - ns < 128) {
                    char sym[128];
                    int slen = (int)(ne - ns);
                    memcpy(sym, ns, slen);
                    sym[slen] = '\0';

                    /* Verify it's a top-level declaration */
                    int is_top = 0;
                    if (program) {
                        for (int j = 0; j < program->as.program.count; j++) {
                            FigNode *s = program->as.program.stmts[j];
                            if (!s) continue;
                            if ((s->type == NODE_LET && s->as.let.name &&
                                 strcmp(s->as.let.name, sym) == 0 &&
                                 s->line == dg->line) ||
                                ((s->type == NODE_FN_DECL ||
                                  s->type == NODE_ASYNC_FN) &&
                                 s->as.fn.name &&
                                 strcmp(s->as.fn.name, sym) == 0 &&
                                 s->line == dg->line)) {
                                is_top = 1;
                                break;
                            }
                        }
                    }

                    if (is_top) {
                        int used_ext = 0;
                        for (int j = 0; j < ext_count; j++)
                            if (strcmp(ext_used[j], sym) == 0)
                                { used_ext = 1; break; }
                        if (used_ext) continue; /* skip diagnostic */
                    }
                }
            }
        }

        if (!first_diag) buf_cat(&b, ",");
        first_diag = 0;
        int line0 = dg->line > 0 ? dg->line - 1 : 0;
        int sev = dg->severity; /* 1=Error, 2=Warning (matches LSP) */
        int pcol, plen;
        diag_precise_range(source, dg->line, dg->col, dg->message,
                           &pcol, &plen);
        buf_printf(&b,
            "{\"range\":{\"start\":{\"line\":%d,\"character\":%d},"
            "\"end\":{\"line\":%d,\"character\":%d}},"
            "\"severity\":%d,\"source\":\"figc\",\"message\":",
            line0, pcol, line0, pcol + plen, sev);
        buf_json_string(&b, dg->message);
        buf_cat(&b, "}");
    }

    buf_cat(&b, "]}");
    lsp_notify("textDocument/publishDiagnostics", b.data);

    fig_node_free(program);
    fig_diag_free(&diags);
    buf_free(&b);
}

/* Re-publish diagnostics for other open docs related to the changed file.
** This handles the case where saving main.fig (which uses utils.name)
** should update the "unused" warnings in utils.fig. */
static void republish_related_docs(const char *changed_uri) {
    const char *changed_path = uri_to_path(changed_uri);
    char real_changed[PATH_MAX];
    if (!realpath(changed_path, real_changed)) return;

    /* Parse the changed file to find its file imports */
    Doc *changed_doc = doc_find(changed_uri);
    char *import_reals[MAX_DOCS];
    int import_count = 0;

    if (changed_doc && changed_doc->content) {
        FigParser mp;
        FigNode *prog = fig_parse(changed_doc->content, changed_path, &mp);
        if (prog) {
            for (int i = 0; i < prog->as.program.count; i++) {
                FigNode *s = prog->as.program.stmts[i];
                if (!s || s->type != NODE_USE) continue;
                if (!s->as.use_stmt.is_file) continue;
                if (!s->as.use_stmt.name || !s->as.use_stmt.path) continue;

                char dir_buf[PATH_MAX];
                if (strlen(changed_path) >= PATH_MAX) continue;
                memcpy(dir_buf, changed_path, strlen(changed_path) + 1);
                char *dir = dirname(dir_buf);
                char full[PATH_MAX];
                snprintf(full, sizeof(full), "%s/%s.fig", dir,
                         s->as.use_stmt.path);

                char *rp = realpath(full, NULL);
                if (rp) import_reals[import_count++] = rp;
            }
            fig_node_free(prog);
        }
    }

    /* Also find docs that import the changed file */
    for (int d = 0; d < doc_count; d++) {
        const char *other_uri = docs[d].uri;
        const char *other_path = uri_to_path(other_uri);
        char real_other[PATH_MAX];
        if (!realpath(other_path, real_other)) continue;
        if (strcmp(real_changed, real_other) == 0) continue;
        if (!docs[d].content) continue;

        int related = 0;

        /* Check if this doc is imported BY the changed file */
        for (int i = 0; i < import_count; i++) {
            if (strcmp(import_reals[i], real_other) == 0) {
                related = 1;
                break;
            }
        }

        /* Check if this doc imports the changed file */
        if (!related) {
            FigParser mp;
            FigNode *prog = fig_parse(docs[d].content, other_path, &mp);
            if (prog) {
                for (int i = 0; i < prog->as.program.count; i++) {
                    FigNode *s = prog->as.program.stmts[i];
                    if (!s || s->type != NODE_USE) continue;
                    if (!s->as.use_stmt.is_file) continue;
                    if (!s->as.use_stmt.name || !s->as.use_stmt.path) continue;

                    char dir_buf[PATH_MAX];
                    if (strlen(other_path) >= PATH_MAX) continue;
                    memcpy(dir_buf, other_path, strlen(other_path) + 1);
                    char *dir = dirname(dir_buf);
                    char full[PATH_MAX];
                    snprintf(full, sizeof(full), "%s/%s.fig", dir,
                             s->as.use_stmt.path);

                    char *rp = realpath(full, NULL);
                    if (rp) {
                        if (strcmp(rp, real_changed) == 0) related = 1;
                        free(rp);
                        if (related) break;
                    }
                }
                fig_node_free(prog);
            }
        }

        if (related)
            publish_diagnostics(other_uri, docs[d].content);
    }

    for (int i = 0; i < import_count; i++)
        free(import_reals[i]);
}

/* ================================================================
**  Completion Handler
** ================================================================ */

/* Extract the word and optional module prefix at a cursor position */
static void get_context(const char *text, int line, int col,
                        char *prefix, int prefix_sz,
                        char *module, int module_sz,
                        char *submodule, int submodule_sz) {
    prefix[0] = '\0';
    module[0] = '\0';
    submodule[0] = '\0';

    /* Navigate to the target line */
    const char *p = text;
    for (int i = 0; i < line && *p; i++) {
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }

    int line_len = 0;
    while (p[line_len] && p[line_len] != '\n') line_len++;
    if (col > line_len) col = line_len;

    /* Walk back from cursor to find word start */
    int start = col;
    while (start > 0 && (isalnum((unsigned char)p[start-1]) || p[start-1] == '_'))
        start--;

    int plen = col - start;
    if (plen >= prefix_sz) plen = prefix_sz - 1;
    memcpy(prefix, p + start, plen);
    prefix[plen] = '\0';

    /* Check for module.prefix pattern */
    if (start > 0 && p[start-1] == '.') {
        int mod_end = start - 1;
        int mod_start = mod_end;
        while (mod_start > 0 && (isalnum((unsigned char)p[mod_start-1]) ||
                                  p[mod_start-1] == '_'))
            mod_start--;
        int mlen = mod_end - mod_start;
        if (mlen >= module_sz) mlen = module_sz - 1;
        memcpy(module, p + mod_start, mlen);
        module[mlen] = '\0';

        /* Check for submodule.module.prefix pattern */
        if (mod_start > 0 && p[mod_start-1] == '.') {
            int sub_end = mod_start - 1;
            int sub_start = sub_end;
            while (sub_start > 0 && (isalnum((unsigned char)p[sub_start-1]) ||
                                      p[sub_start-1] == '_'))
                sub_start--;
            int slen = sub_end - sub_start;
            if (slen >= submodule_sz) slen = submodule_sz - 1;
            memcpy(submodule, p + sub_start, slen);
            submodule[slen] = '\0';
        }
    }
}

/* Check if line starts with 'use' */
static int is_use_context(const char *text, int line) {
    const char *p = text;
    for (int i = 0; i < line && *p; i++) {
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    while (*p == ' ' || *p == '\t') p++;
    return strncmp(p, "use ", 4) == 0;
}

/* Check if a builtin module is imported in the program AST */
static int is_module_imported(FigNode *prog, const char *mod) {
    if (!prog || prog->type != NODE_PROGRAM) return 0;
    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (s && s->type == NODE_USE && !s->as.use_stmt.is_file &&
            s->as.use_stmt.name && strcmp(s->as.use_stmt.name, mod) == 0)
            return 1;
    }
    return 0;
}

static const char *fig_keywords[] = {
    "let", "fn", "if", "elif", "else", "while", "do", "for", "in",
    "match", "struct", "enum", "use", "return", "break", "continue",
    "async", "await", "spawn", "select", "try", "onerror", "throw",
    "true", "false", "null", "and", "or", "not", "const", NULL
};

/* ---- User symbol helpers for completion ---- */

/* Check if a docstring contains @hide */
static int has_hide_tag(const char *doc) {
    if (!doc) return 0;
    return strstr(doc, "@hide") != NULL;
}

/* Add top-level user symbols (variables, functions, structs, enums) */
static void collect_user_completions(FigNode *node, Buf *b, int *first,
                                     const char *prefix) {
    if (!node || node->type != NODE_PROGRAM) return;

    for (int i = 0; i < node->as.program.count; i++) {
        FigNode *s = node->as.program.stmts[i];
        if (!s) continue;

        switch (s->type) {
            case NODE_LET: {
                const char *n = s->as.let.name;
                if (!n) break;
                if (has_hide_tag(s->as.let.docstring)) break;
                if (prefix[0] && strncmp(n, prefix, strlen(prefix)) != 0) break;
                if (!*first) buf_cat(b, ",");
                *first = 0;
                buf_cat(b, "{\"label\":");
                buf_json_string(b, n);
                buf_cat(b, ",\"kind\":6}");  /* Variable */
                break;
            }
            case NODE_FN_DECL:
            case NODE_ASYNC_FN: {
                const char *n = s->as.fn.name;
                if (!n) break;
                if (has_hide_tag(s->as.fn.docstring)) break;
                if (prefix[0] && strncmp(n, prefix, strlen(prefix)) != 0) break;
                if (!*first) buf_cat(b, ",");
                *first = 0;
                char det[512];
                int p = 0;
                p += snprintf(det + p, sizeof(det) - p, "%s(", n);
                for (int j = 0; j < s->as.fn.param_count; j++) {
                    if (j > 0) p += snprintf(det + p, sizeof(det) - p, ", ");
                    if (s->as.fn.has_rest && j == s->as.fn.param_count - 1)
                        p += snprintf(det + p, sizeof(det) - p, "...");
                    p += snprintf(det + p, sizeof(det) - p, "%s",
                                  s->as.fn.params[j]);
                    if (s->as.fn.optional && s->as.fn.optional[j])
                        p += snprintf(det + p, sizeof(det) - p, "?");
                }
                /* Extract @return from docstring for detail */
                const char *uret = NULL;
                int uret_len = 0;
                if (s->as.fn.docstring) {
                    const char *r = strstr(s->as.fn.docstring, "@return");
                    if (r) {
                        const char *rs = r + 7;
                        while (*rs == ' ') rs++;
                        const char *re = rs;
                        while (*re && *re != '\n') re++;
                        while (re > rs && re[-1] == ' ') re--;
                        if (re > rs) { uret = rs; uret_len = (int)(re - rs); }
                    }
                }
                if (uret)
                    snprintf(det + p, sizeof(det) - p, ") -> %.*s",
                             uret_len, uret);
                else
                    snprintf(det + p, sizeof(det) - p, ")");
                buf_cat(b, "{\"label\":");
                buf_json_string(b, n);
                buf_cat(b, ",\"kind\":3,\"detail\":");
                buf_json_string(b, det);
                /* Add documentation from docstring */
                if (s->as.fn.docstring && s->as.fn.docstring[0]) {
                    buf_cat(b, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
                    buf_json_string(b, s->as.fn.docstring);
                    buf_cat(b, "}");
                }
                buf_cat(b, "}");
                break;
            }
            case NODE_STRUCT_DECL: {
                const char *n = s->as.struct_decl.name;
                if (!n) break;
                if (prefix[0] && strncmp(n, prefix, strlen(prefix)) != 0) break;
                if (!*first) buf_cat(b, ",");
                *first = 0;
                char det[256];
                int p = 0;
                p += snprintf(det + p, sizeof(det) - p, "struct %s { ", n);
                for (int j = 0; j < s->as.struct_decl.field_count &&
                         p < 200; j++) {
                    if (j > 0) p += snprintf(det + p, sizeof(det) - p, ", ");
                    p += snprintf(det + p, sizeof(det) - p, "%s",
                                  s->as.struct_decl.field_names[j]);
                }
                snprintf(det + p, sizeof(det) - p, " }");
                buf_cat(b, "{\"label\":");
                buf_json_string(b, n);
                buf_cat(b, ",\"kind\":22,\"detail\":");
                buf_json_string(b, det);
                buf_cat(b, "}");
                break;
            }
            case NODE_ENUM_DECL: {
                const char *n = s->as.enum_decl.name;
                if (!n) break;
                if (prefix[0] && strncmp(n, prefix, strlen(prefix)) != 0) break;
                if (!*first) buf_cat(b, ",");
                *first = 0;
                buf_cat(b, "{\"label\":");
                buf_json_string(b, n);
                buf_cat(b, ",\"kind\":13}");
                break;
            }
            case NODE_USE: {
                if (!s->as.use_stmt.is_file && !s->as.use_stmt.is_third_party)
                    break;
                const char *n = s->as.use_stmt.name;
                if (!n) break;
                if (prefix[0] && strncmp(n, prefix, strlen(prefix)) != 0) break;
                if (!*first) buf_cat(b, ",");
                *first = 0;
                buf_cat(b, "{\"label\":");
                buf_json_string(b, n);
                buf_cat(b, ",\"kind\":9}");  /* Module */
                break;
            }
            default:
                break;
        }
    }
}

/* Emit struct fields + methods as completion items */
static void emit_struct_members(FigNode *sd, const char *prefix,
                                Buf *b, int *first) {
    for (int j = 0; j < sd->as.struct_decl.field_count; j++) {
        const char *fn = sd->as.struct_decl.field_names[j];
        if (prefix[0] && strncmp(fn, prefix, strlen(prefix)) != 0)
            continue;
        if (!*first) buf_cat(b, ",");
        *first = 0;
        buf_cat(b, "{\"label\":");
        buf_json_string(b, fn);
        buf_cat(b, ",\"kind\":5}");  /* Field */
    }
    for (int j = 0; j < sd->as.struct_decl.method_count; j++) {
        FigNode *m = sd->as.struct_decl.methods[j];
        if (!m || m->type != NODE_FN_DECL) continue;
        const char *mn = m->as.fn.name;
        if (!mn) continue;
        if (strcmp(mn, "init") == 0) continue; /* hide constructor */
        if (has_hide_tag(m->as.fn.docstring)) continue;
        if (prefix[0] && strncmp(mn, prefix, strlen(prefix)) != 0)
            continue;
        if (!*first) buf_cat(b, ",");
        *first = 0;
        char det[256];
        int p = 0;
        p += snprintf(det + p, sizeof(det) - p, "%s(", mn);
        for (int k = 0; k < m->as.fn.param_count; k++) {
            if (k > 0)
                p += snprintf(det + p, sizeof(det) - p, ", ");
            p += snprintf(det + p, sizeof(det) - p, "%s",
                          m->as.fn.params[k]);
        }
        snprintf(det + p, sizeof(det) - p, ")");
        buf_cat(b, "{\"label\":");
        buf_json_string(b, mn);
        buf_cat(b, ",\"kind\":2,\"detail\":");
        buf_json_string(b, det);
        buf_cat(b, "}");
    }
}

/* Emit object literal keys as completion items */
static void emit_object_keys(FigNode *obj, const char *prefix,
                              Buf *b, int *first) {
    for (int j = 0; j < obj->as.object.count; j++) {
        const char *key = obj->as.object.keys[j];
        if (!key) continue;
        if (prefix[0] && strncmp(key, prefix, strlen(prefix)) != 0)
            continue;
        if (!*first) buf_cat(b, ",");
        *first = 0;
        buf_cat(b, "{\"label\":");
        buf_json_string(b, key);
        buf_cat(b, ",\"kind\":5}");  /* Field */
    }
}

/* Forward declarations for helpers defined later */
static FigNode *find_local_let_node(FigNode *node, const char *name);
static FigNode *find_for_in_var_node(FigNode *node, const char *name);
static FigNode *resolve_obj_method_return(FigNode *prog, FigNode *enclosing,
                                           const char *obj_name,
                                           const char *method_name);

/* Recursively search a node tree for the deepest enclosing fn at cursor_line.
** Updates *best when a closer (deeper/later) fn is found. */
static void find_enclosing_fn_rec(FigNode *node, int cursor_line,
                                   FigNode **best) {
    if (!node) return;
    /* If this node is a function whose start line <= cursor, it's a candidate */
    if ((node->type == NODE_FN_DECL || node->type == NODE_FN_EXPR ||
         node->type == NODE_ASYNC_FN) && node->line <= cursor_line) {
        *best = node;
        /* Recurse into body to find deeper nested fns */
        if (node->as.fn.body)
            find_enclosing_fn_rec(node->as.fn.body, cursor_line, best);
        return;
    }
    switch (node->type) {
        case NODE_PROGRAM:
            for (int i = 0; i < node->as.program.count; i++)
                find_enclosing_fn_rec(node->as.program.stmts[i],
                                       cursor_line, best);
            break;
        case NODE_BLOCK:
            for (int i = 0; i < node->as.block.count; i++)
                find_enclosing_fn_rec(node->as.block.stmts[i],
                                       cursor_line, best);
            break;
        case NODE_LET:
            if (node->as.let.init)
                find_enclosing_fn_rec(node->as.let.init, cursor_line, best);
            break;
        case NODE_STRUCT_DECL:
            for (int j = 0; j < node->as.struct_decl.method_count; j++)
                find_enclosing_fn_rec(node->as.struct_decl.methods[j],
                                       cursor_line, best);
            break;
        case NODE_IF:
            find_enclosing_fn_rec(node->as.if_stmt.then_block,
                                   cursor_line, best);
            find_enclosing_fn_rec(node->as.if_stmt.else_block,
                                   cursor_line, best);
            break;
        case NODE_WHILE:
        case NODE_DO_WHILE:
            find_enclosing_fn_rec(node->as.while_stmt.body,
                                   cursor_line, best);
            break;
        case NODE_FOR:
            find_enclosing_fn_rec(node->as.for_stmt.body,
                                   cursor_line, best);
            break;
        case NODE_FOR_IN:
            find_enclosing_fn_rec(node->as.for_in_stmt.body,
                                   cursor_line, best);
            break;
        case NODE_TRY_ONERROR:
            find_enclosing_fn_rec(node->as.try_stmt.body,
                                   cursor_line, best);
            find_enclosing_fn_rec(node->as.try_stmt.handler,
                                   cursor_line, best);
            break;
        case NODE_OBJECT_LIT:
            for (int j = 0; j < node->as.object.count; j++)
                find_enclosing_fn_rec(node->as.object.values[j],
                                       cursor_line, best);
            break;
        case NODE_CALL:
            for (int j = 0; j < node->as.call.arg_count; j++)
                find_enclosing_fn_rec(node->as.call.args[j],
                                       cursor_line, best);
            break;
        case NODE_METHOD_CALL:
            for (int j = 0; j < node->as.method_call.arg_count; j++)
                find_enclosing_fn_rec(node->as.method_call.args[j],
                                       cursor_line, best);
            break;
        case NODE_RETURN:
            find_enclosing_fn_rec(node->as.return_stmt.value,
                                   cursor_line, best);
            break;
        case NODE_ASSIGN:
            find_enclosing_fn_rec(node->as.assign.value,
                                   cursor_line, best);
            break;
        case NODE_LIST_LIT:
            for (int j = 0; j < node->as.list.count; j++)
                find_enclosing_fn_rec(node->as.list.elements[j],
                                       cursor_line, best);
            break;
        default:
            break;
    }
}

/* Find the enclosing function for cursor_line (1-based).
** Searches all levels: top-level fns, struct methods, anonymous fns in
** objects, callbacks, nested fns, etc.  Returns the fn node or NULL. */
static FigNode *find_enclosing_fn(FigNode *prog, int cursor_line) {
    FigNode *best = NULL;
    find_enclosing_fn_rec(prog, cursor_line, &best);
    return best;
}

/* Find a struct declaration by name in a program */
static FigNode *find_struct_decl(FigNode *prog, const char *name) {
    if (!prog || prog->type != NODE_PROGRAM) return NULL;
    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (s && s->type == NODE_STRUCT_DECL &&
            strcmp(s->as.struct_decl.name, name) == 0)
            return s;
    }
    return NULL;
}

/* Emit completions for a builtin module object (e.g. flex.scanner).
** mc must be a NODE_METHOD_CALL. Returns 1 if completions were found. */
static int emit_mod_obj_method_completions(FigNode *mc, const char *prefix,
                                            Buf *b, int *first) {
    if (!mc || mc->type != NODE_METHOD_CALL ||
        !mc->as.method_call.object ||
        mc->as.method_call.object->type != NODE_IDENT ||
        !mc->as.method_call.name)
        return 0;
    const char *mod_alias = mc->as.method_call.object->as.name;
    const char *fn_name = mc->as.method_call.name;
    int obj_count;
    const ModObjMethod *objs = fig_get_mod_obj_methods(&obj_count);
    int found = 0;
    for (int i = 0; i < obj_count; i++) {
        if (strcmp(objs[i].module, mod_alias) != 0 ||
            strcmp(objs[i].function, fn_name) != 0) continue;
        if (prefix[0] && strncmp(objs[i].method, prefix,
                                 strlen(prefix)) != 0)
            continue;
        if (!*first) buf_cat(b, ",");
        *first = 0;
        found = 1;
        int kind = objs[i].is_prop ? 10 : 2;
        buf_cat(b, "{\"label\":\"");
        buf_cat(b, objs[i].method);
        buf_printf(b, "\",\"kind\":%d", kind);
        if (objs[i].detail && objs[i].detail[0]) {
            buf_cat(b, ",\"detail\":");
            buf_json_string(b, objs[i].detail);
        }
        buf_cat(b, "}");
    }
    return found;
}

/* Complete struct fields/methods, enum variants, or object keys after dot.
** cur_prog/cur_path are the main program context for cross-file resolution.
** cursor_line is 1-based; used to find variables inside the enclosing fn. */
static void collect_dot_user(FigNode *prog, const char *mod,
                             const char *prefix, Buf *b, int *first,
                             const LspCheckResult *lr,
                             FigNode *cur_prog, const char *cur_path,
                             int cursor_line) {
    if (!prog || prog->type != NODE_PROGRAM) return;

    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s) continue;

        /* Direct struct type: StructName.field */
        if (s->type == NODE_STRUCT_DECL &&
            strcmp(s->as.struct_decl.name, mod) == 0) {
            emit_struct_members(s, prefix, b, first);
            return;
        }

        /* Direct enum type: EnumName.Variant */
        if (s->type == NODE_ENUM_DECL &&
            strcmp(s->as.enum_decl.name, mod) == 0) {
            for (int j = 0; j < s->as.enum_decl.variant_count; j++) {
                const char *vn = s->as.enum_decl.variant_names[j];
                if (prefix[0] && strncmp(vn, prefix, strlen(prefix)) != 0)
                    continue;
                if (!*first) buf_cat(b, ",");
                *first = 0;
                buf_cat(b, "{\"label\":");
                buf_json_string(b, vn);
                buf_cat(b, ",\"kind\":20}");  /* EnumMember */
            }
            return;
        }

        /* Variable instance: let x = StructName(...) or let x = { ... } */
        if (s->type == NODE_LET &&
            strcmp(s->as.let.name, mod) == 0 && s->as.let.init) {
            FigNode *init = s->as.let.init;

            /* let x = StructName(...) → struct instance */
            if (init->type == NODE_CALL && init->as.call.name) {
                FigNode *sd = find_struct_decl(prog, init->as.call.name);
                if (sd) {
                    emit_struct_members(sd, prefix, b, first);
                    return;
                }
                /* Use checker: fn returning struct instance */
                if (lr) {
                    const LspSymbol *sym = lsp_sym_find(lr,
                                                         init->as.call.name);
                    if (sym && sym->return_type == TYPE_INSTANCE &&
                        sym->return_struct_name) {
                        sd = find_struct_decl(prog, sym->return_struct_name);
                        if (sd) {
                            emit_struct_members(sd, prefix, b, first);
                            return;
                        }
                    }
                }
                /* Function returning an object literal, struct, or module obj */
                FigNode *ret_obj = find_fn_return_object(prog,
                                                          init->as.call.name, 4);
                if (ret_obj) {
                    if (ret_obj->type == NODE_OBJECT_LIT) {
                        emit_object_keys(ret_obj, prefix, b, first);
                        return;
                    }
                    if (ret_obj->type == NODE_CALL &&
                        ret_obj->as.call.name) {
                        FigNode *rsd = find_struct_decl(prog,
                            ret_obj->as.call.name);
                        if (rsd) {
                            emit_struct_members(rsd, prefix, b, first);
                            return;
                        }
                    }
                    if (emit_mod_obj_method_completions(ret_obj, prefix,
                                                         b, first))
                        return;
                }
            }

            /* Cross-file: let x = lib.func() → resolve via module checker */
            if (init->type == NODE_METHOD_CALL &&
                init->as.method_call.object &&
                init->as.method_call.object->type == NODE_IDENT &&
                init->as.method_call.name && cur_prog && cur_path) {
                const char *mod_alias = init->as.method_call.object->as.name;
                const char *fn_name = init->as.method_call.name;
                char *ext_src = NULL;
                LspCheckResult ext_lr = {0};
                FigNode *ext_prog = load_use_module_checked(
                    cur_prog, mod_alias, cur_path, &ext_src, &ext_lr);
                if (ext_prog) {
                    /* Direct: call name == struct name */
                    FigNode *sd = find_struct_decl(ext_prog, fn_name);
                    if (!sd) {
                        const LspSymbol *sym = lsp_sym_find(&ext_lr, fn_name);
                        if (sym && sym->return_type == TYPE_INSTANCE &&
                            sym->return_struct_name)
                            sd = find_struct_decl(ext_prog, sym->return_struct_name);
                    }
                    if (sd) {
                        emit_struct_members(sd, prefix, b, first);
                        fig_node_free(ext_prog);
                        fig_lsp_result_free(&ext_lr);
                        free(ext_src);
                        return;
                    }
                    /* Function returning an object literal in ext module */
                    FigNode *ret_obj = find_fn_return_object(ext_prog,
                                                              fn_name, 4);
                    if (ret_obj) {
                        if (ret_obj->type == NODE_OBJECT_LIT) {
                            emit_object_keys(ret_obj, prefix, b, first);
                            fig_node_free(ext_prog);
                            fig_lsp_result_free(&ext_lr);
                            free(ext_src);
                            return;
                        }
                        if (ret_obj->type == NODE_CALL &&
                            ret_obj->as.call.name) {
                            FigNode *rsd = find_struct_decl(ext_prog,
                                ret_obj->as.call.name);
                            if (rsd) {
                                emit_struct_members(rsd, prefix, b, first);
                                fig_node_free(ext_prog);
                                fig_lsp_result_free(&ext_lr);
                                free(ext_src);
                                return;
                            }
                        }
                    }
                }
                fig_node_free(ext_prog);
                fig_lsp_result_free(&ext_lr);
                free(ext_src);
            }

            /* Builtin module: let x = mod.fn() → resolve obj methods */
            if (init->type == NODE_METHOD_CALL &&
                init->as.method_call.object &&
                init->as.method_call.object->type == NODE_IDENT &&
                init->as.method_call.name) {
                const char *mod_alias = init->as.method_call.object->as.name;
                const char *fn_name = init->as.method_call.name;
                int obj_count;
                const ModObjMethod *objs = fig_get_mod_obj_methods(&obj_count);
                int found = 0;
                for (int i = 0; i < obj_count; i++) {
                    if (strcmp(objs[i].module, mod_alias) != 0 ||
                        strcmp(objs[i].function, fn_name) != 0) continue;
                    if (prefix[0] && strncmp(objs[i].method, prefix,
                                             strlen(prefix)) != 0)
                        continue;
                    if (!*first) buf_cat(b, ",");
                    *first = 0;
                    found = 1;
                    int kind = objs[i].is_prop ? 10 : 2; /* Property or Method */
                    buf_cat(b, "{\"label\":\"");
                    buf_cat(b, objs[i].method);
                    buf_printf(b, "\",\"kind\":%d", kind);
                    if (objs[i].detail && objs[i].detail[0]) {
                        buf_cat(b, ",\"detail\":");
                        buf_json_string(b, objs[i].detail);
                    }
                    buf_cat(b, "}");
                }
                if (found) return;
            }

            /* User object method: let x = obj.fn() where obj is { fn: fn() { ... } } */
            if (init->type == NODE_METHOD_CALL &&
                init->as.method_call.object &&
                init->as.method_call.object->type == NODE_IDENT &&
                init->as.method_call.name) {
                FigNode *ret = resolve_obj_method_return(
                    prog, NULL,
                    init->as.method_call.object->as.name,
                    init->as.method_call.name);
                if (ret) {
                    if (ret->type == NODE_OBJECT_LIT) {
                        emit_object_keys(ret, prefix, b, first);
                        return;
                    }
                    if (ret->type == NODE_CALL && ret->as.call.name) {
                        FigNode *rsd = find_struct_decl(prog,
                            ret->as.call.name);
                        if (rsd) {
                            emit_struct_members(rsd, prefix, b, first);
                            return;
                        }
                    }
                    if (emit_mod_obj_method_completions(ret, prefix, b, first))
                        return;
                }
            }

            /* let x = { key: val, ... } → object literal */
            if (init->type == NODE_OBJECT_LIT) {
                emit_object_keys(init, prefix, b, first);
                return;
            }
        }
    }

    /* Search inside enclosing function body for local variable */
    if (cursor_line > 0) {
        FigNode *enclosing = find_enclosing_fn(prog, cursor_line);
        if (enclosing && enclosing->as.fn.body) {
            FigNode *local = find_local_let_node(enclosing->as.fn.body, mod);
            if (local && local->as.let.init) {
                FigNode *init = local->as.let.init;

                /* let x = StructName(...) */
                if (init->type == NODE_CALL && init->as.call.name) {
                    FigNode *sd = find_struct_decl(prog, init->as.call.name);
                    if (sd) {
                        emit_struct_members(sd, prefix, b, first);
                        return;
                    }
                    if (lr) {
                        const LspSymbol *sym = lsp_sym_find(lr,
                                                             init->as.call.name);
                        if (sym && sym->return_type == TYPE_INSTANCE &&
                            sym->return_struct_name) {
                            sd = find_struct_decl(prog, sym->return_struct_name);
                            if (sd) {
                                emit_struct_members(sd, prefix, b, first);
                                return;
                            }
                        }
                    }
                    FigNode *ret_obj = find_fn_return_object(prog,
                                                              init->as.call.name, 4);
                    if (ret_obj) {
                        if (ret_obj->type == NODE_OBJECT_LIT) {
                            emit_object_keys(ret_obj, prefix, b, first);
                            return;
                        }
                        if (ret_obj->type == NODE_CALL &&
                            ret_obj->as.call.name) {
                            FigNode *rsd = find_struct_decl(prog,
                                ret_obj->as.call.name);
                            if (rsd) {
                                emit_struct_members(rsd, prefix, b, first);
                                return;
                            }
                        }
                        if (emit_mod_obj_method_completions(ret_obj, prefix,
                                                             b, first))
                            return;
                    }
                }

                /* Cross-file: let x = lib.func() */
                if (init->type == NODE_METHOD_CALL &&
                    init->as.method_call.object &&
                    init->as.method_call.object->type == NODE_IDENT &&
                    init->as.method_call.name && cur_prog && cur_path) {
                    const char *mod_alias = init->as.method_call.object->as.name;
                    const char *fn_name = init->as.method_call.name;
                    char *ext_src = NULL;
                    LspCheckResult ext_lr = {0};
                    FigNode *ext_prog = load_use_module_checked(
                        cur_prog, mod_alias, cur_path, &ext_src, &ext_lr);
                    if (ext_prog) {
                        FigNode *sd = find_struct_decl(ext_prog, fn_name);
                        if (!sd) {
                            const LspSymbol *sym = lsp_sym_find(&ext_lr, fn_name);
                            if (sym && sym->return_type == TYPE_INSTANCE &&
                                sym->return_struct_name)
                                sd = find_struct_decl(ext_prog, sym->return_struct_name);
                        }
                        if (sd) {
                            emit_struct_members(sd, prefix, b, first);
                            fig_node_free(ext_prog);
                            fig_lsp_result_free(&ext_lr);
                            free(ext_src);
                            return;
                        }
                        FigNode *ret_obj = find_fn_return_object(ext_prog,
                                                                  fn_name, 4);
                        if (ret_obj) {
                            if (ret_obj->type == NODE_OBJECT_LIT) {
                                emit_object_keys(ret_obj, prefix, b, first);
                                fig_node_free(ext_prog);
                                fig_lsp_result_free(&ext_lr);
                                free(ext_src);
                                return;
                            }
                            if (ret_obj->type == NODE_CALL &&
                                ret_obj->as.call.name) {
                                FigNode *rsd = find_struct_decl(ext_prog,
                                    ret_obj->as.call.name);
                                if (rsd) {
                                    emit_struct_members(rsd, prefix, b, first);
                                    fig_node_free(ext_prog);
                                    fig_lsp_result_free(&ext_lr);
                                    free(ext_src);
                                    return;
                                }
                            }
                        }
                    }
                    fig_node_free(ext_prog);
                    fig_lsp_result_free(&ext_lr);
                    free(ext_src);
                }

                /* Builtin module: let x = mod.fn() */
                if (init->type == NODE_METHOD_CALL &&
                    init->as.method_call.object &&
                    init->as.method_call.object->type == NODE_IDENT &&
                    init->as.method_call.name) {
                    const char *mod_alias = init->as.method_call.object->as.name;
                    const char *fn_name = init->as.method_call.name;
                    int obj_count;
                    const ModObjMethod *objs = fig_get_mod_obj_methods(&obj_count);
                    int found = 0;
                    for (int i = 0; i < obj_count; i++) {
                        if (strcmp(objs[i].module, mod_alias) != 0 ||
                            strcmp(objs[i].function, fn_name) != 0) continue;
                        if (prefix[0] && strncmp(objs[i].method, prefix,
                                                 strlen(prefix)) != 0)
                            continue;
                        if (!*first) buf_cat(b, ",");
                        *first = 0;
                        found = 1;
                        int kind = objs[i].is_prop ? 10 : 2;
                        buf_cat(b, "{\"label\":\"");
                        buf_cat(b, objs[i].method);
                        buf_printf(b, "\",\"kind\":%d", kind);
                        if (objs[i].detail && objs[i].detail[0]) {
                            buf_cat(b, ",\"detail\":");
                            buf_json_string(b, objs[i].detail);
                        }
                        buf_cat(b, "}");
                    }
                    if (found) return;
                }

                /* User object method: let x = obj.fn() where obj is { fn: fn() { ... } } */
                if (init->type == NODE_METHOD_CALL &&
                    init->as.method_call.object &&
                    init->as.method_call.object->type == NODE_IDENT &&
                    init->as.method_call.name) {
                    FigNode *ret = resolve_obj_method_return(
                        prog, enclosing,
                        init->as.method_call.object->as.name,
                        init->as.method_call.name);
                    if (ret) {
                        if (ret->type == NODE_OBJECT_LIT) {
                            emit_object_keys(ret, prefix, b, first);
                            return;
                        }
                        if (ret->type == NODE_CALL && ret->as.call.name) {
                            FigNode *rsd = find_struct_decl(prog,
                                ret->as.call.name);
                            if (rsd) {
                                emit_struct_members(rsd, prefix, b, first);
                                return;
                            }
                        }
                        if (emit_mod_obj_method_completions(ret, prefix,
                                                             b, first))
                            return;
                    }
                }

                /* let x = { key: val, ... } → object literal */
                if (init->type == NODE_OBJECT_LIT) {
                    emit_object_keys(init, prefix, b, first);
                    return;
                }
            }
        }
    }
}

/* Complete exports from a file module after dot */
static void collect_file_module_exports(FigNode *prog, const char *mod,
                                        const char *prefix,
                                        const char *current_path,
                                        Buf *b, int *first) {
    if (!prog || prog->type != NODE_PROGRAM) return;

    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s || s->type != NODE_USE) continue;
        if (!s->as.use_stmt.is_file) continue;
        if (!s->as.use_stmt.name || !s->as.use_stmt.path) continue;
        if (strcmp(s->as.use_stmt.name, mod) != 0) continue;

        /* Resolve file path relative to current document */
        char dir_buf[PATH_MAX];
        snprintf(dir_buf, sizeof(dir_buf), "%s", current_path);
        char *dir = dirname(dir_buf);
        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s.fig", dir,
                 s->as.use_stmt.path);

        char *real = realpath(full, NULL);
        if (!real) return;

        FILE *f = fopen(real, "r");
        if (!f) { free(real); return; }
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        char *src = malloc(sz + 1);
        if (!src) { fclose(f); free(real); return; }
        fread(src, 1, sz, f);
        src[sz] = '\0';
        fclose(f);

        FigParser mp;
        FigNode *mod_prog = fig_parse(src, real, &mp);
        if (mod_prog) {
            collect_user_completions(mod_prog, b, first, prefix);
            fig_node_free(mod_prog);
        }
        free(src);
        free(real);
        return;
    }
}

/* Complete exports from a third-party package after dot */
static void collect_third_party_exports(FigNode *prog, const char *mod,
                                        const char *prefix,
                                        Buf *b, int *first) {
    if (!prog || prog->type != NODE_PROGRAM) return;

    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s || s->type != NODE_USE) continue;
        if (!s->as.use_stmt.is_third_party) continue;
        if (!s->as.use_stmt.name || !s->as.use_stmt.path) continue;
        if (strcmp(s->as.use_stmt.name, mod) != 0) continue;

        /* Resolve package path via registry */
        static FigRegistry tp_reg;
        static int tp_reg_loaded = 0;
        if (!tp_reg_loaded) {
            if (fig_registry_load(&tp_reg) == 0)
                tp_reg_loaded = 1;
        }
        if (!tp_reg_loaded) return;

        FigRegEntry *entry = fig_registry_find(&tp_reg, s->as.use_stmt.path);
        if (!entry) return;

        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", entry->path, entry->main_file);

        char *real = realpath(full, NULL);
        if (!real) return;

        FILE *f = fopen(real, "r");
        if (!f) { free(real); return; }
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        char *src = malloc(sz + 1);
        if (!src) { fclose(f); free(real); return; }
        fread(src, 1, sz, f);
        src[sz] = '\0';
        fclose(f);

        FigParser mp;
        FigNode *mod_prog = fig_parse(src, real, &mp);
        if (mod_prog) {
            collect_user_completions(mod_prog, b, first, prefix);
            fig_node_free(mod_prog);
        }
        free(src);
        free(real);
        return;
    }
}

/* ---- Deep access-chain helpers for nested object completion/hover ---- */

/* Extract full access chain from cursor, supporting mixed dot and bracket
** notation in any combination and depth.
** Examples:
**   data.ok.sta|         → chain=["data","ok"],   prefix="sta"
**   data["ok"]["         → chain=["data","ok"],   prefix=""
**   data["ok"].msg|      → chain=["data","ok"],   prefix="msg"
**   data.ok["            → chain=["data","ok"],   prefix=""
**   lib.data["ok"].      → chain=["lib","data","ok"], prefix=""
**   data["ok"].nested["  → chain=["data","ok","nested"], prefix=""
** Returns chain_len (0 = not an access chain). */
static int extract_access_chain(const char *text, int line_no, int col,
                                char chain[][128], int max_chain,
                                char *prefix, int prefix_sz) {
    const char *p = text;
    for (int i = 0; i < line_no && *p; i++) {
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    int line_len = 0;
    while (p[line_len] && p[line_len] != '\n') line_len++;
    if (col > line_len) col = line_len;

    prefix[0] = '\0';
    int pos = col;
    int seg_count = 0;
    char segs[16][128];

    /* Determine cursor context:
    ** 1. After ["  → bracket trigger, prefix empty
    ** 2. After .   → dot trigger, prefix empty
    ** 3. In ident after . → dot trigger, collect prefix ident */
    if (pos >= 2 && p[pos-1] == '"' && p[pos-2] == '[') {
        /* Bracket trigger: ...["  */
        pos -= 2;
    } else {
        /* Try dot trigger: collect prefix ident, then check for dot */
        int start = pos;
        while (start > 0 && (isalnum((unsigned char)p[start-1]) ||
                              p[start-1] == '_'))
            start--;
        int len = pos - start;
        if (len >= prefix_sz) len = prefix_sz - 1;
        memcpy(prefix, p + start, len);
        prefix[len] = '\0';
        pos = start;
        if (pos > 0 && p[pos-1] == '.')
            pos--;
        else
            return 0; /* no dot before prefix = not a chain */
    }

    /* Walk backwards collecting segments (dot and bracket mixed) */
    while (pos > 0 && seg_count < 16) {
        /* Ident segment ending at pos */
        if (isalnum((unsigned char)p[pos-1]) || p[pos-1] == '_') {
            int seg_end = pos;
            int seg_start = seg_end;
            while (seg_start > 0 && (isalnum((unsigned char)p[seg_start-1]) ||
                                      p[seg_start-1] == '_'))
                seg_start--;
            int slen = seg_end - seg_start;
            if (slen > 0 && slen < 128) {
                memcpy(segs[seg_count], p + seg_start, slen);
                segs[seg_count][slen] = '\0';
                seg_count++;
            }
            pos = seg_start;
            if (pos > 0 && p[pos-1] == '.') pos--;
            continue;
        }
        /* Bracket segment ending at pos: ..."]["key"] or ["key"] */
        if (pos >= 2 && p[pos-1] == ']' && p[pos-2] == '"') {
            int q = pos - 3;
            while (q >= 1 && !(p[q-1] == '[' && p[q] == '"')) q--;
            if (q < 1) break;
            int key_start = q + 1;
            int key_end = pos - 2;
            int klen = key_end - key_start;
            if (klen > 0 && klen < 128) {
                memcpy(segs[seg_count], p + key_start, klen);
                segs[seg_count][klen] = '\0';
                seg_count++;
            }
            pos = q - 1;
            if (pos > 0 && p[pos-1] == '.') pos--;
            continue;
        }
        break;
    }

    if (seg_count == 0) return 0;

    int out = 0;
    for (int i = seg_count - 1; i >= 0 && out < max_chain; i--, out++)
        memcpy(chain[out], segs[i], 128);
    return out;
}

/* Given an init node and a key name, find the value node for that key
** in an object literal. Returns NULL if not found or not an object. */
static FigNode *object_lookup_key(FigNode *obj, const char *key) {
    if (!obj || obj->type != NODE_OBJECT_LIT) return NULL;
    for (int i = 0; i < obj->as.object.count; i++) {
        if (obj->as.object.keys[i] && strcmp(obj->as.object.keys[i], key) == 0)
            return obj->as.object.values[i];
    }
    return NULL;
}

/* Given a struct constructor call (NODE_CALL) and a field name, return the
** argument value passed for that field. E.g. Point(1,2) + "x" → arg[0].
** Requires the program AST to find the struct declaration. */
static FigNode *struct_field_value(FigNode *prog, FigNode *call_node,
                                    const char *field_name) {
    if (!call_node || call_node->type != NODE_CALL || !call_node->as.call.name)
        return NULL;
    FigNode *sd = find_struct_decl(prog, call_node->as.call.name);
    if (!sd) return NULL;
    for (int i = 0; i < sd->as.struct_decl.field_count; i++) {
        if (strcmp(sd->as.struct_decl.field_names[i], field_name) == 0) {
            if (i < call_node->as.call.arg_count)
                return call_node->as.call.args[i];
            return NULL;
        }
    }
    return NULL;
}

/* Resolve a variable name to its init node within a block's statements.
** Handles: let x = ...; and later assignment x = ...; */
static FigNode *resolve_var_in_stmts(FigNode **stmts, int count,
                                      const char *name) {
    for (int i = 0; i < count; i++) {
        FigNode *s = stmts[i];
        if (!s) continue;
        if (s->type == NODE_LET && s->as.let.name &&
            strcmp(s->as.let.name, name) == 0 && s->as.let.init)
            return s->as.let.init;
    }
    return NULL;
}

/* Scan a block for return statements and resolve the returned node.
** Follows variable references and function calls (up to max_depth).
** Returns the init node (object literal, call, etc.) or NULL. */
static FigNode *resolve_return_in_block(FigNode *body, FigNode *prog,
                                         int max_depth);

/* Find the object literal (or resolvable init) returned by a function.
** Traces through variable references and nested function calls.
** Returns an AST node (object literal, struct call, etc.) or NULL. */
static FigNode *find_fn_return_object(FigNode *prog, const char *fn_name,
                                       int max_depth) {
    if (max_depth <= 0 || !prog || prog->type != NODE_PROGRAM) return NULL;

    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s) continue;
        if ((s->type == NODE_FN_DECL || s->type == NODE_ASYNC_FN) &&
            s->as.fn.name && strcmp(s->as.fn.name, fn_name) == 0 &&
            s->as.fn.body) {
            return resolve_return_in_block(s->as.fn.body, prog, max_depth);
        }
    }
    return NULL;
}

static FigNode *resolve_return_in_block(FigNode *body, FigNode *prog,
                                         int max_depth) {
    if (!body || body->type != NODE_BLOCK) return NULL;
    FigNode **stmts = body->as.block.stmts;
    int count = body->as.block.count;

    /* Scan backwards to find the last return statement */
    for (int i = count - 1; i >= 0; i--) {
        FigNode *s = stmts[i];
        if (!s) continue;
        if (s->type == NODE_RETURN && s->as.return_stmt.value) {
            FigNode *val = s->as.return_stmt.value;

            /* Direct object literal */
            if (val->type == NODE_OBJECT_LIT) return val;

            /* Variable reference: resolve within this body */
            if (val->type == NODE_IDENT) {
                FigNode *resolved = resolve_var_in_stmts(stmts, count,
                                                          val->as.name);
                if (resolved) {
                    if (resolved->type == NODE_OBJECT_LIT) return resolved;
                    /* Variable holds a struct constructor call */
                    if (resolved->type == NODE_CALL && resolved->as.call.name &&
                        find_struct_decl(prog, resolved->as.call.name))
                        return resolved;
                    /* Variable holds a function call result */
                    if (resolved->type == NODE_CALL && resolved->as.call.name)
                        return find_fn_return_object(prog, resolved->as.call.name,
                                                      max_depth - 1);
                    /* Anything else (method call, etc.) — return as-is */
                    return resolved;
                }
            }

            /* Struct constructor call: return as-is */
            if (val->type == NODE_CALL && val->as.call.name &&
                find_struct_decl(prog, val->as.call.name))
                return val;

            /* Function call: trace into the called function */
            if (val->type == NODE_CALL && val->as.call.name)
                return find_fn_return_object(prog, val->as.call.name,
                                              max_depth - 1);

            return val; /* Return as-is (struct call, etc.) */
        }
    }
    return NULL;
}

/* Resolve a.method(...) where 'a' is a user object literal containing
** a fn expression for 'method'. Traces the fn return value.
** Searches top-level stmts and, if enclosing != NULL, the enclosing fn body.
** Returns the AST node of the return value, or NULL. */
static FigNode *resolve_obj_method_return(FigNode *prog, FigNode *enclosing,
                                           const char *obj_name,
                                           const char *method_name) {
    if (!prog || !obj_name || !method_name) return NULL;

    /* Find the object literal for obj_name */
    FigNode *obj_lit = NULL;

    /* 1) search enclosing fn body first (local vars) */
    if (enclosing && enclosing->as.fn.body) {
        FigNode *local = find_local_let_node(enclosing->as.fn.body, obj_name);
        if (local && local->as.let.init &&
            local->as.let.init->type == NODE_OBJECT_LIT)
            obj_lit = local->as.let.init;
    }

    /* 2) search top-level stmts */
    if (!obj_lit && prog->type == NODE_PROGRAM) {
        for (int i = 0; i < prog->as.program.count; i++) {
            FigNode *s = prog->as.program.stmts[i];
            if (s && s->type == NODE_LET && s->as.let.name &&
                strcmp(s->as.let.name, obj_name) == 0 &&
                s->as.let.init &&
                s->as.let.init->type == NODE_OBJECT_LIT) {
                obj_lit = s->as.let.init;
                break;
            }
        }
    }

    if (!obj_lit) return NULL;

    /* Find method_name key in the object */
    for (int j = 0; j < obj_lit->as.object.count; j++) {
        if (!obj_lit->as.object.keys[j] ||
            strcmp(obj_lit->as.object.keys[j], method_name) != 0)
            continue;
        FigNode *val = obj_lit->as.object.values[j];
        if (val && (val->type == NODE_FN_EXPR || val->type == NODE_FN_DECL ||
                    val->type == NODE_ASYNC_FN) && val->as.fn.body) {
            return resolve_return_in_block(val->as.fn.body, prog, 4);
        }
    }
    return NULL;
}

/* Resolve a dot chain against the program AST.
** chain[0] is the variable name, chain[1..n-1] are intermediate keys.
** Returns the final resolved node (object literal, struct call, etc.)
** or NULL if resolution fails. */
static FigNode *resolve_dot_chain(FigNode *prog, char chain[][128],
                                  int chain_len) {
    if (!prog || prog->type != NODE_PROGRAM || chain_len < 1) return NULL;

    /* Find the variable declaration (or first assignment if no init) */
    FigNode *init = NULL;
    int found_idx = -1;
    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (s && s->type == NODE_LET && s->as.let.name &&
            strcmp(s->as.let.name, chain[0]) == 0) {
            if (s->as.let.init) {
                init = s->as.let.init;
            }
            found_idx = i;
            break;
        }
    }
    /* If declared without init, look for first assignment */
    if (!init && found_idx >= 0) {
        for (int i = found_idx + 1; i < prog->as.program.count; i++) {
            FigNode *s = prog->as.program.stmts[i];
            if (s && s->type == NODE_ASSIGN && s->as.assign.name &&
                strcmp(s->as.assign.name, chain[0]) == 0 && s->as.assign.value) {
                init = s->as.assign.value;
                break;
            }
        }
    }
    if (!init) return NULL;

    /* Resolve function call to its return value (object or struct call) */
    if (init->type == NODE_CALL && init->as.call.name) {
        /* If it's a struct constructor, keep NODE_CALL for field navigation */
        if (!find_struct_decl(prog, init->as.call.name)) {
            FigNode *ret = find_fn_return_object(prog, init->as.call.name, 4);
            if (ret) init = ret;
        }
    }

    /* Navigate through intermediate keys */
    for (int k = 1; k < chain_len; k++) {
        /* Try object literal key lookup */
        FigNode *next = object_lookup_key(init, chain[k]);
        /* Try struct field value lookup */
        if (!next)
            next = struct_field_value(prog, init, chain[k]);
        if (!next) return NULL;
        init = next;
        /* Resolve nested function call at each level */
        if (init->type == NODE_CALL && init->as.call.name) {
            if (!find_struct_decl(prog, init->as.call.name)) {
                FigNode *ret = find_fn_return_object(prog, init->as.call.name, 4);
                if (ret) init = ret;
            }
        }
    }

    return init;
}

/* Load and parse a file module. Caller must free *out_src and
** call fig_node_free() on the returned program. Returns NULL on failure. */
static FigNode *load_file_module(FigNode *use_node, const char *cur_path,
                                 char **out_src) {
    *out_src = NULL;
    char dir_buf[PATH_MAX];
    snprintf(dir_buf, sizeof(dir_buf), "%s", cur_path);
    char *dir = dirname(dir_buf);
    char full[PATH_MAX];
    snprintf(full, sizeof(full), "%s/%s.fig", dir, use_node->as.use_stmt.path);

    char *real = realpath(full, NULL);
    if (!real) return NULL;

    FILE *f = fopen(real, "r");
    if (!f) { free(real); return NULL; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *src = malloc(sz + 1);
    if (!src) { fclose(f); free(real); return NULL; }
    fread(src, 1, sz, f);
    src[sz] = '\0';
    fclose(f);

    FigParser mp;
    FigNode *mod_prog = fig_parse(src, real, &mp);
    free(real);
    if (!mod_prog) { free(src); return NULL; }
    *out_src = src;
    return mod_prog;
}

/* Load, parse, and run the checker on a module file.
** Returns the AST and fills *out_lr with checker type info.
** Caller must free *out_src, fig_node_free(result), fig_lsp_result_free(out_lr). */
static FigNode *load_module_checked(const char *real_path, char **out_src,
                                     LspCheckResult *out_lr) {
    *out_src = NULL;
    *out_lr = (LspCheckResult){.symbols = NULL, .symbol_count = 0};

    char *src = read_file_contents(real_path);
    if (!src) return NULL;

    FigParser mp;
    FigNode *mod_prog = fig_parse(src, real_path, &mp);
    if (!mod_prog) { free(src); return NULL; }

    *out_lr = fig_check_lsp(mod_prog, src, real_path);
    *out_src = src;
    return mod_prog;
}

/* Resolve a module use statement to a real path and load it with checker.
** Returns the AST. Caller must free *out_src, fig_node_free, fig_lsp_result_free. */
static FigNode *load_use_module_checked(FigNode *prog, const char *mod_name,
                                         const char *cur_path, char **out_src,
                                         LspCheckResult *out_lr) {
    *out_src = NULL;
    *out_lr = (LspCheckResult){.symbols = NULL, .symbol_count = 0};
    if (!prog || prog->type != NODE_PROGRAM) return NULL;

    char *real = resolve_file_module_path(prog, mod_name, cur_path);
    if (!real)
        real = resolve_third_party_path(prog, mod_name);
    if (!real) return NULL;

    FigNode *result = load_module_checked(real, out_src, out_lr);
    free(real);
    return result;
}

/* Emit completions for a resolved node: object keys, struct members, or
** enum variants. Returns 1 if completions were emitted, 0 otherwise. */
static int emit_resolved_completions(FigNode *prog, FigNode *node,
                                      const char *prefix, Buf *b, int *first) {
    if (!node) return 0;
    if (node->type == NODE_OBJECT_LIT) {
        emit_object_keys(node, prefix, b, first);
        return 1;
    }
    if (node->type == NODE_CALL && node->as.call.name) {
        FigNode *sd = find_struct_decl(prog, node->as.call.name);
        if (sd) {
            emit_struct_members(sd, prefix, b, first);
            return 1;
        }
    }
    return 0;
}

/* Try to resolve an access chain and emit completions (object keys,
** struct members, etc.). Handles local variables and cross-file imports.
** Returns 1 if resolved, 0 otherwise. */
static int try_chain_completion(FigNode *program, const char *text,
                                int line, int col, const char *cur_path,
                                const char *prefix, Buf *b, int *first) {
    char chain[16][128];
    char chain_prefix[128];
    int chain_len = extract_access_chain(text, line, col, chain, 16,
                                         chain_prefix, sizeof(chain_prefix));
    if (chain_len < 1) return 0;

    /* Check if chain[0] is a file module import */
    FigNode *use_node = NULL;
    for (int i = 0; i < program->as.program.count; i++) {
        FigNode *s = program->as.program.stmts[i];
        if (s && s->type == NODE_USE && s->as.use_stmt.is_file &&
            s->as.use_stmt.name && s->as.use_stmt.path &&
            strcmp(s->as.use_stmt.name, chain[0]) == 0) {
            use_node = s;
            break;
        }
    }

    if (use_node) {
        /* Cross-file: resolve chain[1:] against the module's AST */
        if (chain_len < 2) return 0;
        char *src;
        FigNode *mod_prog = load_file_module(use_node, cur_path, &src);
        if (!mod_prog) return 0;
        FigNode *node = resolve_dot_chain(mod_prog, chain + 1, chain_len - 1);
        int ok = emit_resolved_completions(mod_prog, node, prefix, b, first);
        fig_node_free(mod_prog);
        free(src);
        return ok;
    }

    /* Local: resolve full chain against current program */
    FigNode *node = resolve_dot_chain(program, chain, chain_len);
    if (emit_resolved_completions(program, node, prefix, b, first))
        return 1;

    /* Cross-file fallback: if the variable's init is a method call
    ** (e.g. let x = lib.create()), load the module and resolve through
    ** the function's return value. */
    if (chain_len >= 1 && cur_path) {
        for (int i = 0; i < program->as.program.count; i++) {
            FigNode *s = program->as.program.stmts[i];
            if (!s || s->type != NODE_LET || !s->as.let.name ||
                strcmp(s->as.let.name, chain[0]) != 0 || !s->as.let.init)
                continue;
            FigNode *init = s->as.let.init;
            if (init->type != NODE_METHOD_CALL ||
                !init->as.method_call.object ||
                init->as.method_call.object->type != NODE_IDENT ||
                !init->as.method_call.name)
                break;
            const char *mod_alias = init->as.method_call.object->as.name;
            const char *fn_name = init->as.method_call.name;
            char *ext_src = NULL;
            LspCheckResult ext_lr = {0};
            FigNode *ext_prog = load_use_module_checked(
                program, mod_alias, cur_path, &ext_src, &ext_lr);
            if (!ext_prog) break;
            /* Resolve the function's return value in the external module */
            FigNode *resolved = NULL;
            /* Try direct struct constructor */
            FigNode *sd = find_struct_decl(ext_prog, fn_name);
            if (!sd) {
                /* Try fn → return value */
                resolved = find_fn_return_object(ext_prog, fn_name, 4);
                if (!resolved) {
                    /* Try checker: fn returning struct instance */
                    const LspSymbol *sym = lsp_sym_find(&ext_lr, fn_name);
                    if (sym && sym->return_type == TYPE_INSTANCE &&
                        sym->return_struct_name)
                        sd = find_struct_decl(ext_prog,
                                              sym->return_struct_name);
                }
            }
            /* Navigate remaining chain keys */
            FigNode *current = resolved;
            if (sd && !current) {
                /* For struct without traceable return, can only complete
                ** first level (chain_len == 1 handled by collect_dot_user) */
                if (chain_len == 1) {
                    emit_struct_members(sd, prefix, b, first);
                    fig_node_free(ext_prog);
                    fig_lsp_result_free(&ext_lr);
                    free(ext_src);
                    return 1;
                }
            }
            if (current) {
                for (int k = 1; k < chain_len; k++) {
                    FigNode *next = object_lookup_key(current, chain[k]);
                    if (!next)
                        next = struct_field_value(ext_prog, current, chain[k]);
                    if (!next) { current = NULL; break; }
                    current = next;
                    if (current->type == NODE_CALL && current->as.call.name) {
                        if (!find_struct_decl(ext_prog, current->as.call.name)) {
                            FigNode *ret = find_fn_return_object(ext_prog,
                                current->as.call.name, 4);
                            if (ret) current = ret;
                        }
                    }
                }
                if (current &&
                    emit_resolved_completions(ext_prog, current, prefix,
                                              b, first)) {
                    fig_node_free(ext_prog);
                    fig_lsp_result_free(&ext_lr);
                    free(ext_src);
                    return 1;
                }
            }
            fig_node_free(ext_prog);
            fig_lsp_result_free(&ext_lr);
            free(ext_src);
            break;
        }
    }
    return 0;
}

static void handle_completion(const char *msg, int id) {
    const char *params = json_find_key(msg, "params");
    const char *td = json_find_key(params, "textDocument");
    char *uri = json_get_string(td, "uri");
    const char *pos = json_find_key(params, "position");
    int line = json_get_int(pos, "line");
    int col = json_get_int(pos, "character");

    Doc *doc = uri ? doc_find(uri) : NULL;
    if (!doc || !doc->content) {
        lsp_respond(id, "{\"isIncomplete\":false,\"items\":[]}");
        free(uri);
        return;
    }

    char prefix[128], module[128], submodule[128];
    get_context(doc->content, line, col,
                prefix, sizeof(prefix), module, sizeof(module),
                submodule, sizeof(submodule));

    /* Parse the current document to extract user-defined symbols */
    FigParser parser;
    FigNode *program = fig_parse(doc->content, uri_to_path(uri), &parser);

    /* Run checker to get type information */
    LspCheckResult lr = {0};
    if (program)
        lr = fig_check_lsp(program, doc->content, uri_to_path(uri));

    Buf b;
    buf_init(&b);
    buf_cat(&b, "{\"isIncomplete\":false,\"items\":[");
    int first = 1;

    /* ---- Unified access chain resolution (dot + bracket, any depth) ---- */
    if (program) {
        int resolved = try_chain_completion(program, doc->content, line, col,
                                            uri_to_path(uri), prefix,
                                            &b, &first);
        if (resolved) {
            fig_lsp_result_free(&lr);
            fig_node_free(program);
            buf_cat(&b, "]}");
            lsp_respond(id, b.data);
            buf_free(&b);
            free(uri);
            return;
        }
    }

    /* If triggered by " but not resolved above, suppress completions
    ** to avoid noise when typing regular strings */
    {
        const char *lp = doc->content;
        for (int i = 0; i < line && *lp; i++) {
            while (*lp && *lp != '\n') lp++;
            if (*lp) lp++;
        }
        int ll = 0;
        while (lp[ll] && lp[ll] != '\n') ll++;
        int c = col;
        if (c > ll) c = ll;
        if (c > 0 && lp[c-1] == '"' &&
            !is_use_context(doc->content, line)) {
            fig_lsp_result_free(&lr);
            fig_node_free(program);
            buf_cat(&b, "]}");
            lsp_respond(id, b.data);
            buf_free(&b);
            free(uri);
            return;
        }
    }

    /* Use context: complete module names */
    if (is_use_context(doc->content, line)) {
        /* Navigate to the line to check if we're in string context */
        const char *lp = doc->content;
        for (int li = 0; li < line && *lp; li++) {
            while (*lp && *lp != '\n') lp++;
            if (*lp) lp++;
        }
        const char *line_start = lp;
        while (*lp == ' ' || *lp == '\t') lp++;
        lp += 4; /* skip "use " */

        if (*lp == '"') {
            /* Third-party string context: offer registry packages */
            int quote_col = (int)(lp + 1 - line_start);
            int typed_len = col - quote_col;
            if (typed_len < 0) typed_len = 0;
            char typed[256];
            if (typed_len >= (int)sizeof(typed))
                typed_len = (int)sizeof(typed) - 1;
            memcpy(typed, line_start + quote_col, typed_len);
            typed[typed_len] = '\0';

            static FigRegistry lsp_reg;
            static int lsp_reg_loaded = 0;
            if (!lsp_reg_loaded) {
                if (fig_registry_load(&lsp_reg) == 0)
                    lsp_reg_loaded = 1;
            }
            if (lsp_reg_loaded) {
                for (int i = 0; i < lsp_reg.count; i++) {
                    if (typed[0] &&
                        strncmp(lsp_reg.entries[i].key, typed,
                                strlen(typed)) != 0)
                        continue;
                    if (!first) buf_cat(&b, ",");
                    first = 0;
                    buf_printf(&b,
                        "{\"label\":\"%s\",\"kind\":9,"
                        "\"textEdit\":{\"range\":{\"start\":"
                        "{\"line\":%d,\"character\":%d},"
                        "\"end\":{\"line\":%d,\"character\":%d}},"
                        "\"newText\":\"%s\"}}",
                        lsp_reg.entries[i].key,
                        line, quote_col, line, col,
                        lsp_reg.entries[i].key);
                }
            }
        } else {
            /* Builtin module context */
            int mod_count;
            const char *const *modules = fig_get_valid_modules(&mod_count);
            for (int i = 0; i < mod_count; i++) {
                if (prefix[0] &&
                    strncmp(modules[i], prefix, strlen(prefix)) != 0)
                    continue;
                if (!first) buf_cat(&b, ",");
                first = 0;
                buf_printf(&b, "{\"label\":\"%s\",\"kind\":9}", modules[i]);
            }
        }
    }
    /* Module.function context */
    else if (module[0]) {
        /* Only complete builtin module members if the module is imported */
        int is_builtin_mod = 0;
        {
            int mod_count;
            const char *const *modules = fig_get_valid_modules(&mod_count);
            for (int i = 0; i < mod_count; i++) {
                if (strcmp(modules[i], module) == 0) { is_builtin_mod = 1; break; }
            }
        }
        if (is_builtin_mod && !is_module_imported(program, module)) {
            /* Builtin module not imported — skip builtin completions,
               but still try user dot completions below */
        } else if (is_builtin_mod) {
        int fn_count;
        const ModFnSignature *sigs = fig_get_mod_fn_sigs(&fn_count);
        for (int i = 0; i < fn_count; i++) {
            if (strcmp(sigs[i].module, module) != 0) continue;
            if (prefix[0] && strncmp(sigs[i].name, prefix, strlen(prefix)) != 0)
                continue;
            if (!first) buf_cat(&b, ",");
            first = 0;

            const char *p = sigs[i].params && sigs[i].params[0]
                            ? sigs[i].params : "";
            char detail[256];
            snprintf(detail, sizeof(detail), "%s.%s(%s) -> %s",
                     sigs[i].module, sigs[i].name, p,
                     fig_type_name(sigs[i].return_type));

            buf_cat(&b, "{\"label\":\"");
            buf_cat(&b, sigs[i].name);
            buf_cat(&b, "\",\"kind\":3,\"detail\":");
            buf_json_string(&b, detail);
            if (sigs[i].doc && sigs[i].doc[0]) {
                buf_cat(&b, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
                buf_json_string(&b, sigs[i].doc);
                buf_cat(&b, "}");
            }
            buf_cat(&b, "}");
        }

        /* Module properties */
        int prop_count;
        const ModProperty *props = fig_get_mod_properties(&prop_count);
        for (int i = 0; i < prop_count; i++) {
            if (strcmp(props[i].module, module) != 0) continue;
            if (prefix[0] && strncmp(props[i].name, prefix, strlen(prefix)) != 0)
                continue;
            if (!first) buf_cat(&b, ",");
            first = 0;
            buf_printf(&b, "{\"label\":\"%s\",\"kind\":10,\"detail\":\"%s.%s: %s\"}",
                       props[i].name, props[i].module, props[i].name,
                       fig_type_name(props[i].type));
        }

        } /* end builtin module completions */

        /* Submodule.Type.member or user dot completions */
        if (submodule[0] && program) {
            FigNode *use_node = NULL;
            for (int i = 0; i < program->as.program.count; i++) {
                FigNode *s = program->as.program.stmts[i];
                if (s && s->type == NODE_USE && s->as.use_stmt.is_file &&
                    s->as.use_stmt.name && s->as.use_stmt.path &&
                    strcmp(s->as.use_stmt.name, submodule) == 0) {
                    use_node = s;
                    break;
                }
            }
            if (use_node) {
                char *mod_src = NULL;
                LspCheckResult mod_lr = {0};
                FigNode *mod_prog = load_use_module_checked(
                    program, submodule, uri_to_path(uri), &mod_src, &mod_lr);
                if (mod_prog) {
                    collect_dot_user(mod_prog, module, prefix, &b, &first, &mod_lr,
                                     program, uri_to_path(uri), line + 1);
                    fig_node_free(mod_prog);
                }
                fig_lsp_result_free(&mod_lr);
                free(mod_src);
            }
        } else if (program) {
            collect_dot_user(program, module, prefix, &b, &first, &lr,
                             program, uri_to_path(uri), line + 1);
            collect_file_module_exports(program, module, prefix,
                                        uri_to_path(uri), &b, &first);
            collect_third_party_exports(program, module, prefix,
                                        &b, &first);
        }
    }
    /* General context: keywords + builtins + module names */
    else {
        /* Keywords */
        for (int i = 0; fig_keywords[i]; i++) {
            if (prefix[0] && strncmp(fig_keywords[i], prefix, strlen(prefix)) != 0)
                continue;
            if (!first) buf_cat(&b, ",");
            first = 0;
            buf_printf(&b, "{\"label\":\"%s\",\"kind\":14}", fig_keywords[i]);
        }

        /* Builtins */
        int bi_count;
        const FnSignature *bis = fig_get_builtin_sigs(&bi_count);
        for (int i = 0; i < bi_count; i++) {
            if (prefix[0] && strncmp(bis[i].name, prefix, strlen(prefix)) != 0)
                continue;
            if (!first) buf_cat(&b, ",");
            first = 0;

            const char *p = bis[i].params && bis[i].params[0]
                            ? bis[i].params : "";
            char detail[256];
            snprintf(detail, sizeof(detail), "%s(%s) -> %s",
                     bis[i].name, p,
                     fig_type_name(bis[i].return_type));

            buf_cat(&b, "{\"label\":\"");
            buf_cat(&b, bis[i].name);
            buf_cat(&b, "\",\"kind\":3,\"detail\":");
            buf_json_string(&b, detail);
            if (bis[i].doc && bis[i].doc[0]) {
                buf_cat(&b, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
                buf_json_string(&b, bis[i].doc);
                buf_cat(&b, "}");
            }
            buf_cat(&b, "}");
        }

        /* User-defined symbols */
        if (program)
            collect_user_completions(program, &b, &first, prefix);

        /* Imported builtin modules as identifiers */
        if (program) {
            int mod_count;
            const char *const *modules = fig_get_valid_modules(&mod_count);
            for (int i = 0; i < mod_count; i++) {
                if (!is_module_imported(program, modules[i])) continue;
                if (prefix[0] &&
                    strncmp(modules[i], prefix, strlen(prefix)) != 0)
                    continue;
                if (!first) buf_cat(&b, ",");
                first = 0;
                buf_printf(&b, "{\"label\":\"%s\",\"kind\":9}", modules[i]);
            }
        }
    }

    fig_lsp_result_free(&lr);
    fig_node_free(program);
    buf_cat(&b, "]}");
    lsp_respond(id, b.data);
    buf_free(&b);
    free(uri);
}

/* ================================================================
**  Hover Handler
** ================================================================ */

/* Get the full word under cursor plus optional module prefix */
static void get_word_under_cursor(const char *text, int line, int col,
                                   char *word, int word_sz,
                                   char *module, int module_sz,
                                   char *submodule, int submodule_sz) {
    word[0] = '\0';
    module[0] = '\0';
    submodule[0] = '\0';

    const char *p = text;
    for (int i = 0; i < line && *p; i++) {
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }

    int line_len = 0;
    while (p[line_len] && p[line_len] != '\n') line_len++;
    if (col > line_len) col = line_len;

    int start = col, end = col;
    while (start > 0 && (isalnum((unsigned char)p[start-1]) || p[start-1] == '_'))
        start--;
    while (end < line_len && (isalnum((unsigned char)p[end]) || p[end] == '_'))
        end++;

    int wlen = end - start;
    if (wlen <= 0 || wlen >= word_sz) return;
    memcpy(word, p + start, wlen);
    word[wlen] = '\0';

    /* Check for module prefix (also skip [...] bracket access) */
    if (start > 0 && p[start-1] == '.') {
        int ms = start - 1;
        /* Skip balanced [...] between dot and identifier */
        while (ms > 0 && p[ms-1] == ']') {
            int depth = 1;
            ms -= 2; /* skip past ']' */
            while (ms >= 0 && depth > 0) {
                if (p[ms] == ']') depth++;
                else if (p[ms] == '[') depth--;
                ms--;
            }
            if (ms >= 0 && p[ms] == '.') ms--; /* skip chained dot */
        }
        while (ms > 0 && (isalnum((unsigned char)p[ms-1]) || p[ms-1] == '_'))
            ms--;
        int mlen = start - 1 - ms;
        /* Trim: if mlen includes brackets, recalculate to just the ident */
        {
            int ie = ms;
            while (ie < start - 1 && (isalnum((unsigned char)p[ie]) ||
                                       p[ie] == '_'))
                ie++;
            mlen = ie - ms;
        }
        if (mlen > 0 && mlen < module_sz) {
            memcpy(module, p + ms, mlen);
            module[mlen] = '\0';

            /* Check for submodule prefix */
            if (ms > 0 && p[ms-1] == '.') {
                int ss = ms - 1;
                /* Skip balanced [...] for submodule too */
                while (ss > 0 && p[ss-1] == ']') {
                    int depth = 1;
                    ss -= 2;
                    while (ss >= 0 && depth > 0) {
                        if (p[ss] == ']') depth++;
                        else if (p[ss] == '[') depth--;
                        ss--;
                    }
                }
                while (ss > 0 && (isalnum((unsigned char)p[ss-1]) ||
                                   p[ss-1] == '_'))
                    ss--;
                int slen = ms - 1 - ss;
                {
                    int ie = ss;
                    while (ie < ms - 1 && (isalnum((unsigned char)p[ie]) ||
                                            p[ie] == '_'))
                        ie++;
                    slen = ie - ss;
                }
                if (slen > 0 && slen < submodule_sz) {
                    memcpy(submodule, p + ss, slen);
                    submodule[slen] = '\0';
                }
            }
        }
    }
}

/* Find an LspSymbol by name */
static const LspSymbol *lsp_sym_find(const LspCheckResult *lr,
                                      const char *name) {
    if (!lr || !name) return NULL;
    for (int i = 0; i < lr->symbol_count; i++) {
        if (strcmp(lr->symbols[i].name, name) == 0)
            return &lr->symbols[i];
    }
    return NULL;
}

/* Build a hover string for a user function node into a Buf */
static void hover_fn(FigNode *fn, Buf *hb, const LspCheckResult *lr) {
    int is_async = (fn->type == NODE_ASYNC_FN);

    /* --- Signature line --- */
    buf_cat(hb, "```fig\n");
    if (is_async) buf_cat(hb, "async ");
    buf_cat(hb, "fn ");
    if (fn->as.fn.name) buf_cat(hb, fn->as.fn.name);
    buf_cat(hb, "(");
    for (int i = 0; i < fn->as.fn.param_count; i++) {
        if (i > 0) buf_cat(hb, ", ");
        if (fn->as.fn.has_rest && i == fn->as.fn.param_count - 1)
            buf_cat(hb, "...");
        buf_cat(hb, fn->as.fn.params[i]);
        if (fn->as.fn.optional && fn->as.fn.optional[i])
            buf_cat(hb, "?");
    }
    buf_cat(hb, ")");

    /* Find @return type in docstring to annotate signature */
    const char *ret_type = NULL;
    int ret_type_len = 0;
    char inferred_ret_buf[64];
    if (fn->as.fn.docstring) {
        const char *r = fn->as.fn.docstring;
        while ((r = strstr(r, "@return")) != NULL) {
            const char *s = r + 7;
            while (*s == ' ') s++;
            const char *e = s;
            while (*e && *e != '\n') e++;
            /* trim trailing spaces */
            while (e > s && e[-1] == ' ') e--;
            if (e > s) {
                ret_type = s;
                ret_type_len = (int)(e - s);
            }
            break;
        }
    }
    /* Use checker's return type if no @return docstring */
    if (!ret_type && lr && fn->as.fn.name) {
        const LspSymbol *sym = lsp_sym_find(lr, fn->as.fn.name);
        if (sym && sym->return_type != TYPE_UNKNOWN) {
            const char *tname;
            if (sym->return_type == TYPE_INSTANCE && sym->return_struct_name)
                tname = sym->return_struct_name;
            else
                tname = fig_type_name(sym->return_type);
            snprintf(inferred_ret_buf, sizeof(inferred_ret_buf), "%s", tname);
            ret_type = inferred_ret_buf;
            ret_type_len = (int)strlen(inferred_ret_buf);
        }
    }
    if (ret_type) {
        buf_cat(hb, " -> ");
        buf_printf(hb, "%.*s", ret_type_len, ret_type);
    }

    buf_cat(hb, "\n```");

    /* --- Docstring body --- */
    if (fn->as.fn.docstring) {
        buf_cat(hb, "\n\n---\n\n");

        /* Split docstring into lines and format each */
        const char *p = fn->as.fn.docstring;
        int has_desc = 0;
        int has_params = 0;

        /* First pass: collect description lines (non-tag lines) */
        const char *q = p;
        while (*q) {
            const char *le = q;
            while (*le && *le != '\n') le++;
            int ll = (int)(le - q);

            if (strncmp(q, "@param", 6) != 0 &&
                strncmp(q, "@return", 7) != 0) {
                /* description line */
                if (ll > 0) {
                    buf_printf(hb, "%.*s\n", ll, q);
                    has_desc = 1;
                }
            }
            q = (*le == '\n') ? le + 1 : le;
        }

        /* @param lines */
        q = p;
        while (*q) {
            const char *le = q;
            while (*le && *le != '\n') le++;

            if (strncmp(q, "@param", 6) == 0) {
                if (!has_params) {
                    if (has_desc) buf_cat(hb, "\n");
                    buf_cat(hb, "**Parameters:**\n\n");
                    has_params = 1;
                }
                /* parse: @param name type [desc] */
                const char *s = q + 6;
                while (*s == ' ') s++;
                const char *nstart = s;
                while (*s && *s != ' ' && *s != '\n') s++;
                int nlen = (int)(s - nstart);
                while (*s == ' ') s++;
                int tlen = (int)(le - s);
                /* trim trailing spaces from type/desc */
                while (tlen > 0 && s[tlen - 1] == ' ') tlen--;

                buf_printf(hb, "- `%.*s`", nlen, nstart);
                if (tlen > 0)
                    buf_printf(hb, " — `%.*s`", tlen, s);
                buf_cat(hb, "\n");
            }
            q = (*le == '\n') ? le + 1 : le;
        }

        /* @return line */
        if (ret_type) {
            buf_cat(hb, "\n**Returns:** `");
            buf_printf(hb, "%.*s", ret_type_len, ret_type);
            buf_cat(hb, "`\n");
        }
    }
}

/* Build a hover string for a user struct */
static void hover_struct(FigNode *sd, Buf *hb) {
    /* Find init method to get constructor signature + docstring */
    FigNode *init_fn = NULL;
    for (int i = 0; i < sd->as.struct_decl.method_count; i++) {
        FigNode *m = sd->as.struct_decl.methods[i];
        if (m && m->type == NODE_FN_DECL && m->as.fn.name &&
            strcmp(m->as.fn.name, "init") == 0) {
            init_fn = m;
            break;
        }
    }

    /* Signature: struct Name(init params) or struct Name { fields, methods } */
    buf_cat(hb, "```fig\nstruct ");
    buf_cat(hb, sd->as.struct_decl.name);
    if (init_fn) {
        buf_cat(hb, "(");
        for (int j = 0; j < init_fn->as.fn.param_count; j++) {
            if (j > 0) buf_cat(hb, ", ");
            buf_cat(hb, init_fn->as.fn.params[j]);
        }
        buf_cat(hb, ")");
    }
    buf_cat(hb, " {\n");
    for (int i = 0; i < sd->as.struct_decl.field_count; i++) {
        buf_cat(hb, "    ");
        buf_cat(hb, sd->as.struct_decl.field_names[i]);
        buf_cat(hb, "\n");
    }
    for (int i = 0; i < sd->as.struct_decl.method_count; i++) {
        FigNode *m = sd->as.struct_decl.methods[i];
        if (!m || m->type != NODE_FN_DECL || !m->as.fn.name) continue;
        if (strcmp(m->as.fn.name, "init") == 0) continue; /* hide init */
        buf_cat(hb, "    fn ");
        buf_cat(hb, m->as.fn.name);
        buf_cat(hb, "(");
        for (int j = 0; j < m->as.fn.param_count; j++) {
            if (j > 0) buf_cat(hb, ", ");
            buf_cat(hb, m->as.fn.params[j]);
        }
        buf_cat(hb, ")\n");
    }
    buf_cat(hb, "}\n```");

    /* Append init docstring as struct documentation */
    if (init_fn && init_fn->as.fn.docstring) {
        const char *p = init_fn->as.fn.docstring;
        int has_body = 0;
        while (*p) {
            const char *eol = strchr(p, '\n');
            int llen = eol ? (int)(eol - p) : (int)strlen(p);
            if (llen > 0) {
                if (!has_body) { buf_cat(hb, "\n\n"); has_body = 1; }
                else buf_cat(hb, "\n\n");
                buf_printf(hb, "%.*s", llen, p);
            }
            if (!eol) break;
            p = eol + 1;
        }
    }
}

/* Build a hover string for a user enum */
static void hover_enum(FigNode *ed, Buf *hb) {
    buf_cat(hb, "```fig\nenum ");
    buf_cat(hb, ed->as.enum_decl.name);
    buf_cat(hb, " {\n");
    for (int i = 0; i < ed->as.enum_decl.variant_count; i++) {
        buf_cat(hb, "    ");
        buf_cat(hb, ed->as.enum_decl.variant_names[i]);
        if (i < ed->as.enum_decl.variant_count - 1) buf_cat(hb, ",");
        buf_cat(hb, "\n");
    }
    buf_cat(hb, "}\n```");
}

/* Find an object literal property value by key.
** Walks into the init of a LET that holds an OBJECT_LIT. */
static FigNode *find_obj_prop(FigNode *obj, const char *key) {
    if (!obj || obj->type != NODE_OBJECT_LIT) return NULL;
    for (int i = 0; i < obj->as.object.count; i++) {
        if (obj->as.object.keys[i] &&
            strcmp(obj->as.object.keys[i], key) == 0)
            return obj->as.object.values[i];
    }
    return NULL;
}

/* Build a hover string for a variable (let) */
static const char *infer_init_type(FigNode *init) {
    if (!init) return NULL;
    switch (init->type) {
        case NODE_INT_LIT:    return "int";
        case NODE_FLOAT_LIT:  return "float";
        case NODE_STRING_LIT: return "string";
        case NODE_BOOL_LIT:   return "bool";
        case NODE_NULL_LIT:   return "null";
        case NODE_LIST_LIT:
        case NODE_LIST_COMP:  return "list";
        case NODE_OBJECT_LIT: return "object";
        case NODE_FSTRING:    return "string";
        case NODE_UNARY:      return infer_init_type(init->as.unary.operand);
        case NODE_CALL:
            return init->as.call.name;
        case NODE_BINARY: {
            FigTokenType op = init->as.binary.op;
            if (op == TK_EQEQ || op == TK_NEQ || op == TK_GT ||
                op == TK_LT  || op == TK_GE  || op == TK_LE ||
                op == TK_AND || op == TK_OR)
                return "bool";
            if (op == TK_SLASH)
                return "float";
            const char *lt = infer_init_type(init->as.binary.left);
            const char *rt = infer_init_type(init->as.binary.right);
            if ((lt && strcmp(lt, "float") == 0) ||
                (rt && strcmp(rt, "float") == 0))
                return "float";
            if (lt && rt) return "int";
            return NULL;
        }
        default: return NULL;
    }
}

static void hover_var(FigNode *let, Buf *hb,
                      FigNode **stmts, int stmt_count,
                      const LspCheckResult *lr,
                      FigNode *program, const char *cur_path) {
    buf_cat(hb, "```fig\nlet ");
    buf_cat(hb, let->as.let.name);

    /* Check for @type annotation in docstring first */
    const char *t = NULL;
    char type_buf[128];
    if (let->as.let.docstring) {
        const char *r = strstr(let->as.let.docstring, "@type");
        if (r) {
            const char *s = r + 5;
            while (*s == ' ') s++;
            const char *te = s;
            while (*te && *te != '\n') te++;
            while (te > s && te[-1] == ' ') te--;
            if (te > s) {
                int len = (int)(te - s);
                if (len >= (int)sizeof(type_buf)) len = (int)sizeof(type_buf) - 1;
                memcpy(type_buf, s, len);
                type_buf[len] = '\0';
                t = type_buf;
            }
        }
    }

    /* Use checker type info if available */
    if (!t && lr) {
        const LspSymbol *sym = lsp_sym_find(lr, let->as.let.name);
        if (sym && sym->type != TYPE_UNKNOWN) {
            if (sym->type == TYPE_INSTANCE && sym->return_struct_name) {
                t = sym->return_struct_name;
            } else if (sym->type == TYPE_FUNCTION) {
                /* Var holding a function — check if it's actually a call result */
                /* Fall through to infer_init_type */
            } else if (sym->type == TYPE_INSTANCE) {
                /* Instance without struct name — fall through to cross-file
                   resolution which can determine the actual struct name */
            } else {
                t = fig_type_name(sym->type);
            }
        }
    }

    /* Otherwise infer from initializer */
    if (!t) {
        if (let->as.let.init && let->as.let.init->type == NODE_CALL && lr) {
            /* Use checker's return type for the called function */
            const LspSymbol *fn_sym = lsp_sym_find(lr,
                let->as.let.init->as.call.name);
            if (fn_sym && fn_sym->kind == SYM_FN) {
                if (fn_sym->return_type == TYPE_INSTANCE &&
                    fn_sym->return_struct_name)
                    t = fn_sym->return_struct_name;
                else if (fn_sym->return_type != TYPE_UNKNOWN)
                    t = fig_type_name(fn_sym->return_type);
            } else if (fn_sym && fn_sym->kind == SYM_STRUCT) {
                t = fn_sym->name;
            }
            /* Trace return: fn returning a builtin module object */
            if (!t) {
                FigNode *ret = find_fn_return_object(program,
                    let->as.let.init->as.call.name, 4);
                if (ret && ret->type == NODE_METHOD_CALL &&
                    ret->as.method_call.object &&
                    ret->as.method_call.object->type == NODE_IDENT &&
                    ret->as.method_call.name) {
                    int obj_count;
                    const ModObjMethod *objs = fig_get_mod_obj_methods(&obj_count);
                    for (int i = 0; i < obj_count; i++) {
                        if (strcmp(objs[i].module,
                                  ret->as.method_call.object->as.name) == 0 &&
                            strcmp(objs[i].function,
                                  ret->as.method_call.name) == 0) {
                            static char ret_mod_buf[256];
                            snprintf(ret_mod_buf, sizeof(ret_mod_buf),
                                     "%s.%s",
                                     ret->as.method_call.object->as.name,
                                     ret->as.method_call.name);
                            t = ret_mod_buf;
                            break;
                        }
                    }
                }
            }
        }
        /* Cross-file method call: let p = lib.func() */
        if (!t && let->as.let.init &&
            let->as.let.init->type == NODE_METHOD_CALL &&
            let->as.let.init->as.method_call.object &&
            let->as.let.init->as.method_call.object->type == NODE_IDENT &&
            let->as.let.init->as.method_call.name && program) {
            const char *mod_alias = let->as.let.init->as.method_call.object->as.name;
            const char *fn_name = let->as.let.init->as.method_call.name;
            char *ext_src = NULL;
            FigNode *ext_prog = NULL;
            LspCheckResult ext_lr = {0};
            ext_prog = load_use_module_checked(
                program, mod_alias, cur_path, &ext_src, &ext_lr);
            if (ext_prog) {
                /* Direct struct constructor: fn name == struct name */
                const char *sn = fn_name;
                if (!find_struct_decl(ext_prog, sn)) {
                    /* Check checker return type */
                    const LspSymbol *fn_sym = lsp_sym_find(&ext_lr, fn_name);
                    if (fn_sym && fn_sym->return_type == TYPE_INSTANCE &&
                        fn_sym->return_struct_name)
                        sn = fn_sym->return_struct_name;
                    else
                        sn = NULL;
                }
                if (sn)
                    t = sn;
                else {
                    /* Try object return */
                    FigNode *ret = find_fn_return_object(ext_prog, fn_name, 4);
                    if (ret && ret->type == NODE_OBJECT_LIT)
                        t = "object";
                }
                free(ext_src);
                fig_node_free(ext_prog);
            }
        }
        /* Builtin module method call: let x = mod.fn() */
        if (!t && let->as.let.init &&
            let->as.let.init->type == NODE_METHOD_CALL &&
            let->as.let.init->as.method_call.object &&
            let->as.let.init->as.method_call.object->type == NODE_IDENT &&
            let->as.let.init->as.method_call.name) {
            const char *mod_alias = let->as.let.init->as.method_call.object->as.name;
            const char *fn_name = let->as.let.init->as.method_call.name;
            int obj_count;
            const ModObjMethod *objs = fig_get_mod_obj_methods(&obj_count);
            for (int i = 0; i < obj_count; i++) {
                if (strcmp(objs[i].module, mod_alias) == 0 &&
                    strcmp(objs[i].function, fn_name) == 0) {
                    /* Found — build type as "module.function" */
                    static char mod_type_buf[256];
                    snprintf(mod_type_buf, sizeof(mod_type_buf),
                             "%s.%s", mod_alias, fn_name);
                    t = mod_type_buf;
                    break;
                }
            }
        }
        /* User object method: let x = obj.fn() */
        if (!t && let->as.let.init &&
            let->as.let.init->type == NODE_METHOD_CALL &&
            let->as.let.init->as.method_call.object &&
            let->as.let.init->as.method_call.object->type == NODE_IDENT &&
            let->as.let.init->as.method_call.name && program) {
            FigNode *ret = resolve_obj_method_return(
                program, NULL,
                let->as.let.init->as.method_call.object->as.name,
                let->as.let.init->as.method_call.name);
            if (ret && ret->type == NODE_METHOD_CALL &&
                ret->as.method_call.object &&
                ret->as.method_call.object->type == NODE_IDENT &&
                ret->as.method_call.name) {
                int obj_count;
                const ModObjMethod *objs = fig_get_mod_obj_methods(&obj_count);
                for (int i = 0; i < obj_count; i++) {
                    if (strcmp(objs[i].module,
                              ret->as.method_call.object->as.name) == 0 &&
                        strcmp(objs[i].function,
                              ret->as.method_call.name) == 0) {
                        static char obj_ret_buf[256];
                        snprintf(obj_ret_buf, sizeof(obj_ret_buf),
                                 "%s.%s",
                                 ret->as.method_call.object->as.name,
                                 ret->as.method_call.name);
                        t = obj_ret_buf;
                        break;
                    }
                }
            }
            if (!t && ret && ret->type == NODE_OBJECT_LIT)
                t = "object";
            if (!t && ret && ret->type == NODE_CALL && ret->as.call.name) {
                FigNode *rsd = find_struct_decl(program, ret->as.call.name);
                if (rsd) t = ret->as.call.name;
            }
        }
        if (!t)
            t = let->as.let.init ? infer_init_type(let->as.let.init) : NULL;
    }
    /* If no init, look for the first assignment to this variable */
    if (!t && stmts) {
        int found_decl = 0;
        for (int i = 0; i < stmt_count; i++) {
            FigNode *s = stmts[i];
            if (!s) continue;
            if (s == let) { found_decl = 1; continue; }
            if (found_decl && s->type == NODE_ASSIGN &&
                s->as.assign.name &&
                strcmp(s->as.assign.name, let->as.let.name) == 0) {
                t = infer_init_type(s->as.assign.value);
                break;
            }
        }
        if (!t) t = "null";
    }
    if (t) {
        buf_cat(hb, ": ");
        buf_cat(hb, t);
    }
    buf_cat(hb, "\n```");

    /* Docstring body (lines not starting with @type) */
    if (let->as.let.docstring) {
        const char *p = let->as.let.docstring;
        int has_body = 0;
        while (*p) {
            const char *eol = strchr(p, '\n');
            int llen = eol ? (int)(eol - p) : (int)strlen(p);
            const char *q = p;
            while (*q == ' ') q++;
            if (strncmp(q, "@type", 5) != 0) {
                if (llen > 0) {
                    if (!has_body) { buf_cat(hb, "\n\n"); has_body = 1; }
                    else buf_cat(hb, "\n\n");
                    buf_printf(hb, "%.*s", llen, p);
                }
            }
            if (!eol) break;
            p = eol + 1;
        }
    }
}

static void handle_signature_help(const char *msg, int id) {
    const char *params = json_find_key(msg, "params");
    const char *td = json_find_key(params, "textDocument");
    char *uri = json_get_string(td, "uri");
    const char *pos_obj = json_find_key(params, "position");
    int line = json_get_int(pos_obj, "line");
    int col  = json_get_int(pos_obj, "character");

    Doc *doc = uri ? doc_find(uri) : NULL;
    if (!doc || !doc->content) {
        lsp_respond(id, "null");
        free(uri);
        return;
    }

    /* Navigate to the current line */
    const char *text = doc->content;
    const char *lp = text;
    for (int i = 0; i < line && *lp; i++) {
        while (*lp && *lp != '\n') lp++;
        if (*lp) lp++;
    }
    int line_len = 0;
    while (lp[line_len] && lp[line_len] != '\n') line_len++;
    if (col > line_len) col = line_len;

    /* Walk backward from cursor to find the unmatched '(' */
    int depth = 0;
    int paren_pos = -1;
    int active_param = 0;
    for (int i = col - 1; i >= 0; i--) {
        char c = lp[i];
        if (c == ')') depth++;
        else if (c == '(') {
            if (depth == 0) { paren_pos = i; break; }
            depth--;
        } else if (c == ',' && depth == 0) {
            active_param++;
        }
    }

    if (paren_pos < 0) {
        lsp_respond(id, "null");
        free(uri);
        return;
    }

    /* Extract the function name (and optional module) before '(' */
    int name_end = paren_pos;
    int name_start = name_end;
    while (name_start > 0 && (isalnum((unsigned char)lp[name_start - 1]) ||
                               lp[name_start - 1] == '_'))
        name_start--;

    char fn_name[128] = "";
    char mod_name[128] = "";
    int nlen = name_end - name_start;
    if (nlen <= 0 || nlen >= (int)sizeof(fn_name)) {
        lsp_respond(id, "null");
        free(uri);
        return;
    }
    memcpy(fn_name, lp + name_start, nlen);
    fn_name[nlen] = '\0';

    /* Check for module prefix: module.fn( */
    if (name_start > 0 && lp[name_start - 1] == '.') {
        int ms = name_start - 1;
        while (ms > 0 && (isalnum((unsigned char)lp[ms - 1]) ||
                           lp[ms - 1] == '_'))
            ms--;
        int mlen = name_start - 1 - ms;
        if (mlen > 0 && mlen < (int)sizeof(mod_name)) {
            memcpy(mod_name, lp + ms, mlen);
            mod_name[mlen] = '\0';
        }
    }

    /* Look up the function signature */
    const char *sig_params = NULL;
    const char *sig_doc = NULL;
    const char *sig_ret = NULL;

    if (mod_name[0]) {
        int fn_count;
        const ModFnSignature *sigs = fig_get_mod_fn_sigs(&fn_count);
        for (int i = 0; i < fn_count; i++) {
            if (strcmp(sigs[i].module, mod_name) == 0 &&
                strcmp(sigs[i].name, fn_name) == 0) {
                sig_params = sigs[i].params;
                sig_doc = sigs[i].doc;
                sig_ret = fig_type_name(sigs[i].return_type);
                break;
            }
        }
    } else {
        int fn_count;
        const FnSignature *sigs = fig_get_builtin_sigs(&fn_count);
        for (int i = 0; i < fn_count; i++) {
            if (strcmp(sigs[i].name, fn_name) == 0) {
                sig_params = sigs[i].params;
                sig_doc = sigs[i].doc;
                sig_ret = fig_type_name(sigs[i].return_type);
                break;
            }
        }
    }

    /* If no builtin/module match, try user-defined functions from AST */
    FigNode *user_fn = NULL;
    if (!sig_params && !mod_name[0]) {
        FigParser parser;
        FigNode *program = fig_parse(doc->content, uri_to_path(uri), &parser);
        if (program && program->type == NODE_PROGRAM) {
            for (int i = 0; i < program->as.program.count; i++) {
                FigNode *s = program->as.program.stmts[i];
                if (!s) continue;
                if ((s->type == NODE_FN_DECL || s->type == NODE_ASYNC_FN) &&
                    s->as.fn.name && strcmp(s->as.fn.name, fn_name) == 0) {
                    user_fn = s;
                    break;
                }
            }
        }
    }

    if (!sig_params && !user_fn) {
        lsp_respond(id, "null");
        free(uri);
        return;
    }

    /* Build the signature label: "fn(param1, param2) -> type" */
    Buf sb;
    buf_init(&sb);

    char label[512];
    Buf param_buf;
    buf_init(&param_buf);
    buf_cat(&param_buf, "[");
    int pi = 0;

    if (user_fn) {
        /* Build label and params from user function AST node */
        int lp = 0;
        lp += snprintf(label + lp, sizeof(label) - lp, "%s(", fn_name);
        for (int j = 0; j < user_fn->as.fn.param_count; j++) {
            if (j > 0) lp += snprintf(label + lp, sizeof(label) - lp, ", ");
            if (user_fn->as.fn.has_rest &&
                j == user_fn->as.fn.param_count - 1)
                lp += snprintf(label + lp, sizeof(label) - lp, "...");
            lp += snprintf(label + lp, sizeof(label) - lp, "%s",
                           user_fn->as.fn.params[j]);
            if (user_fn->as.fn.optional && user_fn->as.fn.optional[j])
                lp += snprintf(label + lp, sizeof(label) - lp, "?");

            /* Parameter info */
            if (pi > 0) buf_cat(&param_buf, ",");
            buf_cat(&param_buf, "{\"label\":\"");
            if (user_fn->as.fn.has_rest &&
                j == user_fn->as.fn.param_count - 1)
                buf_cat(&param_buf, "...");
            buf_cat(&param_buf, user_fn->as.fn.params[j]);
            if (user_fn->as.fn.optional && user_fn->as.fn.optional[j])
                buf_cat(&param_buf, "?");
            buf_cat(&param_buf, "\"}");
            pi++;
        }
        /* Extract @return from docstring */
        const char *uret = NULL;
        int uret_len = 0;
        if (user_fn->as.fn.docstring) {
            const char *r = strstr(user_fn->as.fn.docstring, "@return");
            if (r) {
                const char *rs = r + 7;
                while (*rs == ' ') rs++;
                const char *re = rs;
                while (*re && *re != '\n') re++;
                while (re > rs && re[-1] == ' ') re--;
                if (re > rs) { uret = rs; uret_len = (int)(re - rs); }
            }
        }
        if (uret)
            snprintf(label + lp, sizeof(label) - lp, ") -> %.*s",
                     uret_len, uret);
        else
            snprintf(label + lp, sizeof(label) - lp, ")");
    } else {
        /* Builtin/module: use sig_params string */
        if (mod_name[0])
            snprintf(label, sizeof(label), "%s.%s(%s) -> %s",
                     mod_name, fn_name, sig_params, sig_ret ? sig_ret : "any");
        else
            snprintf(label, sizeof(label), "%s(%s) -> %s",
                     fn_name, sig_params, sig_ret ? sig_ret : "any");

        char params_copy[512];
        snprintf(params_copy, sizeof(params_copy), "%s", sig_params);
        char *saveptr = NULL;
        char *tok = strtok_r(params_copy, ",", &saveptr);
        while (tok) {
            while (*tok == ' ') tok++;
            if (pi > 0) buf_cat(&param_buf, ",");
            buf_cat(&param_buf, "{\"label\":\"");
            for (const char *c = tok; *c; c++) {
                if (*c == '"') buf_cat(&param_buf, "\\\"");
                else if (*c == '\\') buf_cat(&param_buf, "\\\\");
                else { char tmp[2] = {*c, '\0'}; buf_cat(&param_buf, tmp); }
            }
            buf_cat(&param_buf, "\"}");
            pi++;
            tok = strtok_r(NULL, ",", &saveptr);
        }
    }
    buf_cat(&param_buf, "]");

    /* Build the full response */
    buf_cat(&sb, "{\"signatures\":[{\"label\":");
    buf_json_string(&sb, label);

    /* Documentation: builtin doc or user docstring */
    if (user_fn && user_fn->as.fn.docstring && user_fn->as.fn.docstring[0]) {
        buf_cat(&sb, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
        buf_json_string(&sb, user_fn->as.fn.docstring);
        buf_cat(&sb, "}");
    } else if (sig_doc && sig_doc[0]) {
        buf_cat(&sb, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
        buf_json_string(&sb, sig_doc);
        buf_cat(&sb, "}");
    }

    buf_cat(&sb, ",\"parameters\":");
    buf_cat(&sb, param_buf.data);
    buf_cat(&sb, "}],\"activeSignature\":0,\"activeParameter\":");
    buf_printf(&sb, "%d", pi > 0 ? (active_param < pi ? active_param : pi - 1) : 0);
    buf_cat(&sb, "}");

    lsp_respond(id, sb.data);

    buf_free(&sb);
    buf_free(&param_buf);
    free(uri);
}

static void handle_hover(const char *msg, int id) {
    const char *params = json_find_key(msg, "params");
    const char *td = json_find_key(params, "textDocument");
    char *uri = json_get_string(td, "uri");
    const char *pos = json_find_key(params, "position");
    int line = json_get_int(pos, "line");
    int col = json_get_int(pos, "character");

    Doc *doc = uri ? doc_find(uri) : NULL;
    if (!doc || !doc->content) {
        lsp_respond(id, "null");
        free(uri);
        return;
    }

    char word[128], module[128], submodule[128];
    get_word_under_cursor(doc->content, line, col,
                          word, sizeof(word), module, sizeof(module),
                          submodule, sizeof(submodule));

    if (!word[0]) {
        lsp_respond(id, "null");
        free(uri);
        return;
    }

    char hover[1024] = "";

    /* Module function */
    if (module[0]) {
        int fn_count;
        const ModFnSignature *sigs = fig_get_mod_fn_sigs(&fn_count);
        for (int i = 0; i < fn_count; i++) {
            if (strcmp(sigs[i].module, module) == 0 &&
                strcmp(sigs[i].name, word) == 0) {
                const char *p = sigs[i].params && sigs[i].params[0]
                                ? sigs[i].params : "";
                const char *d = sigs[i].doc && sigs[i].doc[0]
                                ? sigs[i].doc : NULL;
                if (d)
                    snprintf(hover, sizeof(hover),
                             "```fig\n%s.%s(%s) -> %s\n```\n\n%s",
                             module, word, p,
                             fig_type_name(sigs[i].return_type), d);
                else
                    snprintf(hover, sizeof(hover),
                             "```fig\n%s.%s(%s) -> %s\n```",
                             module, word, p,
                             fig_type_name(sigs[i].return_type));
                break;
            }
        }

        /* Module property */
        if (!hover[0]) {
            int prop_count;
            const ModProperty *props = fig_get_mod_properties(&prop_count);
            for (int i = 0; i < prop_count; i++) {
                if (strcmp(props[i].module, module) == 0 &&
                    strcmp(props[i].name, word) == 0) {
                    snprintf(hover, sizeof(hover),
                             "```\n%s.%s: %s\n```",
                             module, word, fig_type_name(props[i].type));
                    break;
                }
            }
        }
    }
    /* Builtin function */
    else {
        int bi_count;
        const FnSignature *bis = fig_get_builtin_sigs(&bi_count);
        for (int i = 0; i < bi_count; i++) {
            if (strcmp(bis[i].name, word) == 0) {
                const char *p = bis[i].params && bis[i].params[0]
                                ? bis[i].params : "";
                const char *d = bis[i].doc && bis[i].doc[0]
                                ? bis[i].doc : NULL;
                if (d)
                    snprintf(hover, sizeof(hover),
                             "```fig\n%s(%s) -> %s\n```\n\nBuiltin: %s",
                             word, p,
                             fig_type_name(bis[i].return_type), d);
                else
                    snprintf(hover, sizeof(hover),
                             "```fig\n%s(%s) -> %s\n```\n\nBuiltin function",
                             word, p,
                             fig_type_name(bis[i].return_type));
                break;
            }
        }
    }

    if (!hover[0]) {
        /* Try user-defined symbols from the AST */
        FigParser parser;
        FigNode *program = fig_parse(doc->content, uri_to_path(uri), &parser);
        if (program && program->type == NODE_PROGRAM) {
            /* Run checker to get type info */
            LspCheckResult lr = fig_check_lsp(program, doc->content,
                                               uri_to_path(uri));
            Buf hb;
            buf_init(&hb);

            for (int i = 0; i < program->as.program.count; i++) {
                FigNode *s = program->as.program.stmts[i];
                if (!s) continue;

                if ((s->type == NODE_FN_DECL || s->type == NODE_ASYNC_FN) &&
                    s->as.fn.name && strcmp(s->as.fn.name, word) == 0 &&
                    !module[0]) {
                    hover_fn(s, &hb, &lr);
                    break;
                }
                if (s->type == NODE_STRUCT_DECL &&
                    strcmp(s->as.struct_decl.name, word) == 0 && !module[0]) {
                    hover_struct(s, &hb);
                    break;
                }
                if (s->type == NODE_ENUM_DECL &&
                    strcmp(s->as.enum_decl.name, word) == 0 && !module[0]) {
                    hover_enum(s, &hb);
                    break;
                }
                if (s->type == NODE_LET &&
                    strcmp(s->as.let.name, word) == 0 && !module[0]) {
                    hover_var(s, &hb,
                              program->as.program.stmts,
                              program->as.program.count, &lr,
                              program, uri_to_path(uri));
                    break;
                }

                /* Struct field/method hover via module prefix */
                if (module[0] && s->type == NODE_STRUCT_DECL &&
                    strcmp(s->as.struct_decl.name, module) == 0) {
                    /* Check methods (skip init — it's the constructor) */
                    for (int j = 0; j < s->as.struct_decl.method_count; j++) {
                        FigNode *m = s->as.struct_decl.methods[j];
                        if (m && m->type == NODE_FN_DECL && m->as.fn.name &&
                            strcmp(m->as.fn.name, "init") != 0 &&
                            strcmp(m->as.fn.name, word) == 0) {
                            hover_fn(m, &hb, &lr);
                            break;
                        }
                    }
                    /* Check fields */
                    if (!hb.len) {
                        for (int j = 0; j < s->as.struct_decl.field_count; j++) {
                            if (strcmp(s->as.struct_decl.field_names[j],
                                       word) == 0) {
                                buf_printf(&hb, "```fig\n%s.%s\n```\nField of struct `%s`",
                                           module, word, module);
                                break;
                            }
                        }
                    }
                    break;
                }

                /* Enum variant hover */
                if (module[0] && s->type == NODE_ENUM_DECL &&
                    strcmp(s->as.enum_decl.name, module) == 0) {
                    for (int j = 0; j < s->as.enum_decl.variant_count; j++) {
                        if (strcmp(s->as.enum_decl.variant_names[j],
                                   word) == 0) {
                            buf_printf(&hb, "```fig\n%s.%s\n```\nVariant of enum `%s`",
                                       module, word, module);
                            break;
                        }
                    }
                    break;
                }

                /* Variable instance: hover its struct methods/fields */
                if (module[0] && s->type == NODE_LET &&
                    strcmp(s->as.let.name, module) == 0 && s->as.let.init) {
                    /* Resolve the struct name for the variable */
                    const char *struct_name = NULL;
                    FigNode *search_prog = program; /* AST to find struct in */
                    LspCheckResult *search_lr = &lr;
                    char *ext_src = NULL;
                    FigNode *ext_prog = NULL;
                    LspCheckResult ext_lr = {0};

                    if (s->as.let.init->type == NODE_CALL &&
                        s->as.let.init->as.call.name) {
                        struct_name = s->as.let.init->as.call.name;
                        /* If call name isn't a struct, use checker */
                        if (!find_struct_decl(program, struct_name)) {
                            const LspSymbol *fn_sym = lsp_sym_find(&lr,
                                s->as.let.init->as.call.name);
                            if (fn_sym && fn_sym->return_type == TYPE_INSTANCE
                                && fn_sym->return_struct_name)
                                struct_name = fn_sym->return_struct_name;
                            else
                                struct_name = NULL;
                        }
                    }
                    /* Cross-file: let data = lib.func() */
                    else if (s->as.let.init->type == NODE_METHOD_CALL &&
                             s->as.let.init->as.method_call.object &&
                             s->as.let.init->as.method_call.object->type == NODE_IDENT &&
                             s->as.let.init->as.method_call.name) {
                        const char *mod_alias = s->as.let.init->as.method_call.object->as.name;
                        const char *fn_name = s->as.let.init->as.method_call.name;
                        ext_prog = load_use_module_checked(
                            program, mod_alias, uri_to_path(uri),
                            &ext_src, &ext_lr);
                        if (ext_prog) {
                            /* Direct: call name == struct name */
                            struct_name = fn_name;
                            if (!find_struct_decl(ext_prog, struct_name)) {
                                /* Checker: fn returning struct instance */
                                const LspSymbol *fn_sym = lsp_sym_find(&ext_lr, fn_name);
                                if (fn_sym && fn_sym->return_type == TYPE_INSTANCE &&
                                    fn_sym->return_struct_name)
                                    struct_name = fn_sym->return_struct_name;
                                else
                                    struct_name = NULL;
                            }
                            search_prog = ext_prog;
                            search_lr = &ext_lr;
                        }
                    }

                    if (struct_name) {
                        FigNode *sd = find_struct_decl(search_prog, struct_name);
                        if (sd) {
                            for (int j = 0; j < sd->as.struct_decl.method_count; j++) {
                                FigNode *m = sd->as.struct_decl.methods[j];
                                if (m && m->type == NODE_FN_DECL &&
                                    m->as.fn.name &&
                                    strcmp(m->as.fn.name, "init") != 0 &&
                                    strcmp(m->as.fn.name, word) == 0) {
                                    hover_fn(m, &hb, search_lr);
                                    break;
                                }
                            }
                            if (!hb.len) {
                                for (int j = 0; j < sd->as.struct_decl.field_count; j++) {
                                    if (strcmp(sd->as.struct_decl.field_names[j],
                                               word) == 0) {
                                        buf_printf(&hb,
                                            "```fig\n%s.%s\n```\nField of struct `%s`",
                                            module, word,
                                            sd->as.struct_decl.name);
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (!hb.len && s->as.let.init->type == NODE_CALL &&
                        s->as.let.init->as.call.name && !struct_name) {
                        FigNode *ret_obj = find_fn_return_object(program,
                            s->as.let.init->as.call.name, 4);
                        if (ret_obj && ret_obj->type == NODE_OBJECT_LIT) {
                            for (int j = 0; j < ret_obj->as.object.count; j++) {
                                if (ret_obj->as.object.keys[j] &&
                                    strcmp(ret_obj->as.object.keys[j],
                                           word) == 0) {
                                    const char *vt = infer_init_type(
                                        ret_obj->as.object.values[j]);
                                    buf_printf(&hb,
                                        "```fig\n%s.%s: %s\n```\n"
                                        "Property of object `%s`",
                                        module, word, vt ? vt : "unknown",
                                        module);
                                    break;
                                }
                            }
                        }
                        /* Fn returning builtin module object */
                        if (!hb.len && ret_obj &&
                            ret_obj->type == NODE_METHOD_CALL &&
                            ret_obj->as.method_call.object &&
                            ret_obj->as.method_call.object->type == NODE_IDENT &&
                            ret_obj->as.method_call.name) {
                            const char *ma = ret_obj->as.method_call.object->as.name;
                            const char *fn = ret_obj->as.method_call.name;
                            int oc;
                            const ModObjMethod *objs = fig_get_mod_obj_methods(&oc);
                            for (int i = 0; i < oc; i++) {
                                if (strcmp(objs[i].module, ma) == 0 &&
                                    strcmp(objs[i].function, fn) == 0 &&
                                    strcmp(objs[i].method, word) == 0) {
                                    const char *kind = objs[i].is_prop
                                        ? "property" : "method";
                                    buf_printf(&hb,
                                        "```fig\n%s.%s: %s\n```\n%s",
                                        module, word, kind,
                                        objs[i].detail ? objs[i].detail : "");
                                    break;
                                }
                            }
                        }
                    }
                    /* Cross-file: let x = lib.func() where func returns object */
                    if (!hb.len && s->as.let.init->type == NODE_METHOD_CALL &&
                        s->as.let.init->as.method_call.object &&
                        s->as.let.init->as.method_call.object->type == NODE_IDENT &&
                        s->as.let.init->as.method_call.name &&
                        !struct_name && ext_prog) {
                        FigNode *ret_obj = find_fn_return_object(ext_prog,
                            s->as.let.init->as.method_call.name, 4);
                        if (ret_obj && ret_obj->type == NODE_OBJECT_LIT) {
                            for (int j = 0; j < ret_obj->as.object.count; j++) {
                                if (ret_obj->as.object.keys[j] &&
                                    strcmp(ret_obj->as.object.keys[j],
                                           word) == 0) {
                                    const char *vt = infer_init_type(
                                        ret_obj->as.object.values[j]);
                                    buf_printf(&hb,
                                        "```fig\n%s.%s: %s\n```\n"
                                        "Property of object `%s`",
                                        module, word, vt ? vt : "unknown",
                                        module);
                                    break;
                                }
                            }
                        }
                    }
                    /* Builtin module object: let sc = flex.scanner(...) */
                    if (!hb.len && s->as.let.init->type == NODE_METHOD_CALL &&
                        s->as.let.init->as.method_call.object &&
                        s->as.let.init->as.method_call.object->type == NODE_IDENT &&
                        s->as.let.init->as.method_call.name) {
                        const char *mod_alias = s->as.let.init->as.method_call.object->as.name;
                        const char *fn_name = s->as.let.init->as.method_call.name;
                        int obj_count;
                        const ModObjMethod *objs = fig_get_mod_obj_methods(&obj_count);
                        for (int i = 0; i < obj_count; i++) {
                            if (strcmp(objs[i].module, mod_alias) == 0 &&
                                strcmp(objs[i].function, fn_name) == 0 &&
                                strcmp(objs[i].method, word) == 0) {
                                const char *kind = objs[i].is_prop ? "property" : "method";
                                buf_printf(&hb,
                                    "```fig\n%s.%s: %s\n```\n%s",
                                    module, word, kind,
                                    objs[i].detail ? objs[i].detail : "");
                                break;
                            }
                        }
                    }
                    /* User object method: let l = a.make("abc")
                    ** where a = { make: fn(s) { return flex.lexer(s) } } */
                    if (!hb.len && s->as.let.init->type == NODE_METHOD_CALL &&
                        s->as.let.init->as.method_call.object &&
                        s->as.let.init->as.method_call.object->type == NODE_IDENT &&
                        s->as.let.init->as.method_call.name) {
                        const char *on = s->as.let.init->as.method_call.object->as.name;
                        const char *mn = s->as.let.init->as.method_call.name;
                        FigNode *ret = resolve_obj_method_return(program, NULL, on, mn);
                        if (ret && ret->type == NODE_METHOD_CALL &&
                            ret->as.method_call.object &&
                            ret->as.method_call.object->type == NODE_IDENT &&
                            ret->as.method_call.name) {
                            const char *ma = ret->as.method_call.object->as.name;
                            const char *fn = ret->as.method_call.name;
                            int oc;
                            const ModObjMethod *objs = fig_get_mod_obj_methods(&oc);
                            for (int i = 0; i < oc; i++) {
                                if (strcmp(objs[i].module, ma) == 0 &&
                                    strcmp(objs[i].function, fn) == 0 &&
                                    strcmp(objs[i].method, word) == 0) {
                                    const char *kind = objs[i].is_prop
                                        ? "property" : "method";
                                    buf_printf(&hb,
                                        "```fig\n%s.%s: %s\n```\n%s",
                                        module, word, kind,
                                        objs[i].detail ? objs[i].detail : "");
                                    break;
                                }
                            }
                        }
                    }
                    if (!hb.len && s->as.let.init->type == NODE_OBJECT_LIT) {
                        for (int j = 0; j < s->as.let.init->as.object.count; j++) {
                            if (s->as.let.init->as.object.keys[j] &&
                                strcmp(s->as.let.init->as.object.keys[j],
                                       word) == 0) {
                                const char *vt = infer_init_type(
                                    s->as.let.init->as.object.values[j]);
                                buf_printf(&hb,
                                    "```fig\n%s.%s: %s\n```\n"
                                    "Property of object `%s`",
                                    module, word, vt ? vt : "unknown",
                                    module);
                                break;
                            }
                        }
                    }
                    /* List of objects: let people = [{name: ..}, ..] */
                    if (!hb.len && s->as.let.init->type == NODE_LIST_LIT &&
                        s->as.let.init->as.list.count > 0) {
                        int list_count = s->as.let.init->as.list.count;
                        /* Scan all elements for the property and collect types */
                        int found = 0;
                        char types[16][32];
                        int type_count = 0;
                        for (int el = 0; el < list_count; el++) {
                            FigNode *elem = s->as.let.init->as.list.elements[el];
                            if (!elem || elem->type != NODE_OBJECT_LIT)
                                continue;
                            for (int j = 0; j < elem->as.object.count; j++) {
                                if (elem->as.object.keys[j] &&
                                    strcmp(elem->as.object.keys[j],
                                           word) == 0) {
                                    found = 1;
                                    const char *vt = infer_init_type(
                                        elem->as.object.values[j]);
                                    if (!vt) vt = "unknown";
                                    /* Add type if not already seen */
                                    int dup = 0;
                                    for (int t = 0; t < type_count; t++) {
                                        if (strcmp(types[t], vt) == 0) {
                                            dup = 1; break;
                                        }
                                    }
                                    if (!dup && type_count < 16) {
                                        snprintf(types[type_count], 32,
                                                 "%s", vt);
                                        type_count++;
                                    }
                                    break;
                                }
                            }
                        }
                        if (found) {
                            buf_printf(&hb, "```fig\n%s[].%s: ",
                                       module, word);
                            for (int t = 0; t < type_count; t++) {
                                if (t > 0) buf_cat(&hb, " | ");
                                buf_cat(&hb, types[t]);
                            }
                            buf_printf(&hb, "\n```\n"
                                "Property of object in `%s` "
                                "(%d elements)",
                                module, list_count);
                        }
                    }
                    fig_node_free(ext_prog);
                    fig_lsp_result_free(&ext_lr);
                    free(ext_src);
                    break;
                }
            }

            /* Local variable inside function body with module prefix:
            ** e.g. lex.peek where lex = flex.lexer(...) inside a fn */
            if (!hb.len && module[0]) {
                int cursor_line = line + 1;
                FigNode *enclosing = find_enclosing_fn(program, cursor_line);
                if (enclosing && enclosing->as.fn.body) {
                    FigNode *local = find_local_let_node(
                        enclosing->as.fn.body, module);
                    if (local && local->as.let.init) {
                        FigNode *init = local->as.let.init;
                        /* Builtin module object: let sc = flex.scanner(...) */
                        if (init->type == NODE_METHOD_CALL &&
                            init->as.method_call.object &&
                            init->as.method_call.object->type == NODE_IDENT &&
                            init->as.method_call.name) {
                            const char *mod_alias = init->as.method_call.object->as.name;
                            const char *fn_name = init->as.method_call.name;
                            int obj_count;
                            const ModObjMethod *objs = fig_get_mod_obj_methods(&obj_count);
                            for (int i = 0; i < obj_count; i++) {
                                if (strcmp(objs[i].module, mod_alias) == 0 &&
                                    strcmp(objs[i].function, fn_name) == 0 &&
                                    strcmp(objs[i].method, word) == 0) {
                                    const char *kind = objs[i].is_prop
                                        ? "property" : "method";
                                    buf_printf(&hb,
                                        "```fig\n%s.%s: %s\n```\n%s",
                                        module, word, kind,
                                        objs[i].detail ? objs[i].detail : "");
                                    break;
                                }
                            }
                        }
                        /* Cross-file object: let x = lib.func() */
                        if (!hb.len && init->type == NODE_METHOD_CALL &&
                            init->as.method_call.object &&
                            init->as.method_call.object->type == NODE_IDENT &&
                            init->as.method_call.name) {
                            const char *mod_alias = init->as.method_call.object->as.name;
                            const char *fn_name = init->as.method_call.name;
                            char *ext_src2 = NULL;
                            LspCheckResult ext_lr2 = {0};
                            FigNode *ext_prog2 = load_use_module_checked(
                                program, mod_alias, uri_to_path(uri),
                                &ext_src2, &ext_lr2);
                            if (ext_prog2) {
                                const char *sn = fn_name;
                                if (!find_struct_decl(ext_prog2, sn)) {
                                    const LspSymbol *fs = lsp_sym_find(&ext_lr2, fn_name);
                                    if (fs && fs->return_type == TYPE_INSTANCE &&
                                        fs->return_struct_name)
                                        sn = fs->return_struct_name;
                                    else
                                        sn = NULL;
                                }
                                if (sn) {
                                    FigNode *sd = find_struct_decl(ext_prog2, sn);
                                    if (sd) {
                                        for (int j = 0; j < sd->as.struct_decl.method_count; j++) {
                                            FigNode *m = sd->as.struct_decl.methods[j];
                                            if (m && m->type == NODE_FN_DECL &&
                                                m->as.fn.name &&
                                                strcmp(m->as.fn.name, "init") != 0 &&
                                                strcmp(m->as.fn.name, word) == 0) {
                                                hover_fn(m, &hb, &ext_lr2);
                                                break;
                                            }
                                        }
                                        if (!hb.len) {
                                            for (int j = 0; j < sd->as.struct_decl.field_count; j++) {
                                                if (strcmp(sd->as.struct_decl.field_names[j],
                                                           word) == 0) {
                                                    buf_printf(&hb,
                                                        "```fig\n%s.%s\n```\nField of struct `%s`",
                                                        module, word, sn);
                                                    break;
                                                }
                                            }
                                        }
                                    }
                                }
                                fig_node_free(ext_prog2);
                            }
                            fig_lsp_result_free(&ext_lr2);
                            free(ext_src2);
                        }
                        /* Struct call: let x = StructName(...) */
                        if (!hb.len && init->type == NODE_CALL &&
                            init->as.call.name) {
                            FigNode *sd = find_struct_decl(program,
                                init->as.call.name);
                            if (sd) {
                                for (int j = 0; j < sd->as.struct_decl.method_count; j++) {
                                    FigNode *m = sd->as.struct_decl.methods[j];
                                    if (m && m->type == NODE_FN_DECL &&
                                        m->as.fn.name &&
                                        strcmp(m->as.fn.name, "init") != 0 &&
                                        strcmp(m->as.fn.name, word) == 0) {
                                        hover_fn(m, &hb, &lr);
                                        break;
                                    }
                                }
                                if (!hb.len) {
                                    for (int j = 0; j < sd->as.struct_decl.field_count; j++) {
                                        if (strcmp(sd->as.struct_decl.field_names[j],
                                                   word) == 0) {
                                            buf_printf(&hb,
                                                "```fig\n%s.%s\n```\nField of struct `%s`",
                                                module, word,
                                                sd->as.struct_decl.name);
                                            break;
                                        }
                                    }
                                }
                            }
                            /* Fn returning a builtin module object */
                            if (!hb.len) {
                                FigNode *ret = find_fn_return_object(program,
                                    init->as.call.name, 4);
                                if (ret && ret->type == NODE_METHOD_CALL &&
                                    ret->as.method_call.object &&
                                    ret->as.method_call.object->type == NODE_IDENT &&
                                    ret->as.method_call.name) {
                                    const char *ma = ret->as.method_call.object->as.name;
                                    const char *fn = ret->as.method_call.name;
                                    int oc;
                                    const ModObjMethod *objs = fig_get_mod_obj_methods(&oc);
                                    for (int i = 0; i < oc; i++) {
                                        if (strcmp(objs[i].module, ma) == 0 &&
                                            strcmp(objs[i].function, fn) == 0 &&
                                            strcmp(objs[i].method, word) == 0) {
                                            const char *kind = objs[i].is_prop
                                                ? "property" : "method";
                                            buf_printf(&hb,
                                                "```fig\n%s.%s: %s\n```\n%s",
                                                module, word, kind,
                                                objs[i].detail ? objs[i].detail : "");
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                        /* Object literal: let x = { key: val, ... } */
                        if (!hb.len && init->type == NODE_OBJECT_LIT) {
                            for (int j = 0; j < init->as.object.count; j++) {
                                if (init->as.object.keys[j] &&
                                    strcmp(init->as.object.keys[j],
                                           word) == 0) {
                                    const char *vt = infer_init_type(
                                        init->as.object.values[j]);
                                    buf_printf(&hb,
                                        "```fig\n%s.%s: %s\n```\n"
                                        "Property of object `%s`",
                                        module, word, vt ? vt : "unknown",
                                        module);
                                    break;
                                }
                            }
                        }
                        /* User object method: let l = a.make("abc")
                        ** where a = { make: fn(s) { return flex.lexer(s) } } */
                        if (!hb.len && init->type == NODE_METHOD_CALL &&
                            init->as.method_call.object &&
                            init->as.method_call.object->type == NODE_IDENT &&
                            init->as.method_call.name) {
                            const char *on = init->as.method_call.object->as.name;
                            const char *mn = init->as.method_call.name;
                            FigNode *ret = resolve_obj_method_return(
                                program, enclosing, on, mn);
                            if (ret && ret->type == NODE_METHOD_CALL &&
                                ret->as.method_call.object &&
                                ret->as.method_call.object->type == NODE_IDENT &&
                                ret->as.method_call.name) {
                                const char *ma = ret->as.method_call.object->as.name;
                                const char *fn = ret->as.method_call.name;
                                int oc;
                                const ModObjMethod *objs = fig_get_mod_obj_methods(&oc);
                                for (int i = 0; i < oc; i++) {
                                    if (strcmp(objs[i].module, ma) == 0 &&
                                        strcmp(objs[i].function, fn) == 0 &&
                                        strcmp(objs[i].method, word) == 0) {
                                        const char *kind = objs[i].is_prop
                                            ? "property" : "method";
                                        buf_printf(&hb,
                                            "```fig\n%s.%s: %s\n```\n%s",
                                            module, word, kind,
                                            objs[i].detail ? objs[i].detail : "");
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
            }

            /* Parameter hover: find enclosing function and look up param
            ** in docstring for type info. line is 0-based from LSP. */
            if (!hb.len && !module[0]) {
                int cursor_line = line + 1; /* FigNode.line is 1-based */
                FigNode *enclosing = find_enclosing_fn(program, cursor_line);

                if (enclosing) {
                    for (int p = 0; p < enclosing->as.fn.param_count; p++) {
                        if (strcmp(enclosing->as.fn.params[p], word) != 0)
                            continue;

                        buf_cat(&hb, "```fig\n(parameter) ");
                        buf_cat(&hb, word);

                        /* Try to find type from docstring @param */
                        if (enclosing->as.fn.docstring) {
                            const char *ds = enclosing->as.fn.docstring;
                            const char *r = ds;
                            while ((r = strstr(r, "@param")) != NULL) {
                                const char *s = r + 6;
                                while (*s == ' ') s++;
                                const char *nstart = s;
                                while (*s && *s != ' ' && *s != '\n') s++;
                                int nlen = (int)(s - nstart);
                                if (nlen == (int)strlen(word) &&
                                    strncmp(nstart, word, nlen) == 0) {
                                    while (*s == ' ') s++;
                                    const char *te = s;
                                    while (*te && *te != '\n') te++;
                                    while (te > s && te[-1] == ' ') te--;
                                    if (te > s) {
                                        buf_cat(&hb, ": ");
                                        buf_printf(&hb, "%.*s",
                                                   (int)(te - s), s);
                                    }
                                    break;
                                }
                                r = s;
                            }
                        }

                        buf_cat(&hb, "\n```");

                        if (enclosing->as.fn.name) {
                            buf_printf(&hb, "\n\nParameter of `%s`",
                                       enclosing->as.fn.name);
                        }
                        break;
                    }
                }

                /* Local variable inside function body */
                if (!hb.len && enclosing && enclosing->as.fn.body) {
                    FigNode *local = find_local_let_node(
                        enclosing->as.fn.body, word);
                    if (local) {
                        FigNode **bstmts = NULL;
                        int bcount = 0;
                        if (enclosing->as.fn.body->type == NODE_BLOCK) {
                            bstmts = enclosing->as.fn.body->as.block.stmts;
                            bcount = enclosing->as.fn.body->as.block.count;
                        }
                        hover_var(local, &hb, bstmts, bcount, &lr,
                                  program, uri_to_path(uri));
                    }
                }

                /* for-in loop variable */
                if (!hb.len && enclosing && enclosing->as.fn.body) {
                    FigNode *fi = find_for_in_var_node(
                        enclosing->as.fn.body, word);
                    if (fi) {
                        buf_printf(&hb,
                            "```fig\n(for-in variable) %s\n```", word);
                    }
                }
            }

            /* this inside struct method */
            if (!hb.len && !module[0] && strcmp(word, "this") == 0) {
                int cursor_line = line + 1;
                const char *sname = NULL;
                for (int i = 0; i < program->as.program.count; i++) {
                    FigNode *s = program->as.program.stmts[i];
                    if (!s || s->type != NODE_STRUCT_DECL) continue;
                    for (int j = 0; j < s->as.struct_decl.method_count; j++){
                        FigNode *m = s->as.struct_decl.methods[j];
                        if (m && m->line <= cursor_line)
                            sname = s->as.struct_decl.name;
                    }
                }
                if (sname)
                    buf_printf(&hb,
                        "```fig\n(this) %s\n```\nInstance of struct `%s`",
                        sname, sname);
            }

            /* Top-level local variable (let inside for/if/etc at program level) */
            if (!hb.len && !module[0]) {
                for (int i = 0; i < program->as.program.count; i++) {
                    FigNode *s = program->as.program.stmts[i];
                    if (!s) continue;
                    FigNode *local = find_local_let_node(s, word);
                    if (local) {
                        hover_var(local, &hb,
                                  program->as.program.stmts,
                                  program->as.program.count, &lr,
                                  program, uri_to_path(uri));
                        break;
                    }
                }
            }

            /* Top-level for-in variable */
            if (!hb.len && !module[0]) {
                for (int i = 0; i < program->as.program.count; i++) {
                    FigNode *s = program->as.program.stmts[i];
                    if (!s) continue;
                    FigNode *fi = find_for_in_var_node(s, word);
                    if (fi) {
                        buf_printf(&hb,
                            "```fig\n(for-in variable) %s\n```", word);
                        break;
                    }
                }
            }

            /* Object literal key hover: cursor is on 'nome' in
            ** {nome: "Carlos", idade: 30} — show type of the value.
            ** Also works for keys inside functions and nested objects. */
            if (!hb.len && !module[0]) {
                int cursor_line = line + 1; /* FigNode.line is 1-based */
                /* Search top-level lets */
                for (int i = 0; i < program->as.program.count && !hb.len; i++) {
                    FigNode *s = program->as.program.stmts[i];
                    if (!s) continue;
                    FigNode *obj = NULL;
                    const char *var_name = NULL;
                    if (s->type == NODE_LET && s->as.let.init &&
                        s->as.let.init->type == NODE_OBJECT_LIT) {
                        obj = s->as.let.init;
                        var_name = s->as.let.name;
                    }
                    if (obj) {
                        for (int j = 0; j < obj->as.object.count; j++) {
                            if (!obj->as.object.keys[j] ||
                                strcmp(obj->as.object.keys[j], word) != 0)
                                continue;
                            FigNode *val = obj->as.object.values[j];
                            if (!val) continue;
                            /* Check that this key's value is on the cursor line */
                            if (val->line != cursor_line) continue;
                            const char *vt = infer_init_type(val);
                            buf_printf(&hb,
                                "```fig\n(property) %s: %s\n```\n"
                                "Property of `%s`",
                                word, vt ? vt : "unknown",
                                var_name ? var_name : "object");
                            break;
                        }
                    }
                }
                /* Search inside function bodies */
                if (!hb.len) {
                    FigNode *enclosing = find_enclosing_fn(program, cursor_line);
                    if (enclosing && enclosing->as.fn.body) {
                        FigNode *body = enclosing->as.fn.body;
                        if (body->type == NODE_BLOCK) {
                            for (int i = 0; i < body->as.block.count && !hb.len; i++) {
                                FigNode *s = body->as.block.stmts[i];
                                if (!s || s->type != NODE_LET || !s->as.let.init)
                                    continue;
                                FigNode *obj = NULL;
                                const char *var_name = NULL;
                                if (s->as.let.init->type == NODE_OBJECT_LIT) {
                                    obj = s->as.let.init;
                                    var_name = s->as.let.name;
                                }
                                if (!obj) continue;
                                for (int j = 0; j < obj->as.object.count; j++) {
                                    if (!obj->as.object.keys[j] ||
                                        strcmp(obj->as.object.keys[j], word) != 0)
                                        continue;
                                    FigNode *val = obj->as.object.values[j];
                                    if (!val) continue;
                                    if (val->line != cursor_line) continue;
                                    const char *vt = infer_init_type(val);
                                    buf_printf(&hb,
                                        "```fig\n(property) %s: %s\n```\n"
                                        "Property of `%s`",
                                        word, vt ? vt : "unknown",
                                        var_name ? var_name : "object");
                                    break;
                                }
                            }
                        }
                    }
                }
            }

            /* Two-level dot hover: submodule.module.word
            ** e.g. config.db.host  or  lib.Type.method */
            if (!hb.len && submodule[0] && module[0]) {
                /* First: try local object nested access (config.db.host) */
                for (int i = 0; i < program->as.program.count; i++) {
                    FigNode *s = program->as.program.stmts[i];
                    if (!s) continue;
                    if (s->type == NODE_LET &&
                        strcmp(s->as.let.name, submodule) == 0 &&
                        s->as.let.init) {
                        /* config.db.host — plain nested object */
                        if (s->as.let.init->type == NODE_OBJECT_LIT) {
                            FigNode *mid = find_obj_prop(
                                s->as.let.init, module);
                            if (mid && mid->type == NODE_OBJECT_LIT) {
                                FigNode *val = find_obj_prop(mid, word);
                                if (val) {
                                    const char *vt = infer_init_type(val);
                                    buf_printf(&hb,
                                        "```fig\n%s.%s.%s: %s\n```\n"
                                        "Property of `%s.%s`",
                                        submodule, module, word,
                                        vt ? vt : "unknown",
                                        submodule, module);
                                }
                            }
                        }
                        /* branches[0].info.currency — list of nested objects */
                        if (!hb.len &&
                            s->as.let.init->type == NODE_LIST_LIT &&
                            s->as.let.init->as.list.count > 0) {
                            int lc = s->as.let.init->as.list.count;
                            int found = 0;
                            char types[16][32];
                            int tc = 0;
                            for (int el = 0; el < lc; el++) {
                                FigNode *elem =
                                    s->as.let.init->as.list.elements[el];
                                if (!elem ||
                                    elem->type != NODE_OBJECT_LIT)
                                    continue;
                                FigNode *mid = find_obj_prop(elem, module);
                                if (!mid ||
                                    mid->type != NODE_OBJECT_LIT)
                                    continue;
                                FigNode *val = find_obj_prop(mid, word);
                                if (!val) continue;
                                found = 1;
                                const char *vt = infer_init_type(val);
                                if (!vt) vt = "unknown";
                                int dup = 0;
                                for (int t = 0; t < tc; t++) {
                                    if (strcmp(types[t], vt) == 0) {
                                        dup = 1; break;
                                    }
                                }
                                if (!dup && tc < 16) {
                                    snprintf(types[tc], 32, "%s", vt);
                                    tc++;
                                }
                            }
                            if (found) {
                                buf_printf(&hb,
                                    "```fig\n%s[].%s.%s: ",
                                    submodule, module, word);
                                for (int t = 0; t < tc; t++) {
                                    if (t > 0) buf_cat(&hb, " | ");
                                    buf_cat(&hb, types[t]);
                                }
                                buf_printf(&hb,
                                    "\n```\nProperty of `%s.%s` "
                                    "(%d elements)",
                                    submodule, module, lc);
                            }
                        }
                        break;
                    }
                }
                /* Then: try cross-file module (lib.Type.method) */
                if (!hb.len) {
                char *mod_src = NULL;
                LspCheckResult mod_lr = {0};
                FigNode *mod_prog = load_use_module_checked(
                    program, submodule, uri_to_path(uri), &mod_src, &mod_lr);
                if (mod_prog && mod_prog->type == NODE_PROGRAM) {
                    for (int j = 0; j < mod_prog->as.program.count; j++) {
                        FigNode *ms = mod_prog->as.program.stmts[j];
                        if (!ms) continue;

                        /* Struct field/method */
                        if (ms->type == NODE_STRUCT_DECL &&
                            strcmp(ms->as.struct_decl.name, module) == 0) {
                            for (int k = 0; k < ms->as.struct_decl.method_count; k++) {
                                FigNode *m = ms->as.struct_decl.methods[k];
                                if (m && m->type == NODE_FN_DECL &&
                                    m->as.fn.name &&
                                    strcmp(m->as.fn.name, "init") != 0 &&
                                    strcmp(m->as.fn.name, word) == 0) {
                                    hover_fn(m, &hb, &mod_lr);
                                    break;
                                }
                            }
                            if (!hb.len) {
                                for (int k = 0; k < ms->as.struct_decl.field_count; k++) {
                                    if (strcmp(ms->as.struct_decl.field_names[k], word) == 0) {
                                        buf_printf(&hb, "```fig\n%s.%s\n```\nField of struct `%s`",
                                                   module, word, module);
                                        break;
                                    }
                                }
                            }
                            break;
                        }

                        /* Enum variant */
                        if (ms->type == NODE_ENUM_DECL &&
                            strcmp(ms->as.enum_decl.name, module) == 0) {
                            for (int k = 0; k < ms->as.enum_decl.variant_count; k++) {
                                if (strcmp(ms->as.enum_decl.variant_names[k], word) == 0) {
                                    buf_printf(&hb, "```fig\n%s.%s\n```\nVariant of enum `%s`",
                                               module, word, module);
                                    break;
                                }
                            }
                            break;
                        }

                        /* Variable instance: use checker to resolve fn→struct */
                        if (ms->type == NODE_LET &&
                            strcmp(ms->as.let.name, module) == 0 &&
                            ms->as.let.init) {
                            FigNode *sd = NULL;
                            if (ms->as.let.init->type == NODE_CALL &&
                                ms->as.let.init->as.call.name) {
                                const char *call_name = ms->as.let.init->as.call.name;
                                /* Direct match: call name == struct name */
                                sd = find_struct_decl(mod_prog, call_name);
                                /* Checker: fn returning struct instance */
                                if (!sd) {
                                    const LspSymbol *sym = lsp_sym_find(&mod_lr, call_name);
                                    if (sym && sym->return_type == TYPE_INSTANCE &&
                                        sym->return_struct_name)
                                        sd = find_struct_decl(mod_prog, sym->return_struct_name);
                                }
                            }
                            if (sd) {
                                for (int l = 0; l < sd->as.struct_decl.method_count; l++) {
                                    FigNode *m = sd->as.struct_decl.methods[l];
                                    if (m && m->type == NODE_FN_DECL &&
                                        m->as.fn.name &&
                                        strcmp(m->as.fn.name, "init") != 0 &&
                                        strcmp(m->as.fn.name, word) == 0) {
                                        hover_fn(m, &hb, &mod_lr);
                                        break;
                                    }
                                }
                                if (!hb.len) {
                                    for (int l = 0; l < sd->as.struct_decl.field_count; l++) {
                                        if (strcmp(sd->as.struct_decl.field_names[l], word) == 0) {
                                            buf_printf(&hb, "```fig\n%s.%s\n```\nField of struct `%s`",
                                                       module, word, sd->as.struct_decl.name);
                                            break;
                                        }
                                    }
                                }
                            }
                            break;
                        }
                    }
                }
                fig_node_free(mod_prog);
                fig_lsp_result_free(&mod_lr);
                free(mod_src);
                } /* end if (!hb.len) — cross-file two-level */
            }

            /* Dynamic property hover: pessoa.email where
            ** pessoa.email = "value" was assigned after declaration. */
            if (!hb.len && module[0]) {
                for (int i = 0; i < program->as.program.count; i++) {
                    FigNode *s = program->as.program.stmts[i];
                    if (!s || s->type != NODE_DOT_ASSIGN) continue;
                    if (!s->as.dot_assign.object ||
                        s->as.dot_assign.object->type != NODE_IDENT)
                        continue;
                    if (strcmp(s->as.dot_assign.object->as.name, module) != 0)
                        continue;
                    if (!s->as.dot_assign.name ||
                        strcmp(s->as.dot_assign.name, word) != 0)
                        continue;
                    const char *vt = infer_init_type(s->as.dot_assign.value);
                    buf_printf(&hb,
                        "```fig\n%s.%s: %s\n```\n"
                        "Property of `%s` (assigned)",
                        module, word, vt ? vt : "unknown", module);
                    break;
                }
                /* Also check inside enclosing function body */
                if (!hb.len) {
                    int cursor_line = line + 1;
                    FigNode *enclosing = find_enclosing_fn(program, cursor_line);
                    if (enclosing && enclosing->as.fn.body &&
                        enclosing->as.fn.body->type == NODE_BLOCK) {
                        FigNode *body = enclosing->as.fn.body;
                        for (int i = 0; i < body->as.block.count; i++) {
                            FigNode *s = body->as.block.stmts[i];
                            if (!s || s->type != NODE_DOT_ASSIGN) continue;
                            if (!s->as.dot_assign.object ||
                                s->as.dot_assign.object->type != NODE_IDENT)
                                continue;
                            if (strcmp(s->as.dot_assign.object->as.name, module) != 0)
                                continue;
                            if (!s->as.dot_assign.name ||
                                strcmp(s->as.dot_assign.name, word) != 0)
                                continue;
                            const char *vt = infer_init_type(s->as.dot_assign.value);
                            buf_printf(&hb,
                                "```fig\n%s.%s: %s\n```\n"
                                "Property of `%s` (assigned)",
                                module, word, vt ? vt : "unknown", module);
                            break;
                        }
                    }
                }
            }

            /* Undefined property hover: pessoa.telefone where telefone
            ** is not a key in the object literal nor a dot_assign. */
            if (!hb.len && module[0]) {
                for (int i = 0; i < program->as.program.count; i++) {
                    FigNode *s = program->as.program.stmts[i];
                    if (!s || s->type != NODE_LET) continue;
                    if (strcmp(s->as.let.name, module) != 0) continue;
                    if (s->as.let.init &&
                        s->as.let.init->type == NODE_OBJECT_LIT) {
                        buf_printf(&hb,
                            "```fig\n%s.%s: null\n```\n"
                            "Property not defined on `%s`",
                            module, word, module);
                    }
                    break;
                }
            }

            /* Module hover: resolve use "./path" or third-party and look up symbol */
            if (!hb.len && module[0]) {
                char *mod_src = NULL;
                LspCheckResult mod_lr = {0};
                FigNode *mod_prog = load_use_module_checked(
                    program, module, uri_to_path(uri), &mod_src, &mod_lr);
                if (mod_prog && mod_prog->type == NODE_PROGRAM) {
                    for (int j = 0; j < mod_prog->as.program.count; j++) {
                        FigNode *ms = mod_prog->as.program.stmts[j];
                        if (!ms) continue;
                        if ((ms->type == NODE_FN_DECL ||
                             ms->type == NODE_ASYNC_FN) &&
                            ms->as.fn.name &&
                            strcmp(ms->as.fn.name, word) == 0) {
                            hover_fn(ms, &hb, &mod_lr);
                            break;
                        }
                        if (ms->type == NODE_STRUCT_DECL &&
                            strcmp(ms->as.struct_decl.name, word) == 0) {
                            hover_struct(ms, &hb);
                            break;
                        }
                        if (ms->type == NODE_ENUM_DECL &&
                            strcmp(ms->as.enum_decl.name, word) == 0) {
                            hover_enum(ms, &hb);
                            break;
                        }
                        if (ms->type == NODE_LET &&
                            strcmp(ms->as.let.name, word) == 0) {
                            hover_var(ms, &hb,
                                      mod_prog->as.program.stmts,
                                      mod_prog->as.program.count, &mod_lr,
                                      mod_prog, NULL);
                            break;
                        }
                    }
                }
                fig_node_free(mod_prog);
                fig_lsp_result_free(&mod_lr);
                free(mod_src);
            }

            if (hb.len) {
                Buf rb;
                buf_init(&rb);
                buf_cat(&rb, "{\"contents\":{\"kind\":\"markdown\",\"value\":");
                buf_json_string(&rb, hb.data);
                buf_cat(&rb, "}}");
                lsp_respond(id, rb.data);
                buf_free(&rb);
            } else {
                lsp_respond(id, "null");
            }
            buf_free(&hb);
            fig_lsp_result_free(&lr);
        } else {
            lsp_respond(id, "null");
        }
        fig_node_free(program);
    } else {
        Buf rb;
        buf_init(&rb);
        buf_cat(&rb, "{\"contents\":{\"kind\":\"markdown\",\"value\":");
        buf_json_string(&rb, hover);
        buf_cat(&rb, "}}");
        lsp_respond(id, rb.data);
        buf_free(&rb);
    }
    free(uri);
}

/* ================================================================
**  Document Symbols Handler
** ================================================================ */

static void collect_symbols(FigNode *node, Buf *b, int *first) {
    if (!node) return;

    const char *name = NULL;
    int kind = 0;

    switch (node->type) {
        case NODE_FN_DECL:
        case NODE_ASYNC_FN:
            name = node->as.fn.name;
            kind = 12; /* Function */
            break;
        case NODE_STRUCT_DECL:
            name = node->as.struct_decl.name;
            kind = 23; /* Struct */
            break;
        case NODE_ENUM_DECL:
            name = node->as.enum_decl.name;
            kind = 10; /* Enum */
            break;
        case NODE_LET:
            name = node->as.let.name;
            kind = 13; /* Variable */
            break;
        default:
            break;
    }

    if (name && kind) {
        if (!*first) buf_cat(b, ",");
        *first = 0;
        int line0 = node->line > 0 ? node->line - 1 : 0;
        buf_cat(b, "{\"name\":");
        buf_json_string(b, name);
        buf_printf(b,
            ",\"kind\":%d,"
            "\"range\":{\"start\":{\"line\":%d,\"character\":0},"
            "\"end\":{\"line\":%d,\"character\":0}},"
            "\"selectionRange\":{\"start\":{\"line\":%d,\"character\":0},"
            "\"end\":{\"line\":%d,\"character\":0}}}",
            kind, line0, line0, line0, line0);
    }

    /* Recurse into compound nodes */
    switch (node->type) {
        case NODE_PROGRAM:
            for (int i = 0; i < node->as.program.count; i++)
                collect_symbols(node->as.program.stmts[i], b, first);
            break;
        case NODE_BLOCK:
            for (int i = 0; i < node->as.block.count; i++)
                collect_symbols(node->as.block.stmts[i], b, first);
            break;
        case NODE_IF:
            collect_symbols(node->as.if_stmt.then_block, b, first);
            for (int i = 0; i < node->as.if_stmt.elif_count; i++)
                collect_symbols(node->as.if_stmt.elif_blocks[i], b, first);
            if (node->as.if_stmt.else_block)
                collect_symbols(node->as.if_stmt.else_block, b, first);
            break;
        case NODE_WHILE:
        case NODE_DO_WHILE:
            collect_symbols(node->as.while_stmt.body, b, first);
            break;
        case NODE_FOR:
            collect_symbols(node->as.for_stmt.body, b, first);
            break;
        case NODE_FOR_IN:
            collect_symbols(node->as.for_in_stmt.body, b, first);
            break;
        case NODE_FN_DECL:
        case NODE_ASYNC_FN:
            collect_symbols(node->as.fn.body, b, first);
            break;
        case NODE_TRY_ONERROR:
            collect_symbols(node->as.try_stmt.body, b, first);
            if (node->as.try_stmt.handler)
                collect_symbols(node->as.try_stmt.handler, b, first);
            break;
        default:
            break;
    }
}

static void handle_document_symbol(const char *msg, int id) {
    const char *params = json_find_key(msg, "params");
    const char *td = json_find_key(params, "textDocument");
    char *uri = json_get_string(td, "uri");

    Doc *doc = uri ? doc_find(uri) : NULL;
    if (!doc || !doc->content) {
        lsp_respond(id, "[]");
        free(uri);
        return;
    }

    FigParser parser;
    FigNode *program = fig_parse(doc->content, uri_to_path(uri), &parser);

    Buf b;
    buf_init(&b);
    buf_cat(&b, "[");
    int first = 1;
    collect_symbols(program, &b, &first);
    buf_cat(&b, "]");

    lsp_respond(id, b.data);
    fig_node_free(program);
    buf_free(&b);
    free(uri);
}

/* ================================================================
**  Goto Definition Handler
** ================================================================ */

/* Helper: read a file into malloc'd buffer, return NULL on failure */
static char *read_file_contents(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *src = malloc(sz + 1);
    if (!src) { fclose(f); return NULL; }
    fread(src, 1, sz, f);
    src[sz] = '\0';
    fclose(f);
    return src;
}

/* Search for a local NODE_LET by name inside a block tree.
** Returns the FigNode* or NULL if not found. */
static FigNode *find_local_let_node(FigNode *node, const char *name) {
    if (!node) return NULL;
    switch (node->type) {
        case NODE_LET:
            if (node->as.let.name && strcmp(node->as.let.name, name) == 0)
                return node;
            break;
        case NODE_BLOCK:
            for (int i = 0; i < node->as.block.count; i++) {
                FigNode *r = find_local_let_node(node->as.block.stmts[i],
                                                  name);
                if (r) return r;
            }
            break;
        case NODE_IF: {
            FigNode *r = find_local_let_node(node->as.if_stmt.then_block,
                                              name);
            if (r) return r;
            r = find_local_let_node(node->as.if_stmt.else_block, name);
            if (r) return r;
            break;
        }
        case NODE_WHILE:
        case NODE_DO_WHILE:
            return find_local_let_node(node->as.while_stmt.body, name);
        case NODE_FOR: {
            FigNode *r = find_local_let_node(node->as.for_stmt.init, name);
            if (r) return r;
            return find_local_let_node(node->as.for_stmt.body, name);
        }
        case NODE_FOR_IN:
            return find_local_let_node(node->as.for_in_stmt.body, name);
        case NODE_TRY_ONERROR: {
            FigNode *r = find_local_let_node(node->as.try_stmt.body, name);
            if (r) return r;
            r = find_local_let_node(node->as.try_stmt.handler, name);
            if (r) return r;
            break;
        }
        default:
            break;
    }
    return NULL;
}

/* Search for a for-in node whose variable matches 'name'.
** Returns the NODE_FOR_IN node or NULL. */
static FigNode *find_for_in_var_node(FigNode *node, const char *name) {
    if (!node) return NULL;
    switch (node->type) {
        case NODE_FOR_IN:
            if ((node->as.for_in_stmt.var_name &&
                 strcmp(node->as.for_in_stmt.var_name, name) == 0) ||
                (node->as.for_in_stmt.var_name2 &&
                 strcmp(node->as.for_in_stmt.var_name2, name) == 0))
                return node;
            return find_for_in_var_node(node->as.for_in_stmt.body, name);
        case NODE_BLOCK:
            for (int i = 0; i < node->as.block.count; i++) {
                FigNode *r = find_for_in_var_node(node->as.block.stmts[i],
                                                   name);
                if (r) return r;
            }
            break;
        case NODE_IF: {
            FigNode *r = find_for_in_var_node(node->as.if_stmt.then_block,
                                               name);
            if (r) return r;
            return find_for_in_var_node(node->as.if_stmt.else_block, name);
        }
        case NODE_WHILE:
        case NODE_DO_WHILE:
            return find_for_in_var_node(node->as.while_stmt.body, name);
        case NODE_FOR:
            return find_for_in_var_node(node->as.for_stmt.body, name);
        case NODE_TRY_ONERROR: {
            FigNode *r = find_for_in_var_node(node->as.try_stmt.body, name);
            if (r) return r;
            return find_for_in_var_node(node->as.try_stmt.handler, name);
        }
        default:
            break;
    }
    return NULL;
}

/* Search for a local variable or parameter declaration inside a block tree.
** Returns the 0-based line of the first match, or -1 if not found. */
static int find_local_in_block(FigNode *node, const char *name) {
    if (!node) return -1;
    switch (node->type) {
        case NODE_LET:
            if (node->as.let.name && strcmp(node->as.let.name, name) == 0)
                return node->line - 1;
            break;
        case NODE_BLOCK:
            for (int i = 0; i < node->as.block.count; i++) {
                int r = find_local_in_block(node->as.block.stmts[i], name);
                if (r >= 0) return r;
            }
            break;
        case NODE_IF: {
            int r = find_local_in_block(node->as.if_stmt.then_block, name);
            if (r >= 0) return r;
            r = find_local_in_block(node->as.if_stmt.else_block, name);
            if (r >= 0) return r;
            break;
        }
        case NODE_WHILE:
        case NODE_DO_WHILE:
            return find_local_in_block(node->as.while_stmt.body, name);
        case NODE_FOR: {
            int r = find_local_in_block(node->as.for_stmt.init, name);
            if (r >= 0) return r;
            return find_local_in_block(node->as.for_stmt.body, name);
        }
        case NODE_FOR_IN:
            if (node->as.for_in_stmt.var_name &&
                strcmp(node->as.for_in_stmt.var_name, name) == 0)
                return node->line - 1;
            if (node->as.for_in_stmt.var_name2 &&
                strcmp(node->as.for_in_stmt.var_name2, name) == 0)
                return node->line - 1;
            return find_local_in_block(node->as.for_in_stmt.body, name);
        case NODE_TRY_ONERROR: {
            int r = find_local_in_block(node->as.try_stmt.body, name);
            if (r >= 0) return r;
            r = find_local_in_block(node->as.try_stmt.handler, name);
            if (r >= 0) return r;
            break;
        }
        default:
            break;
    }
    return -1;
}

/* Find the enclosing function for a given cursor line (0-based) and
** search for a local symbol (let or parameter) inside it.
** Returns 0-based line of the declaration, or -1 if not found. */
static int find_local_symbol(FigNode *prog, const char *name, int cursor_line) {
    if (!prog || prog->type != NODE_PROGRAM) return -1;
    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s) continue;
        if (s->type != NODE_FN_DECL && s->type != NODE_ASYNC_FN) continue;
        /* Check if cursor is inside this function (between fn line and body) */
        if (s->line - 1 > cursor_line) continue;
        if (!s->as.fn.body) continue;

        /* Check parameters first */
        for (int p = 0; p < s->as.fn.param_count; p++) {
            if (s->as.fn.params[p] && strcmp(s->as.fn.params[p], name) == 0)
                return s->line - 1;  /* point to the function line */
        }

        /* Search body for local let declarations */
        int r = find_local_in_block(s->as.fn.body, name);
        if (r >= 0) return r;

        /* Also search struct methods */
        if (s->type == NODE_STRUCT_DECL) continue;
    }

    /* Also search inside struct methods */
    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s || s->type != NODE_STRUCT_DECL) continue;
        for (int j = 0; j < s->as.struct_decl.method_count; j++) {
            FigNode *m = s->as.struct_decl.methods[j];
            if (!m || !m->as.fn.body) continue;
            if (m->line - 1 > cursor_line) continue;

            /* Check method parameters */
            for (int p = 0; p < m->as.fn.param_count; p++) {
                if (m->as.fn.params[p] &&
                    strcmp(m->as.fn.params[p], name) == 0)
                    return m->line - 1;
            }
            int r = find_local_in_block(m->as.fn.body, name);
            if (r >= 0) return r;
        }
    }

    /* Also search top-level statements (for, for-in, if, etc.) */
    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s) continue;
        int r = find_local_in_block(s, name);
        if (r >= 0) return r;
    }
    return -1;
}

/* Helper: find a top-level symbol in a program and return its 0-based line */
static int find_symbol_line(FigNode *prog, const char *name) {
    if (!prog || prog->type != NODE_PROGRAM) return -1;
    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s) continue;
        switch (s->type) {
            case NODE_LET:
                if (s->as.let.name && strcmp(s->as.let.name, name) == 0)
                    return s->line - 1;
                break;
            case NODE_FN_DECL:
            case NODE_ASYNC_FN:
                if (s->as.fn.name && strcmp(s->as.fn.name, name) == 0)
                    return s->line - 1;
                break;
            case NODE_STRUCT_DECL:
                if (s->as.struct_decl.name &&
                    strcmp(s->as.struct_decl.name, name) == 0)
                    return s->line - 1;
                break;
            case NODE_ENUM_DECL:
                if (s->as.enum_decl.name &&
                    strcmp(s->as.enum_decl.name, name) == 0)
                    return s->line - 1;
                break;
            default:
                break;
        }
    }
    return -1;
}

/* Emit a Location JSON response */
static void emit_location(int id, const char *path, int line0) {
    Buf b;
    buf_init(&b);
    buf_printf(&b,
        "{\"uri\":\"file://%s\","
        "\"range\":{\"start\":{\"line\":%d,\"character\":0},"
        "\"end\":{\"line\":%d,\"character\":0}}}",
        path, line0, line0);
    lsp_respond(id, b.data);
    buf_free(&b);
}

/* Resolve a file module use-statement to its real path.
** Returns malloc'd realpath or NULL. */
static char *resolve_file_module_path(FigNode *prog, const char *mod,
                                      const char *current_path) {
    if (!prog || prog->type != NODE_PROGRAM) return NULL;
    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s || s->type != NODE_USE) continue;
        if (!s->as.use_stmt.is_file) continue;
        if (!s->as.use_stmt.name || !s->as.use_stmt.path) continue;
        if (strcmp(s->as.use_stmt.name, mod) != 0) continue;

        char dir_buf[PATH_MAX];
        snprintf(dir_buf, sizeof(dir_buf), "%s", current_path);
        char *dir = dirname(dir_buf);
        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s.fig", dir, s->as.use_stmt.path);
        return realpath(full, NULL);
    }
    return NULL;
}

/* Resolve a third-party module use-statement to its real entry point path.
** Returns malloc'd realpath or NULL. */
static char *resolve_third_party_path(FigNode *prog, const char *mod) {
    if (!prog || prog->type != NODE_PROGRAM) return NULL;
    for (int i = 0; i < prog->as.program.count; i++) {
        FigNode *s = prog->as.program.stmts[i];
        if (!s || s->type != NODE_USE) continue;
        if (!s->as.use_stmt.is_third_party) continue;
        if (!s->as.use_stmt.name || !s->as.use_stmt.path) continue;
        if (strcmp(s->as.use_stmt.name, mod) != 0) continue;

        static FigRegistry def_reg;
        static int def_reg_loaded = 0;
        if (!def_reg_loaded) {
            if (fig_registry_load(&def_reg) == 0)
                def_reg_loaded = 1;
        }
        if (!def_reg_loaded) return NULL;

        FigRegEntry *entry = fig_registry_find(&def_reg, s->as.use_stmt.path);
        if (!entry) return NULL;

        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", entry->path, entry->main_file);
        return realpath(full, NULL);
    }
    return NULL;
}

static void handle_definition(const char *msg, int id) {
    const char *params = json_find_key(msg, "params");
    const char *td = json_find_key(params, "textDocument");
    char *uri = json_get_string(td, "uri");
    const char *pos = json_find_key(params, "position");
    int line = json_get_int(pos, "line");
    int col = json_get_int(pos, "character");

    Doc *doc = uri ? doc_find(uri) : NULL;
    if (!doc || !doc->content) {
        lsp_respond(id, "null");
        free(uri);
        return;
    }

    const char *cur_path = uri_to_path(uri);

    FigParser parser;
    FigNode *program = fig_parse(doc->content, cur_path, &parser);
    if (!program) {
        lsp_respond(id, "null");
        free(uri);
        return;
    }

    /* Case 1: cursor is on a `use` line → go to module file */
    if (is_use_context(doc->content, line)) {
        if (program->type == NODE_PROGRAM) {
            for (int i = 0; i < program->as.program.count; i++) {
                FigNode *s = program->as.program.stmts[i];
                if (!s || s->type != NODE_USE) continue;
                if (s->line - 1 != line) continue;

                char *real = NULL;
                if (s->as.use_stmt.is_file && s->as.use_stmt.path) {
                    real = resolve_file_module_path(program,
                                s->as.use_stmt.name, cur_path);
                } else if (s->as.use_stmt.is_third_party) {
                    real = resolve_third_party_path(program,
                                s->as.use_stmt.name);
                }
                if (real) {
                    emit_location(id, real, 0);
                    free(real);
                    fig_node_free(program);
                    free(uri);
                    return;
                }
                break;
            }
        }
        lsp_respond(id, "null");
        fig_node_free(program);
        free(uri);
        return;
    }

    char word[128], module[128], submodule[128];
    get_word_under_cursor(doc->content, line, col,
                          word, sizeof(word), module, sizeof(module),
                          submodule, sizeof(submodule));

    if (!word[0]) {
        lsp_respond(id, "null");
        fig_node_free(program);
        free(uri);
        return;
    }

    /* Case 2: module.symbol → go to symbol in module */
    if (module[0] && program->type == NODE_PROGRAM) {
        /* Try file module */
        char *real = resolve_file_module_path(program, module, cur_path);
        /* Try third-party */
        if (!real)
            real = resolve_third_party_path(program, module);

        if (real) {
            char *src = read_file_contents(real);
            if (src) {
                FigParser mp;
                FigNode *mod_prog = fig_parse(src, real, &mp);
                if (mod_prog) {
                    int sym_line = find_symbol_line(mod_prog, word);
                    if (sym_line >= 0) {
                        emit_location(id, real, sym_line);
                        fig_node_free(mod_prog);
                        free(src);
                        free(real);
                        fig_node_free(program);
                        free(uri);
                        return;
                    }
                    fig_node_free(mod_prog);
                }
                free(src);
            }
            free(real);
        }
    }

    /* Case 2b: Struct.field/method, Enum.Variant, Instance.member */
    if (module[0] && program->type == NODE_PROGRAM) {
        for (int i = 0; i < program->as.program.count; i++) {
            FigNode *s = program->as.program.stmts[i];
            if (!s) continue;

            /* Struct.method or Struct.field */
            if (s->type == NODE_STRUCT_DECL &&
                strcmp(s->as.struct_decl.name, module) == 0) {
                for (int j = 0; j < s->as.struct_decl.method_count; j++) {
                    FigNode *m = s->as.struct_decl.methods[j];
                    if (m && m->type == NODE_FN_DECL && m->as.fn.name &&
                        strcmp(m->as.fn.name, word) == 0) {
                        emit_location(id, cur_path, m->line - 1);
                        fig_node_free(program);
                        free(uri);
                        return;
                    }
                }
                for (int j = 0; j < s->as.struct_decl.field_count; j++) {
                    if (strcmp(s->as.struct_decl.field_names[j], word) == 0) {
                        emit_location(id, cur_path, s->line - 1);
                        fig_node_free(program);
                        free(uri);
                        return;
                    }
                }
                break;
            }

            /* Enum.Variant */
            if (s->type == NODE_ENUM_DECL &&
                strcmp(s->as.enum_decl.name, module) == 0) {
                for (int j = 0; j < s->as.enum_decl.variant_count; j++) {
                    if (strcmp(s->as.enum_decl.variant_names[j], word) == 0) {
                        emit_location(id, cur_path, s->line - 1);
                        fig_node_free(program);
                        free(uri);
                        return;
                    }
                }
                break;
            }

            /* Instance.field/method (e.g., p.x where p: Point) */
            if (s->type == NODE_LET &&
                strcmp(s->as.let.name, module) == 0 && s->as.let.init) {
                const char *struct_name = NULL;
                if (s->as.let.init->type == NODE_CALL &&
                    s->as.let.init->as.call.name)
                    struct_name = s->as.let.init->as.call.name;
                /* Direct constructor: let p = Point() */
                FigNode *sd = struct_name
                    ? find_struct_decl(program, struct_name) : NULL;
                /* fn→struct: let p = make_point() — use checker */
                if (!sd && s->as.let.init->type == NODE_CALL &&
                    s->as.let.init->as.call.name) {
                    LspCheckResult lr = fig_check_lsp(program,
                        doc->content, cur_path);
                    const LspSymbol *sym = lsp_sym_find(&lr,
                        s->as.let.init->as.call.name);
                    if (sym && sym->return_type == TYPE_INSTANCE &&
                        sym->return_struct_name)
                        sd = find_struct_decl(program,
                            sym->return_struct_name);
                    fig_lsp_result_free(&lr);
                }
                if (sd) {
                    for (int j = 0; j < sd->as.struct_decl.method_count; j++){
                        FigNode *m = sd->as.struct_decl.methods[j];
                        if (m && m->type == NODE_FN_DECL && m->as.fn.name &&
                            strcmp(m->as.fn.name, word) == 0) {
                            emit_location(id, cur_path, m->line - 1);
                            fig_node_free(program);
                            free(uri);
                            return;
                        }
                    }
                    for (int j = 0; j < sd->as.struct_decl.field_count;j++) {
                        if (strcmp(sd->as.struct_decl.field_names[j],
                                   word) == 0) {
                            emit_location(id, cur_path, sd->line - 1);
                            fig_node_free(program);
                            free(uri);
                            return;
                        }
                    }
                }
                break;
            }
        }
    }

    /* Case 3: local symbol → find declaration in current file */
    if (!module[0] && program->type == NODE_PROGRAM) {
        int sym_line = find_symbol_line(program, word);
        if (sym_line >= 0) {
            emit_location(id, cur_path, sym_line);
            fig_node_free(program);
            free(uri);
            return;
        }
        /* Try local variables and parameters inside functions */
        sym_line = find_local_symbol(program, word, line);
        if (sym_line >= 0) {
            emit_location(id, cur_path, sym_line);
            fig_node_free(program);
            free(uri);
            return;
        }
    }

    lsp_respond(id, "null");
    fig_node_free(program);
    free(uri);
}

/* ================================================================
**  Main Entry Point
** ================================================================ */

int fig_lsp_main(void) {
    setvbuf(stdin, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);

    int running = 1;
    int shutdown_received = 0;

    while (running) {
        char *msg = lsp_read();
        if (!msg) break;

        char *method = json_get_string(msg, "method");
        int id = json_get_int(msg, "id");

        if (!method) { free(msg); continue; }

        /* === Lifecycle === */
        if (strcmp(method, "initialize") == 0) {
            lsp_respond(id,
                "{\"capabilities\":{"
                    "\"textDocumentSync\":1,"
                    "\"completionProvider\":{"
                        "\"triggerCharacters\":[\".\",\"\\\"\"  ],"
                        "\"resolveProvider\":false},"
                    "\"hoverProvider\":true,"
                    "\"signatureHelpProvider\":{"
                        "\"triggerCharacters\":[\"(\",\",\"]},"
                    "\"definitionProvider\":true,"
                    "\"documentSymbolProvider\":true"
                "},"
                "\"serverInfo\":{\"name\":\"figc-lsp\",\"version\":\"1.0.0\"}"
                "}");
        }
        else if (strcmp(method, "initialized") == 0) {
            /* no-op */
        }
        else if (strcmp(method, "shutdown") == 0) {
            lsp_respond(id, "null");
            shutdown_received = 1;
        }
        else if (strcmp(method, "exit") == 0) {
            free(msg);
            return shutdown_received ? 0 : 1;
        }

        /* === Text Sync === */
        else if (strcmp(method, "textDocument/didOpen") == 0) {
            const char *par = json_find_key(msg, "params");
            const char *tdi = json_find_key(par, "textDocument");
            char *uri = json_get_string(tdi, "uri");
            char *text = json_get_string(tdi, "text");
            if (uri && text) {
                doc_open(uri, text);
                publish_diagnostics(uri, text);
                republish_related_docs(uri);
            }
            free(uri);
            free(text);
        }
        else if (strcmp(method, "textDocument/didChange") == 0) {
            const char *par = json_find_key(msg, "params");
            const char *tdi = json_find_key(par, "textDocument");
            char *uri = json_get_string(tdi, "uri");
            /* Full sync: contentChanges[0].text */
            const char *changes = json_find_key(par, "contentChanges");
            char *text = NULL;
            if (changes) {
                while (*changes && *changes != '[') changes++;
                if (*changes == '[') changes++;
                text = json_get_string(changes, "text");
            }
            if (uri && text) {
                doc_open(uri, text);
                publish_diagnostics(uri, text);
                republish_related_docs(uri);
            }
            free(uri);
            free(text);
        }
        else if (strcmp(method, "textDocument/didSave") == 0) {
            const char *par = json_find_key(msg, "params");
            const char *tdi = json_find_key(par, "textDocument");
            char *uri = json_get_string(tdi, "uri");
            Doc *doc = uri ? doc_find(uri) : NULL;
            if (doc && doc->content) {
                publish_diagnostics(uri, doc->content);
                republish_related_docs(uri);
            }
            free(uri);
        }
        else if (strcmp(method, "textDocument/didClose") == 0) {
            const char *par = json_find_key(msg, "params");
            const char *tdi = json_find_key(par, "textDocument");
            char *uri = json_get_string(tdi, "uri");
            if (uri) {
                /* Clear diagnostics */
                Buf cb;
                buf_init(&cb);
                buf_cat(&cb, "{\"uri\":");
                buf_json_string(&cb, uri);
                buf_cat(&cb, ",\"diagnostics\":[]}");
                lsp_notify("textDocument/publishDiagnostics", cb.data);
                buf_free(&cb);
                doc_close(uri);
            }
            free(uri);
        }

        /* === Features === */
        else if (strcmp(method, "textDocument/completion") == 0) {
            handle_completion(msg, id);
        }
        else if (strcmp(method, "textDocument/hover") == 0) {
            handle_hover(msg, id);
        }
        else if (strcmp(method, "textDocument/signatureHelp") == 0) {
            handle_signature_help(msg, id);
        }
        else if (strcmp(method, "textDocument/definition") == 0) {
            handle_definition(msg, id);
        }
        else if (strcmp(method, "textDocument/documentSymbol") == 0) {
            handle_document_symbol(msg, id);
        }

        free(method);
        free(msg);
    }

    /* Cleanup open documents */
    for (int i = 0; i < doc_count; i++)
        free(docs[i].content);
    doc_count = 0;

    return 0;
}
