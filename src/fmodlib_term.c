/*
** fmodlib_term.c — terminal manipulation module for FigC
**
** Raw mode, styles, colors, cursor, screen buffers, input,
** off-screen buffers, events, timing, and environment queries.
*/

#include "fmodlib_term.h"
#include "fvm.h"
#include "fmem.h"
#include "ferror.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <signal.h>
#include <time.h>


/* ================================================================
** Internal state
** ================================================================ */

static struct termios s_orig_termios;
static int s_raw_mode = 0;

/* Style state */
static int s_fg = 0;       /* 0 = default */
static int s_bg = 0;
static int s_bold = 0;
static int s_underline = 0;
static int s_invert = 0;

/* onResize callback */
static FigValue s_resize_cb;
static FigState *s_resize_state = NULL;
static volatile sig_atomic_t s_resize_flag = 0;

/* Frame limiter state */
static struct timespec s_frame_start;
static int s_frame_started = 0;


/* ================================================================
** Helpers
** ================================================================ */

static FigValue call_callback(FigFunction *fn, FigValue *args, int argc,
                               FigState *state) {
    fig_state_push_scope(state);
    for (int i = 0; i < fn->capture_count; i++)
        fig_state_declare(state, fn->captures[i].name,
                          fig_value_copy(fn->captures[i].value));
    for (int i = 0; i < fn->param_count && i < argc; i++)
        fig_state_declare(state, fn->param_names[i], fig_value_copy(args[i]));
    for (int i = argc; i < fn->param_count; i++)
        fig_state_declare(state, fn->param_names[i], fig_null());

    fig_value_free(&state->return_value);
    state->return_value = fig_null();
    int exec_result = fig_exec_statement(fn->body, state);

    FigValue result;
    if (exec_result == FIG_EXEC_RETURN) {
        result = state->return_value;
        state->return_value = fig_null();
    } else {
        result = fig_null();
    }
    fig_state_pop_scope(state);
    return result;
}

/* Map a color name to an ANSI foreground code (30-37, 90-97). Returns -1 on failure. */
static int color_name_to_fg(const char *name) {
    static const struct { const char *n; int c; } map[] = {
        {"black",         30}, {"red",           31}, {"green",         32},
        {"yellow",        33}, {"blue",          34}, {"magenta",       35},
        {"cyan",          36}, {"white",         37},
        {"brightBlack",   90}, {"brightRed",     91}, {"brightGreen",   92},
        {"brightYellow",  93}, {"brightBlue",    94}, {"brightMagenta", 95},
        {"brightCyan",    96}, {"brightWhite",   97},
        {NULL, 0}
    };
    for (int i = 0; map[i].n; i++)
        if (strcmp(name, map[i].n) == 0) return map[i].c;
    return -1;
}

/* Map a color name to an ANSI background code (40-47, 100-107). */
static int color_name_to_bg(const char *name) {
    int fg = color_name_to_fg(name);
    if (fg < 0) return -1;
    return fg + 10;
}

/* Emit the current style state as an ANSI sequence to stdout. */
static void emit_style(void) {
    if (!s_fg && !s_bg && !s_bold && !s_underline && !s_invert) return;
    fputs("\033[", stdout);
    int need_sep = 0;
    if (s_bold) { fputs("1", stdout); need_sep = 1; }
    if (s_underline) { if (need_sep) fputc(';', stdout); fputs("4", stdout); need_sep = 1; }
    if (s_invert) { if (need_sep) fputc(';', stdout); fputs("7", stdout); need_sep = 1; }
    if (s_fg) { if (need_sep) fputc(';', stdout); fprintf(stdout, "%d", s_fg); need_sep = 1; }
    if (s_bg) { if (need_sep) fputc(';', stdout); fprintf(stdout, "%d", s_bg); }
    fputc('m', stdout);
}


/* Get a style/color attribute code for term.style(). Returns ANSI code string fragment.
   Writes into buf (at least 16 bytes). Returns 1 on success. */
static int style_attr_code(const char *name, char *buf, int bufsize) {
    /* Colors as foreground */
    int fg = color_name_to_fg(name);
    if (fg >= 0) { snprintf(buf, bufsize, "%d", fg); return 1; }
    /* Background colors (bgRed, bgGreen, etc.) */
    if (strncmp(name, "bg", 2) == 0 && name[2] >= 'A' && name[2] <= 'Z') {
        char lower[64];
        int len = (int)strlen(name + 2);
        if (len >= (int)sizeof(lower)) return 0;
        lower[0] = (char)(name[2] + 32); /* lowercase first letter */
        memcpy(lower + 1, name + 3, len - 1);
        lower[len] = '\0';
        int bg = color_name_to_bg(lower);
        if (bg >= 0) { snprintf(buf, bufsize, "%d", bg); return 1; }
    }
    /* Named attributes */
    if (strcmp(name, "bold") == 0)          { snprintf(buf, bufsize, "1"); return 1; }
    if (strcmp(name, "dim") == 0)           { snprintf(buf, bufsize, "2"); return 1; }
    if (strcmp(name, "italic") == 0)        { snprintf(buf, bufsize, "3"); return 1; }
    if (strcmp(name, "underline") == 0)     { snprintf(buf, bufsize, "4"); return 1; }
    if (strcmp(name, "blink") == 0)         { snprintf(buf, bufsize, "5"); return 1; }
    if (strcmp(name, "inverse") == 0)       { snprintf(buf, bufsize, "7"); return 1; }
    if (strcmp(name, "hidden") == 0)        { snprintf(buf, bufsize, "8"); return 1; }
    if (strcmp(name, "strikethrough") == 0) { snprintf(buf, bufsize, "9"); return 1; }
    return 0;
}

