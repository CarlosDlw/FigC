/*
** fmodlib_math.c — Math builtin module for FigC
**
** 9 constants + 76 functions in 13 categories:
**   Constants, Basic Arithmetic, Rounding, Powers/Roots/Logs,
**   Trigonometry, Hyperbolic, Division/Modulo, Comparison/Checks,
**   Combinatorics, List Operations, Randomness, Base Conversion,
**   Bitwise, Geometry.
**
** Pure C — uses only <math.h> (-lm already linked).
*/

#include "fmodlib_math.h"
#include "fmem.h"
#include "ferror.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
#include <limits.h>
#include <time.h>
#include <stdio.h>

/* ----------------------------------------------------------------
** Helpers
** ---------------------------------------------------------------- */

static double to_number(FigValue v) {
    if (v.type == VAL_INT) return (double)v.as.integer;
    if (v.type == VAL_FLOAT) return v.as.number;
    return 0.0;
}

static int is_number(FigValue v) {
    return v.type == VAL_INT || v.type == VAL_FLOAT;
}

static int seeded = 0;

static void ensure_seeded(void) {
    if (!seeded) {
        srand((unsigned)time(NULL));
        seeded = 1;
    }
}

/* ================================================================
** Aritmética Básica
** ================================================================ */

/* math.abs(x) → number */
static FigValue math_abs(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.abs(x) expects a number");
        return fig_null();
    }
    if (args[0].type == VAL_INT) {
        fig_Integer v = args[0].as.integer;
        return fig_int(v < 0 ? -v : v);
    }
    return fig_float(fabs(args[0].as.number));
}

/* math.sign(x) → int */
static FigValue math_sign(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.sign(x) expects a number");
        return fig_null();
    }
    double v = to_number(args[0]);
    if (v > 0) return fig_int(1);
    if (v < 0) return fig_int(-1);
    return fig_int(0);
}

/* math.max(a, b) → number */
static FigValue math_max(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.max(a, b) expects two numbers");
        return fig_null();
    }
    double a = to_number(args[0]), b = to_number(args[1]);
    if (a >= b) return args[0];
    return args[1];
}

/* math.min(a, b) → number */
static FigValue math_min(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.min(a, b) expects two numbers");
        return fig_null();
    }
    double a = to_number(args[0]), b = to_number(args[1]);
    if (a <= b) return args[0];
    return args[1];
}

/* math.clamp(x, lo, hi) → number */
static FigValue math_clamp(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || !is_number(args[0]) || !is_number(args[1]) || !is_number(args[2])) {
        fig_runtime_error(state, 0, "math.clamp(x, lo, hi) expects three numbers");
        return fig_null();
    }
    double x = to_number(args[0]), lo = to_number(args[1]), hi = to_number(args[2]);
    if (x < lo) return args[1];
    if (x > hi) return args[2];
    return args[0];
}

/* math.lerp(a, b, t) → float */
static FigValue math_lerp(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || !is_number(args[0]) || !is_number(args[1]) || !is_number(args[2])) {
        fig_runtime_error(state, 0, "math.lerp(a, b, t) expects three numbers");
        return fig_null();
    }
    double a = to_number(args[0]), b = to_number(args[1]), t = to_number(args[2]);
    return fig_float(a + (b - a) * t);
}

/* math.map(x, inMin, inMax, outMin, outMax) → float */
static FigValue math_map(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 5) {
        fig_runtime_error(state, 0, "math.map(x, inMin, inMax, outMin, outMax) expects 5 numbers");
        return fig_null();
    }
    double x = to_number(args[0]);
    double inMin = to_number(args[1]), inMax = to_number(args[2]);
    double outMin = to_number(args[3]), outMax = to_number(args[4]);
    double denom = inMax - inMin;
    if (denom == 0.0) {
        fig_runtime_error(state, 0, "math.map: inMin == inMax (division by zero)");
        return fig_null();
    }
    return fig_float(outMin + (x - inMin) * (outMax - outMin) / denom);
}

/* ================================================================
** Arredondamento
** ================================================================ */

/* math.floor(x) → int */
static FigValue math_floor(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.floor(x) expects a number");
        return fig_null();
    }
    return fig_int((fig_Integer)floor(to_number(args[0])));
}

/* math.ceil(x) → int */
static FigValue math_ceil(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.ceil(x) expects a number");
        return fig_null();
    }
    return fig_int((fig_Integer)ceil(to_number(args[0])));
}

/* math.round(x) → int */
static FigValue math_round(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.round(x) expects a number");
        return fig_null();
    }
    return fig_int((fig_Integer)round(to_number(args[0])));
}

/* math.trunc(x) → int */
static FigValue math_trunc(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.trunc(x) expects a number");
        return fig_null();
    }
    return fig_int((fig_Integer)trunc(to_number(args[0])));
}

/* math.fract(x) → float */
static FigValue math_fract(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.fract(x) expects a number");
        return fig_null();
    }
    double v = to_number(args[0]);
    return fig_float(v - trunc(v));
}

/* math.roundTo(x, decimals) → float */
static FigValue math_roundTo(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.roundTo(x, decimals) expects two numbers");
        return fig_null();
    }
    double x = to_number(args[0]);
    int dec = (int)to_number(args[1]);
    double factor = pow(10.0, dec);
    return fig_float(round(x * factor) / factor);
}

/* ================================================================
** Potências, Raízes e Logaritmos
** ================================================================ */

/* math.pow(base, exp) → float */
static FigValue math_pow(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.pow(base, exp) expects two numbers");
        return fig_null();
    }
    return fig_float(pow(to_number(args[0]), to_number(args[1])));
}

