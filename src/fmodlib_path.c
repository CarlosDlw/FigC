/*
** fmodlib_path.c — Path builtin module for FigC
**
** Pure path string manipulation (no filesystem access except cwd/home/resolve/expand).
*/

#include "fmodlib_path.h"
#include "fmem.h"
#include "ferror.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <libgen.h>
#include <limits.h>
#include <fnmatch.h>

/* ------------------------------------------------------------------ */
/*  Helpers                                                           */
/* ------------------------------------------------------------------ */

/* Find the last '/' in path, return pointer to it or NULL. */
static const char *last_sep(const char *path) {
    const char *p = strrchr(path, '/');
    return p;
}

/* Find the last '.' in a filename (not path).  Returns pointer or NULL. */
static const char *last_dot(const char *base) {
    const char *dot = strrchr(base, '.');
    /* Ignore leading dot (hidden files like ".bashrc") */
    if (dot == base) return NULL;
    return dot;
}

/*
** Normalize a path in-place inside a freshly allocated buffer.
** Resolves "." and "..", removes duplicate and trailing slashes.
** Returns a fig_alloc'd string (caller must fig_free).
*/
static char *normalize_path(const char *path) {
    int len = (int)strlen(path);
    if (len == 0) return fig_strdup(".");

    int is_abs = (path[0] == '/');

    /* Split into segments */
    char *tmp = fig_strdup(path);
    char *segments[256];
    int nseg = 0;

    char *tok = strtok(tmp, "/");
    while (tok && nseg < 256) {
        if (strcmp(tok, ".") == 0) {
            /* skip */
        } else if (strcmp(tok, "..") == 0) {
            if (nseg > 0 && strcmp(segments[nseg - 1], "..") != 0) {
                nseg--;
            } else if (!is_abs) {
                segments[nseg++] = "..";
            }
            /* if absolute, just skip (can't go above root) */
        } else {
            segments[nseg++] = tok;
        }
        tok = strtok(NULL, "/");
    }

    /* Rebuild */
    int bufsize = len + 2;
    char *result = fig_alloc(bufsize);
    int pos = 0;

    if (is_abs) result[pos++] = '/';

    for (int i = 0; i < nseg; i++) {
        if (i > 0) result[pos++] = '/';
        int slen = (int)strlen(segments[i]);
        memcpy(result + pos, segments[i], slen);
        pos += slen;
    }

    if (pos == 0) {
        result[pos++] = '.';
    }
    result[pos] = '\0';

    fig_free(tmp);
    return result;
}

/* ------------------------------------------------------------------ */
/*  1. Componentes                                                    */
/* ------------------------------------------------------------------ */

/* path.basename(path) → string */
static FigValue path_basename(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.basename(path) expects a string");
        return fig_null();
    }
    char *tmp = fig_strdup(args[0].as.string);
    char *base = basename(tmp);
    FigValue result = fig_string(base);
    fig_free(tmp);
    return result;
}

/* path.dirname(path) → string */
static FigValue path_dirname(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.dirname(path) expects a string");
        return fig_null();
    }
    char *tmp = fig_strdup(args[0].as.string);
    char *dir = dirname(tmp);
    FigValue result = fig_string(dir);
    fig_free(tmp);
    return result;
}

/* path.extname(path) → string  (e.g. ".txt") */
static FigValue path_extname(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.extname(path) expects a string");
        return fig_null();
    }
    /* Get the basename first */
    char *tmp = fig_strdup(args[0].as.string);
    char *base = basename(tmp);
    const char *dot = last_dot(base);
    FigValue result = dot ? fig_string(dot) : fig_string("");
    fig_free(tmp);
    return result;
}

/* path.stem(path) → string  (filename without extension) */
static FigValue path_stem(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.stem(path) expects a string");
        return fig_null();
    }
    char *tmp = fig_strdup(args[0].as.string);
    char *base = basename(tmp);
    char *dot = (char *)last_dot(base);
    if (dot) *dot = '\0';  /* Truncate at the dot */
    FigValue result = fig_string(base);
    fig_free(tmp);
    return result;
}

