/*
** fmodlib_date.c — date/time builtin module for FigC
**
** Provides: now, nowMs, today, clock,
**           year, month, day, hour, minute, second, weekday, yearday,
**           make, format, parse,
**           addSeconds, addMinutes, addHours, addDays, diff, diffDays,
**           isLeapYear, daysInMonth, toUTC, toLocal.
**
** Pure C — uses only <time.h> and <sys/time.h>.
*/

#include "fmodlib_date.h"
#include "ferror.h"

#include <time.h>
#include <sys/time.h>
#include <stdio.h>
#include <string.h>

/* ================================================================
** Helpers
** ================================================================ */

/* Get a time_t from args: if argc > argIdx and it's INT, use it; else time(NULL) */
static time_t get_timestamp(FigValue *args, int argc, int argIdx) {
    if (argc > argIdx && args[argIdx].type == VAL_INT)
        return (time_t)args[argIdx].as.integer;
    return time(NULL);
}

/* ================================================================
** Obtenção
** ================================================================ */

/* date.now() → int */
static FigValue dt_now(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_int((fig_Integer)time(NULL));
}

/* date.nowMs() → int */
static FigValue dt_nowMs(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    struct timeval tv;
    gettimeofday(&tv, NULL);
    long long ms = (long long)tv.tv_sec * 1000LL + (long long)(tv.tv_usec / 1000);
    return fig_int((fig_Integer)ms);
}

/* date.today() → string */
static FigValue dt_today(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    time_t t = time(NULL);
    struct tm *lt = localtime(&t);
    char buf[48];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d",
             lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday);
    return fig_string(buf);
}

/* date.clock() → string */
static FigValue dt_clock(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    time_t t = time(NULL);
    struct tm *lt = localtime(&t);
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
             lt->tm_hour, lt->tm_min, lt->tm_sec);
    return fig_string(buf);
}

/* ================================================================
** Componentes
** ================================================================ */

/* date.year(timestamp?) → int */
static FigValue dt_year(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)state; (void)udata;
    time_t t = get_timestamp(args, argc, 0);
    struct tm *lt = localtime(&t);
    return fig_int(lt->tm_year + 1900);
}

/* date.month(timestamp?) → int */
static FigValue dt_month(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state; (void)udata;
    time_t t = get_timestamp(args, argc, 0);
    struct tm *lt = localtime(&t);
    return fig_int(lt->tm_mon + 1);
}

/* date.day(timestamp?) → int */
static FigValue dt_day(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)state; (void)udata;
    time_t t = get_timestamp(args, argc, 0);
    struct tm *lt = localtime(&t);
    return fig_int(lt->tm_mday);
}

/* date.hour(timestamp?) → int */
static FigValue dt_hour(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)state; (void)udata;
    time_t t = get_timestamp(args, argc, 0);
    struct tm *lt = localtime(&t);
    return fig_int(lt->tm_hour);
}

/* date.minute(timestamp?) → int */
static FigValue dt_minute(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)state; (void)udata;
    time_t t = get_timestamp(args, argc, 0);
    struct tm *lt = localtime(&t);
    return fig_int(lt->tm_min);
}

/* date.second(timestamp?) → int */
static FigValue dt_second(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)state; (void)udata;
    time_t t = get_timestamp(args, argc, 0);
    struct tm *lt = localtime(&t);
    return fig_int(lt->tm_sec);
}

/* date.weekday(timestamp?) → int */
static FigValue dt_weekday(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    time_t t = get_timestamp(args, argc, 0);
    struct tm *lt = localtime(&t);
    return fig_int(lt->tm_wday);
}

/* date.yearday(timestamp?) → int */
static FigValue dt_yearday(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    time_t t = get_timestamp(args, argc, 0);
    struct tm *lt = localtime(&t);
    return fig_int(lt->tm_yday + 1);
}

/* ================================================================
** Construção
** ================================================================ */

/* date.make(year, month, day, hour?, minute?, second?) → int */
static FigValue dt_make(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[0].type != VAL_INT ||
        args[1].type != VAL_INT || args[2].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.make(year, month, day, ...) expects at least 3 ints");
        return fig_null();
    }
    struct tm tm_val;
    memset(&tm_val, 0, sizeof(tm_val));
    tm_val.tm_year = (int)args[0].as.integer - 1900;
    tm_val.tm_mon  = (int)args[1].as.integer - 1;
    tm_val.tm_mday = (int)args[2].as.integer;
    tm_val.tm_hour = (argc > 3 && args[3].type == VAL_INT) ? (int)args[3].as.integer : 0;
    tm_val.tm_min  = (argc > 4 && args[4].type == VAL_INT) ? (int)args[4].as.integer : 0;
    tm_val.tm_sec  = (argc > 5 && args[5].type == VAL_INT) ? (int)args[5].as.integer : 0;
    tm_val.tm_isdst = -1;
    time_t t = mktime(&tm_val);
    return fig_int((fig_Integer)t);
}

