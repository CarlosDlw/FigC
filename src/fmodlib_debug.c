/*
** fmodlib_debug.c — debug/inspection builtin module for FigC
**
** Provides: inspect, dump, keys, values, size,
**           timerStart, timerStop, elapsed, sleep,
**           log, info, warn, error, trace, setLevel,
**           snapshot, snapshots, clearSnapshots,
**           count, countGet, countReset.
**
** Pure C — uses only <time.h>, <sys/time.h>, <unistd.h>.
*/

#include "fmodlib_debug.h"
#include "fmem.h"
#include "ferror.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <unistd.h>

/* ================================================================
** Internal state — timers, log level, snapshots, counters
** ================================================================ */

/* --- Timers --- */
#define DBG_MAX_TIMERS 64

typedef struct {
    char label[64];
    struct timeval start;
    int active;
} DbgTimer;

static DbgTimer dbg_timers[DBG_MAX_TIMERS];
static int dbg_timer_count = 0;

static DbgTimer *find_timer(const char *label) {
    for (int i = 0; i < dbg_timer_count; i++) {
        if (dbg_timers[i].active && strcmp(dbg_timers[i].label, label) == 0)
            return &dbg_timers[i];
    }
    return NULL;
}

/* --- Log levels --- */
enum { LVL_TRACE = 0, LVL_INFO = 1, LVL_WARN = 2, LVL_ERROR = 3 };

static int dbg_log_level = LVL_TRACE;

static int parse_level(const char *s) {
    if (strcmp(s, "TRACE") == 0) return LVL_TRACE;
    if (strcmp(s, "INFO") == 0)  return LVL_INFO;
    if (strcmp(s, "WARN") == 0)  return LVL_WARN;
    if (strcmp(s, "ERROR") == 0) return LVL_ERROR;
    return -1;
}

static const char *level_name(int lvl) {
    switch (lvl) {
        case LVL_TRACE: return "TRACE";
        case LVL_INFO:  return "INFO";
        case LVL_WARN:  return "WARN";
        case LVL_ERROR: return "ERROR";
    }
    return "UNKNOWN";
}

/* --- Snapshots --- */
#define DBG_MAX_SNAPSHOTS 256

typedef struct {
    char label[64];
    FigValue value;
    fig_Integer timestamp;
} DbgSnapshot;

static DbgSnapshot dbg_snap_store[DBG_MAX_SNAPSHOTS];
static int dbg_snapshot_count = 0;

/* --- Counters --- */
#define DBG_MAX_COUNTERS 64

typedef struct {
    char label[64];
    int value;
} DbgCounter;

static DbgCounter dbg_counters[DBG_MAX_COUNTERS];
static int dbg_counter_count = 0;

static DbgCounter *find_counter(const char *label) {
    for (int i = 0; i < dbg_counter_count; i++) {
        if (strcmp(dbg_counters[i].label, label) == 0)
            return &dbg_counters[i];
    }
    return NULL;
}

/* ================================================================
** Helpers
** ================================================================ */

/* Build type prefix string for inspect */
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

/* Build an inspect string for a single value. Caller must free. */
static char *inspect_value(FigValue v) {
    char *repr = fig_value_tostring(v);
    char buf[1024];

    switch (v.type) {
        case VAL_NULL:
            fig_free(repr);
            return fig_strdup("null");
        case VAL_BOOL:
            snprintf(buf, sizeof(buf), "bool: %s", repr);
            break;
        case VAL_INT:
            snprintf(buf, sizeof(buf), "int: %s", repr);
            break;
        case VAL_FLOAT:
            snprintf(buf, sizeof(buf), "float: %s", repr);
            break;
        case VAL_STRING:
            snprintf(buf, sizeof(buf), "string(%d): \"%s\"",
                     (int)strlen(v.as.string), repr);
            break;
        case VAL_LIST:
            snprintf(buf, sizeof(buf), "list(%d): %s",
                     v.as.list->count, repr);
            break;
        case VAL_OBJECT:
            snprintf(buf, sizeof(buf), "object(%d): %s",
                     v.as.object->count, repr);
            break;
        default:
            snprintf(buf, sizeof(buf), "%s: %s", type_name(v.type), repr);
            break;
    }
    fig_free(repr);
    return fig_strdup(buf);
}

/* Get label from args or return "default" */
static const char *get_label(FigValue *args, int argc, int idx) {
    if (argc > idx && args[idx].type == VAL_STRING)
        return args[idx].as.string;
    return "default";
}