/* path.parse(path) → object {root, dir, base, ext, name} */
static FigValue path_parse(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.parse(path) expects a string");
        return fig_null();
    }
    const char *path = args[0].as.string;
    FigObject *obj = fig_object_new();

    /* root */
    if (path[0] == '/') {
        fig_object_set(obj, "root", fig_string("/"));
    } else {
        fig_object_set(obj, "root", fig_string(""));
    }

    /* dir */
    char *tmp1 = fig_strdup(path);
    char *dir = dirname(tmp1);
    fig_object_set(obj, "dir", fig_string(dir));
    fig_free(tmp1);

    /* base */
    char *tmp2 = fig_strdup(path);
    char *base = basename(tmp2);

    fig_object_set(obj, "base", fig_string(base));

    /* ext and name */
    const char *dot = last_dot(base);
    if (dot) {
        fig_object_set(obj, "ext", fig_string(dot));
        /* name = base without ext */
        int namelen = (int)(dot - base);
        char *namebuf = fig_alloc(namelen + 1);
        memcpy(namebuf, base, namelen);
        namebuf[namelen] = '\0';
        fig_object_set(obj, "name", fig_string(namebuf));
        fig_free(namebuf);
    } else {
        fig_object_set(obj, "ext", fig_string(""));
        fig_object_set(obj, "name", fig_string(base));
    }

    fig_free(tmp2);
    return fig_object(obj);
}

/* path.format(obj) → string */
static FigValue path_format(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_OBJECT) {
        fig_runtime_error(state, 0, "path.format(obj) expects an object");
        return fig_null();
    }
    FigObject *obj = args[0].as.object;

    FigValue *dir  = fig_object_get(obj, "dir");
    FigValue *base = fig_object_get(obj, "base");
    FigValue *name = fig_object_get(obj, "name");
    FigValue *ext  = fig_object_get(obj, "ext");

    /* If base is provided, use dir + "/" + base */
    /* If only name/ext, use dir + "/" + name + ext */
    char buf[PATH_MAX];
    buf[0] = '\0';

    const char *d = (dir && dir->type == VAL_STRING) ? dir->as.string : "";
    int dlen = (int)strlen(d);

    if (base && base->type == VAL_STRING && strlen(base->as.string) > 0) {
        if (dlen > 0) {
            snprintf(buf, PATH_MAX, "%s/%s", d, base->as.string);
        } else {
            snprintf(buf, PATH_MAX, "%s", base->as.string);
        }
    } else {
        const char *n = (name && name->type == VAL_STRING) ? name->as.string : "";
        const char *e = (ext && ext->type == VAL_STRING) ? ext->as.string : "";
        if (dlen > 0) {
            snprintf(buf, PATH_MAX, "%s/%s%s", d, n, e);
        } else {
            snprintf(buf, PATH_MAX, "%s%s", n, e);
        }
    }

    return fig_string(buf);
}

/* path.segments(path) → list */
static FigValue path_segments(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.segments(path) expects a string");
        return fig_null();
    }
    FigList *list = fig_list_new();
    char *tmp = fig_strdup(args[0].as.string);

    char *tok = strtok(tmp, "/");
    while (tok) {
        fig_list_push(list, fig_string(tok));
        tok = strtok(NULL, "/");
    }

    fig_free(tmp);
    return fig_list(list);
}

/* ------------------------------------------------------------------ */
/*  2. Construção                                                     */
/* ------------------------------------------------------------------ */

/* path.join(...parts) → string */
static FigValue path_join(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1) return fig_string(".");

    /* Calculate total length */
    int total = 0;
    for (int i = 0; i < argc; i++) {
        if (args[i].type == VAL_STRING)
            total += (int)strlen(args[i].as.string) + 1;
    }
    if (total == 0) return fig_string(".");

    char *buf = fig_alloc(total + 1);
    int pos = 0;

    for (int i = 0; i < argc; i++) {
        if (args[i].type != VAL_STRING) continue;
        const char *part = args[i].as.string;
        int plen = (int)strlen(part);
        if (plen == 0) continue;

        if (pos > 0 && buf[pos - 1] != '/' && part[0] != '/') {
            buf[pos++] = '/';
        }
        memcpy(buf + pos, part, plen);
        pos += plen;
    }
    buf[pos] = '\0';

    /* Normalize the joined result */
    char *norm = normalize_path(buf);
    FigValue result = fig_string(norm);
    fig_free(buf);
    fig_free(norm);
    return result;
}

/* path.normalize(path) → string */
static FigValue path_normalize(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.normalize(path) expects a string");
        return fig_null();
    }
    char *norm = normalize_path(args[0].as.string);
    FigValue result = fig_string(norm);
    fig_free(norm);
    return result;
}