/* SIGWINCH handler */
static void sigwinch_handler(int sig) {
    (void)sig;
    s_resize_flag = 1;
}

/* Get terminal size via ioctl */
static void get_term_size(int *rows, int *cols) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
        *rows = ws.ws_row;
        *cols = ws.ws_col;
    } else {
        *rows = 24;
        *cols = 80;
    }
}

/* Read a single key from stdin (non-blocking if non_block=1).
   Returns allocated string (caller must free) or NULL if no key. */
static char *read_key_internal(int non_block) {
    unsigned char buf[8];
    ssize_t n;

    if (non_block) {
        fd_set fds;
        struct timeval tv = {0, 0};
        FD_ZERO(&fds);
        FD_SET(STDIN_FILENO, &fds);
        if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) <= 0)
            return NULL;
    }

    n = read(STDIN_FILENO, buf, sizeof(buf));
    if (n <= 0) return NULL;

    /* Escape sequences */
    if (buf[0] == 27 && n >= 3 && buf[1] == '[') {
        switch (buf[2]) {
            case 'A': return fig_strdup("ArrowUp");
            case 'B': return fig_strdup("ArrowDown");
            case 'C': return fig_strdup("ArrowRight");
            case 'D': return fig_strdup("ArrowLeft");
            case 'H': return fig_strdup("Home");
            case 'F': return fig_strdup("End");
        }
        /* \033[3~ = Delete, \033[5~ = PageUp, \033[6~ = PageDown */
        if (n >= 4 && buf[3] == '~') {
            switch (buf[2]) {
                case '2': return fig_strdup("Insert");
                case '3': return fig_strdup("Delete");
                case '5': return fig_strdup("PageUp");
                case '6': return fig_strdup("PageDown");
            }
        }
        /* Function keys: \033[1x~ patterns */
        if (n >= 5 && buf[4] == '~') {
            int code = (buf[2] - '0') * 10 + (buf[3] - '0');
            char fname[8];
            switch (code) {
                case 11: snprintf(fname, sizeof(fname), "F1"); break;
                case 12: snprintf(fname, sizeof(fname), "F2"); break;
                case 13: snprintf(fname, sizeof(fname), "F3"); break;
                case 14: snprintf(fname, sizeof(fname), "F4"); break;
                case 15: snprintf(fname, sizeof(fname), "F5"); break;
                case 17: snprintf(fname, sizeof(fname), "F6"); break;
                case 18: snprintf(fname, sizeof(fname), "F7"); break;
                case 19: snprintf(fname, sizeof(fname), "F8"); break;
                case 20: snprintf(fname, sizeof(fname), "F9"); break;
                case 21: snprintf(fname, sizeof(fname), "F10"); break;
                case 23: snprintf(fname, sizeof(fname), "F11"); break;
                case 24: snprintf(fname, sizeof(fname), "F12"); break;
                default: snprintf(fname, sizeof(fname), "F?"); break;
            }
            return fig_strdup(fname);
        }
        /* Mouse: \033[M followed by 3 bytes (X10) */
        if (buf[2] == 'M' && n >= 6) {
            int button = buf[3] - 32;
            int col = buf[4] - 32;
            int row = buf[5] - 32;
            const char *type = "click";
            if (button == 64) type = "scrollUp";
            else if (button == 65) type = "scrollDown";
            else if (button == 35) type = "move";
            char mbuf[64];
            snprintf(mbuf, sizeof(mbuf), "Mouse(%s, %d, %d)", type, col, row);
            return fig_strdup(mbuf);
        }
        /* SGR mouse: \033[<...M or \033[<...m */
        if (buf[2] == '<') {
            /* Read remaining until M or m */
            char seq[64];
            int si = 0;
            for (int i = 3; i < (int)n && si < (int)sizeof(seq) - 1; i++)
                seq[si++] = buf[i];
            seq[si] = '\0';
            int btn = 0, mc = 0, mr = 0;
            char trail = 'M';
            if (sscanf(seq, "%d;%d;%d%c", &btn, &mc, &mr, &trail) >= 3) {
                const char *type = (trail == 'm') ? "release" : "click";
                if (btn == 64) type = "scrollUp";
                else if (btn == 65) type = "scrollDown";
                else if (btn == 35) type = "move";
                char mbuf[64];
                snprintf(mbuf, sizeof(mbuf), "Mouse(%s, %d, %d)", type, mc, mr);
                return fig_strdup(mbuf);
            }
        }
        /* Unknown escape sequence */
        return fig_strdup("Escape");
    }

    /* Single escape */
    if (buf[0] == 27 && n == 1) return fig_strdup("Escape");

    /* Ctrl combos */
    if (buf[0] < 32) {
        switch (buf[0]) {
            case  9: return fig_strdup("Tab");
            case 10: return fig_strdup("Enter");
            case 13: return fig_strdup("Enter");
            case 127: return fig_strdup("Backspace");
        }
        char ctrl[8];
        snprintf(ctrl, sizeof(ctrl), "Ctrl+%c", (char)(buf[0] + 64));
        return fig_strdup(ctrl);
    }

    /* Regular character (handle multi-byte UTF-8) */
    char ch[16];
    memcpy(ch, buf, n);
    ch[n] = '\0';
    return fig_strdup(ch);
}


/* ================================================================
** Off-screen buffer data structure
** ================================================================ */

typedef struct {
    int w, h;
    char **rows; /* array of h strings, each of length w */
} TermBuffer;

static TermBuffer *termbuf_new(int w, int h) {
    TermBuffer *b = (TermBuffer *)fig_alloc(sizeof(TermBuffer));
    b->w = w;
    b->h = h;
    b->rows = (char **)fig_alloc(sizeof(char *) * h);
    for (int r = 0; r < h; r++) {
        b->rows[r] = (char *)fig_alloc(w + 1);
        memset(b->rows[r], ' ', w);
        b->rows[r][w] = '\0';
    }
    return b;
}

