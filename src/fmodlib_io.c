/*
** fmodlib_io.c — I/O builtin module for FigC
**
** Provides: readFile, readLines, readBytes,
**           writeFile, appendFile, writeLines, writeBytes,
**           exists, isFile, isDir, fileSize, stat,
**           rename, copy, remove, mkdir, rmdir,
**           listDir, glob,
**           absPath, baseName, dirName, extension, join,
**           input, tempDir, tempFile.
**
** Pure C — POSIX. No external dependencies.
*/

#include "fmodlib_io.h"
#include "fmem.h"
#include "ferror.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <glob.h>
#include <limits.h>
#include <libgen.h>

/* ================================================================
** Leitura de Arquivos
** ================================================================ */

/* io.readFile(path) → string | null */
static FigValue io_readFile(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.readFile(path) expects a string");
        return fig_null();
    }
    FILE *f = fopen(args[0].as.string, "rb");
    if (!f) return fig_null();

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *buf = fig_alloc((int)size + 1);
    long read_count = (long)fread(buf, 1, (size_t)size, f);
    buf[read_count] = '\0';
    fclose(f);

    FigValue result = fig_string(buf);
    fig_free(buf);
    return result;
}

/* io.readLines(path) → list | null */
static FigValue io_readLines(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.readLines(path) expects a string");
        return fig_null();
    }
    FILE *f = fopen(args[0].as.string, "r");
    if (!f) return fig_null();

    FigList *list = fig_list_new();
    char line[8192];
    while (fgets(line, (int)sizeof(line), f)) {
        /* Remove trailing newline */
        int len = (int)strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        fig_list_push(list, fig_string(line));
    }
    fclose(f);
    return fig_list(list);
}

/* io.readBytes(path) → list | null */
static FigValue io_readBytes(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.readBytes(path) expects a string");
        return fig_null();
    }
    FILE *f = fopen(args[0].as.string, "rb");
    if (!f) return fig_null();

    FigList *list = fig_list_new();
    int c;
    while ((c = fgetc(f)) != EOF) {
        fig_list_push(list, fig_int(c));
    }
    fclose(f);
    return fig_list(list);
}

/* ================================================================
** Escrita de Arquivos
** ================================================================ */

/* io.writeFile(path, content) → bool */
static FigValue io_writeFile(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.writeFile(path, content) expects two strings");
        return fig_bool(0);
    }
    FILE *f = fopen(args[0].as.string, "wb");
    if (!f) return fig_bool(0);
    int len = (int)strlen(args[1].as.string);
    int written = (int)fwrite(args[1].as.string, 1, (size_t)len, f);
    fclose(f);
    return fig_bool(written == len);
}

/* io.appendFile(path, content) → bool */
static FigValue io_appendFile(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.appendFile(path, content) expects two strings");
        return fig_bool(0);
    }
    FILE *f = fopen(args[0].as.string, "ab");
    if (!f) return fig_bool(0);
    int len = (int)strlen(args[1].as.string);
    int written = (int)fwrite(args[1].as.string, 1, (size_t)len, f);
    fclose(f);
    return fig_bool(written == len);
}

/* io.writeLines(path, lines) → bool */
static FigValue io_writeLines(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "io.writeLines(path, lines) expects a string and a list");
        return fig_bool(0);
    }
    FILE *f = fopen(args[0].as.string, "w");
    if (!f) return fig_bool(0);
    FigList *list = args[1].as.list;
    for (int i = 0; i < list->count; i++) {
        char *s = fig_value_tostring(list->items[i]);
        fputs(s, f);
        fputc('\n', f);
        fig_free(s);
    }
    fclose(f);
    return fig_bool(1);
}

/* io.writeBytes(path, bytes) → bool */
static FigValue io_writeBytes(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "io.writeBytes(path, bytes) expects a string and a list");
        return fig_bool(0);
    }
    FILE *f = fopen(args[0].as.string, "wb");
    if (!f) return fig_bool(0);
    FigList *list = args[1].as.list;
    for (int i = 0; i < list->count; i++) {
        if (list->items[i].type == VAL_INT) {
            unsigned char b = (unsigned char)(list->items[i].as.integer & 0xFF);
            fwrite(&b, 1, 1, f);
        }
    }
    fclose(f);
    return fig_bool(1);
}