/* path.resolve(...parts) → string (resolve to absolute path) */
static FigValue path_resolve(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof(cwd))) {
        fig_runtime_error(state, 0, "path.resolve: cannot get cwd");
        return fig_null();
    }

    /* Start from cwd, then apply each part */
    char result[PATH_MAX];
    snprintf(result, PATH_MAX, "%s", cwd);

    for (int i = 0; i < argc; i++) {
        if (args[i].type != VAL_STRING) continue;
        const char *part = args[i].as.string;
        if (strlen(part) == 0) continue;

        if (part[0] == '/') {
            /* Absolute path resets */
            snprintf(result, PATH_MAX, "%s", part);
        } else {
            /* Append to current */
            int rlen = (int)strlen(result);
            if (rlen > 0 && result[rlen - 1] != '/') {
                strncat(result, "/", PATH_MAX - rlen - 1);
            }
            strncat(result, part, PATH_MAX - (int)strlen(result) - 1);
        }
    }

    /* Normalize the final result */
    char *norm = normalize_path(result);
    FigValue ret = fig_string(norm);
    fig_free(norm);
    return ret;
}

/* path.relative(from, to) → string */
static FigValue path_relative(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "path.relative(from, to) expects two strings");
        return fig_null();
    }

    /* Normalize both paths */
    char *from = normalize_path(args[0].as.string);
    char *to   = normalize_path(args[1].as.string);

    /* Split into segments */
    char *from_copy = fig_strdup(from);
    char *to_copy   = fig_strdup(to);

    char *from_segs[256], *to_segs[256];
    int nfrom = 0, nto = 0;

    char *tok = strtok(from_copy, "/");
    while (tok && nfrom < 256) { from_segs[nfrom++] = tok; tok = strtok(NULL, "/"); }
    tok = strtok(to_copy, "/");
    while (tok && nto < 256) { to_segs[nto++] = tok; tok = strtok(NULL, "/"); }

    /* Find common prefix length */
    int common = 0;
    while (common < nfrom && common < nto &&
           strcmp(from_segs[common], to_segs[common]) == 0) {
        common++;
    }

    /* Build relative path */
    char buf[PATH_MAX];
    int pos = 0;

    /* Go up from 'from' to common ancestor */
    for (int i = common; i < nfrom; i++) {
        if (pos > 0) buf[pos++] = '/';
        buf[pos++] = '.'; buf[pos++] = '.';
    }

    /* Go down to 'to' */
    for (int i = common; i < nto; i++) {
        if (pos > 0) buf[pos++] = '/';
        int slen = (int)strlen(to_segs[i]);
        memcpy(buf + pos, to_segs[i], slen);
        pos += slen;
    }

    if (pos == 0) { buf[pos++] = '.'; }
    buf[pos] = '\0';

    fig_free(from);
    fig_free(to);
    fig_free(from_copy);
    fig_free(to_copy);

    return fig_string(buf);
}

/* ------------------------------------------------------------------ */
/*  3. Consulta                                                       */
/* ------------------------------------------------------------------ */

/* path.isAbsolute(path) → bool */
static FigValue path_isAbsolute(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.isAbsolute(path) expects a string");
        return fig_bool(0);
    }
    return fig_bool(args[0].as.string[0] == '/');
}

/* path.isRelative(path) → bool */
static FigValue path_isRelative(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.isRelative(path) expects a string");
        return fig_bool(0);
    }
    return fig_bool(args[0].as.string[0] != '/');
}

/* path.hasExt(path, ext?) → bool */
static FigValue path_hasExt(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) return fig_bool(0);

    char *tmp = fig_strdup(args[0].as.string);
    char *base = basename(tmp);
    const char *dot = last_dot(base);

    if (!dot) {
        fig_free(tmp);
        return fig_bool(0);
    }

    if (argc >= 2 && args[1].type == VAL_STRING) {
        /* Check specific extension */
        const char *want = args[1].as.string;
        /* Allow both ".txt" and "txt" */
        if (want[0] == '.') {
            int match = (strcmp(dot, want) == 0);
            fig_free(tmp);
            return fig_bool(match);
        } else {
            int match = (strcmp(dot + 1, want) == 0);
            fig_free(tmp);
            return fig_bool(match);
        }
    }

    fig_free(tmp);
    return fig_bool(1);  /* Has some extension */
}

/* ------------------------------------------------------------------ */
/*  4. Transformação                                                  */
/* ------------------------------------------------------------------ */

