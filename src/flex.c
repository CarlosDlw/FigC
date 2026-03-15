/*
** flex.c — lexer for FigC
*/

#include "flex.h"
#include "fmem.h"
#include "figconf.h"

void fig_lexer_init(FigLexer *lex, const char *source) {
    lex->source = source;
    lex->current = source;
    lex->line_start = source;
    lex->line = 1;
}

static FigToken make_token(FigLexer *lex, FigTokenType type,
                           const char *start, int length) {
    FigToken tk;
    tk.type = type;
    tk.start = start;
    tk.length = length;
    tk.line = lex->line;
    tk.col = (int)(start - lex->line_start) + 1;
    return tk;
}

static FigToken error_token(FigLexer *lex, const char *msg) {
    FigToken tk;
    tk.type = TK_ERROR;
    tk.start = msg;
    tk.length = (int)strlen(msg);
    tk.line = lex->line;
    tk.col = (int)(lex->current - lex->line_start);
    return tk;
}

static int is_at_end(FigLexer *lex) {
    return *lex->current == '\0';
}

static char peek(FigLexer *lex) {
    return *lex->current;
}

static char peek_next(FigLexer *lex) {
    if (is_at_end(lex)) return '\0';
    return lex->current[1];
}

static char advance(FigLexer *lex) {
    char c = *lex->current;
    lex->current++;
    return c;
}

static void skip_whitespace(FigLexer *lex) {
    for (;;) {
        char c = peek(lex);
        if (c == ' ' || c == '\t' || c == '\r') {
            advance(lex);
        } else {
            return;
        }
    }
}

static void skip_comment(FigLexer *lex) {
    /* # is a single-line comment, ## is a section comment (also single-line) */
    while (!is_at_end(lex) && peek(lex) != '\n') {
        advance(lex);
    }
}

static FigToken lex_string(FigLexer *lex, char quote) {
    const char *start = lex->current;  /* after the opening quote */
    while (!is_at_end(lex) && peek(lex) != quote) {
        if (peek(lex) == '\\') {
            advance(lex);  /* skip backslash */
            if (!is_at_end(lex)) {
                /* 16.2: validate escape sequence */
                char esc = peek(lex);
                if (esc != 'n' && esc != 't' && esc != 'r' &&
                    esc != '\\' && esc != '\'' && esc != '"' &&
                    esc != '0' && esc != 'x' && esc != 'u' &&
                    !(esc >= '1' && esc <= '7')) {
                    return error_token(lex,
                        "invalid escape sequence in string");
                }
                advance(lex);  /* skip escaped char */
            }
        } else {
            if (peek(lex) == '\n') {
                lex->line++;
                lex->line_start = lex->current + 1;
            }
            advance(lex);
        }
    }
    if (is_at_end(lex)) {
        return error_token(lex, "unterminated string");
    }
    int length = (int)(lex->current - start);
    if (length > FIG_MAX_STRING) {
        return error_token(lex, "string too long");
    }
    advance(lex);  /* closing quote */
    return make_token(lex, TK_STRING, start, length);
}

static FigToken lex_fstring(FigLexer *lex, char quote) {
    const char *start = lex->current;  /* after the opening quote */
    while (!is_at_end(lex) && peek(lex) != quote) {
        if (peek(lex) == '\\') {
            advance(lex);
            if (!is_at_end(lex)) advance(lex);
        } else if (peek(lex) == '{') {
            advance(lex);  /* skip '{' */
            int depth = 1;
            while (!is_at_end(lex) && depth > 0) {
                if (peek(lex) == '{') depth++;
                else if (peek(lex) == '}') depth--;
                if (depth > 0) advance(lex);
            }
            if (is_at_end(lex)) {
                return error_token(lex,
                    "unterminated '{' in f-string");
            }
            advance(lex);  /* skip closing '}' */
        } else {
            if (peek(lex) == '\n') {
                lex->line++;
                lex->line_start = lex->current + 1;
            }
            advance(lex);
        }
    }
    if (is_at_end(lex)) {
        return error_token(lex, "unterminated f-string");
    }
    int length = (int)(lex->current - start);
    if (length > FIG_MAX_STRING) {
        return error_token(lex, "f-string too long");
    }
    advance(lex);  /* closing quote */
    return make_token(lex, TK_FSTRING, start, length);
}