/* ================================================================
** Informações de Arquivos
** ================================================================ */

/* io.exists(path) → bool */
static FigValue io_exists(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.exists(path) expects a string");
        return fig_bool(0);
    }
    struct stat st;
    return fig_bool(stat(args[0].as.string, &st) == 0);
}

/* io.isFile(path) → bool */
static FigValue io_isFile(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.isFile(path) expects a string");
        return fig_bool(0);
    }
    struct stat st;
    if (stat(args[0].as.string, &st) != 0) return fig_bool(0);
    return fig_bool(S_ISREG(st.st_mode));
}

/* io.isDir(path) → bool */
static FigValue io_isDir(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.isDir(path) expects a string");
        return fig_bool(0);
    }
    struct stat st;
    if (stat(args[0].as.string, &st) != 0) return fig_bool(0);
    return fig_bool(S_ISDIR(st.st_mode));
}

/* io.fileSize(path) → int */
static FigValue io_fileSize(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.fileSize(path) expects a string");
        return fig_int(-1);
    }
    struct stat st;
    if (stat(args[0].as.string, &st) != 0) return fig_int(-1);
    return fig_int((fig_Integer)st.st_size);
}

/* io.stat(path) → object | null */
static FigValue io_stat_fn(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.stat(path) expects a string");
        return fig_null();
    }
    struct stat st;
    if (stat(args[0].as.string, &st) != 0) return fig_null();

    FigObject *obj = fig_object_new();
    fig_object_set(obj, "size", fig_int((fig_Integer)st.st_size));
    fig_object_set(obj, "isFile", fig_bool(S_ISREG(st.st_mode)));
    fig_object_set(obj, "isDir", fig_bool(S_ISDIR(st.st_mode)));
    fig_object_set(obj, "modified", fig_int((fig_Integer)st.st_mtime));
    fig_object_set(obj, "accessed", fig_int((fig_Integer)st.st_atime));
    fig_object_set(obj, "created", fig_int((fig_Integer)st.st_ctime));
    fig_object_set(obj, "permissions", fig_int((fig_Integer)(st.st_mode & 0777)));
    return fig_object(obj);
}

/* ================================================================
** Manipulação de Arquivos e Diretórios
** ================================================================ */

/* io.rename(oldPath, newPath) → bool */
static FigValue io_rename_fn(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.rename(old, new) expects two strings");
        return fig_bool(0);
    }
    return fig_bool(rename(args[0].as.string, args[1].as.string) == 0);
}

/* io.copy(src, dst) → bool */
static FigValue io_copy(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.copy(src, dst) expects two strings");
        return fig_bool(0);
    }
    FILE *src = fopen(args[0].as.string, "rb");
    if (!src) return fig_bool(0);
    FILE *dst = fopen(args[1].as.string, "wb");
    if (!dst) { fclose(src); return fig_bool(0); }

    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), src)) > 0) {
        if (fwrite(buf, 1, n, dst) != n) {
            fclose(src);
            fclose(dst);
            return fig_bool(0);
        }
    }
    fclose(src);
    fclose(dst);
    return fig_bool(1);
}

/* io.remove(path) → bool */
static FigValue io_remove_fn(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.remove(path) expects a string");
        return fig_bool(0);
    }
    return fig_bool(remove(args[0].as.string) == 0);
}

/* io.mkdir(path) → bool */
static FigValue io_mkdir(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.mkdir(path) expects a string");
        return fig_bool(0);
    }
    return fig_bool(mkdir(args[0].as.string, 0755) == 0);
}

/* io.rmdir(path) → bool */
static FigValue io_rmdir(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.rmdir(path) expects a string");
        return fig_bool(0);
    }
    return fig_bool(rmdir(args[0].as.string) == 0);
}

