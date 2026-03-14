/*
** flex.h — lexer for FigC
*/

#ifndef flex_h
#define flex_h

#include "fprefix.h"

typedef enum {
    /* Literals */
    TK_INT,         /* 42 */
    TK_FLOAT,       /* 3.14 */
    TK_STRING,      /* "hello" or 'hello' */
    TK_FSTRING,     /* f"hello {x}" */
    TK_IDENT,       /* variable names */

    /* Keywords */
    TK_LET,
    TK_TRUE,
    TK_FALSE,
    TK_NULL,
    TK_IF,
    TK_ELIF,
    TK_ELSE,
    TK_WHILE,
    TK_DO,
    TK_BREAK,
    TK_CONTINUE,
    TK_FOR,
    TK_IN,
    TK_MATCH,
    TK_FN,
    TK_RETURN,
    TK_STRUCT,
    TK_THIS,
    TK_ENUM,
    TK_USE,
    TK_ASYNC,
    TK_AWAIT,
    TK_SPAWN,
    TK_SELECT,
    TK_TRY,
    TK_ONERROR,
    TK_THROW,

    /* Operators */
    TK_PLUS,        /* + */
    TK_MINUS,       /* - */
    TK_STAR,        /* * */
    TK_SLASH,       /* / */
    TK_PERCENT,     /* % */
    TK_EQ,          /* = */

    /* Comparison */
    TK_EQEQ,       /* == */
    TK_NEQ,         /* != */
    TK_GT,          /* > */
    TK_LT,          /* < */
    TK_GE,          /* >= */
    TK_LE,          /* <= */

    /* Logical */
    TK_AND,         /* && */
    TK_OR,          /* || */
    TK_NOT,         /* ! */

    /* Increment / Decrement */
    TK_PLUSPLUS,    /* ++ */
    TK_MINUSMINUS,  /* -- */

    /* Compound assignment */
    TK_PLUS_EQ,     /* += */
    TK_MINUS_EQ,    /* -= */
    TK_STAR_EQ,     /* *= */
    TK_SLASH_EQ,    /* /= */
    TK_PERCENT_EQ,  /* %= */

    /* Delimiters */
    TK_LPAREN,      /* ( */
    TK_RPAREN,      /* ) */
    TK_LBRACKET,    /* [ */
    TK_RBRACKET,    /* ] */
    TK_LBRACE,      /* { */
    TK_RBRACE,      /* } */
    TK_COMMA,       /* , */
    TK_COLON,       /* : */
    TK_DOT,         /* . */
    TK_DOTDOTDOT,   /* ... */
    TK_SEMICOLON,   /* ; */
    TK_PIPE,        /* | */
    TK_QUESTION,    /* ? */
    TK_QUESTION_QUESTION,  /* ?? */
    TK_ARROW,       /* => */

    /* Special */
    TK_DOC_COMMENT, /* ## docstring */
    TK_NEWLINE,
    TK_EOF,
    TK_ERROR
} FigTokenType;

typedef struct {
    FigTokenType type;
    const char *start;      /* pointer into source */
    int length;
    int line;
    int col;
} FigToken;

typedef struct {
    const char *source;     /* full source */
    const char *current;    /* current position */
    const char *line_start; /* start of current line */
    int line;
} FigLexer;

void fig_lexer_init(FigLexer *lex, const char *source);
FigToken fig_lexer_next(FigLexer *lex);

/* Get token text as a new allocated string (caller must free) */
char *fig_token_text(FigToken *tk);

#endif