/* Get current time as HH:MM:SS string */
static void get_clock_str(char *buf, int size) {
    time_t t = time(NULL);
    struct tm *lt = localtime(&t);
    snprintf(buf, size, "%02d:%02d:%02d", lt->tm_hour, lt->tm_min, lt->tm_sec);
}

/* Get elapsed ms between two timevals */
static double timeval_diff_ms(struct timeval *start, struct timeval *end) {
    double sec = (double)(end->tv_sec - start->tv_sec);
    double usec = (double)(end->tv_usec - start->tv_usec);
    return sec * 1000.0 + usec / 1000.0;
}

/* ================================================================
** Inspeção
** ================================================================ */

/* debug.inspect(value) → string */
static FigValue dbg_inspect(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "debug.inspect(value) expects 1 argument");
        return fig_null();
    }
    char *s = inspect_value(args[0]);
    FigValue result = fig_string(s);
    fig_free(s);
    return result;
}

/* debug.dump(...values) → null */
static FigValue dbg_dump(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1) {
        fprintf(stderr, "[DUMP] (no args)\n");
        return fig_null();
    }
    fprintf(stderr, "[DUMP] ");
    for (int i = 0; i < argc; i++) {
        if (i > 0) fprintf(stderr, " | ");
        char *s = inspect_value(args[i]);
        fprintf(stderr, "%s", s);
        fig_free(s);
    }
    fprintf(stderr, "\n");
    return fig_null();
}

/* debug.keys(object) → list */
static FigValue dbg_keys(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "debug.keys(object) expects 1 argument");
        return fig_null();
    }
    FigList *list = fig_list_new();

    if (args[0].type == VAL_OBJECT) {
        FigObject *obj = args[0].as.object;
        for (int i = 0; i < obj->count; i++)
            fig_list_push(list, fig_string(obj->keys[i]));
    } else if (args[0].type == VAL_INSTANCE) {
        FigObject *fields = args[0].as.instance->fields;
        for (int i = 0; i < fields->count; i++)
            fig_list_push(list, fig_string(fields->keys[i]));
    } else {
        fig_runtime_error(state, 0, "debug.keys() expects an object or struct instance");
        return fig_null();
    }
    return fig_list(list);
}

/* debug.values(object) → list */
static FigValue dbg_values(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "debug.values(object) expects 1 argument");
        return fig_null();
    }
    FigList *list = fig_list_new();

    if (args[0].type == VAL_OBJECT) {
        FigObject *obj = args[0].as.object;
        for (int i = 0; i < obj->count; i++)
            fig_list_push(list, fig_value_copy(obj->values[i]));
    } else if (args[0].type == VAL_INSTANCE) {
        FigObject *fields = args[0].as.instance->fields;
        for (int i = 0; i < fields->count; i++)
            fig_list_push(list, fig_value_copy(fields->values[i]));
    } else {
        fig_runtime_error(state, 0, "debug.values() expects an object or struct instance");
        return fig_null();
    }
    return fig_list(list);
}

/* debug.size(value) → int */
static FigValue dbg_size(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1) return fig_int(-1);

    switch (args[0].type) {
        case VAL_STRING:
            return fig_int((fig_Integer)strlen(args[0].as.string));
        case VAL_LIST:
            return fig_int(args[0].as.list->count);
        case VAL_OBJECT:
            return fig_int(args[0].as.object->count);
        case VAL_INSTANCE:
            return fig_int(args[0].as.instance->fields->count);
        default:
            return fig_int(-1);
    }
}

/* ================================================================
** Temporização
** ================================================================ */

/* debug.timerStart(label?) → string */
static FigValue dbg_timerStart(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    const char *label = get_label(args, argc, 0);

    /* Check if timer already exists */
    DbgTimer *t = find_timer(label);
    if (t) {
        gettimeofday(&t->start, NULL);
        return fig_string(label);
    }
    if (dbg_timer_count >= DBG_MAX_TIMERS) {
        fig_runtime_error(state, 0, "debug.timerStart: max timers (%d) reached", DBG_MAX_TIMERS);
        return fig_null();
    }
    DbgTimer *nt = &dbg_timers[dbg_timer_count++];
    snprintf(nt->label, sizeof(nt->label), "%s", label);
    gettimeofday(&nt->start, NULL);
    nt->active = 1;
    return fig_string(label);
}