/* math.sqrt(x) → float */
static FigValue math_sqrt(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.sqrt(x) expects a number");
        return fig_null();
    }
    return fig_float(sqrt(to_number(args[0])));
}

/* math.cbrt(x) → float */
static FigValue math_cbrt(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.cbrt(x) expects a number");
        return fig_null();
    }
    return fig_float(cbrt(to_number(args[0])));
}

/* math.nroot(x, n) → float */
static FigValue math_nroot(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.nroot(x, n) expects two numbers");
        return fig_null();
    }
    double x = to_number(args[0]), n = to_number(args[1]);
    if (n == 0.0) {
        fig_runtime_error(state, 0, "math.nroot: n cannot be zero");
        return fig_null();
    }
    return fig_float(pow(x, 1.0 / n));
}

/* math.exp(x) → float */
static FigValue math_exp(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.exp(x) expects a number");
        return fig_null();
    }
    return fig_float(exp(to_number(args[0])));
}

/* math.exp2(x) → float */
static FigValue math_exp2(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.exp2(x) expects a number");
        return fig_null();
    }
    return fig_float(exp2(to_number(args[0])));
}

/* math.log(x) → float */
static FigValue math_log(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.log(x) expects a number");
        return fig_null();
    }
    return fig_float(log(to_number(args[0])));
}

/* math.log2(x) → float */
static FigValue math_log2(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.log2(x) expects a number");
        return fig_null();
    }
    return fig_float(log2(to_number(args[0])));
}

/* math.log10(x) → float */
static FigValue math_log10(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.log10(x) expects a number");
        return fig_null();
    }
    return fig_float(log10(to_number(args[0])));
}

/* math.logBase(x, base) → float */
static FigValue math_logBase(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.logBase(x, base) expects two numbers");
        return fig_null();
    }
    double x = to_number(args[0]), base = to_number(args[1]);
    double lb = log(base);
    if (lb == 0.0) {
        fig_runtime_error(state, 0, "math.logBase: base must not be 1");
        return fig_null();
    }
    return fig_float(log(x) / lb);
}

/* math.hypot(x, y) → float */
static FigValue math_hypot(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.hypot(x, y) expects two numbers");
        return fig_null();
    }
    return fig_float(hypot(to_number(args[0]), to_number(args[1])));
}

/* ================================================================
** Trigonometria
** ================================================================ */

/* math.sin(x) → float */
static FigValue math_sin(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.sin(x) expects a number");
        return fig_null();
    }
    return fig_float(sin(to_number(args[0])));
}

/* math.cos(x) → float */
static FigValue math_cos(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.cos(x) expects a number");
        return fig_null();
    }
    return fig_float(cos(to_number(args[0])));
}

/* math.tan(x) → float */
static FigValue math_tan(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.tan(x) expects a number");
        return fig_null();
    }
    return fig_float(tan(to_number(args[0])));
}

/* math.asin(x) → float */
static FigValue math_asin(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.asin(x) expects a number");
        return fig_null();
    }
    return fig_float(asin(to_number(args[0])));
}

/* math.acos(x) → float */
static FigValue math_acos(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.acos(x) expects a number");
        return fig_null();
    }
    return fig_float(acos(to_number(args[0])));
}

/* math.atan(x) → float */
static FigValue math_atan(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.atan(x) expects a number");
        return fig_null();
    }
    return fig_float(atan(to_number(args[0])));
}

/* math.atan2(y, x) → float */
static FigValue math_atan2(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.atan2(y, x) expects two numbers");
        return fig_null();
    }
    return fig_float(atan2(to_number(args[0]), to_number(args[1])));
}

/* math.toRadians(degrees) → float */
static FigValue math_toRadians(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.toRadians(deg) expects a number");
        return fig_null();
    }
    return fig_float(to_number(args[0]) * M_PI / 180.0);
}

/* math.toDegrees(radians) → float */
static FigValue math_toDegrees(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.toDegrees(rad) expects a number");
        return fig_null();
    }
    return fig_float(to_number(args[0]) * 180.0 / M_PI);
}

/* ================================================================
** Trigonometria Hiperbólica
** ================================================================ */

/* math.sinh(x) → float */
static FigValue math_sinh(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.sinh(x) expects a number");
        return fig_null();
    }
    return fig_float(sinh(to_number(args[0])));
}

/* math.cosh(x) → float */
static FigValue math_cosh(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.cosh(x) expects a number");
        return fig_null();
    }
    return fig_float(cosh(to_number(args[0])));
}

/* math.tanh(x) → float */
static FigValue math_tanh(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.tanh(x) expects a number");
        return fig_null();
    }
    return fig_float(tanh(to_number(args[0])));
}

/* math.asinh(x) → float */
static FigValue math_asinh(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.asinh(x) expects a number");
        return fig_null();
    }
    return fig_float(asinh(to_number(args[0])));
}

/* math.acosh(x) → float */
static FigValue math_acosh(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.acosh(x) expects a number");
        return fig_null();
    }
    return fig_float(acosh(to_number(args[0])));
}

/* math.atanh(x) → float */
static FigValue math_atanh(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || !is_number(args[0])) {
        fig_runtime_error(state, 0, "math.atanh(x) expects a number");
        return fig_null();
    }
    return fig_float(atanh(to_number(args[0])));
}

/* ================================================================
** Divisão e Módulo
** ================================================================ */

