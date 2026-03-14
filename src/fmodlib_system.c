/*
** fmodlib_system.c — system utilities module for FigC
*/

#include "fmodlib_system.h"
#include "fmem.h"
#include "ferror.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/sysinfo.h>
#include <sys/stat.h>
#include <locale.h>
#include <pwd.h>


/* ================================================================
** Static storage for script arguments
** ================================================================ */

static int    s_argc = 0;
static char **s_argv = NULL;

void system_set_args(int argc, char **argv) {
    s_argc = argc;
    s_argv = argv;
}


/* ================================================================
** Helpers
** ================================================================ */

/* Read all output from an open FILE* into a heap-allocated string. */
static char *read_stream(FILE *fp) {
    size_t cap = 1024, len = 0;
    char *buf = fig_alloc(cap);
    char tmp[512];
    while (fgets(tmp, sizeof(tmp), fp)) {
        size_t n = strlen(tmp);
        if (len + n + 1 > cap) {
            cap = (len + n + 1) * 2;
            buf = fig_realloc(buf, cap);
        }
        memcpy(buf + len, tmp, n);
        len += n;
    }
    buf[len] = '\0';
    return buf;
}

/* Strip trailing newline(s) from a string in-place. */
static void strip_trailing_newlines(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r'))
        s[--len] = '\0';
}


/* ================================================================
** Command Execution
** ================================================================ */

/* system.exec(cmd) → string (stdout, trailing newlines stripped) */
static FigValue sys_exec(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "system.exec(cmd) expects a string");
        return fig_null();
    }
    FILE *fp = popen(args[0].as.string, "r");
    if (!fp) {
        fig_runtime_error(state, 0, "system.exec: failed to execute command");
        return fig_null();
    }
    char *out = read_stream(fp);
    pclose(fp);
    strip_trailing_newlines(out);
    FigValue r = fig_string(out);
    fig_free(out);
    return r;
}

/* system.execAll(cmd) → {stdout, stderr, exitCode} */
static FigValue sys_execAll(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "system.execAll(cmd) expects a string");
        return fig_null();
    }
    const char *cmd = args[0].as.string;

    /* Create temp file for stderr */
    char errpath[] = "/tmp/fig_stderr_XXXXXX";
    int errfd = mkstemp(errpath);
    if (errfd < 0) {
        fig_runtime_error(state, 0, "system.execAll: cannot create temp file");
        return fig_null();
    }
    close(errfd);

    /* Build command: { cmd; } 2>errpath */
    size_t cmdlen = strlen(cmd) + strlen(errpath) + 16;
    char *full = fig_alloc(cmdlen);
    snprintf(full, cmdlen, "{ %s; } 2>%s", cmd, errpath);

    FILE *fp = popen(full, "r");
    fig_free(full);
    if (!fp) {
        unlink(errpath);
        fig_runtime_error(state, 0, "system.execAll: failed to execute command");
        return fig_null();
    }

    char *out = read_stream(fp);
    int status = pclose(fp);
    int exitcode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;

    /* Read stderr from temp file */
    FILE *ef = fopen(errpath, "r");
    char *err = NULL;
    if (ef) {
        err = read_stream(ef);
        fclose(ef);
    } else {
        err = fig_strdup("");
    }
    unlink(errpath);

    strip_trailing_newlines(out);
    strip_trailing_newlines(err);

    FigObject *obj = fig_object_new();
    fig_object_set(obj, "stdout",   fig_string(out));
    fig_object_set(obj, "stderr",   fig_string(err));
    fig_object_set(obj, "exitCode", fig_int(exitcode));

    fig_free(out);
    fig_free(err);
    return fig_object(obj);
}

/* system.which(cmd) → string | null */
static FigValue sys_which(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "system.which(cmd) expects a string");
        return fig_null();
    }
    const char *name = args[0].as.string;

    /* Reject names with path separators or shell meta-characters */
    for (const char *p = name; *p; p++) {
        if (*p == '/' || *p == ';' || *p == '&' || *p == '|' ||
            *p == '`' || *p == '$' || *p == '\n')
            return fig_null();
    }

    const char *pathenv = getenv("PATH");
    if (!pathenv) return fig_null();

    char *pathcopy = fig_strdup(pathenv);
    char *saveptr = NULL;
    char *dir = strtok_r(pathcopy, ":", &saveptr);
    char fullpath[1024];

    while (dir) {
        snprintf(fullpath, sizeof(fullpath), "%s/%s", dir, name);
        if (access(fullpath, X_OK) == 0) {
            fig_free(pathcopy);
            return fig_string(fullpath);
        }
        dir = strtok_r(NULL, ":", &saveptr);
    }
    fig_free(pathcopy);
    return fig_null();
}


/* ================================================================
** User Information
** ================================================================ */

/* system.user() → string */
static FigValue sys_user(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)udata;
    const char *u = getenv("USER");
    if (!u) {
        struct passwd *pw = getpwuid(getuid());
        u = pw ? pw->pw_name : NULL;
    }
    if (!u) {
        fig_runtime_error(state, 0, "system.user: cannot determine user");
        return fig_null();
    }
    return fig_string(u);
}