/* debug.timerStop(label?) → float */
static FigValue dbg_timerStop(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    const char *label = get_label(args, argc, 0);
    DbgTimer *t = find_timer(label);
    if (!t) {
        fig_runtime_error(state, 0, "debug.timerStop: timer '%s' not found", label);
        return fig_null();
    }
    struct timeval now;
    gettimeofday(&now, NULL);
    double ms = timeval_diff_ms(&t->start, &now);
    t->active = 0;
    return fig_float(ms);
}

/* debug.elapsed(label?) → float */
static FigValue dbg_elapsed(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    const char *label = get_label(args, argc, 0);
    DbgTimer *t = find_timer(label);
    if (!t) {
        fig_runtime_error(state, 0, "debug.elapsed: timer '%s' not found", label);
        return fig_null();
    }
    struct timeval now;
    gettimeofday(&now, NULL);
    double ms = timeval_diff_ms(&t->start, &now);
    return fig_float(ms);
}

/* debug.sleep(ms) → null */
static FigValue dbg_sleep(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "debug.sleep(ms) expects an int");
        return fig_null();
    }
    long ms = (long)args[0].as.integer;
    if (ms > 0) usleep((useconds_t)(ms * 1000));
    return fig_null();
}

/* ================================================================
** Logging
** ================================================================ */

/* Internal: emit a log line at the given level */
static void emit_log(int lvl, FigValue *args, int argc, int arg_start) {
    if (lvl < dbg_log_level) return;
    char clock[16];
    get_clock_str(clock, sizeof(clock));
    fprintf(stderr, "[%s %s] ", level_name(lvl), clock);
    for (int i = arg_start; i < argc; i++) {
        if (i > arg_start) fprintf(stderr, " ");
        char *s = fig_value_tostring(args[i]);
        fprintf(stderr, "%s", s);
        fig_free(s);
    }
    fprintf(stderr, "\n");
}

/* debug.log(level, ...args) → null */
static FigValue dbg_log(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "debug.log(level, ...) expects a string level");
        return fig_null();
    }
    int lvl = parse_level(args[0].as.string);
    if (lvl < 0) {
        fig_runtime_error(state, 0, "debug.log: invalid level '%s'", args[0].as.string);
        return fig_null();
    }
    emit_log(lvl, args, argc, 1);
    return fig_null();
}

/* debug.info(...args) → null */
static FigValue dbg_info(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state; (void)udata;
    emit_log(LVL_INFO, args, argc, 0);
    return fig_null();
}

/* debug.warn(...args) → null */
static FigValue dbg_warn(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state; (void)udata;
    emit_log(LVL_WARN, args, argc, 0);
    return fig_null();
}

/* debug.error(...args) → null */
static FigValue dbg_error(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)state; (void)udata;
    emit_log(LVL_ERROR, args, argc, 0);
    return fig_null();
}

/* debug.trace(...args) → null */
static FigValue dbg_trace(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)state; (void)udata;
    emit_log(LVL_TRACE, args, argc, 0);
    return fig_null();
}

/* debug.setLevel(level) → null */
static FigValue dbg_setLevel(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "debug.setLevel(level) expects a string");
        return fig_null();
    }
    int lvl = parse_level(args[0].as.string);
    if (lvl < 0) {
        fig_runtime_error(state, 0, "debug.setLevel: invalid level '%s'", args[0].as.string);
        return fig_null();
    }
    dbg_log_level = lvl;
    return fig_null();
}

/* ================================================================
** Snapshots
** ================================================================ */

/* debug.snapshot(label, value) → null */
static FigValue dbg_snapshot(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "debug.snapshot(label, value) expects a string label and a value");
        return fig_null();
    }
    if (dbg_snapshot_count >= DBG_MAX_SNAPSHOTS) {
        fig_runtime_error(state, 0, "debug.snapshot: max snapshots (%d) reached", DBG_MAX_SNAPSHOTS);
        return fig_null();
    }
    DbgSnapshot *sn = &dbg_snap_store[dbg_snapshot_count++];
    snprintf(sn->label, sizeof(sn->label), "%s", args[0].as.string);
    sn->value = fig_value_copy(args[1]);
    sn->timestamp = (fig_Integer)time(NULL);
    return fig_null();
}