/* ================================================================
** Listagem de Diretórios
** ================================================================ */

/* io.listDir(path) → list | null */
static FigValue io_listDir(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.listDir(path) expects a string");
        return fig_null();
    }
    DIR *d = opendir(args[0].as.string);
    if (!d) return fig_null();

    FigList *list = fig_list_new();
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        fig_list_push(list, fig_string(ent->d_name));
    }
    closedir(d);
    return fig_list(list);
}

/* io.glob(pattern) → list */
static FigValue io_glob_fn(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.glob(pattern) expects a string");
        return fig_list(fig_list_new());
    }
    glob_t g;
    FigList *list = fig_list_new();
    int ret = glob(args[0].as.string, GLOB_NOSORT, NULL, &g);
    if (ret == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++) {
            fig_list_push(list, fig_string(g.gl_pathv[i]));
        }
        globfree(&g);
    }
    return fig_list(list);
}

/* ================================================================
** Caminhos
** ================================================================ */

/* io.absPath(path) → string */
static FigValue io_absPath(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.absPath(path) expects a string");
        return fig_null();
    }
    char resolved[PATH_MAX + PATH_MAX];
    if (realpath(args[0].as.string, resolved) == NULL) {
        /* If file does not exist, build an absolute path manually */
        char cwd[PATH_MAX];
        if (getcwd(cwd, sizeof(cwd)) == NULL) return fig_null();
        snprintf(resolved, sizeof(resolved), "%s/%s", cwd, args[0].as.string);
    }
    return fig_string(resolved);
}

/* io.baseName(path) → string */
static FigValue io_baseName(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.baseName(path) expects a string");
        return fig_null();
    }
    /* basename() may modify its argument, so we copy */
    char *tmp = fig_strdup(args[0].as.string);
    char *base = basename(tmp);
    FigValue result = fig_string(base);
    fig_free(tmp);
    return result;
}

/* io.dirName(path) → string */
static FigValue io_dirName(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.dirName(path) expects a string");
        return fig_null();
    }
    char *tmp = fig_strdup(args[0].as.string);
    char *dir = dirname(tmp);
    FigValue result = fig_string(dir);
    fig_free(tmp);
    return result;
}

/* io.extension(path) → string */
static FigValue io_extension(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "io.extension(path) expects a string");
        return fig_string("");
    }
    /* Find last '.' after last '/' */
    const char *path = args[0].as.string;
    const char *slash = strrchr(path, '/');
    const char *dot = strrchr(path, '.');

    if (!dot || (slash && dot < slash)) {
        return fig_string("");
    }
    return fig_string(dot);
}

/* io.join(...parts) → string */
static FigValue io_join(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1) return fig_string("");

    /* Calculate total length */
    int total = 0;
    for (int i = 0; i < argc; i++) {
        if (args[i].type == VAL_STRING)
            total += (int)strlen(args[i].as.string) + 1; /* +1 for separator */
    }

    char *buf = fig_alloc(total + 1);
    int pos = 0;

    for (int i = 0; i < argc; i++) {
        if (args[i].type != VAL_STRING) continue;
        const char *part = args[i].as.string;
        int plen = (int)strlen(part);
        if (plen == 0) continue;

        if (pos > 0 && buf[pos - 1] != '/' && part[0] != '/') {
            buf[pos++] = '/';
        } else if (pos > 0 && buf[pos - 1] == '/' && part[0] == '/') {
            part++;
            plen--;
        }
        memcpy(buf + pos, part, plen);
        pos += plen;
    }
    buf[pos] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    return result;
}

/* ================================================================
** Entrada do Usuário
** ================================================================ */

/* io.input(prompt?) → string */
static FigValue io_input(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc > 0 && args[0].type == VAL_STRING) {
        fputs(args[0].as.string, stdout);
        fflush(stdout);
    }
    char line[8192];
    if (fgets(line, (int)sizeof(line), stdin) == NULL) {
        return fig_string("");
    }
    /* Remove trailing newline */
    int len = (int)strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
        line[--len] = '\0';
    return fig_string(line);
}