/* path.changeExt(path, newExt) → string */
static FigValue path_changeExt(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "path.changeExt(path, ext) expects two strings");
        return fig_null();
    }
    const char *path = args[0].as.string;
    const char *newext = args[1].as.string;

    /* Find the last dot in the basename part */
    const char *sep = last_sep(path);
    const char *base_start = sep ? sep + 1 : path;
    const char *dot = last_dot(base_start);

    char buf[PATH_MAX];
    if (dot) {
        int prefix_len = (int)(dot - path);
        memcpy(buf, path, prefix_len);
        /* Ensure newext starts with dot */
        if (newext[0] == '.') {
            snprintf(buf + prefix_len, PATH_MAX - prefix_len, "%s", newext);
        } else {
            buf[prefix_len] = '.';
            snprintf(buf + prefix_len + 1, PATH_MAX - prefix_len - 1,
                     "%s", newext);
        }
    } else {
        /* No extension, just append */
        if (newext[0] == '.') {
            snprintf(buf, PATH_MAX, "%s%s", path, newext);
        } else {
            snprintf(buf, PATH_MAX, "%s.%s", path, newext);
        }
    }

    return fig_string(buf);
}

/* path.removeExt(path) → string */
static FigValue path_removeExt(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.removeExt(path) expects a string");
        return fig_null();
    }
    const char *path = args[0].as.string;
    const char *sep = last_sep(path);
    const char *base_start = sep ? sep + 1 : path;
    const char *dot = last_dot(base_start);

    if (!dot) return fig_string(path);

    int prefix_len = (int)(dot - path);
    char *buf = fig_alloc(prefix_len + 1);
    memcpy(buf, path, prefix_len);
    buf[prefix_len] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    return result;
}

/* path.expand(path) → string  (expand ~ to home) */
static FigValue path_expand(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.expand(path) expects a string");
        return fig_null();
    }
    const char *path = args[0].as.string;

    if (path[0] != '~') return fig_string(path);

    const char *home = getenv("HOME");
    if (!home) return fig_string(path);

    /* ~/rest or just ~ */
    if (path[1] == '\0') {
        return fig_string(home);
    } else if (path[1] == '/') {
        char buf[PATH_MAX];
        snprintf(buf, PATH_MAX, "%s%s", home, path + 1);
        return fig_string(buf);
    }

    /* ~user form not supported, return as-is */
    return fig_string(path);
}

/* path.addSep(path) → string  (ensure trailing /) */
static FigValue path_addSep(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.addSep(path) expects a string");
        return fig_null();
    }
    const char *path = args[0].as.string;
    int len = (int)strlen(path);

    if (len == 0) return fig_string("/");
    if (path[len - 1] == '/') return fig_string(path);

    char *buf = fig_alloc(len + 2);
    memcpy(buf, path, len);
    buf[len] = '/';
    buf[len + 1] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    return result;
}

/* path.removeSep(path) → string  (remove trailing /) */
static FigValue path_removeSep(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "path.removeSep(path) expects a string");
        return fig_null();
    }
    const char *path = args[0].as.string;
    int len = (int)strlen(path);

    /* Don't remove the root "/" */
    if (len <= 1) return fig_string(path);

    while (len > 1 && path[len - 1] == '/') len--;

    char *buf = fig_alloc(len + 1);
    memcpy(buf, path, len);
    buf[len] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    return result;
}

/* ------------------------------------------------------------------ */
/*  5. Sistema                                                        */
/* ------------------------------------------------------------------ */

/* path.cwd() → string */
static FigValue path_cwd(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)udata;
    char buf[PATH_MAX];
    if (!getcwd(buf, sizeof(buf))) {
        fig_runtime_error(state, 0, "path.cwd: cannot get working directory");
        return fig_null();
    }
    return fig_string(buf);
}

/* path.home() → string */
static FigValue path_home(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)udata;
    const char *home = getenv("HOME");
    if (!home) {
        fig_runtime_error(state, 0, "path.home: HOME not set");
        return fig_null();
    }
    return fig_string(home);
}

/* ------------------------------------------------------------------ */
/*  6. Utilitários                                                    */
/* ------------------------------------------------------------------ */