static void termbuf_clear(TermBuffer *b) {
    for (int r = 0; r < b->h; r++) {
        memset(b->rows[r], ' ', b->w);
        b->rows[r][b->w] = '\0';
    }
}

static void termbuf_fill(TermBuffer *b, char c) {
    for (int r = 0; r < b->h; r++) {
        memset(b->rows[r], c, b->w);
        b->rows[r][b->w] = '\0';
    }
}

static void termbuf_set(TermBuffer *b, int row, int col, char c) {
    if (row >= 1 && row <= b->h && col >= 1 && col <= b->w)
        b->rows[row - 1][col - 1] = c;
}

static void termbuf_copy(TermBuffer *dst, TermBuffer *src, int drow, int dcol) {
    for (int r = 0; r < src->h; r++) {
        int dr = drow - 1 + r;
        if (dr < 0 || dr >= dst->h) continue;
        for (int c = 0; c < src->w; c++) {
            int dc = dcol - 1 + c;
            if (dc < 0 || dc >= dst->w) continue;
            dst->rows[dr][dc] = src->rows[r][c];
        }
    }
}


/* ================================================================
** Buffer method native functions
** ================================================================ */

static FigValue buf_method_set(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)state;
    TermBuffer *b = (TermBuffer *)udata;
    if (argc < 3 || args[0].type != VAL_INT || args[1].type != VAL_INT
        || args[2].type != VAL_STRING)
        return fig_null();
    termbuf_set(b, (int)args[0].as.integer, (int)args[1].as.integer,
                args[2].as.string[0]);
    return fig_null();
}

static FigValue buf_method_clear(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state;
    termbuf_clear((TermBuffer *)udata);
    return fig_null();
}

static FigValue buf_method_fill(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)state;
    TermBuffer *b = (TermBuffer *)udata;
    if (argc < 1 || args[0].type != VAL_STRING) return fig_null();
    termbuf_fill(b, args[0].as.string[0]);
    return fig_null();
}

static FigValue buf_method_copy(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)state;
    TermBuffer *dst = (TermBuffer *)udata;
    if (argc < 3 || args[0].type != VAL_OBJECT
        || args[1].type != VAL_INT || args[2].type != VAL_INT)
        return fig_null();
    /* Look for _termbuf pointer inside the source object */
    FigValue *ptr_val = fig_object_get(args[0].as.object, "_termbuf");
    if (!ptr_val || ptr_val->type != VAL_INT) return fig_null();
    TermBuffer *src = (TermBuffer *)(intptr_t)ptr_val->as.integer;
    termbuf_copy(dst, src, (int)args[1].as.integer, (int)args[2].as.integer);
    return fig_null();
}


/* ================================================================
** 1. Raw Mode
** ================================================================ */

static FigValue tm_startRaw(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    if (s_raw_mode) return fig_null();
    tcgetattr(STDIN_FILENO, &s_orig_termios);
    struct termios raw = s_orig_termios;
    raw.c_lflag &= ~(ECHO | ICANON | ISIG | IEXTEN);
    raw.c_iflag &= ~(IXON | ICRNL | BRKINT | INPCK | ISTRIP);
    raw.c_oflag &= ~(OPOST);
    raw.c_cflag |= CS8;
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
    s_raw_mode = 1;
    return fig_null();
}

static FigValue tm_stopRaw(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    if (!s_raw_mode) return fig_null();
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &s_orig_termios);
    s_raw_mode = 0;
    return fig_null();
}

static FigValue tm_isRaw(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_bool(s_raw_mode);
}


/* ================================================================
** 2. Output
** ================================================================ */

static FigValue tm_write(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) return fig_null();
    emit_style();
    fputs(args[0].as.string, stdout);
    return fig_null();
}

static FigValue tm_writeln(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) return fig_null();
    emit_style();
    fputs(args[0].as.string, stdout);
    fputc('\n', stdout);
    return fig_null();
}

static FigValue tm_writeAt(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 3 || args[2].type != VAL_STRING)
        return fig_null();
    int x, y;
    if (args[0].type == VAL_INT) x = (int)args[0].as.integer;
    else if (args[0].type == VAL_FLOAT) x = (int)args[0].as.number;
    else return fig_null();
    if (args[1].type == VAL_INT) y = (int)args[1].as.integer;
    else if (args[1].type == VAL_FLOAT) y = (int)args[1].as.number;
    else return fig_null();
    printf("\033[%d;%dH", y, x);
    emit_style();
    fputs(args[2].as.string, stdout);
    return fig_null();
}

static FigValue tm_flush(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[?2026l", stdout);  /* end synchronized output */
    fflush(stdout);
    fputs("\033[?2026h", stdout);  /* begin next frame */
    return fig_null();
}

static FigValue tm_refresh(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fflush(stdout);
    return fig_null();
}


/* ================================================================
** 3. Style (State-based)
** ================================================================ */

static FigValue tm_fg(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) return fig_null();
    int c = color_name_to_fg(args[0].as.string);
    if (c >= 0) s_fg = c;
    return fig_null();
}

static FigValue tm_bg(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) return fig_null();
    int c = color_name_to_bg(args[0].as.string);
    if (c >= 0) s_bg = c;
    return fig_null();
}

static FigValue tm_bold(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    s_bold = 1;
    return fig_null();
}

static FigValue tm_underline(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    s_underline = 1;
    return fig_null();
}

static FigValue tm_invert(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    s_invert = 1;
    return fig_null();
}

static FigValue tm_resetStyle(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    s_fg = 0; s_bg = 0; s_bold = 0; s_underline = 0; s_invert = 0;
    fputs("\033[0m", stdout);
    return fig_null();
}