/* system.uid() → int */
static FigValue sys_uid(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_int((int)getuid());
}

/* system.gid() → int */
static FigValue sys_gid(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_int((int)getgid());
}

/* system.shell() → string | null */
static FigValue sys_shell(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    const char *sh = getenv("SHELL");
    return sh ? fig_string(sh) : fig_null();
}

/* system.isRoot() → bool */
static FigValue sys_isRoot(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_bool(getuid() == 0);
}


/* ================================================================
** System Information
** ================================================================ */

/* system.cpuCount() → int */
static FigValue sys_cpuCount(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return fig_int(n > 0 ? (int)n : 1);
}

/* system.totalMem() → int (bytes) */
static FigValue sys_totalMem(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    struct sysinfo si;
    if (sysinfo(&si) != 0) return fig_float(0.0);
    return fig_float((double)si.totalram * (double)si.mem_unit);
}

/* system.freeMem() → float (bytes) */
static FigValue sys_freeMem(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    struct sysinfo si;
    if (sysinfo(&si) != 0) return fig_float(0.0);
    return fig_float((double)si.freeram * (double)si.mem_unit);
}

/* system.uptime() → int (seconds) */
static FigValue sys_uptime(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    struct sysinfo si;
    if (sysinfo(&si) != 0) return fig_int(0);
    return fig_int((int)si.uptime);
}

/* system.loadAvg() → [float, float, float] */
static FigValue sys_loadAvg(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    double avg[3];
    if (getloadavg(avg, 3) < 0) {
        avg[0] = avg[1] = avg[2] = 0.0;
    }
    FigList *list = fig_list_new();
    fig_list_push(list, fig_float(avg[0]));
    fig_list_push(list, fig_float(avg[1]));
    fig_list_push(list, fig_float(avg[2]));
    return fig_list(list);
}

/* system.locale() → string */
static FigValue sys_locale(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    const char *loc = getenv("LANG");
    if (!loc) loc = setlocale(LC_ALL, NULL);
    if (!loc) loc = "C";
    return fig_string(loc);
}


/* ================================================================
** Process Control
** ================================================================ */

/* system.kill(pid, signal) → bool */
static FigValue sys_kill(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "system.kill(pid, signal) expects two integers");
        return fig_null();
    }
    int pid = args[0].as.integer;
    int sig = args[1].as.integer;
    return fig_bool(kill(pid, sig) == 0);
}

/* system.open(target) → bool (opens file/URL with default program) */
static FigValue sys_open(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "system.open(target) expects a string");
        return fig_null();
    }
    const char *target = args[0].as.string;

    /* Validate: reject shell meta-characters to prevent injection */
    for (const char *p = target; *p; p++) {
        if (*p == ';' || *p == '&' || *p == '|' || *p == '`' ||
            *p == '$' || *p == '\n' || *p == '(' || *p == ')') {
            fig_runtime_error(state, 0,
                "system.open: target contains invalid characters");
            return fig_bool(0);
        }
    }

    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "xdg-open '%s' >/dev/null 2>&1 &", target);
    int r = system(cmd);
    return fig_bool(r == 0);
}


/* ================================================================
** Module Initialization
** ================================================================ */

FigValue system_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Command Execution */
    fig_object_set(obj, "exec",    fig_native_fn("exec",    sys_exec,    NULL));
    fig_object_set(obj, "execAll", fig_native_fn("execAll", sys_execAll, NULL));
    fig_object_set(obj, "which",   fig_native_fn("which",   sys_which,   NULL));

    /* Script Arguments (property) */
    FigList *arglist = fig_list_new();
    for (int i = 0; i < s_argc; i++) {
        fig_list_push(arglist, fig_string(s_argv[i]));
    }
    fig_object_set(obj, "args", fig_list(arglist));

    /* User Information */
    fig_object_set(obj, "user",   fig_native_fn("user",   sys_user,   NULL));
    fig_object_set(obj, "uid",    fig_native_fn("uid",    sys_uid,    NULL));
    fig_object_set(obj, "gid",    fig_native_fn("gid",    sys_gid,    NULL));
    fig_object_set(obj, "shell",  fig_native_fn("shell",  sys_shell,  NULL));
    fig_object_set(obj, "isRoot", fig_native_fn("isRoot", sys_isRoot, NULL));

    /* System Information */
    fig_object_set(obj, "cpuCount", fig_native_fn("cpuCount", sys_cpuCount, NULL));
    fig_object_set(obj, "totalMem", fig_native_fn("totalMem", sys_totalMem, NULL));
    fig_object_set(obj, "freeMem",  fig_native_fn("freeMem",  sys_freeMem,  NULL));
    fig_object_set(obj, "uptime",   fig_native_fn("uptime",   sys_uptime,   NULL));
    fig_object_set(obj, "loadAvg",  fig_native_fn("loadAvg",  sys_loadAvg,  NULL));
    fig_object_set(obj, "locale",   fig_native_fn("locale",   sys_locale,   NULL));

    /* Process Control */
    fig_object_set(obj, "kill", fig_native_fn("kill", sys_kill, NULL));
    fig_object_set(obj, "open", fig_native_fn("open", sys_open, NULL));

    return fig_object(obj);
}