/* math.mod(a, b) → number  (euclidean remainder, always >= 0 for b > 0) */
static FigValue math_mod(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.mod(a, b) expects two numbers");
        return fig_null();
    }
    if (args[0].type == VAL_INT && args[1].type == VAL_INT) {
        fig_Integer a = args[0].as.integer, b = args[1].as.integer;
        if (b == 0) {
            fig_runtime_error(state, 0, "math.mod: division by zero");
            return fig_null();
        }
        fig_Integer r = a % b;
        if (r < 0) r += (b < 0 ? -b : b);
        return fig_int(r);
    }
    double a = to_number(args[0]), b = to_number(args[1]);
    if (b == 0.0) {
        fig_runtime_error(state, 0, "math.mod: division by zero");
        return fig_null();
    }
    double r = fmod(a, b);
    if (r < 0) r += fabs(b);
    return fig_float(r);
}

/* math.div(a, b) → int  (floor division) */
static FigValue math_div(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.div(a, b) expects two numbers");
        return fig_null();
    }
    double a = to_number(args[0]), b = to_number(args[1]);
    if (b == 0.0) {
        fig_runtime_error(state, 0, "math.div: division by zero");
        return fig_null();
    }
    return fig_int((fig_Integer)floor(a / b));
}

/* math.divmod(a, b) → [quotient, remainder] */
static FigValue math_divmod(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.divmod(a, b) expects two numbers");
        return fig_null();
    }
    if (args[0].type == VAL_INT && args[1].type == VAL_INT) {
        fig_Integer a = args[0].as.integer, b = args[1].as.integer;
        if (b == 0) {
            fig_runtime_error(state, 0, "math.divmod: division by zero");
            return fig_null();
        }
        fig_Integer q = a / b;
        fig_Integer r = a % b;
        /* floor division semantics */
        if (r != 0 && ((r ^ b) < 0)) { q--; r += b; }
        FigList *list = fig_list_new();
        fig_list_push(list, fig_int(q));
        fig_list_push(list, fig_int(r));
        return fig_list(list);
    }
    double a = to_number(args[0]), b = to_number(args[1]);
    if (b == 0.0) {
        fig_runtime_error(state, 0, "math.divmod: division by zero");
        return fig_null();
    }
    double q = floor(a / b);
    double r = a - q * b;
    FigList *list = fig_list_new();
    fig_list_push(list, fig_int((fig_Integer)q));
    fig_list_push(list, fig_float(r));
    return fig_list(list);
}

/* math.fmod(a, b) → float */
static FigValue math_fmod(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.fmod(a, b) expects two numbers");
        return fig_null();
    }
    return fig_float(fmod(to_number(args[0]), to_number(args[1])));
}

/* ================================================================
** Comparação e Verificação
** ================================================================ */

/* math.isNaN(x) → bool */
static FigValue math_isNaN(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_bool(0);
    if (args[0].type == VAL_FLOAT) return fig_bool(isnan(args[0].as.number));
    return fig_bool(0);
}

/* math.isInf(x) → bool */
static FigValue math_isInf(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_bool(0);
    if (args[0].type == VAL_FLOAT) return fig_bool(isinf(args[0].as.number));
    return fig_bool(0);
}

/* math.isFinite(x) → bool */
static FigValue math_isFinite(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_bool(0);
    if (args[0].type == VAL_INT) return fig_bool(1);
    if (args[0].type == VAL_FLOAT) return fig_bool(isfinite(args[0].as.number));
    return fig_bool(0);
}

/* math.isEven(x) → bool */
static FigValue math_isEven(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.isEven(x) expects an integer");
        return fig_null();
    }
    return fig_bool((args[0].as.integer % 2) == 0);
}

/* math.isOdd(x) → bool */
static FigValue math_isOdd(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.isOdd(x) expects an integer");
        return fig_null();
    }
    return fig_bool((args[0].as.integer % 2) != 0);
}

/* math.isPrime(x) → bool */
static FigValue math_isPrime(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.isPrime(x) expects an integer");
        return fig_null();
    }
    fig_Integer n = args[0].as.integer;
    if (n < 2) return fig_bool(0);
    if (n < 4) return fig_bool(1);
    if (n % 2 == 0 || n % 3 == 0) return fig_bool(0);
    for (fig_Integer i = 5; i * i <= n; i += 6) {
        if (n % i == 0 || n % (i + 2) == 0) return fig_bool(0);
    }
    return fig_bool(1);
}

/* math.approxEqual(a, b, epsilon?) → bool */
static FigValue math_approxEqual(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.approxEqual(a, b [, eps]) expects numbers");
        return fig_null();
    }
    double a = to_number(args[0]), b = to_number(args[1]);
    double eps = (argc >= 3 && is_number(args[2])) ? to_number(args[2]) : 1e-9;
    return fig_bool(fabs(a - b) <= eps);
}

/* ================================================================
** Combinatória e Teoria dos Números
** ================================================================ */

/* math.factorial(n) → int */
static FigValue math_factorial(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.factorial(n) expects an integer");
        return fig_null();
    }
    fig_Integer n = args[0].as.integer;
    if (n < 0) {
        fig_runtime_error(state, 0, "math.factorial: n must be >= 0");
        return fig_null();
    }
    fig_Integer result = 1;
    for (fig_Integer i = 2; i <= n; i++) result *= i;
    return fig_int(result);
}

/* math.gcd(a, b) → int */
static FigValue math_gcd(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.gcd(a, b) expects two integers");
        return fig_null();
    }
    fig_Integer a = args[0].as.integer, b = args[1].as.integer;
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b) { fig_Integer t = b; b = a % b; a = t; }
    return fig_int(a);
}