/* ================================================================
** 4. Style (Inline)
** ================================================================ */

static FigValue tm_style(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING) return fig_string("");

    /* Build ANSI open sequence */
    char open[256];
    int pos = 0;
    pos += snprintf(open + pos, sizeof(open) - pos, "\033[");
    for (int i = 1; i < argc; i++) {
        if (args[i].type != VAL_STRING) continue;
        char code[16];
        if (!style_attr_code(args[i].as.string, code, sizeof(code))) continue;
        if (i > 1 && pos > 2) pos += snprintf(open + pos, sizeof(open) - pos, ";");
        pos += snprintf(open + pos, sizeof(open) - pos, "%s", code);
    }
    pos += snprintf(open + pos, sizeof(open) - pos, "m");

    /* Build result: open + text + reset */
    const char *text = args[0].as.string;
    size_t len = strlen(open) + strlen(text) + 4 + 1; /* \033[0m + NUL */
    char *result = (char *)fig_alloc(len);
    snprintf(result, len, "%s%s\033[0m", open, text);
    FigValue rv = fig_string(result);
    fig_free(result);
    return rv;
}

static FigValue tm_rgb(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 4 || args[0].type != VAL_STRING
        || args[1].type != VAL_INT || args[2].type != VAL_INT
        || args[3].type != VAL_INT)
        return fig_string("");
    int r = (int)args[1].as.integer;
    int g = (int)args[2].as.integer;
    int b = (int)args[3].as.integer;
    char buf[128];
    snprintf(buf, sizeof(buf), "\033[38;2;%d;%d;%dm%s\033[0m", r, g, b,
             args[0].as.string);
    return fig_string(buf);
}

static FigValue tm_bgRgb(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 4 || args[0].type != VAL_STRING
        || args[1].type != VAL_INT || args[2].type != VAL_INT
        || args[3].type != VAL_INT)
        return fig_string("");
    int r = (int)args[1].as.integer;
    int g = (int)args[2].as.integer;
    int b = (int)args[3].as.integer;
    char buf[128];
    snprintf(buf, sizeof(buf), "\033[48;2;%d;%d;%dm%s\033[0m", r, g, b,
             args[0].as.string);
    return fig_string(buf);
}

static FigValue tm_color256(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_INT)
        return fig_string("");
    char buf[128];
    snprintf(buf, sizeof(buf), "\033[38;5;%dm%s\033[0m",
             (int)args[1].as.integer, args[0].as.string);
    return fig_string(buf);
}

static FigValue tm_bgColor256(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_INT)
        return fig_string("");
    char buf[128];
    snprintf(buf, sizeof(buf), "\033[48;5;%dm%s\033[0m",
             (int)args[1].as.integer, args[0].as.string);
    return fig_string(buf);
}

static FigValue tm_strip(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) return fig_string("");
    const char *src = args[0].as.string;
    size_t len = strlen(src);
    char *out = (char *)fig_alloc(len + 1);
    int oi = 0;
    int in_esc = 0;
    for (size_t i = 0; i < len; i++) {
        if (src[i] == '\033') { in_esc = 1; continue; }
        if (in_esc) {
            if ((src[i] >= 'A' && src[i] <= 'Z') || (src[i] >= 'a' && src[i] <= 'z'))
                in_esc = 0;
            continue;
        }
        out[oi++] = src[i];
    }
    out[oi] = '\0';
    FigValue rv = fig_string(out);
    fig_free(out);
    return rv;
}


/* ================================================================
** 5. Cursor
** ================================================================ */

static FigValue tm_move(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT)
        return fig_null();
    printf("\033[%d;%dH", (int)args[0].as.integer, (int)args[1].as.integer);
    return fig_null();
}

static FigValue tm_moveUp(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    printf("\033[%dA", n);
    return fig_null();
}

static FigValue tm_moveDown(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    printf("\033[%dB", n);
    return fig_null();
}

static FigValue tm_moveLeft(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    printf("\033[%dD", n);
    return fig_null();
}

static FigValue tm_moveRight(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    printf("\033[%dC", n);
    return fig_null();
}

static FigValue tm_moveToCol(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) return fig_null();
    printf("\033[%dG", (int)args[0].as.integer);
    return fig_null();
}