/* ================================================================
** Formatação e Parsing
** ================================================================ */

static const char *weekday_names[] = {
    "Sunday", "Monday", "Tuesday", "Wednesday",
    "Thursday", "Friday", "Saturday"
};

static const char *month_names[] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};

/* date.format(timestamp, pattern) → string */
static FigValue dt_format(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "date.format(timestamp, pattern) expects int and string");
        return fig_null();
    }
    time_t t = (time_t)args[0].as.integer;
    const char *pat = args[1].as.string;
    struct tm *lt = localtime(&t);

    /* Build output manually to control specifiers */
    char buf[512];
    int pos = 0;
    for (int i = 0; pat[i] && pos < 500; i++) {
        if (pat[i] == '%' && pat[i+1]) {
            i++;
            switch (pat[i]) {
                case 'Y': pos += snprintf(buf+pos, 512-pos, "%04d", lt->tm_year+1900); break;
                case 'm': pos += snprintf(buf+pos, 512-pos, "%02d", lt->tm_mon+1); break;
                case 'd': pos += snprintf(buf+pos, 512-pos, "%02d", lt->tm_mday); break;
                case 'H': pos += snprintf(buf+pos, 512-pos, "%02d", lt->tm_hour); break;
                case 'M': pos += snprintf(buf+pos, 512-pos, "%02d", lt->tm_min); break;
                case 'S': pos += snprintf(buf+pos, 512-pos, "%02d", lt->tm_sec); break;
                case 'A': pos += snprintf(buf+pos, 512-pos, "%s", weekday_names[lt->tm_wday]); break;
                case 'B': pos += snprintf(buf+pos, 512-pos, "%s", month_names[lt->tm_mon]); break;
                case '%': buf[pos++] = '%'; break;
                default:  buf[pos++] = '%'; buf[pos++] = pat[i]; break;
            }
        } else {
            buf[pos++] = pat[i];
        }
    }
    buf[pos] = '\0';
    return fig_string(buf);
}

/* Simple integer parser helper: reads digits at *p, advances *p, returns value */
static int parse_int(const char **p, int digits) {
    int val = 0;
    for (int i = 0; i < digits && **p >= '0' && **p <= '9'; i++) {
        val = val * 10 + (**p - '0');
        (*p)++;
    }
    return val;
}

/* date.parse(dateString, pattern) → int */
static FigValue dt_parse(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "date.parse(dateString, pattern) expects two strings");
        return fig_null();
    }
    const char *src = args[0].as.string;
    const char *pat = args[1].as.string;

    struct tm tm_val;
    memset(&tm_val, 0, sizeof(tm_val));
    tm_val.tm_isdst = -1;

    const char *s = src;
    for (int i = 0; pat[i]; i++) {
        if (pat[i] == '%' && pat[i+1]) {
            i++;
            switch (pat[i]) {
                case 'Y': tm_val.tm_year = parse_int(&s, 4) - 1900; break;
                case 'm': tm_val.tm_mon  = parse_int(&s, 2) - 1; break;
                case 'd': tm_val.tm_mday = parse_int(&s, 2); break;
                case 'H': tm_val.tm_hour = parse_int(&s, 2); break;
                case 'M': tm_val.tm_min  = parse_int(&s, 2); break;
                case 'S': tm_val.tm_sec  = parse_int(&s, 2); break;
                case '%':
                    if (*s == '%') s++;
                    break;
                default: break;
            }
        } else {
            if (*s) s++;
        }
    }

    time_t t = mktime(&tm_val);
    return fig_int((fig_Integer)t);
}

/* ================================================================
** Aritmética
** ================================================================ */

/* date.addSeconds(timestamp, n) → int */
static FigValue dt_addSeconds(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.addSeconds(timestamp, n) expects two ints");
        return fig_null();
    }
    return fig_int(args[0].as.integer + args[1].as.integer);
}

/* date.addMinutes(timestamp, n) → int */
static FigValue dt_addMinutes(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.addMinutes(timestamp, n) expects two ints");
        return fig_null();
    }
    return fig_int(args[0].as.integer + args[1].as.integer * 60);
}

/* date.addHours(timestamp, n) → int */
static FigValue dt_addHours(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.addHours(timestamp, n) expects two ints");
        return fig_null();
    }
    return fig_int(args[0].as.integer + args[1].as.integer * 3600);
}

/* date.addDays(timestamp, n) → int */
static FigValue dt_addDays(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.addDays(timestamp, n) expects two ints");
        return fig_null();
    }
    return fig_int(args[0].as.integer + args[1].as.integer * 86400);
}