/* math.lcm(a, b) → int */
static FigValue math_lcm(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.lcm(a, b) expects two integers");
        return fig_null();
    }
    fig_Integer a = args[0].as.integer, b = args[1].as.integer;
    if (a == 0 || b == 0) return fig_int(0);
    fig_Integer aa = a < 0 ? -a : a;
    fig_Integer bb = b < 0 ? -b : b;
    fig_Integer ga = aa, gb = bb;
    while (gb) { fig_Integer t = gb; gb = ga % gb; ga = t; }
    return fig_int(aa / ga * bb);
}

/* math.fib(n) → int */
static FigValue math_fib(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.fib(n) expects an integer");
        return fig_null();
    }
    fig_Integer n = args[0].as.integer;
    if (n < 0) {
        fig_runtime_error(state, 0, "math.fib: n must be >= 0");
        return fig_null();
    }
    if (n == 0) return fig_int(0);
    if (n == 1) return fig_int(1);
    fig_Integer a = 0, b = 1;
    for (fig_Integer i = 2; i <= n; i++) {
        fig_Integer t = a + b;
        a = b;
        b = t;
    }
    return fig_int(b);
}

/* math.comb(n, k) → int */
static FigValue math_comb(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.comb(n, k) expects two integers");
        return fig_null();
    }
    fig_Integer n = args[0].as.integer, k = args[1].as.integer;
    if (k < 0 || k > n) return fig_int(0);
    if (k == 0 || k == n) return fig_int(1);
    if (k > n - k) k = n - k;
    fig_Integer result = 1;
    for (fig_Integer i = 0; i < k; i++) {
        result = result * (n - i) / (i + 1);
    }
    return fig_int(result);
}

/* math.perm(n, k) → int */
static FigValue math_perm(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.perm(n, k) expects two integers");
        return fig_null();
    }
    fig_Integer n = args[0].as.integer, k = args[1].as.integer;
    if (k < 0 || k > n) return fig_int(0);
    fig_Integer result = 1;
    for (fig_Integer i = 0; i < k; i++) result *= (n - i);
    return fig_int(result);
}

/* ================================================================
** Operações sobre Listas
** ================================================================ */