static FigValue tm_saveCursor(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[s", stdout);
    return fig_null();
}

static FigValue tm_restoreCursor(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[u", stdout);
    return fig_null();
}

static FigValue tm_cursorPos(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)udata;
    /* Query cursor position: write DSR, read response \033[row;colR */
    fputs("\033[6n", stdout);
    fflush(stdout);

    /* We need raw mode temporarily to read the response */
    int was_raw = s_raw_mode;
    if (!was_raw) {
        struct termios raw;
        tcgetattr(STDIN_FILENO, &raw);
        raw.c_lflag &= ~(ECHO | ICANON);
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 1; /* 100ms timeout */
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
    }

    char buf[32];
    int i = 0;
    while (i < (int)sizeof(buf) - 1) {
        char c;
        if (read(STDIN_FILENO, &c, 1) != 1) break;
        buf[i++] = c;
        if (c == 'R') break;
    }
    buf[i] = '\0';

    if (!was_raw) tcsetattr(STDIN_FILENO, TCSAFLUSH, &s_orig_termios);

    int row = 1, col = 1;
    /* Parse \033[row;colR */
    char *semi = strchr(buf, ';');
    if (semi) {
        *semi = '\0';
        char *start = strchr(buf, '[');
        if (start) row = atoi(start + 1);
        col = atoi(semi + 1);
    }

    FigObject *obj = fig_object_new();
    fig_object_set(obj, "row", fig_int(row));
    fig_object_set(obj, "col", fig_int(col));
    return fig_object(obj);
    (void)state;
}

static FigValue tm_hideCursor(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[?25l", stdout);
    return fig_null();
}

static FigValue tm_showCursor(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[?25h", stdout);
    return fig_null();
}


/* ================================================================
** 6. Screen
** ================================================================ */

static FigValue tm_clear(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[2J\033[H", stdout);
    return fig_null();
}

static FigValue tm_clearLine(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[2K", stdout);
    return fig_null();
}

static FigValue tm_clearDown(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[J", stdout);
    return fig_null();
}

static FigValue tm_clearUp(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[1J", stdout);
    return fig_null();
}

static FigValue tm_clearLineRight(FigValue *args, int argc,
                                   struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[K", stdout);
    return fig_null();
}

static FigValue tm_clearLineLeft(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[1K", stdout);
    return fig_null();
}

static FigValue tm_scrollUp(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    for (int i = 0; i < n; i++) fputs("\033[S", stdout);
    return fig_null();
}

static FigValue tm_scrollDown(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    for (int i = 0; i < n; i++) fputs("\033[T", stdout);
    return fig_null();
}


/* ================================================================
** 7. Alt Screen
** ================================================================ */

static FigValue tm_enterAltScreen(FigValue *args, int argc,
                                   struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    tm_startRaw(NULL, 0, NULL, NULL);
    fputs("\033[?1049h", stdout);
    fputs("\033[?2026h", stdout);  /* begin synchronized output */
    fflush(stdout);
    return fig_null();
}

static FigValue tm_exitAltScreen(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[?2026l", stdout);  /* end synchronized output */
    fputs("\033[?1049l", stdout);
    fflush(stdout);
    tm_stopRaw(NULL, 0, NULL, NULL);
    return fig_null();
}


/* ================================================================
** 8. Terminal Size
** ================================================================ */

static FigValue tm_size(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    int rows, cols;
    get_term_size(&rows, &cols);
    FigObject *obj = fig_object_new();
    fig_object_set(obj, "rows", fig_int(rows));
    fig_object_set(obj, "cols", fig_int(cols));
    return fig_object(obj);
}

static FigValue tm_rows(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    int rows, cols;
    get_term_size(&rows, &cols);
    return fig_int(rows);
}

static FigValue tm_cols(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    int rows, cols;
    get_term_size(&rows, &cols);
    return fig_int(cols);
}


/* ================================================================
** 9. Drawing
** ================================================================ */

static FigValue tm_fillRow(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_STRING)
        return fig_null();
    int row = (int)args[0].as.integer;
    const char *ch = args[1].as.string;
    int rows, cols;
    get_term_size(&rows, &cols);
    (void)rows;
    printf("\033[%d;1H", row);
    for (int c = 0; c < cols; c++) fputs(ch, stdout);
    return fig_null();
}

static FigValue tm_fillCol(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 4 || args[0].type != VAL_INT || args[1].type != VAL_STRING
        || args[2].type != VAL_INT || args[3].type != VAL_INT)
        return fig_null();
    int col = (int)args[0].as.integer;
    const char *ch = args[1].as.string;
    int start = (int)args[2].as.integer;
    int end = (int)args[3].as.integer;
    for (int r = start; r <= end; r++) {
        printf("\033[%d;%dH%s", r, col, ch);
    }
    return fig_null();
}

static FigValue tm_fillRect(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 5 || args[0].type != VAL_INT || args[1].type != VAL_INT
        || args[2].type != VAL_INT || args[3].type != VAL_INT
        || args[4].type != VAL_STRING)
        return fig_null();
    int row = (int)args[0].as.integer;
    int col = (int)args[1].as.integer;
    int w   = (int)args[2].as.integer;
    int h   = (int)args[3].as.integer;
    const char *ch = args[4].as.string;
    for (int r = 0; r < h; r++) {
        printf("\033[%d;%dH", row + r, col);
        for (int c = 0; c < w; c++) fputs(ch, stdout);
    }
    return fig_null();
}

static FigValue tm_box(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 4 || args[0].type != VAL_INT || args[1].type != VAL_INT
        || args[2].type != VAL_INT || args[3].type != VAL_INT)
        return fig_null();
    int row = (int)args[0].as.integer;
    int col = (int)args[1].as.integer;
    int w   = (int)args[2].as.integer;
    int h   = (int)args[3].as.integer;

    /* Top border */
    printf("\033[%d;%dH\xe2\x94\x8c", row, col); /* ┌ */
    for (int i = 0; i < w - 2; i++) fputs("\xe2\x94\x80", stdout); /* ─ */
    fputs("\xe2\x94\x90", stdout); /* ┐ */

    /* Side borders */
    for (int r = 1; r < h - 1; r++) {
        printf("\033[%d;%dH\xe2\x94\x82", row + r, col); /* │ */
        printf("\033[%d;%dH\xe2\x94\x82", row + r, col + w - 1);
    }

    /* Bottom border */
    printf("\033[%d;%dH\xe2\x94\x94", row + h - 1, col); /* └ */
    for (int i = 0; i < w - 2; i++) fputs("\xe2\x94\x80", stdout); /* ─ */
    fputs("\xe2\x94\x98", stdout); /* ┘ */

    return fig_null();
}


/* ================================================================
** 10. Off-Screen Buffer
** ================================================================ */

static FigValue tm_createBuffer(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT)
        return fig_null();
    int w = (int)args[0].as.integer;
    int h = (int)args[1].as.integer;
    if (w <= 0 || h <= 0) return fig_null();

    TermBuffer *b = termbuf_new(w, h);

    FigObject *obj = fig_object_new();
    fig_object_set(obj, "w", fig_int(w));
    fig_object_set(obj, "h", fig_int(h));
    /* Store pointer as int for copy() to find it */
    fig_object_set(obj, "_termbuf", fig_int((fig_Integer)(intptr_t)b));

    /* Build rows list */
    FigList *rows = fig_list_new();
    for (int r = 0; r < h; r++)
        fig_list_push(rows, fig_string(b->rows[r]));
    fig_object_set(obj, "rows", fig_list(rows));

    /* Attach methods */
    fig_object_set(obj, "set",   fig_native_fn("set",   buf_method_set,   b));
    fig_object_set(obj, "clear", fig_native_fn("clear", buf_method_clear, b));
    fig_object_set(obj, "fill",  fig_native_fn("fill",  buf_method_fill,  b));
    fig_object_set(obj, "copy",  fig_native_fn("copy",  buf_method_copy,  b));

    return fig_object(obj);
}

static FigValue tm_drawBuffer(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 3 || args[0].type != VAL_OBJECT
        || args[1].type != VAL_INT || args[2].type != VAL_INT)
        return fig_null();
    FigValue *ptr_val = fig_object_get(args[0].as.object, "_termbuf");
    if (!ptr_val || ptr_val->type != VAL_INT) return fig_null();
    TermBuffer *b = (TermBuffer *)(intptr_t)ptr_val->as.integer;
    int row = (int)args[1].as.integer;
    int col = (int)args[2].as.integer;
    for (int r = 0; r < b->h; r++) {
        printf("\033[%d;%dH%s", row + r, col, b->rows[r]);
    }
    return fig_null();
}


/* ================================================================
** 11. Input
** ================================================================ */

static FigValue tm_readKey(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    /* Fire pending resize callback if set */
    if (s_resize_flag && s_resize_state && s_resize_cb.type == VAL_FUNCTION) {
        s_resize_flag = 0;
        int rows, cols;
        get_term_size(&rows, &cols);
        FigObject *sz = fig_object_new();
        fig_object_set(sz, "rows", fig_int(rows));
        fig_object_set(sz, "cols", fig_int(cols));
        FigValue cb_args[1] = { fig_object(sz) };
        call_callback(s_resize_cb.as.function, cb_args, 1, s_resize_state);
        fig_value_free(&cb_args[0]);
    }
    char *key = read_key_internal(1);
    if (!key) return fig_string("");
    FigValue rv = fig_string(key);
    fig_free(key);
    return rv;
}

static FigValue tm_readKeyBlocking(FigValue *args, int argc,
                                    struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    char *key = read_key_internal(0);
    if (!key) return fig_string("");
    FigValue rv = fig_string(key);
    fig_free(key);
    return rv;
}

static FigValue tm_pollKey(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    char *key = read_key_internal(1);
    if (!key) return fig_null();
    FigValue rv = fig_string(key);
    fig_free(key);
    return rv;
}

static FigValue tm_keyPressed(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fd_set fds;
    struct timeval tv = {0, 0};
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    int result = select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv);
    return fig_bool(result > 0);
}


/* ================================================================
** 12. Line & Character Operations
** ================================================================ */

static FigValue tm_insertLines(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    printf("\033[%dL", n);
    return fig_null();
}

static FigValue tm_deleteLines(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    printf("\033[%dM", n);
    return fig_null();
}

static FigValue tm_insertChars(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    printf("\033[%d@", n);
    return fig_null();
}

static FigValue tm_deleteChars(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)state; (void)udata;
    int n = (argc >= 1 && args[0].type == VAL_INT) ? (int)args[0].as.integer : 1;
    printf("\033[%dP", n);
    return fig_null();
}


/* ================================================================
** 13. Mouse
** ================================================================ */

static FigValue tm_mouseEnable(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[?1000h\033[?1006h", stdout); /* X10 + SGR extended */
    fflush(stdout);
    return fig_null();
}

static FigValue tm_mouseDisable(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputs("\033[?1006l\033[?1000l", stdout);
    fflush(stdout);
    return fig_null();
}


/* ================================================================
** 14. Events
** ================================================================ */

static FigValue tm_onKey(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "onKey: expected a function");
        return fig_null();
    }

    FigFunction *fn = args[0].as.function;
    /* Enter a blocking loop reading keys */
    for (;;) {
        /* Check resize */
        if (s_resize_flag && s_resize_state && s_resize_cb.type == VAL_FUNCTION) {
            s_resize_flag = 0;
            int rows, cols;
            get_term_size(&rows, &cols);
            FigObject *sz = fig_object_new();
            fig_object_set(sz, "rows", fig_int(rows));
            fig_object_set(sz, "cols", fig_int(cols));
            FigValue cb_args[1] = { fig_object(sz) };
            call_callback(s_resize_cb.as.function, cb_args, 1, s_resize_state);
            fig_value_free(&cb_args[0]);
        }

        char *key = read_key_internal(0);
        if (!key) continue;

        FigValue key_val = fig_string(key);
        fig_free(key);

        FigValue result = call_callback(fn, &key_val, 1, state);
        fig_value_free(&key_val);

        /* If callback returns false or "stop", exit the loop */
        if (result.type == VAL_BOOL && !result.as.boolean) {
            fig_value_free(&result);
            break;
        }
        fig_value_free(&result);
    }
    return fig_null();
}

static FigValue tm_onResize(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_FUNCTION) {
        fig_runtime_error(state, 0, "onResize: expected a function");
        return fig_null();
    }

    s_resize_cb = fig_value_copy(args[0]);
    s_resize_state = state;
    s_resize_flag = 0;

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sigwinch_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGWINCH, &sa, NULL);

    return fig_null();
}


/* ================================================================
** 15. Timing & Game Loop
** ================================================================ */

static FigValue tm_sleep(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1) return fig_null();
    int ms = 0;
    if (args[0].type == VAL_INT) ms = (int)args[0].as.integer;
    else if (args[0].type == VAL_FLOAT) ms = (int)args[0].as.number;
    if (ms > 0) usleep((useconds_t)ms * 1000);
    return fig_null();
}