/* date.diff(timestamp1, timestamp2) → int */
static FigValue dt_diff(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.diff(t1, t2) expects two ints");
        return fig_null();
    }
    return fig_int(args[0].as.integer - args[1].as.integer);
}

/* date.diffDays(timestamp1, timestamp2) → int */
static FigValue dt_diffDays(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.diffDays(t1, t2) expects two ints");
        return fig_null();
    }
    long long d = args[0].as.integer - args[1].as.integer;
    return fig_int(d / 86400);
}

/* ================================================================
** Informação
** ================================================================ */

/* date.isLeapYear(year) → bool */
static FigValue dt_isLeapYear(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.isLeapYear(year) expects an int");
        return fig_null();
    }
    int y = (int)args[0].as.integer;
    int leap = (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
    return fig_bool(leap);
}

/* date.daysInMonth(year, month) → int */
static FigValue dt_daysInMonth(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.daysInMonth(year, month) expects two ints");
        return fig_null();
    }
    int y = (int)args[0].as.integer;
    int m = (int)args[1].as.integer;
    static const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m < 1 || m > 12) {
        fig_runtime_error(state, 0, "date.daysInMonth: month must be 1..12");
        return fig_null();
    }
    int d = days[m - 1];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0)))
        d = 29;
    return fig_int(d);
}

/* date.toUTC(timestamp) → int */
static FigValue dt_toUTC(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.toUTC(timestamp) expects an int");
        return fig_null();
    }
    time_t t = (time_t)args[0].as.integer;
    struct tm *lt = localtime(&t);
    long offset = lt->tm_gmtoff;
    return fig_int((fig_Integer)(t - offset));
}

/* date.toLocal(timestamp) → int */
static FigValue dt_toLocal(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "date.toLocal(timestamp) expects an int");
        return fig_null();
    }
    time_t t = (time_t)args[0].as.integer;
    struct tm *lt = localtime(&t);
    long offset = lt->tm_gmtoff;
    return fig_int((fig_Integer)(t + offset));
}

/* ==== Module Initialization ==== */

FigValue date_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Obtenção */
    fig_object_set(obj, "now",    fig_native_fn("now",    dt_now,    NULL));
    fig_object_set(obj, "nowMs",  fig_native_fn("nowMs",  dt_nowMs,  NULL));
    fig_object_set(obj, "today",  fig_native_fn("today",  dt_today,  NULL));
    fig_object_set(obj, "clock",  fig_native_fn("clock",  dt_clock,  NULL));

    /* Componentes */
    fig_object_set(obj, "year",    fig_native_fn("year",    dt_year,    NULL));
    fig_object_set(obj, "month",   fig_native_fn("month",   dt_month,   NULL));
    fig_object_set(obj, "day",     fig_native_fn("day",     dt_day,     NULL));
    fig_object_set(obj, "hour",    fig_native_fn("hour",    dt_hour,    NULL));
    fig_object_set(obj, "minute",  fig_native_fn("minute",  dt_minute,  NULL));
    fig_object_set(obj, "second",  fig_native_fn("second",  dt_second,  NULL));
    fig_object_set(obj, "weekday", fig_native_fn("weekday", dt_weekday, NULL));
    fig_object_set(obj, "yearday", fig_native_fn("yearday", dt_yearday, NULL));

    /* Construção */
    fig_object_set(obj, "make", fig_native_fn("make", dt_make, NULL));

    /* Formatação e Parsing */
    fig_object_set(obj, "format", fig_native_fn("format", dt_format, NULL));
    fig_object_set(obj, "parse",  fig_native_fn("parse",  dt_parse,  NULL));

    /* Aritmética */
    fig_object_set(obj, "addSeconds", fig_native_fn("addSeconds", dt_addSeconds, NULL));
    fig_object_set(obj, "addMinutes", fig_native_fn("addMinutes", dt_addMinutes, NULL));
    fig_object_set(obj, "addHours",   fig_native_fn("addHours",   dt_addHours,   NULL));
    fig_object_set(obj, "addDays",    fig_native_fn("addDays",    dt_addDays,    NULL));
    fig_object_set(obj, "diff",       fig_native_fn("diff",       dt_diff,       NULL));
    fig_object_set(obj, "diffDays",   fig_native_fn("diffDays",   dt_diffDays,   NULL));

    /* Informação */
    fig_object_set(obj, "isLeapYear",  fig_native_fn("isLeapYear",  dt_isLeapYear,  NULL));
    fig_object_set(obj, "daysInMonth", fig_native_fn("daysInMonth", dt_daysInMonth, NULL));
    fig_object_set(obj, "toUTC",       fig_native_fn("toUTC",       dt_toUTC,       NULL));
    fig_object_set(obj, "toLocal",     fig_native_fn("toLocal",     dt_toLocal,     NULL));

    return fig_object(obj);
}