/* math.sum(list) → number */
static FigValue math_sum(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.sum(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    int has_float = 0;
    fig_Integer isum = 0;
    double fsum = 0.0;
    for (int i = 0; i < list->count; i++) {
        if (!is_number(list->items[i])) {
            fig_runtime_error(state, 0, "math.sum: all elements must be numbers");
            return fig_null();
        }
        if (list->items[i].type == VAL_FLOAT) has_float = 1;
        fsum += to_number(list->items[i]);
        if (list->items[i].type == VAL_INT) isum += list->items[i].as.integer;
        else isum = (fig_Integer)fsum;
    }
    if (has_float) return fig_float(fsum);
    return fig_int(isum);
}

/* math.product(list) → number */
static FigValue math_product(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.product(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    int has_float = 0;
    fig_Integer iprod = 1;
    double fprod = 1.0;
    for (int i = 0; i < list->count; i++) {
        if (!is_number(list->items[i])) {
            fig_runtime_error(state, 0, "math.product: all elements must be numbers");
            return fig_null();
        }
        if (list->items[i].type == VAL_FLOAT) has_float = 1;
        fprod *= to_number(list->items[i]);
        if (list->items[i].type == VAL_INT) iprod *= list->items[i].as.integer;
        else iprod = (fig_Integer)fprod;
    }
    if (has_float) return fig_float(fprod);
    return fig_int(iprod);
}

/* math.mean(list) → float */
static FigValue math_mean(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.mean(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) {
        fig_runtime_error(state, 0, "math.mean: empty list");
        return fig_null();
    }
    double sum = 0.0;
    for (int i = 0; i < list->count; i++) {
        if (!is_number(list->items[i])) {
            fig_runtime_error(state, 0, "math.mean: all elements must be numbers");
            return fig_null();
        }
        sum += to_number(list->items[i]);
    }
    return fig_float(sum / list->count);
}

/* helper: compare doubles for qsort */
static int cmp_double(const void *a, const void *b) {
    double da = *(const double *)a, db = *(const double *)b;
    if (da < db) return -1;
    if (da > db) return 1;
    return 0;
}

/* math.median(list) → float */
static FigValue math_median(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.median(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    int n = list->count;
    if (n == 0) {
        fig_runtime_error(state, 0, "math.median: empty list");
        return fig_null();
    }
    double *sorted = fig_alloc((int)(n * (int)sizeof(double)));
    for (int i = 0; i < n; i++) {
        if (!is_number(list->items[i])) {
            fig_runtime_error(state, 0, "math.median: all elements must be numbers");
            fig_free(sorted);
            return fig_null();
        }
        sorted[i] = to_number(list->items[i]);
    }
    qsort(sorted, (size_t)n, sizeof(double), cmp_double);
    double result;
    if (n % 2 == 1)
        result = sorted[n / 2];
    else
        result = (sorted[n / 2 - 1] + sorted[n / 2]) / 2.0;
    fig_free(sorted);
    return fig_float(result);
}

/* math.mode(list) → value */
static FigValue math_mode(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.mode(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) {
        fig_runtime_error(state, 0, "math.mode: empty list");
        return fig_null();
    }
    int best_count = 0;
    int best_idx = 0;
    for (int i = 0; i < list->count; i++) {
        int cnt = 0;
        for (int j = 0; j < list->count; j++) {
            if (fig_values_equal(&list->items[i], &list->items[j])) cnt++;
        }
        if (cnt > best_count) {
            best_count = cnt;
            best_idx = i;
        }
    }
    return list->items[best_idx];
}

/* math.variance(list) → float */
static FigValue math_variance(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.variance(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    int n = list->count;
    if (n == 0) {
        fig_runtime_error(state, 0, "math.variance: empty list");
        return fig_null();
    }
    double sum = 0.0;
    for (int i = 0; i < n; i++) {
        if (!is_number(list->items[i])) {
            fig_runtime_error(state, 0, "math.variance: all elements must be numbers");
            return fig_null();
        }
        sum += to_number(list->items[i]);
    }
    double mean = sum / n;
    double var = 0.0;
    for (int i = 0; i < n; i++) {
        double d = to_number(list->items[i]) - mean;
        var += d * d;
    }
    return fig_float(var / n);
}

/* math.stddev(list) → float */
static FigValue math_stddev(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.stddev(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    int n = list->count;
    if (n == 0) {
        fig_runtime_error(state, 0, "math.stddev: empty list");
        return fig_null();
    }
    double sum = 0.0;
    for (int i = 0; i < n; i++) {
        if (!is_number(list->items[i])) {
            fig_runtime_error(state, 0, "math.stddev: all elements must be numbers");
            return fig_null();
        }
        sum += to_number(list->items[i]);
    }
    double mean = sum / n;
    double var = 0.0;
    for (int i = 0; i < n; i++) {
        double d = to_number(list->items[i]) - mean;
        var += d * d;
    }
    return fig_float(sqrt(var / n));
}

/* math.maxList(list) → number */
static FigValue math_maxList(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.maxList(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) {
        fig_runtime_error(state, 0, "math.maxList: empty list");
        return fig_null();
    }
    int best = 0;
    for (int i = 1; i < list->count; i++) {
        if (!is_number(list->items[i])) {
            fig_runtime_error(state, 0, "math.maxList: all elements must be numbers");
            return fig_null();
        }
        if (to_number(list->items[i]) > to_number(list->items[best])) best = i;
    }
    return list->items[best];
}

/* math.minList(list) → number */
static FigValue math_minList(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.minList(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) {
        fig_runtime_error(state, 0, "math.minList: empty list");
        return fig_null();
    }
    int best = 0;
    for (int i = 1; i < list->count; i++) {
        if (!is_number(list->items[i])) {
            fig_runtime_error(state, 0, "math.minList: all elements must be numbers");
            return fig_null();
        }
        if (to_number(list->items[i]) < to_number(list->items[best])) best = i;
    }
    return list->items[best];
}

/* ================================================================
** Aleatoriedade
** ================================================================ */

/* math.random() → float */
static FigValue math_random(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    ensure_seeded();
    return fig_float((double)rand() / ((double)RAND_MAX + 1.0));
}

/* math.randomInt(min, max) → int */
static FigValue math_randomInt(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.randomInt(min, max) expects two integers");
        return fig_null();
    }
    ensure_seeded();
    fig_Integer lo = args[0].as.integer, hi = args[1].as.integer;
    if (lo > hi) { fig_Integer t = lo; lo = hi; hi = t; }
    fig_Integer range = hi - lo + 1;
    return fig_int(lo + (fig_Integer)(rand() % (int)range));
}

/* math.randomFloat(min, max) → float */
static FigValue math_randomFloat(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || !is_number(args[0]) || !is_number(args[1])) {
        fig_runtime_error(state, 0, "math.randomFloat(min, max) expects two numbers");
        return fig_null();
    }
    ensure_seeded();
    double lo = to_number(args[0]), hi = to_number(args[1]);
    double r = (double)rand() / ((double)RAND_MAX + 1.0);
    return fig_float(lo + r * (hi - lo));
}

/* math.randomSeed(seed) → null */
static FigValue math_randomSeed(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.randomSeed(seed) expects an integer");
        return fig_null();
    }
    srand((unsigned)args[0].as.integer);
    seeded = 1;
    return fig_null();
}

/* math.shuffle(list) → new shuffled list */
static FigValue math_shuffle(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.shuffle(list) expects a list");
        return fig_null();
    }
    ensure_seeded();
    FigList *src = args[0].as.list;
    FigList *result = fig_list_new();
    for (int i = 0; i < src->count; i++) {
        fig_list_push(result, fig_value_copy(src->items[i]));
    }
    for (int i = result->count - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        FigValue tmp = result->items[i];
        result->items[i] = result->items[j];
        result->items[j] = tmp;
    }
    return fig_list(result);
}

/* math.choice(list) → value */
static FigValue math_choice(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_LIST) {
        fig_runtime_error(state, 0, "math.choice(list) expects a list");
        return fig_null();
    }
    FigList *list = args[0].as.list;
    if (list->count == 0) {
        fig_runtime_error(state, 0, "math.choice: empty list");
        return fig_null();
    }
    ensure_seeded();
    return list->items[rand() % list->count];
}

/* math.sample(list, n) → list */
static FigValue math_sample(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_LIST || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.sample(list, n) expects a list and an integer");
        return fig_null();
    }
    FigList *src = args[0].as.list;
    int n = (int)args[1].as.integer;
    if (n < 0 || n > src->count) {
        fig_runtime_error(state, 0, "math.sample: n out of range");
        return fig_null();
    }
    ensure_seeded();
    /* Fisher-Yates partial shuffle on a copy of indices */
    int *indices = fig_alloc(src->count * (int)sizeof(int));
    for (int i = 0; i < src->count; i++) indices[i] = i;
    for (int i = 0; i < n; i++) {
        int j = i + rand() % (src->count - i);
        int tmp = indices[i]; indices[i] = indices[j]; indices[j] = tmp;
    }
    FigList *result = fig_list_new();
    for (int i = 0; i < n; i++) {
        fig_list_push(result, src->items[indices[i]]);
    }
    fig_free(indices);
    return fig_list(result);
}