static FigValue tm_now(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    double ms = (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
    return fig_float(ms);
}

static FigValue tm_frameLimit(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1) return fig_null();
    double fps = 60.0;
    if (args[0].type == VAL_INT) fps = (double)args[0].as.integer;
    else if (args[0].type == VAL_FLOAT) fps = args[0].as.number;
    if (fps <= 0) fps = 60.0;

    double frame_time_ms = 1000.0 / fps;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    if (s_frame_started) {
        double elapsed = ((double)now.tv_sec - (double)s_frame_start.tv_sec) * 1000.0
                       + ((double)now.tv_nsec - (double)s_frame_start.tv_nsec) / 1e6;
        double remaining = frame_time_ms - elapsed;
        if (remaining > 0)
            usleep((useconds_t)(remaining * 1000));
    }

    clock_gettime(CLOCK_MONOTONIC, &s_frame_start);
    s_frame_started = 1;
    return fig_null();
}


/* ================================================================
** 16. Title & Bell
** ================================================================ */

static FigValue tm_setTitle(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)state; (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) return fig_null();
    printf("\033]0;%s\007", args[0].as.string);
    fflush(stdout);
    return fig_null();
}

static FigValue tm_bell(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    fputc('\a', stdout);
    fflush(stdout);
    return fig_null();
}