static FigToken lex_number(FigLexer *lex, const char *start) {
    int is_float = 0;

    while (!is_at_end(lex) && isdigit(peek(lex))) {
        advance(lex);
    }

    if (peek(lex) == '.' && isdigit(peek_next(lex))) {
        is_float = 1;
        advance(lex);  /* consume '.' */
        while (!is_at_end(lex) && isdigit(peek(lex))) {
            advance(lex);
        }
    }

    /* Scientific notation: e/E followed by optional +/- and digits.
    ** If the base has no decimal point and exponent is non-negative,
    ** keep the token as integer (e.g. 1e9 = 1000000000). */
    if (peek(lex) == 'e' || peek(lex) == 'E') {
        int had_dot = is_float;
        int neg_exp = 0;
        advance(lex);  /* consume e/E */
        if (peek(lex) == '+' || peek(lex) == '-') {
            if (peek(lex) == '-') neg_exp = 1;
            advance(lex);
        }
        while (!is_at_end(lex) && isdigit(peek(lex))) {
            advance(lex);
        }
        if (had_dot || neg_exp) {
            is_float = 1;
        }
    }

    int length = (int)(lex->current - start);

    /* 16.3: overflow detection */
    char buf[64];
    if (length < (int)sizeof(buf)) {
        memcpy(buf, start, length);
        buf[length] = '\0';
        errno = 0;
        if (is_float) {
            strtod(buf, NULL);
        } else if (strchr(buf, 'e') || strchr(buf, 'E')) {
            /* Integer with scientific notation (e.g. 1e9): compute via
            ** strtod and check that result fits in int64 range. */
            double d = strtod(buf, NULL);
            if (d > (double)LLONG_MAX || d < (double)LLONG_MIN) {
                errno = ERANGE;
            }
        } else {
            strtoll(buf, NULL, 10);
        }
        if (errno == ERANGE) {
            return error_token(lex, is_float
                ? "float literal overflow"
                : "integer literal overflow");
        }
    }

    return make_token(lex, is_float ? TK_FLOAT : TK_INT, start, length);
}

static FigTokenType check_keyword(const char *start, int len,
                                  const char *kw, FigTokenType type) {
    int kwlen = (int)strlen(kw);
    if (len == kwlen && memcmp(start, kw, kwlen) == 0) {
        return type;
    }
    return TK_IDENT;
}

static FigTokenType ident_type(const char *start, int len) {
    FigTokenType t;
    t = check_keyword(start, len, "let", TK_LET);       if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "true", TK_TRUE);      if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "false", TK_FALSE);    if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "null", TK_NULL);      if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "if", TK_IF);          if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "elif", TK_ELIF);      if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "else", TK_ELSE);      if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "while", TK_WHILE);    if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "do", TK_DO);          if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "break", TK_BREAK);      if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "continue", TK_CONTINUE);if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "for", TK_FOR);         if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "in", TK_IN);           if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "match", TK_MATCH);     if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "fn", TK_FN);            if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "return", TK_RETURN);    if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "struct", TK_STRUCT);    if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "this", TK_THIS);      if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "enum", TK_ENUM);      if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "use", TK_USE);        if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "async", TK_ASYNC);    if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "await", TK_AWAIT);    if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "spawn", TK_SPAWN);    if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "select", TK_SELECT);  if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "try", TK_TRY);        if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "onerror", TK_ONERROR);if (t != TK_IDENT) return t;
    t = check_keyword(start, len, "throw", TK_THROW);    if (t != TK_IDENT) return t;
    return TK_IDENT;
}

static FigToken lex_ident(FigLexer *lex, const char *start) {
    while (!is_at_end(lex) && (isalnum(peek(lex)) || peek(lex) == '_')) {
        advance(lex);
    }
    int length = (int)(lex->current - start);
    /* f"..." or f'...' — f-string */
    if (length == 1 && start[0] == 'f' &&
        !is_at_end(lex) && (peek(lex) == '"' || peek(lex) == '\'')) {
        char quote = advance(lex);  /* skip opening quote */
        return lex_fstring(lex, quote);
    }
    if (length > FIG_MAX_IDENT) {
        return error_token(lex, "identifier too long");
    }
    FigTokenType type = ident_type(start, length);
    return make_token(lex, type, start, length);
}