/* ================================================================
** Conversão de Bases
** ================================================================ */

/* math.toBin(n) → string */
static FigValue math_toBin(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.toBin(n) expects an integer");
        return fig_null();
    }
    fig_Integer n = args[0].as.integer;
    if (n == 0) return fig_string("0");
    char buf[66];
    int pos = 65;
    buf[pos] = '\0';
    fig_Integer v = n < 0 ? -n : n;
    while (v > 0) {
        buf[--pos] = '0' + (char)(v & 1);
        v >>= 1;
    }
    if (n < 0) buf[--pos] = '-';
    return fig_string(&buf[pos]);
}

/* math.toOct(n) → string */
static FigValue math_toOct(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.toOct(n) expects an integer");
        return fig_null();
    }
    char buf[32];
    fig_Integer n = args[0].as.integer;
    if (n < 0)
        snprintf(buf, sizeof(buf), "-%llo", (unsigned long long)(-n));
    else
        snprintf(buf, sizeof(buf), "%llo", (unsigned long long)n);
    return fig_string(buf);
}

/* math.toHex(n) → string */
static FigValue math_toHex(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.toHex(n) expects an integer");
        return fig_null();
    }
    char buf[32];
    fig_Integer n = args[0].as.integer;
    if (n < 0)
        snprintf(buf, sizeof(buf), "-%llx", (unsigned long long)(-n));
    else
        snprintf(buf, sizeof(buf), "%llx", (unsigned long long)n);
    return fig_string(buf);
}

/* math.fromBin(str) → int */
static FigValue math_fromBin(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "math.fromBin(str) expects a string");
        return fig_null();
    }
    const char *s = args[0].as.string;
    fig_Integer result = 0;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    while (*s == '0' || *s == '1') {
        result = (result << 1) | (*s - '0');
        s++;
    }
    return fig_int(neg ? -result : result);
}

/* math.fromOct(str) → int */
static FigValue math_fromOct(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "math.fromOct(str) expects a string");
        return fig_null();
    }
    fig_Integer result = (fig_Integer)strtoll(args[0].as.string, NULL, 8);
    return fig_int(result);
}

/* math.fromHex(str) → int */
static FigValue math_fromHex(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "math.fromHex(str) expects a string");
        return fig_null();
    }
    fig_Integer result = (fig_Integer)strtoll(args[0].as.string, NULL, 16);
    return fig_int(result);
}

/* ================================================================
** Operações Bitwise
** ================================================================ */

/* math.bitAnd(a, b) → int */
static FigValue math_bitAnd(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.bitAnd(a, b) expects two integers");
        return fig_null();
    }
    return fig_int(args[0].as.integer & args[1].as.integer);
}

/* math.bitOr(a, b) → int */
static FigValue math_bitOr(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.bitOr(a, b) expects two integers");
        return fig_null();
    }
    return fig_int(args[0].as.integer | args[1].as.integer);
}

/* math.bitXor(a, b) → int */
static FigValue math_bitXor(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.bitXor(a, b) expects two integers");
        return fig_null();
    }
    return fig_int(args[0].as.integer ^ args[1].as.integer);
}

/* math.bitNot(a) → int */
static FigValue math_bitNot(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.bitNot(a) expects an integer");
        return fig_null();
    }
    return fig_int(~args[0].as.integer);
}

/* math.bitShiftL(a, n) → int */
static FigValue math_bitShiftL(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.bitShiftL(a, n) expects two integers");
        return fig_null();
    }
    return fig_int(args[0].as.integer << args[1].as.integer);
}

/* math.bitShiftR(a, n) → int */
static FigValue math_bitShiftR(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.bitShiftR(a, n) expects two integers");
        return fig_null();
    }
    return fig_int(args[0].as.integer >> args[1].as.integer);
}

/* math.popcount(n) → int */
static FigValue math_popcount(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "math.popcount(n) expects an integer");
        return fig_null();
    }
    unsigned long long v = (unsigned long long)args[0].as.integer;
    int count = 0;
    while (v) { count += (int)(v & 1); v >>= 1; }
    return fig_int(count);
}

/* ================================================================
** Distância e Geometria
** ================================================================ */

/* math.dist2D(x1, y1, x2, y2) → float */
static FigValue math_dist2D(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 4) {
        fig_runtime_error(state, 0, "math.dist2D(x1, y1, x2, y2) expects 4 numbers");
        return fig_null();
    }
    double dx = to_number(args[2]) - to_number(args[0]);
    double dy = to_number(args[3]) - to_number(args[1]);
    return fig_float(sqrt(dx * dx + dy * dy));
}

/* math.dist3D(x1, y1, z1, x2, y2, z2) → float */
static FigValue math_dist3D(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 6) {
        fig_runtime_error(state, 0, "math.dist3D(x1, y1, z1, x2, y2, z2) expects 6 numbers");
        return fig_null();
    }
    double dx = to_number(args[3]) - to_number(args[0]);
    double dy = to_number(args[4]) - to_number(args[1]);
    double dz = to_number(args[5]) - to_number(args[2]);
    return fig_float(sqrt(dx * dx + dy * dy + dz * dz));
}