/* debug.snapshots() → list */
static FigValue dbg_getSnapshots(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    FigList *list = fig_list_new();
    for (int i = 0; i < dbg_snapshot_count; i++) {
        FigObject *obj = fig_object_new();
        fig_object_set(obj, "label", fig_string(dbg_snap_store[i].label));
        fig_object_set(obj, "value", fig_value_copy(dbg_snap_store[i].value));
        fig_object_set(obj, "timestamp", fig_int(dbg_snap_store[i].timestamp));
        fig_list_push(list, fig_object(obj));
    }
    return fig_list(list);
}

/* debug.clearSnapshots() → null */
static FigValue dbg_clearSnapshots(FigValue *args, int argc,
                                   struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    dbg_snapshot_count = 0;
    return fig_null();
}

/* ================================================================
** Contadores
** ================================================================ */

/* debug.count(label?) → int */
static FigValue dbg_count(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    const char *label = get_label(args, argc, 0);
    DbgCounter *c = find_counter(label);
    if (c) {
        c->value++;
        return fig_int(c->value);
    }
    if (dbg_counter_count >= DBG_MAX_COUNTERS) {
        fig_runtime_error(state, 0, "debug.count: max counters (%d) reached", DBG_MAX_COUNTERS);
        return fig_null();
    }
    DbgCounter *nc = &dbg_counters[dbg_counter_count++];
    snprintf(nc->label, sizeof(nc->label), "%s", label);
    nc->value = 1;
    return fig_int(1);
}

/* debug.countGet(label?) → int */
static FigValue dbg_countGet(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state; (void)udata;
    const char *label = get_label(args, argc, 0);
    DbgCounter *c = find_counter(label);
    if (c) return fig_int(c->value);
    return fig_int(0);
}

/* debug.countReset(label?) → null */
static FigValue dbg_countReset(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)state; (void)udata;
    const char *label = get_label(args, argc, 0);
    DbgCounter *c = find_counter(label);
    if (c) c->value = 0;
    return fig_null();
}

/* ================================================================
** Module Initialization
** ================================================================ */

FigValue debug_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Inspeção */
    fig_object_set(obj, "inspect",  fig_native_fn("inspect",  dbg_inspect,  NULL));
    fig_object_set(obj, "dump",     fig_native_fn("dump",     dbg_dump,     NULL));
    fig_object_set(obj, "keys",     fig_native_fn("keys",     dbg_keys,     NULL));
    fig_object_set(obj, "values",   fig_native_fn("values",   dbg_values,   NULL));
    fig_object_set(obj, "size",     fig_native_fn("size",     dbg_size,     NULL));

    /* Temporização */
    fig_object_set(obj, "timerStart", fig_native_fn("timerStart", dbg_timerStart, NULL));
    fig_object_set(obj, "timerStop",  fig_native_fn("timerStop",  dbg_timerStop,  NULL));
    fig_object_set(obj, "elapsed",    fig_native_fn("elapsed",    dbg_elapsed,    NULL));
    fig_object_set(obj, "sleep",      fig_native_fn("sleep",      dbg_sleep,      NULL));

    /* Logging */
    fig_object_set(obj, "log",      fig_native_fn("log",      dbg_log,      NULL));
    fig_object_set(obj, "info",     fig_native_fn("info",     dbg_info,     NULL));
    fig_object_set(obj, "warn",     fig_native_fn("warn",     dbg_warn,     NULL));
    fig_object_set(obj, "error",    fig_native_fn("error",    dbg_error,    NULL));
    fig_object_set(obj, "trace",    fig_native_fn("trace",    dbg_trace,    NULL));
    fig_object_set(obj, "setLevel", fig_native_fn("setLevel", dbg_setLevel, NULL));

    /* Snapshots */
    fig_object_set(obj, "snapshot",       fig_native_fn("snapshot",       dbg_snapshot,       NULL));
    fig_object_set(obj, "snapshots",      fig_native_fn("snapshots",      dbg_getSnapshots,   NULL));
    fig_object_set(obj, "clearSnapshots", fig_native_fn("clearSnapshots", dbg_clearSnapshots, NULL));

    /* Contadores */
    fig_object_set(obj, "count",      fig_native_fn("count",      dbg_count,      NULL));
    fig_object_set(obj, "countGet",   fig_native_fn("countGet",   dbg_countGet,   NULL));
    fig_object_set(obj, "countReset", fig_native_fn("countReset", dbg_countReset, NULL));

    return fig_object(obj);
}