FigToken fig_lexer_next(FigLexer *lex) {
restart:
    skip_whitespace(lex);

    if (is_at_end(lex)) {
        return make_token(lex, TK_EOF, lex->current, 0);
    }

    const char *start = lex->current;
    char c = advance(lex);

    switch (c) {
        case '\n':
            lex->line++;
            lex->line_start = lex->current;
            return make_token(lex, TK_NEWLINE, start, 1);
        case '+':
            if (peek(lex) == '+') { advance(lex); return make_token(lex, TK_PLUSPLUS, start, 2); }
            if (peek(lex) == '=') { advance(lex); return make_token(lex, TK_PLUS_EQ, start, 2); }
            return make_token(lex, TK_PLUS, start, 1);
        case '-':
            if (peek(lex) == '-') { advance(lex); return make_token(lex, TK_MINUSMINUS, start, 2); }
            if (peek(lex) == '=') { advance(lex); return make_token(lex, TK_MINUS_EQ, start, 2); }
            /* 16.7: detect -> */
            if (peek(lex) == '>') {
                advance(lex);
                return error_token(lex, "use '=>' instead of '->'");
            }
            return make_token(lex, TK_MINUS, start, 1);
        case '*':
            if (peek(lex) == '=') { advance(lex); return make_token(lex, TK_STAR_EQ, start, 2); }
            return make_token(lex, TK_STAR, start, 1);
        case '/':
            if (peek(lex) == '=') { advance(lex); return make_token(lex, TK_SLASH_EQ, start, 2); }
            return make_token(lex, TK_SLASH, start, 1);
        case '%':
            if (peek(lex) == '=') { advance(lex); return make_token(lex, TK_PERCENT_EQ, start, 2); }
            return make_token(lex, TK_PERCENT, start, 1);
        case '=':
            if (peek(lex) == '>') { advance(lex); return make_token(lex, TK_ARROW, start, 2); }
            if (peek(lex) == '=') {
                advance(lex);
                /* 16.4: detect === */
                if (peek(lex) == '=') {
                    advance(lex);
                    return error_token(lex, "use '==' instead of '==='");
                }
                return make_token(lex, TK_EQEQ, start, 2);
            }
            return make_token(lex, TK_EQ, start, 1);
        case '!':
            if (peek(lex) == '=') {
                advance(lex);
                /* 16.5: detect !== */
                if (peek(lex) == '=') {
                    advance(lex);
                    return error_token(lex, "use '!=' instead of '!=='");
                }
                return make_token(lex, TK_NEQ, start, 2);
            }
            return make_token(lex, TK_NOT, start, 1);
        case '>':
            if (peek(lex) == '=') { advance(lex); return make_token(lex, TK_GE, start, 2); }
            return make_token(lex, TK_GT, start, 1);
        case '<':
            if (peek(lex) == '=') { advance(lex); return make_token(lex, TK_LE, start, 2); }
            return make_token(lex, TK_LT, start, 1);
        case '&':
            if (peek(lex) == '&') { advance(lex); return make_token(lex, TK_AND, start, 2); }
            return error_token(lex, "unexpected '&', did you mean '&&'?");
        case '|':
            if (peek(lex) == '|') { advance(lex); return make_token(lex, TK_OR, start, 2); }
            return make_token(lex, TK_PIPE, start, 1);
        case '(': return make_token(lex, TK_LPAREN, start, 1);
        case ')': return make_token(lex, TK_RPAREN, start, 1);
        case '[': return make_token(lex, TK_LBRACKET, start, 1);
        case ']': return make_token(lex, TK_RBRACKET, start, 1);
        case '{': return make_token(lex, TK_LBRACE, start, 1);
        case '}': return make_token(lex, TK_RBRACE, start, 1);
        case ',': return make_token(lex, TK_COMMA, start, 1);
        case ':':
            /* 16.6: detect := */
            if (peek(lex) == '=') {
                advance(lex);
                return error_token(lex,
                    "use 'let x = ...' or 'x = ...' instead of ':='");
            }
            return make_token(lex, TK_COLON, start, 1);
        case '.':
            if (peek(lex) == '.' && lex->current[1] == '.') {
                advance(lex); advance(lex);
                return make_token(lex, TK_DOTDOTDOT, start, 3);
            }
            return make_token(lex, TK_DOT, start, 1);
        case ';': return make_token(lex, TK_SEMICOLON, start, 1);
        case '?':
            if (peek(lex) == '?') { advance(lex); return make_token(lex, TK_QUESTION_QUESTION, start, 2); }
            return make_token(lex, TK_QUESTION, start, 1);
        case '#':
            if (peek(lex) == '#') {
                /* ## docstring — emit as TK_DOC_COMMENT */
                advance(lex);  /* skip second # */
                /* skip leading space after ## */
                if (!is_at_end(lex) && peek(lex) == ' ') advance(lex);
                const char *doc_start = lex->current;
                while (!is_at_end(lex) && peek(lex) != '\n') {
                    advance(lex);
                }
                int doc_len = (int)(lex->current - doc_start);
                return make_token(lex, TK_DOC_COMMENT, doc_start, doc_len);
            }
            skip_comment(lex);
            goto restart;  /* iterative instead of recursive */
        case '"':
        case '\'':
            return lex_string(lex, c);
        default:
            if (isdigit(c)) {
                return lex_number(lex, start);
            }
            if (isalpha(c) || c == '_') {
                return lex_ident(lex, start);
            }
            return error_token(lex, "unexpected character");
    }
}

char *fig_token_text(FigToken *tk) {
    char *s = fig_alloc(tk->length + 1);
    memcpy(s, tk->start, tk->length);
    s[tk->length] = '\0';
    return s;
}