/* ================================================================
** 17. Environment
** ================================================================ */

static FigValue tm_isatty(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_bool(isatty(STDOUT_FILENO));
}

static FigValue tm_supportsColor(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    if (!isatty(STDOUT_FILENO)) return fig_bool(0);
    const char *term = getenv("TERM");
    if (!term) return fig_bool(0);
    /* Most terminals with "color", "xterm", "screen", "tmux", "256color" support color */
    if (strstr(term, "color") || strstr(term, "xterm") || strstr(term, "screen")
        || strstr(term, "tmux") || strstr(term, "linux"))
        return fig_bool(1);
    return fig_bool(0);
}

static FigValue tm_supportsTrueColor(FigValue *args, int argc,
                                      struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    const char *ct = getenv("COLORTERM");
    if (ct && (strcmp(ct, "truecolor") == 0 || strcmp(ct, "24bit") == 0))
        return fig_bool(1);
    return fig_bool(0);
}

static FigValue tm_envTerm(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    const char *t = getenv("TERM");
    return fig_string(t ? t : "");
}


/* ================================================================
** Module init — register all 71 functions
** ================================================================ */

FigValue term_init(FigState *state) {
    (void)state;

    /* Initialize resize callback as null */
    s_resize_cb = fig_null();

    FigObject *mod = fig_object_new();

    /* Raw Mode (3) */
    fig_object_set(mod, "startRaw",       fig_native_fn("startRaw",       tm_startRaw,       NULL));
    fig_object_set(mod, "stopRaw",        fig_native_fn("stopRaw",        tm_stopRaw,        NULL));
    fig_object_set(mod, "isRaw",          fig_native_fn("isRaw",          tm_isRaw,          NULL));

    /* Output (5) */
    fig_object_set(mod, "write",          fig_native_fn("write",          tm_write,          NULL));
    fig_object_set(mod, "writeln",        fig_native_fn("writeln",        tm_writeln,        NULL));
    fig_object_set(mod, "writeAt",        fig_native_fn("writeAt",        tm_writeAt,        NULL));
    fig_object_set(mod, "flush",          fig_native_fn("flush",          tm_flush,          NULL));
    fig_object_set(mod, "refresh",        fig_native_fn("refresh",        tm_refresh,        NULL));

    /* Style State (6) */
    fig_object_set(mod, "fg",             fig_native_fn("fg",             tm_fg,             NULL));
    fig_object_set(mod, "bg",             fig_native_fn("bg",             tm_bg,             NULL));
    fig_object_set(mod, "bold",           fig_native_fn("bold",           tm_bold,           NULL));
    fig_object_set(mod, "underline",      fig_native_fn("underline",      tm_underline,      NULL));
    fig_object_set(mod, "invert",         fig_native_fn("invert",         tm_invert,         NULL));
    fig_object_set(mod, "resetStyle",     fig_native_fn("resetStyle",     tm_resetStyle,     NULL));

    /* Style Inline (6) */
    fig_object_set(mod, "style",          fig_native_fn("style",          tm_style,          NULL));
    fig_object_set(mod, "rgb",            fig_native_fn("rgb",            tm_rgb,            NULL));
    fig_object_set(mod, "bgRgb",          fig_native_fn("bgRgb",         tm_bgRgb,          NULL));
    fig_object_set(mod, "color256",       fig_native_fn("color256",       tm_color256,       NULL));
    fig_object_set(mod, "bgColor256",     fig_native_fn("bgColor256",     tm_bgColor256,     NULL));
    fig_object_set(mod, "strip",          fig_native_fn("strip",          tm_strip,          NULL));

    /* Cursor (11) */
    fig_object_set(mod, "move",           fig_native_fn("move",           tm_move,           NULL));
    fig_object_set(mod, "moveUp",         fig_native_fn("moveUp",         tm_moveUp,         NULL));
    fig_object_set(mod, "moveDown",       fig_native_fn("moveDown",       tm_moveDown,       NULL));
    fig_object_set(mod, "moveLeft",       fig_native_fn("moveLeft",       tm_moveLeft,       NULL));
    fig_object_set(mod, "moveRight",      fig_native_fn("moveRight",      tm_moveRight,      NULL));
    fig_object_set(mod, "moveToCol",      fig_native_fn("moveToCol",      tm_moveToCol,      NULL));
    fig_object_set(mod, "saveCursor",     fig_native_fn("saveCursor",     tm_saveCursor,     NULL));
    fig_object_set(mod, "restoreCursor",  fig_native_fn("restoreCursor",  tm_restoreCursor,  NULL));
    fig_object_set(mod, "cursorPos",      fig_native_fn("cursorPos",      tm_cursorPos,      NULL));
    fig_object_set(mod, "hideCursor",     fig_native_fn("hideCursor",     tm_hideCursor,     NULL));
    fig_object_set(mod, "showCursor",     fig_native_fn("showCursor",     tm_showCursor,     NULL));

    /* Screen (8) */
    fig_object_set(mod, "clear",          fig_native_fn("clear",          tm_clear,          NULL));
    fig_object_set(mod, "clearLine",      fig_native_fn("clearLine",      tm_clearLine,      NULL));
    fig_object_set(mod, "clearDown",      fig_native_fn("clearDown",      tm_clearDown,      NULL));
    fig_object_set(mod, "clearUp",        fig_native_fn("clearUp",        tm_clearUp,        NULL));
    fig_object_set(mod, "clearLineRight", fig_native_fn("clearLineRight", tm_clearLineRight, NULL));
    fig_object_set(mod, "clearLineLeft",  fig_native_fn("clearLineLeft",  tm_clearLineLeft,  NULL));
    fig_object_set(mod, "scrollUp",       fig_native_fn("scrollUp",       tm_scrollUp,       NULL));
    fig_object_set(mod, "scrollDown",     fig_native_fn("scrollDown",     tm_scrollDown,     NULL));

    /* Alt Screen (2) */
    fig_object_set(mod, "enterAltScreen", fig_native_fn("enterAltScreen", tm_enterAltScreen, NULL));
    fig_object_set(mod, "exitAltScreen",  fig_native_fn("exitAltScreen",  tm_exitAltScreen,  NULL));

    /* Size (3) */
    fig_object_set(mod, "size",           fig_native_fn("size",           tm_size,           NULL));
    fig_object_set(mod, "rows",           fig_native_fn("rows",           tm_rows,           NULL));
    fig_object_set(mod, "cols",           fig_native_fn("cols",           tm_cols,           NULL));

    /* Drawing (4) */
    fig_object_set(mod, "fillRow",        fig_native_fn("fillRow",        tm_fillRow,        NULL));
    fig_object_set(mod, "fillCol",        fig_native_fn("fillCol",        tm_fillCol,        NULL));
    fig_object_set(mod, "fillRect",       fig_native_fn("fillRect",       tm_fillRect,       NULL));
    fig_object_set(mod, "box",            fig_native_fn("box",            tm_box,            NULL));

    /* Buffer (2) */
    fig_object_set(mod, "createBuffer",   fig_native_fn("createBuffer",   tm_createBuffer,   NULL));
    fig_object_set(mod, "drawBuffer",     fig_native_fn("drawBuffer",     tm_drawBuffer,     NULL));

    /* Input (4) */
    fig_object_set(mod, "readKey",        fig_native_fn("readKey",        tm_readKey,        NULL));
    fig_object_set(mod, "readKeyBlocking",fig_native_fn("readKeyBlocking",tm_readKeyBlocking,NULL));
    fig_object_set(mod, "pollKey",        fig_native_fn("pollKey",        tm_pollKey,        NULL));
    fig_object_set(mod, "keyPressed",     fig_native_fn("keyPressed",     tm_keyPressed,     NULL));

    /* Line Ops (4) */
    fig_object_set(mod, "insertLines",    fig_native_fn("insertLines",    tm_insertLines,    NULL));
    fig_object_set(mod, "deleteLines",    fig_native_fn("deleteLines",    tm_deleteLines,    NULL));
    fig_object_set(mod, "insertChars",    fig_native_fn("insertChars",    tm_insertChars,    NULL));
    fig_object_set(mod, "deleteChars",    fig_native_fn("deleteChars",    tm_deleteChars,    NULL));

    /* Mouse (2) */
    fig_object_set(mod, "mouseEnable",    fig_native_fn("mouseEnable",    tm_mouseEnable,    NULL));
    fig_object_set(mod, "mouseDisable",   fig_native_fn("mouseDisable",   tm_mouseDisable,   NULL));

    /* Events (2) */
    fig_object_set(mod, "onKey",          fig_native_fn("onKey",          tm_onKey,          NULL));
    fig_object_set(mod, "onResize",       fig_native_fn("onResize",       tm_onResize,       NULL));

    /* Timing (3) */
    fig_object_set(mod, "sleep",          fig_native_fn("sleep",          tm_sleep,          NULL));
    fig_object_set(mod, "now",            fig_native_fn("now",            tm_now,            NULL));
    fig_object_set(mod, "frameLimit",     fig_native_fn("frameLimit",     tm_frameLimit,     NULL));

    /* Title & Bell (2) */
    fig_object_set(mod, "setTitle",       fig_native_fn("setTitle",       tm_setTitle,       NULL));
    fig_object_set(mod, "bell",           fig_native_fn("bell",           tm_bell,           NULL));

    /* Environment (4) */
    fig_object_set(mod, "isatty",         fig_native_fn("isatty",         tm_isatty,         NULL));
    fig_object_set(mod, "supportsColor",  fig_native_fn("supportsColor",  tm_supportsColor,  NULL));
    fig_object_set(mod, "supportsTrueColor", fig_native_fn("supportsTrueColor", tm_supportsTrueColor, NULL));
    fig_object_set(mod, "envTerm",        fig_native_fn("envTerm",        tm_envTerm,        NULL));

    return fig_object(mod);
}
