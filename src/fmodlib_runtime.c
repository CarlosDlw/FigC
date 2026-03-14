/*
** fmodlib_runtime.c — runtime introspection module for FigC
*/

#include "fmodlib_runtime.h"
#include "ferror.h"
#include "figconf.h"

#include <stdlib.h>
#include <time.h>
#include <unistd.h>


/* ================================================================
** Type introspection
** ================================================================ */

static const char *type_name(FigValueType t) {
    switch (t) {
        case VAL_NULL:       return "null";
        case VAL_BOOL:       return "bool";
        case VAL_INT:        return "int";
        case VAL_FLOAT:      return "float";
        case VAL_STRING:     return "string";
        case VAL_LIST:       return "list";
        case VAL_OBJECT:     return "object";
        case VAL_FUNCTION:   return "function";
        case VAL_STRUCT_DEF: return "struct_def";
        case VAL_INSTANCE:   return "instance";
        case VAL_ENUM:       return "enum";
        case VAL_NATIVE_FN:  return "native_fn";
        case VAL_FUTURE:     return "future";
    }
    return "unknown";
}

static FigValue rt_type(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "runtime.type(value) expects 1 argument");
        return fig_null();
    }
    return fig_string(type_name(args[0].type));
}


/* ================================================================
** Interpreter info
** ================================================================ */

static FigValue rt_version(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_string(FIG_VERSION);
}

static FigValue rt_platform(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
#if defined(__linux__)
    return fig_string("linux");
#elif defined(__APPLE__)
    return fig_string("macos");
#elif defined(_WIN32)
    return fig_string("windows");
#elif defined(__FreeBSD__)
    return fig_string("freebsd");
#else
    return fig_string("unknown");
#endif
}

static FigValue rt_arch(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
#if defined(__x86_64__) || defined(_M_X64)
    return fig_string("x86_64");
#elif defined(__i386__) || defined(_M_IX86)
    return fig_string("x86");
#elif defined(__aarch64__) || defined(_M_ARM64)
    return fig_string("aarch64");
#elif defined(__arm__) || defined(_M_ARM)
    return fig_string("arm");
#elif defined(__riscv)
    return fig_string("riscv");
#else
    return fig_string("unknown");
#endif
}


/* ================================================================
** Process / environment
** ================================================================ */

static FigValue rt_exit(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    int code = 0;
    if (argc >= 1) {
        if (args[0].type != VAL_INT) {
            fig_runtime_error(state, 0, "runtime.exit(code) expects an int");
            return fig_null();
        }
        code = (int)args[0].as.integer;
    }
    exit(code);
    return fig_null(); /* unreachable */
}

static FigValue rt_env(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "runtime.env(key) expects a string");
        return fig_null();
    }
    const char *val = getenv(args[0].as.string);
    if (!val) return fig_null();
    return fig_string(val);
}

static FigValue rt_setEnv(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "runtime.setEnv(key, value) expects two strings");
        return fig_null();
    }
    setenv(args[0].as.string, args[1].as.string, 1);
    return fig_null();
}

static FigValue rt_pid(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_int((fig_Integer)getpid());
}

static FigValue rt_cwd(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)udata;
    char buf[4096];
    if (getcwd(buf, sizeof(buf)) == NULL) {
        fig_runtime_error(state, 0, "runtime.cwd: failed to get working directory");
        return fig_null();
    }
    return fig_string(buf);
}

static FigValue rt_hostname(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)udata;
    char buf[256];
    if (gethostname(buf, sizeof(buf)) != 0) {
        fig_runtime_error(state, 0, "runtime.hostname: failed to get hostname");
        return fig_null();
    }
    buf[sizeof(buf) - 1] = '\0';
    return fig_string(buf);
}


/* ================================================================
** Timing
** ================================================================ */

static FigValue rt_clock(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    double ms = (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
    return fig_float(ms);
}

static FigValue rt_sleep(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "runtime.sleep(ms) expects an int");
        return fig_null();
    }
    long ms = (long)args[0].as.integer;
    if (ms > 0) {
        struct timespec req;
        req.tv_sec = ms / 1000;
        req.tv_nsec = (ms % 1000) * 1000000L;
        nanosleep(&req, NULL);
    }
    return fig_null();
}


/* ================================================================
** Module Initialization
** ================================================================ */

FigValue runtime_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Type introspection */
    fig_object_set(obj, "type",     fig_native_fn("type",     rt_type,     NULL));

    /* Interpreter info */
    fig_object_set(obj, "version",  fig_native_fn("version",  rt_version,  NULL));
    fig_object_set(obj, "platform", fig_native_fn("platform", rt_platform, NULL));
    fig_object_set(obj, "arch",     fig_native_fn("arch",     rt_arch,     NULL));

    /* Process / environment */
    fig_object_set(obj, "exit",     fig_native_fn("exit",     rt_exit,     NULL));
    fig_object_set(obj, "env",      fig_native_fn("env",      rt_env,      NULL));
    fig_object_set(obj, "setEnv",   fig_native_fn("setEnv",   rt_setEnv,   NULL));
    fig_object_set(obj, "pid",      fig_native_fn("pid",      rt_pid,      NULL));
    fig_object_set(obj, "cwd",      fig_native_fn("cwd",      rt_cwd,      NULL));
    fig_object_set(obj, "hostname", fig_native_fn("hostname", rt_hostname, NULL));

    /* Timing */
    fig_object_set(obj, "clock",    fig_native_fn("clock",    rt_clock,    NULL));
    fig_object_set(obj, "sleep",    fig_native_fn("sleep",    rt_sleep,    NULL));

    return fig_object(obj);
}