/* math.manhattan(x1, y1, x2, y2) → number */
static FigValue math_manhattan(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 4) {
        fig_runtime_error(state, 0, "math.manhattan(x1, y1, x2, y2) expects 4 numbers");
        return fig_null();
    }
    double dx = fabs(to_number(args[2]) - to_number(args[0]));
    double dy = fabs(to_number(args[3]) - to_number(args[1]));
    if (args[0].type == VAL_INT && args[1].type == VAL_INT &&
        args[2].type == VAL_INT && args[3].type == VAL_INT) {
        return fig_int((fig_Integer)(dx + dy));
    }
    return fig_float(dx + dy);
}

/* ================================================================
** Module init — register all constants and functions
** ================================================================ */

FigValue math_mod_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* === Constants === */
    fig_object_set(obj, "PI",        fig_float(M_PI));
    fig_object_set(obj, "E",         fig_float(M_E));
    fig_object_set(obj, "TAU",       fig_float(2.0 * M_PI));
    fig_object_set(obj, "INF",       fig_float(INFINITY));
    fig_object_set(obj, "NAN",       fig_float(NAN));
    fig_object_set(obj, "MAX_INT",   fig_int(LLONG_MAX));
    fig_object_set(obj, "MIN_INT",   fig_int(LLONG_MIN));
    fig_object_set(obj, "MAX_FLOAT", fig_float(DBL_MAX));
    fig_object_set(obj, "EPSILON",   fig_float(DBL_EPSILON));

    /* === Aritmética Básica === */
    fig_object_set(obj, "abs",   fig_native_fn("abs",   math_abs,   NULL));
    fig_object_set(obj, "sign",  fig_native_fn("sign",  math_sign,  NULL));
    fig_object_set(obj, "max",   fig_native_fn("max",   math_max,   NULL));
    fig_object_set(obj, "min",   fig_native_fn("min",   math_min,   NULL));
    fig_object_set(obj, "clamp", fig_native_fn("clamp", math_clamp, NULL));
    fig_object_set(obj, "lerp",  fig_native_fn("lerp",  math_lerp,  NULL));
    fig_object_set(obj, "map",   fig_native_fn("map",   math_map,   NULL));

    /* === Arredondamento === */
    fig_object_set(obj, "floor",   fig_native_fn("floor",   math_floor,   NULL));
    fig_object_set(obj, "ceil",    fig_native_fn("ceil",    math_ceil,    NULL));
    fig_object_set(obj, "round",   fig_native_fn("round",   math_round,   NULL));
    fig_object_set(obj, "trunc",   fig_native_fn("trunc",   math_trunc,   NULL));
    fig_object_set(obj, "fract",   fig_native_fn("fract",   math_fract,   NULL));
    fig_object_set(obj, "roundTo", fig_native_fn("roundTo", math_roundTo, NULL));

    /* === Potências, Raízes e Logaritmos === */
    fig_object_set(obj, "pow",     fig_native_fn("pow",     math_pow,     NULL));
    fig_object_set(obj, "sqrt",    fig_native_fn("sqrt",    math_sqrt,    NULL));
    fig_object_set(obj, "cbrt",    fig_native_fn("cbrt",    math_cbrt,    NULL));
    fig_object_set(obj, "nroot",   fig_native_fn("nroot",   math_nroot,   NULL));
    fig_object_set(obj, "exp",     fig_native_fn("exp",     math_exp,     NULL));
    fig_object_set(obj, "exp2",    fig_native_fn("exp2",    math_exp2,    NULL));
    fig_object_set(obj, "log",     fig_native_fn("log",     math_log,     NULL));
    fig_object_set(obj, "log2",    fig_native_fn("log2",    math_log2,    NULL));
    fig_object_set(obj, "log10",   fig_native_fn("log10",   math_log10,   NULL));
    fig_object_set(obj, "logBase", fig_native_fn("logBase", math_logBase, NULL));
    fig_object_set(obj, "hypot",   fig_native_fn("hypot",   math_hypot,   NULL));

    /* === Trigonometria === */
    fig_object_set(obj, "sin",       fig_native_fn("sin",       math_sin,       NULL));
    fig_object_set(obj, "cos",       fig_native_fn("cos",       math_cos,       NULL));
    fig_object_set(obj, "tan",       fig_native_fn("tan",       math_tan,       NULL));
    fig_object_set(obj, "asin",      fig_native_fn("asin",      math_asin,      NULL));
    fig_object_set(obj, "acos",      fig_native_fn("acos",      math_acos,      NULL));
    fig_object_set(obj, "atan",      fig_native_fn("atan",      math_atan,      NULL));
    fig_object_set(obj, "atan2",     fig_native_fn("atan2",     math_atan2,     NULL));
    fig_object_set(obj, "toRadians", fig_native_fn("toRadians", math_toRadians, NULL));
    fig_object_set(obj, "toDegrees", fig_native_fn("toDegrees", math_toDegrees, NULL));

    /* === Hiperbólica === */
    fig_object_set(obj, "sinh",  fig_native_fn("sinh",  math_sinh,  NULL));
    fig_object_set(obj, "cosh",  fig_native_fn("cosh",  math_cosh,  NULL));
    fig_object_set(obj, "tanh",  fig_native_fn("tanh",  math_tanh,  NULL));
    fig_object_set(obj, "asinh", fig_native_fn("asinh", math_asinh, NULL));
    fig_object_set(obj, "acosh", fig_native_fn("acosh", math_acosh, NULL));
    fig_object_set(obj, "atanh", fig_native_fn("atanh", math_atanh, NULL));

    /* === Divisão e Módulo === */
    fig_object_set(obj, "mod",    fig_native_fn("mod",    math_mod,    NULL));
    fig_object_set(obj, "div",    fig_native_fn("div",    math_div,    NULL));
    fig_object_set(obj, "divmod", fig_native_fn("divmod", math_divmod, NULL));
    fig_object_set(obj, "fmod",   fig_native_fn("fmod",   math_fmod,   NULL));

    /* === Comparação e Verificação === */
    fig_object_set(obj, "isNaN",       fig_native_fn("isNaN",       math_isNaN,       NULL));
    fig_object_set(obj, "isInf",       fig_native_fn("isInf",       math_isInf,       NULL));
    fig_object_set(obj, "isFinite",    fig_native_fn("isFinite",    math_isFinite,    NULL));
    fig_object_set(obj, "isEven",      fig_native_fn("isEven",      math_isEven,      NULL));
    fig_object_set(obj, "isOdd",       fig_native_fn("isOdd",       math_isOdd,       NULL));
    fig_object_set(obj, "isPrime",     fig_native_fn("isPrime",     math_isPrime,     NULL));
    fig_object_set(obj, "approxEqual", fig_native_fn("approxEqual", math_approxEqual, NULL));

    /* === Combinatória === */
    fig_object_set(obj, "factorial", fig_native_fn("factorial", math_factorial, NULL));
    fig_object_set(obj, "gcd",       fig_native_fn("gcd",       math_gcd,       NULL));
    fig_object_set(obj, "lcm",       fig_native_fn("lcm",       math_lcm,       NULL));
    fig_object_set(obj, "fib",       fig_native_fn("fib",       math_fib,       NULL));
    fig_object_set(obj, "comb",      fig_native_fn("comb",      math_comb,      NULL));
    fig_object_set(obj, "perm",      fig_native_fn("perm",      math_perm,      NULL));

    /* === Operações sobre Listas === */
    fig_object_set(obj, "sum",      fig_native_fn("sum",      math_sum,      NULL));
    fig_object_set(obj, "product",  fig_native_fn("product",  math_product,  NULL));
    fig_object_set(obj, "mean",     fig_native_fn("mean",     math_mean,     NULL));
    fig_object_set(obj, "median",   fig_native_fn("median",   math_median,   NULL));
    fig_object_set(obj, "mode",     fig_native_fn("mode",     math_mode,     NULL));
    fig_object_set(obj, "variance", fig_native_fn("variance", math_variance, NULL));
    fig_object_set(obj, "stddev",   fig_native_fn("stddev",   math_stddev,   NULL));
    fig_object_set(obj, "maxList",  fig_native_fn("maxList",  math_maxList,  NULL));
    fig_object_set(obj, "minList",  fig_native_fn("minList",  math_minList,  NULL));

    /* === Aleatoriedade === */
    fig_object_set(obj, "random",      fig_native_fn("random",      math_random,      NULL));
    fig_object_set(obj, "randomInt",   fig_native_fn("randomInt",   math_randomInt,   NULL));
    fig_object_set(obj, "randomFloat", fig_native_fn("randomFloat", math_randomFloat, NULL));
    fig_object_set(obj, "randomSeed",  fig_native_fn("randomSeed",  math_randomSeed,  NULL));
    fig_object_set(obj, "shuffle",     fig_native_fn("shuffle",     math_shuffle,     NULL));
    fig_object_set(obj, "choice",      fig_native_fn("choice",      math_choice,      NULL));
    fig_object_set(obj, "sample",      fig_native_fn("sample",      math_sample,      NULL));

    /* === Conversão de Bases === */
    fig_object_set(obj, "toBin",   fig_native_fn("toBin",   math_toBin,   NULL));
    fig_object_set(obj, "toOct",   fig_native_fn("toOct",   math_toOct,   NULL));
    fig_object_set(obj, "toHex",   fig_native_fn("toHex",   math_toHex,   NULL));
    fig_object_set(obj, "fromBin", fig_native_fn("fromBin", math_fromBin, NULL));
    fig_object_set(obj, "fromOct", fig_native_fn("fromOct", math_fromOct, NULL));
    fig_object_set(obj, "fromHex", fig_native_fn("fromHex", math_fromHex, NULL));

    /* === Bitwise === */
    fig_object_set(obj, "bitAnd",    fig_native_fn("bitAnd",    math_bitAnd,    NULL));
    fig_object_set(obj, "bitOr",     fig_native_fn("bitOr",     math_bitOr,     NULL));
    fig_object_set(obj, "bitXor",    fig_native_fn("bitXor",    math_bitXor,    NULL));
    fig_object_set(obj, "bitNot",    fig_native_fn("bitNot",    math_bitNot,    NULL));
    fig_object_set(obj, "bitShiftL", fig_native_fn("bitShiftL", math_bitShiftL, NULL));
    fig_object_set(obj, "bitShiftR", fig_native_fn("bitShiftR", math_bitShiftR, NULL));
    fig_object_set(obj, "popcount",  fig_native_fn("popcount",  math_popcount,  NULL));

    /* === Geometria === */
    fig_object_set(obj, "dist2D",    fig_native_fn("dist2D",    math_dist2D,    NULL));
    fig_object_set(obj, "dist3D",    fig_native_fn("dist3D",    math_dist3D,    NULL));
    fig_object_set(obj, "manhattan", fig_native_fn("manhattan", math_manhattan, NULL));

    return fig_object(obj);
}