/* path.commonPrefix(...paths) → string */
static FigValue path_commonPrefix(FigValue *args, int argc,
                                   struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0,
            "path.commonPrefix(...paths) expects at least one string");
        return fig_string("");
    }

    /* Validate all args are strings */
    for (int i = 0; i < argc; i++) {
        if (args[i].type != VAL_STRING) {
            fig_runtime_error(state, 0,
                "path.commonPrefix: all arguments must be strings");
            return fig_string("");
        }
    }

    if (argc == 1) return fig_string(args[0].as.string);

    /* Find char-by-char common prefix */
    const char *first = args[0].as.string;
    int prefix_len = (int)strlen(first);

    for (int i = 1; i < argc; i++) {
        const char *s = args[i].as.string;
        int j = 0;
        while (j < prefix_len && s[j] != '\0' && first[j] == s[j]) j++;
        prefix_len = j;
    }

    /* Trim to last separator for path-aware prefix */
    int last_slash = -1;
    for (int i = 0; i < prefix_len; i++) {
        if (first[i] == '/') last_slash = i;
    }

    /* If the prefix itself is a complete segment match for all strings,
       keep it.  Otherwise trim to last separator. */
    int use_len = prefix_len;
    for (int i = 0; i < argc; i++) {
        const char *s = args[i].as.string;
        if (s[prefix_len] != '\0' && s[prefix_len] != '/') {
            /* Not a clean boundary — trim to last slash */
            use_len = (last_slash >= 0) ? last_slash : 0;
            break;
        }
    }

    if (use_len == 0 && first[0] == '/') use_len = 1; /* Keep root */

    char *buf = fig_alloc(use_len + 1);
    memcpy(buf, first, use_len);
    buf[use_len] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    return result;
}

/* path.glob(path, pattern) → bool  (glob matching) */
static FigValue path_glob(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "path.glob(path, pattern) expects two strings");
        return fig_bool(0);
    }
    int r = fnmatch(args[1].as.string, args[0].as.string, 0);
    return fig_bool(r == 0);
}

/* path.tempDir() → string */
static FigValue path_tempDir(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    const char *tmp = getenv("TMPDIR");
    if (!tmp) tmp = "/tmp";
    return fig_string(tmp);
}

/* ------------------------------------------------------------------ */
/*  Module init                                                       */
/* ------------------------------------------------------------------ */

FigValue path_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* 1. Componentes */
    fig_object_set(obj, "basename",  fig_native_fn("basename",  path_basename,  NULL));
    fig_object_set(obj, "dirname",   fig_native_fn("dirname",   path_dirname,   NULL));
    fig_object_set(obj, "extname",   fig_native_fn("extname",   path_extname,   NULL));
    fig_object_set(obj, "stem",      fig_native_fn("stem",      path_stem,      NULL));
    fig_object_set(obj, "parse",     fig_native_fn("parse",     path_parse,     NULL));
    fig_object_set(obj, "format",    fig_native_fn("format",    path_format,    NULL));
    fig_object_set(obj, "segments",  fig_native_fn("segments",  path_segments,  NULL));

    /* 2. Construção */
    fig_object_set(obj, "join",      fig_native_fn("join",      path_join,      NULL));
    fig_object_set(obj, "normalize", fig_native_fn("normalize", path_normalize, NULL));
    fig_object_set(obj, "resolve",   fig_native_fn("resolve",   path_resolve,   NULL));
    fig_object_set(obj, "relative",  fig_native_fn("relative",  path_relative,  NULL));

    /* 3. Consulta */
    fig_object_set(obj, "isAbsolute", fig_native_fn("isAbsolute", path_isAbsolute, NULL));
    fig_object_set(obj, "isRelative", fig_native_fn("isRelative", path_isRelative, NULL));
    fig_object_set(obj, "hasExt",     fig_native_fn("hasExt",     path_hasExt,     NULL));

    /* 4. Transformação */
    fig_object_set(obj, "changeExt", fig_native_fn("changeExt", path_changeExt, NULL));
    fig_object_set(obj, "removeExt", fig_native_fn("removeExt", path_removeExt, NULL));
    fig_object_set(obj, "expand",    fig_native_fn("expand",    path_expand,    NULL));
    fig_object_set(obj, "addSep",    fig_native_fn("addSep",    path_addSep,    NULL));
    fig_object_set(obj, "removeSep", fig_native_fn("removeSep", path_removeSep, NULL));

    /* 5. Sistema */
    fig_object_set(obj, "cwd",       fig_native_fn("cwd",       path_cwd,       NULL));
    fig_object_set(obj, "home",      fig_native_fn("home",      path_home,      NULL));
    fig_object_set(obj, "sep",       fig_string("/"));
    fig_object_set(obj, "delimiter", fig_string(":"));

    /* 6. Utilitários */
    fig_object_set(obj, "commonPrefix", fig_native_fn("commonPrefix", path_commonPrefix, NULL));
    fig_object_set(obj, "glob",        fig_native_fn("glob",        path_glob,        NULL));
    fig_object_set(obj, "tempDir",      fig_native_fn("tempDir",      path_tempDir,      NULL));

    return fig_object(obj);
}