/* ================================================================
** Temporários
** ================================================================ */

/* io.tempDir() → string */
static FigValue io_tempDir(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    const char *tmp = getenv("TMPDIR");
    if (!tmp) tmp = "/tmp";
    return fig_string(tmp);
}

/* io.tempFile(prefix?) → string */
static FigValue io_tempFile(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    const char *prefix = "fig_";
    if (argc > 0 && args[0].type == VAL_STRING) {
        prefix = args[0].as.string;
    }
    const char *tmp = getenv("TMPDIR");
    if (!tmp) tmp = "/tmp";

    char template[PATH_MAX];
    snprintf(template, sizeof(template), "%s/%sXXXXXX", tmp, prefix);

    int fd = mkstemp(template);
    if (fd < 0) {
        fig_runtime_error(state, 0, "io.tempFile: failed to create temp file");
        return fig_null();
    }
    close(fd);
    return fig_string(template);
}

/* ================================================================
** Module Initialization
** ================================================================ */

FigValue io_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Leitura */
    fig_object_set(obj, "readFile",   fig_native_fn("readFile",   io_readFile,   NULL));
    fig_object_set(obj, "readLines",  fig_native_fn("readLines",  io_readLines,  NULL));
    fig_object_set(obj, "readBytes",  fig_native_fn("readBytes",  io_readBytes,  NULL));

    /* Escrita */
    fig_object_set(obj, "writeFile",  fig_native_fn("writeFile",  io_writeFile,  NULL));
    fig_object_set(obj, "appendFile", fig_native_fn("appendFile", io_appendFile, NULL));
    fig_object_set(obj, "writeLines", fig_native_fn("writeLines", io_writeLines, NULL));
    fig_object_set(obj, "writeBytes", fig_native_fn("writeBytes", io_writeBytes, NULL));

    /* Informações */
    fig_object_set(obj, "exists",   fig_native_fn("exists",   io_exists,   NULL));
    fig_object_set(obj, "isFile",   fig_native_fn("isFile",   io_isFile,   NULL));
    fig_object_set(obj, "isDir",    fig_native_fn("isDir",    io_isDir,    NULL));
    fig_object_set(obj, "fileSize", fig_native_fn("fileSize", io_fileSize, NULL));
    fig_object_set(obj, "stat",     fig_native_fn("stat",     io_stat_fn,  NULL));

    /* Manipulação */
    fig_object_set(obj, "rename", fig_native_fn("rename", io_rename_fn, NULL));
    fig_object_set(obj, "copy",   fig_native_fn("copy",   io_copy,      NULL));
    fig_object_set(obj, "remove", fig_native_fn("remove", io_remove_fn, NULL));
    fig_object_set(obj, "mkdir",  fig_native_fn("mkdir",  io_mkdir,     NULL));
    fig_object_set(obj, "rmdir",  fig_native_fn("rmdir",  io_rmdir,     NULL));

    /* Listagem */
    fig_object_set(obj, "listDir", fig_native_fn("listDir", io_listDir,  NULL));
    fig_object_set(obj, "glob",    fig_native_fn("glob",    io_glob_fn,  NULL));

    /* Caminhos */
    fig_object_set(obj, "absPath",   fig_native_fn("absPath",   io_absPath,   NULL));
    fig_object_set(obj, "baseName",  fig_native_fn("baseName",  io_baseName,  NULL));
    fig_object_set(obj, "dirName",   fig_native_fn("dirName",   io_dirName,   NULL));
    fig_object_set(obj, "extension", fig_native_fn("extension", io_extension, NULL));
    fig_object_set(obj, "join",      fig_native_fn("join",      io_join,      NULL));

    /* Entrada */
    fig_object_set(obj, "input", fig_native_fn("input", io_input, NULL));

    /* Temporários */
    fig_object_set(obj, "tempDir",  fig_native_fn("tempDir",  io_tempDir,  NULL));
    fig_object_set(obj, "tempFile", fig_native_fn("tempFile", io_tempFile, NULL));

    return fig_object(obj);
}
