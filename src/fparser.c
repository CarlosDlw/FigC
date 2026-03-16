/*
** fparser.c — parser and AST for FigC
*/

#include "fparser.h"
#include "fmem.h"
#include "fstring.h"
#include "ferror.h"
#include "figconf.h"
#include <errno.h>
#include <math.h>

/* --- Node constructors --- */

static FigNode *new_node(FigNodeType type, int line, int col) {
    FigNode *n = fig_alloc(sizeof(FigNode));
    memset(n, 0, sizeof(FigNode));
    n->type = type;
    n->line = line;
    n->col = col;
    return n;
}

/* --- Parser helpers --- */

static void parser_advance(FigParser *p) {
    p->previous = p->current;
    for (;;) {
        p->current = fig_lexer_next(&p->lexer);
        if (p->current.type != TK_ERROR) break;
        if (!p->panic_mode) {
            p->panic_mode = 1;
            p->had_error = 1;
            snprintf(p->error_msg, sizeof(p->error_msg),
                     "line %d: %.*s", p->current.line,
                     p->current.length, p->current.start);
            fig_error_report(p->source, p->filename,
                             p->current.line, p->current.col,
                             "%.*s", p->current.length, p->current.start);
        }
        return;
    }
}

static void skip_newlines(FigParser *p) {
    /* Reset pending doc — each skip_newlines starts fresh */
    if (p->pending_doc) {
        fig_free(p->pending_doc);
        p->pending_doc = NULL;
        p->pending_doc_len = 0;
    }
    while (p->current.type == TK_NEWLINE || p->current.type == TK_DOC_COMMENT) {
        if (p->current.type == TK_DOC_COMMENT) {
            int len = p->current.length;
            const char *text = p->current.start;
            int need = p->pending_doc_len + len + 2; /* \n + \0 */
            if (!p->pending_doc) {
                p->pending_doc = fig_alloc(need);
                p->pending_doc_len = 0;
            } else {
                p->pending_doc = fig_realloc(p->pending_doc, need);
                p->pending_doc[p->pending_doc_len++] = '\n';
            }
            memcpy(p->pending_doc + p->pending_doc_len, text, len);
            p->pending_doc_len += len;
            p->pending_doc[p->pending_doc_len] = '\0';
        }
        parser_advance(p);
    }
}

static int check(FigParser *p, FigTokenType type) {
    return p->current.type == type;
}

static int match(FigParser *p, FigTokenType type) {
    if (check(p, type)) {
        parser_advance(p);
        return 1;
    }
    return 0;
}

static void expect(FigParser *p, FigTokenType type, const char *msg) {
    if (check(p, type)) {
        parser_advance(p);
        return;
    }
    if (!p->panic_mode) {
        p->panic_mode = 1;
        p->had_error = 1;
        snprintf(p->error_msg, sizeof(p->error_msg),
                 "line %d: %s", p->current.line, msg);
        fig_error_report(p->source, p->filename,
                         p->current.line, p->current.col, "%s", msg);
    }
}

/* Synchronize after a parse error: skip tokens until we reach a
   statement boundary so parsing can continue. Clears panic_mode. */
static void synchronize(FigParser *p) {
    p->panic_mode = 0;
    /* Always advance once to skip past the problematic token,
       ensuring forward progress and avoiding infinite loops. */
    parser_advance(p);
    while (!check(p, TK_EOF)) {
        if (p->previous.type == TK_NEWLINE) return;
        if (p->previous.type == TK_RBRACE) return;
        switch (p->current.type) {
            case TK_LET: case TK_FN: case TK_IF: case TK_WHILE:
            case TK_FOR: case TK_RETURN: case TK_STRUCT: case TK_ENUM:
            case TK_USE: case TK_MATCH: case TK_ASYNC: case TK_TRY:
                return;
            default:
                break;
        }
        parser_advance(p);
    }
}

/* --- Expression parsing (precedence climbing) --- */

static FigNode *parse_expression(FigParser *p);
static FigNode *parse_statement(FigParser *p);
static FigNode *parse_match(FigParser *p);
static FigNode *parse_try(FigParser *p);

/* Parse function parameter list: (name, name = default, name?, ...)
   Allocates params/defaults/optional arrays. Returns param count.
   Called after '(' was consumed. */
static int parse_fn_params(FigParser *p, char ***out_params,
                           FigNode ***out_defaults, int **out_optional,
                           int *out_has_rest) {
    int capacity = 4;
    int count = 0;
    int has_rest = 0;
    char **params = fig_alloc(sizeof(char*) * capacity);
    FigNode **defaults = fig_alloc(sizeof(FigNode*) * capacity);
    int *optional = fig_alloc(sizeof(int) * capacity);

    if (!check(p, TK_RPAREN)) {
        do {
            if (count >= FIG_MAX_ARGS) {
                p->had_error = 1;
                fig_error_report(p->source, p->filename,
                                 p->current.line, p->current.col,
                                 "too many parameters (limit %d)", FIG_MAX_ARGS);
                break;
            }
            /* 17.3.3: trailing comma in parameters */
            if (check(p, TK_RPAREN)) {
                p->had_error = 1;
                fig_error_report(p->source, p->filename,
                    p->current.line, p->current.col,
                    "trailing comma not allowed in parameters");
                break;
            }
            if (count >= capacity) {
                capacity *= 2;
                params = fig_realloc(params, sizeof(char*) * capacity);
                defaults = fig_realloc(defaults, sizeof(FigNode*) * capacity);
                optional = fig_realloc(optional, sizeof(int) * capacity);
            }
            if (match(p, TK_DOTDOTDOT)) {
                expect(p, TK_IDENT, "expected parameter name after '...'");
                params[count] = fig_token_text(&p->previous);
                defaults[count] = NULL;
                optional[count] = 0;
                has_rest = 1;
                count++;
                break;
            }
            expect(p, TK_IDENT, "expected parameter name");
            params[count] = fig_token_text(&p->previous);
            defaults[count] = NULL;
            optional[count] = 0;
            if (match(p, TK_QUESTION)) {
                optional[count] = 1;
            } else if (match(p, TK_EQ)) {
                defaults[count] = parse_expression(p);
            }
            count++;
        } while (match(p, TK_COMMA));
    }
    expect(p, TK_RPAREN, "expected ')' after parameters");

    *out_params = params;
    *out_defaults = defaults;
    *out_optional = optional;
    *out_has_rest = has_rest;
    return count;
}

static FigNode *parse_block(FigParser *p) {
    int line = p->previous.line;  /* line of '{' */
    int col = p->previous.col;
    FigNode *n = new_node(NODE_BLOCK, line, col);
    int capacity = 8;
    n->as.block.stmts = fig_alloc(sizeof(FigNode*) * capacity);
    n->as.block.count = 0;

    skip_newlines(p);
    while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
        FigNode *stmt = parse_statement(p);
        if (p->panic_mode) {
            synchronize(p);
            fig_node_free(stmt);
            skip_newlines(p);
            continue;
        }
        if (n->as.block.count >= capacity) {
            capacity *= 2;
            n->as.block.stmts = fig_realloc(n->as.block.stmts,
                                 sizeof(FigNode*) * capacity);
        }
        n->as.block.stmts[n->as.block.count++] = stmt;
        /* 17.3.1: detect unnecessary semicolons */
        if (check(p, TK_SEMICOLON)) {
            fig_warning_report(p->source, p->filename,
                p->current.line, p->current.col,
                "unnecessary ';' — FigC uses newlines as "
                "statement separators");
            parser_advance(p);
        }
        skip_newlines(p);
    }
    expect(p, TK_RBRACE, "expected '}' after block");
    return n;
}

static FigNode *parse_if(FigParser *p) {
    int line = p->previous.line;  /* line of 'if' */
    int col = p->previous.col;
    expect(p, TK_LPAREN, "expected '(' after 'if'");
    FigNode *condition = parse_expression(p);
    expect(p, TK_RPAREN, "expected ')' after if condition");
    skip_newlines(p);
    /* 17.2.5: detect 'then' after if condition */
    if (check(p, TK_IDENT) && p->current.length == 4 &&
        memcmp(p->current.start, "then", 4) == 0) {
        p->had_error = 1;
        fig_error_report(p->source, p->filename,
            p->current.line, p->current.col,
            "unexpected 'then' — use 'if (cond) { }'");
        return new_node(NODE_NULL_LIT, line, col);
    }
    expect(p, TK_LBRACE, "expected '{' after if condition");
    FigNode *then_block = parse_block(p);

    /* Collect elif chains */
    int elif_cap = 4;
    FigNode **elif_conds = fig_alloc(sizeof(FigNode*) * elif_cap);
    FigNode **elif_blocks = fig_alloc(sizeof(FigNode*) * elif_cap);
    int elif_count = 0;
    FigNode *else_block = NULL;

    skip_newlines(p);
    while (check(p, TK_ELIF) && !p->panic_mode) {
        parser_advance(p);  /* consume 'elif' */
        expect(p, TK_LPAREN, "expected '(' after 'elif'");
        FigNode *ec = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')' after elif condition");
        skip_newlines(p);
        expect(p, TK_LBRACE, "expected '{' after elif condition");
        FigNode *eb = parse_block(p);

        if (elif_count >= elif_cap) {
            elif_cap *= 2;
            elif_conds = fig_realloc(elif_conds, sizeof(FigNode*) * elif_cap);
            elif_blocks = fig_realloc(elif_blocks, sizeof(FigNode*) * elif_cap);
        }
        elif_conds[elif_count] = ec;
        elif_blocks[elif_count] = eb;
        elif_count++;
        skip_newlines(p);
    }

    if (check(p, TK_ELSE) && !p->panic_mode) {
        parser_advance(p);  /* consume 'else' */
        skip_newlines(p);
        /* 17.2.1: detect 'else if' instead of 'elif' */
        if (check(p, TK_IF)) {
            p->had_error = 1;
            fig_error_report(p->source, p->filename,
                p->current.line, p->current.col,
                "use 'elif' instead of 'else if'");
            fig_free(elif_conds);
            fig_free(elif_blocks);
            return new_node(NODE_NULL_LIT, line, col);
        }
        expect(p, TK_LBRACE, "expected '{' after 'else'");
        else_block = parse_block(p);
    }

    FigNode *n = new_node(NODE_IF, line, col);
    n->as.if_stmt.condition = condition;
    n->as.if_stmt.then_block = then_block;
    n->as.if_stmt.elif_conditions = elif_conds;
    n->as.if_stmt.elif_blocks = elif_blocks;
    n->as.if_stmt.elif_count = elif_count;
    n->as.if_stmt.else_block = else_block;
    return n;
}

static FigNode *parse_primary(FigParser *p) {
    if (p->panic_mode) return new_node(NODE_NULL_LIT, p->current.line, p->current.col);

    p->depth++;
    if (p->depth > FIG_MAX_DEPTH) {
        p->had_error = 1;
        snprintf(p->error_msg, sizeof(p->error_msg),
                 "line %d: expression nesting too deep", p->current.line);
        fig_error_report(p->source, p->filename,
                         p->current.line, p->current.col,
                         "expression nesting too deep (limit %d)", FIG_MAX_DEPTH);
        p->depth--;
        return new_node(NODE_NULL_LIT, p->current.line, p->current.col);
    }

    if (match(p, TK_INT)) {
        FigNode *n = new_node(NODE_INT_LIT, p->previous.line, p->previous.col);
        char *txt = fig_token_text(&p->previous);
        errno = 0;
        if (strchr(txt, 'e') || strchr(txt, 'E')) {
            n->as.int_val = (long long)strtod(txt, NULL);
        } else {
            n->as.int_val = strtoll(txt, NULL, 10);
        }
        if (errno == ERANGE) {
            p->had_error = 1;
            snprintf(p->error_msg, sizeof(p->error_msg),
                     "line %d: integer literal too large", p->previous.line);
            fig_error_report(p->source, p->filename,
                             p->previous.line, p->previous.col,
                             "integer literal too large");
        }
        fig_free(txt);
        p->depth--;
        return n;
    }
    if (match(p, TK_FLOAT)) {
        FigNode *n = new_node(NODE_FLOAT_LIT, p->previous.line, p->previous.col);
        char *txt = fig_token_text(&p->previous);
        errno = 0;
        n->as.float_val = strtod(txt, NULL);
        if (errno == ERANGE || isinf(n->as.float_val)) {
            p->had_error = 1;
            snprintf(p->error_msg, sizeof(p->error_msg),
                     "line %d: float literal out of range", p->previous.line);
            fig_error_report(p->source, p->filename,
                             p->previous.line, p->previous.col,
                             "float literal out of range");
        }
        fig_free(txt);
        p->depth--;
        return n;
    }
    if (match(p, TK_STRING)) {
        FigNode *n = new_node(NODE_STRING_LIT, p->previous.line, p->previous.col);
        n->as.string_val = fig_str_unescape(p->previous.start, p->previous.length);
        p->depth--;
        return n;
    }
    if (match(p, TK_FSTRING)) {
        int line = p->previous.line;
        int col = p->previous.col;
        const char *raw = p->previous.start;
        int raw_len = p->previous.length;

        int capacity = 8;
        FigNode **parts = fig_alloc(sizeof(FigNode*) * capacity);
        int count = 0;

        int i = 0;
        while (i < raw_len) {
            if (raw[i] == '{') {
                /* Find matching '}' */
                i++;  /* skip '{' */
                int start = i;
                int depth = 1;
                while (i < raw_len && depth > 0) {
                    if (raw[i] == '{') depth++;
                    else if (raw[i] == '}') depth--;
                    if (depth > 0) i++;
                }
                int expr_len = i - start;
                i++;  /* skip '}' */

                /* Sub-parse the expression */
                char *expr_src = fig_alloc(expr_len + 1);
                memcpy(expr_src, raw + start, expr_len);
                expr_src[expr_len] = '\0';

                FigParser sub;
                fig_lexer_init(&sub.lexer, expr_src);
                sub.source = p->source;
                sub.filename = p->filename;
                sub.had_error = 0;
                sub.panic_mode = 0;
                sub.depth = 0;
                sub.error_msg[0] = '\0';
                sub.pending_doc = NULL;
                sub.pending_doc_len = 0;
                parser_advance(&sub);

                FigNode *expr = parse_expression(&sub);
                if (sub.had_error) {
                    p->had_error = 1;
                    fig_error_report(p->source, p->filename,
                        line, 0, "invalid expression in f-string");
                }
                fig_free(expr_src);

                if (count >= capacity) {
                    capacity *= 2;
                    parts = fig_realloc(parts, sizeof(FigNode*) * capacity);
                }
                parts[count++] = expr;
            } else {
                /* Text segment: collect until '{' or end */
                int start = i;
                while (i < raw_len && raw[i] != '{') {
                    if (raw[i] == '\\' && i + 1 < raw_len) {
                        i += 2;  /* skip escape */
                    } else {
                        i++;
                    }
                }
                FigNode *s = new_node(NODE_STRING_LIT, line, col);
                s->as.string_val = fig_str_unescape(raw + start, i - start);
                if (count >= capacity) {
                    capacity *= 2;
                    parts = fig_realloc(parts, sizeof(FigNode*) * capacity);
                }
                parts[count++] = s;
            }
        }

        FigNode *n = new_node(NODE_FSTRING, line, col);
        n->as.fstring.parts = parts;
        n->as.fstring.part_count = count;
        p->depth--;
        return n;
    }
    if (match(p, TK_TRUE)) {
        FigNode *n = new_node(NODE_BOOL_LIT, p->previous.line, p->previous.col);
        n->as.bool_val = 1;
        p->depth--;
        return n;
    }
    if (match(p, TK_FALSE)) {
        FigNode *n = new_node(NODE_BOOL_LIT, p->previous.line, p->previous.col);
        n->as.bool_val = 0;
        p->depth--;
        return n;
    }
    if (match(p, TK_NULL)) {
        p->depth--;
        return new_node(NODE_NULL_LIT, p->previous.line, p->previous.col);
    }
    if (match(p, TK_THIS)) {
        FigNode *n = new_node(NODE_IDENT, p->previous.line, p->previous.col);
        n->as.name = fig_strdup("this");
        p->depth--;
        return n;
    }
    if (match(p, TK_FN)) {
        int line = p->previous.line;
        int col = p->previous.col;
        expect(p, TK_LPAREN, "expected '(' after 'fn'");
        char **params; FigNode **defaults; int *optional; int has_rest = 0;
        int param_count = parse_fn_params(p, &params, &defaults, &optional, &has_rest);
        skip_newlines(p);
        expect(p, TK_LBRACE, "expected '{' after function parameters");
        FigNode *body = parse_block(p);
        FigNode *n = new_node(NODE_FN_EXPR, line, col);
        n->as.fn.name = NULL;
        n->as.fn.params = params;
        n->as.fn.defaults = defaults;
        n->as.fn.optional = optional;
        n->as.fn.param_count = param_count;
        n->as.fn.has_rest = has_rest;
        n->as.fn.body = body;
        p->depth--;
        return n;
    }
    if (match(p, TK_IDENT)) {
        char *name = fig_token_text(&p->previous);
        int line = p->previous.line;
        int col = p->previous.col;

        /* Check for function call: ident( */
        if (check(p, TK_LPAREN)) {
            parser_advance(p);  /* consume ( */
            FigNode *n = new_node(NODE_CALL, line, col);
            n->as.call.name = name;
            n->as.call.args = NULL;
            n->as.call.arg_count = 0;

            int capacity = 4;
            n->as.call.args = fig_alloc(sizeof(FigNode*) * capacity);

            if (!check(p, TK_RPAREN)) {
                do {
                    if (n->as.call.arg_count >= FIG_MAX_ARGS) {
                        p->had_error = 1;
                        snprintf(p->error_msg, sizeof(p->error_msg),
                                 "line %d: too many arguments (limit %d)",
                                 p->current.line, FIG_MAX_ARGS);
                        fig_error_report(p->source, p->filename,
                                         p->current.line, p->current.col,
                                         "too many arguments (limit %d)", FIG_MAX_ARGS);
                        break;
                    }
                    /* 17.3.2: trailing comma in arguments */
                    if (check(p, TK_RPAREN)) {
                        p->had_error = 1;
                        fig_error_report(p->source, p->filename,
                            p->current.line, p->current.col,
                            "trailing comma not allowed in arguments");
                        break;
                    }
                    if (n->as.call.arg_count >= capacity) {
                        capacity *= 2;
                        n->as.call.args = fig_realloc(n->as.call.args,
                                          sizeof(FigNode*) * capacity);
                    }
                    if (match(p, TK_DOTDOTDOT)) {
                        int sline = p->previous.line;
                        int scol = p->previous.col;
                        FigNode *sp = new_node(NODE_SPREAD, sline, scol);
                        sp->as.spread.operand = parse_expression(p);
                        n->as.call.args[n->as.call.arg_count++] = sp;
                    } else {
                        n->as.call.args[n->as.call.arg_count++] = parse_expression(p);
                    }
                } while (match(p, TK_COMMA));
            }
            expect(p, TK_RPAREN, "expected ')' after arguments");
            p->depth--;
            return n;
        }

        FigNode *n = new_node(NODE_IDENT, line, col);
        n->as.name = name;
        p->depth--;
        return n;
    }
    if (match(p, TK_LPAREN)) {
        FigNode *expr = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')'");
        p->depth--;
        return expr;
    }
    if (match(p, TK_LBRACKET)) {
        int line = p->previous.line;
        int col = p->previous.col;

        skip_newlines(p);

        /* Empty list [] */
        if (check(p, TK_RBRACKET)) {
            FigNode *n = new_node(NODE_LIST_LIT, line, col);
            n->as.list.elements = fig_alloc(sizeof(FigNode*) * 4);
            n->as.list.count = 0;
            parser_advance(p);
            p->depth--;
            return n;
        }

        /* Parse first expression (could be list element or comprehension expr) */
        FigNode *first = NULL;
        if (match(p, TK_DOTDOTDOT)) {
            int sline = p->previous.line;
            int scol = p->previous.col;
            FigNode *sp = new_node(NODE_SPREAD, sline, scol);
            sp->as.spread.operand = parse_expression(p);
            first = sp;
        } else {
            first = parse_expression(p);
        }

        skip_newlines(p);

        /* List comprehension: [expr | var in iterable] or [expr | var in iterable | cond] */
        if (check(p, TK_PIPE)) {
            parser_advance(p);
            skip_newlines(p);
            FigNode *comp = new_node(NODE_LIST_COMP, line, col);
            comp->as.list_comp.expr = first;

            /* var name */
            expect(p, TK_IDENT, "expected variable name in list comprehension");
            comp->as.list_comp.var_name = fig_token_text(&p->previous);

            expect(p, TK_IN, "expected 'in' in list comprehension");

            comp->as.list_comp.iterable = parse_expression(p);
            comp->as.list_comp.condition = NULL;

            skip_newlines(p);

            /* Optional filter: | condition */
            if (check(p, TK_PIPE)) {
                parser_advance(p);
                skip_newlines(p);
                comp->as.list_comp.condition = parse_expression(p);
                skip_newlines(p);
            }

            expect(p, TK_RBRACKET, "expected ']' after list comprehension");
            p->depth--;
            return comp;
        }

        /* Normal list literal — continue parsing remaining elements */
        FigNode *n = new_node(NODE_LIST_LIT, line, col);
        int capacity = 4;
        n->as.list.elements = fig_alloc(sizeof(FigNode*) * capacity);
        n->as.list.count = 0;
        n->as.list.elements[n->as.list.count++] = first;

        while (match(p, TK_COMMA)) {
            skip_newlines(p);
            /* trailing comma check */
            if (check(p, TK_RBRACKET)) {
                p->had_error = 1;
                fig_error_report(p->source, p->filename,
                    p->current.line, p->current.col,
                    "trailing comma not allowed in list");
                break;
            }
            if (n->as.list.count >= FIG_MAX_CHILDREN) {
                p->had_error = 1;
                snprintf(p->error_msg, sizeof(p->error_msg),
                         "line %d: too many list elements (limit %d)",
                         p->current.line, FIG_MAX_CHILDREN);
                fig_error_report(p->source, p->filename,
                                 p->current.line, p->current.col,
                                 "too many list elements (limit %d)", FIG_MAX_CHILDREN);
                break;
            }
            if (n->as.list.count >= capacity) {
                capacity *= 2;
                n->as.list.elements = fig_realloc(n->as.list.elements,
                                      sizeof(FigNode*) * capacity);
            }
            if (match(p, TK_DOTDOTDOT)) {
                int sline = p->previous.line;
                int scol = p->previous.col;
                FigNode *sp = new_node(NODE_SPREAD, sline, scol);
                sp->as.spread.operand = parse_expression(p);
                n->as.list.elements[n->as.list.count++] = sp;
            } else {
                n->as.list.elements[n->as.list.count++] = parse_expression(p);
            }
            skip_newlines(p);
        }
        skip_newlines(p);
        expect(p, TK_RBRACKET, "expected ']' after list elements");
        p->depth--;
        return n;
    }
    if (match(p, TK_LBRACE)) {
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *n = new_node(NODE_OBJECT_LIT, line, col);
        int capacity = 4;
        n->as.object.keys = fig_alloc(sizeof(char*) * capacity);
        n->as.object.values = fig_alloc(sizeof(FigNode*) * capacity);
        n->as.object.count = 0;

        skip_newlines(p);
        if (!check(p, TK_RBRACE)) {
            do {
                skip_newlines(p);
                /* 17.3.5: trailing comma in object literal */
                if (check(p, TK_RBRACE)) {
                    p->had_error = 1;
                    fig_error_report(p->source, p->filename,
                        p->current.line, p->current.col,
                        "trailing comma not allowed in object");
                    break;
                }
                if (n->as.object.count >= FIG_MAX_CHILDREN) {
                    p->had_error = 1;
                    fig_error_report(p->source, p->filename,
                                     p->current.line, p->current.col,
                                     "too many object properties (limit %d)", FIG_MAX_CHILDREN);
                    break;
                }
                /* Spread: ...expr */
                if (match(p, TK_DOTDOTDOT)) {
                    int sline = p->previous.line;
                    int scol = p->previous.col;
                    FigNode *sp = new_node(NODE_SPREAD, sline, scol);
                    sp->as.spread.operand = parse_expression(p);
                    if (n->as.object.count >= capacity) {
                        capacity *= 2;
                        n->as.object.keys = fig_realloc(n->as.object.keys,
                                            sizeof(char*) * capacity);
                        n->as.object.values = fig_realloc(n->as.object.values,
                                              sizeof(FigNode*) * capacity);
                    }
                    n->as.object.keys[n->as.object.count] = NULL;
                    n->as.object.values[n->as.object.count] = sp;
                    n->as.object.count++;
                    skip_newlines(p);
                    continue;
                }
                /* Key: identifier or string */
                char *key = NULL;
                if (match(p, TK_IDENT)) {
                    key = fig_token_text(&p->previous);
                } else if (match(p, TK_STRING)) {
                    key = fig_str_unescape(p->previous.start, p->previous.length);
                } else {
                    p->had_error = 1;
                    fig_error_report(p->source, p->filename,
                                     p->current.line, p->current.col,
                                     "expected property name");
                    break;
                }
                expect(p, TK_COLON, "expected ':' after property name");
                FigNode *val = parse_expression(p);
                if (n->as.object.count >= capacity) {
                    capacity *= 2;
                    n->as.object.keys = fig_realloc(n->as.object.keys,
                                        sizeof(char*) * capacity);
                    n->as.object.values = fig_realloc(n->as.object.values,
                                          sizeof(FigNode*) * capacity);
                }
                n->as.object.keys[n->as.object.count] = key;
                n->as.object.values[n->as.object.count] = val;
                n->as.object.count++;
                skip_newlines(p);
            } while (match(p, TK_COMMA));
        }
        skip_newlines(p);
        expect(p, TK_RBRACE, "expected '}' after object properties");
        p->depth--;
        return n;
    }

    p->panic_mode = 1;
    p->had_error = 1;
    snprintf(p->error_msg, sizeof(p->error_msg),
             "line %d: unexpected token", p->current.line);
    fig_error_report(p->source, p->filename,
                     p->current.line, p->current.col, "unexpected token");
    p->depth--;
    return new_node(NODE_NULL_LIT, p->current.line, p->current.col);
}

static FigNode *parse_postfix(FigParser *p) {
    FigNode *node = parse_primary(p);
    while (check(p, TK_LBRACKET) || check(p, TK_DOT)) {
        if (match(p, TK_LBRACKET)) {
            int line = p->previous.line;
            int col = p->previous.col;
            /* Detect slice: [start:stop:step] */
            if (check(p, TK_COLON)) {
                /* [:...] — start is NULL */
                parser_advance(p);  /* consume ':' */
                FigNode *stop = NULL;
                FigNode *step = NULL;
                if (!check(p, TK_RBRACKET) && !check(p, TK_COLON)) {
                    stop = parse_expression(p);
                }
                if (match(p, TK_COLON)) {
                    if (!check(p, TK_RBRACKET)) {
                        step = parse_expression(p);
                    }
                }
                expect(p, TK_RBRACKET, "expected ']' after slice");
                FigNode *n = new_node(NODE_SLICE, line, col);
                n->as.slice.object = node;
                n->as.slice.start = NULL;
                n->as.slice.stop = stop;
                n->as.slice.step = step;
                node = n;
            } else {
                FigNode *first = parse_expression(p);
                if (check(p, TK_COLON)) {
                    /* [start:...] — slice with start */
                    parser_advance(p);  /* consume ':' */
                    FigNode *stop = NULL;
                    FigNode *step = NULL;
                    if (!check(p, TK_RBRACKET) && !check(p, TK_COLON)) {
                        stop = parse_expression(p);
                    }
                    if (match(p, TK_COLON)) {
                        if (!check(p, TK_RBRACKET)) {
                            step = parse_expression(p);
                        }
                    }
                    expect(p, TK_RBRACKET, "expected ']' after slice");
                    FigNode *n = new_node(NODE_SLICE, line, col);
                    n->as.slice.object = node;
                    n->as.slice.start = first;
                    n->as.slice.stop = stop;
                    n->as.slice.step = step;
                    node = n;
                } else {
                    /* Normal index: [expr] */
                    expect(p, TK_RBRACKET, "expected ']' after index");
                    FigNode *n = new_node(NODE_INDEX, line, col);
                    n->as.index.object = node;
                    n->as.index.index = first;
                    node = n;
                }
            }
        } else if (match(p, TK_DOT)) {
            int line = p->previous.line;
            int col = p->previous.col;
            expect(p, TK_IDENT, "expected property name after '.'");
            char *prop_name = fig_token_text(&p->previous);
            if (check(p, TK_LPAREN)) {
                /* Method call: expr.name(args...) */
                parser_advance(p);  /* consume ( */
                FigNode *n = new_node(NODE_METHOD_CALL, line, col);
                n->as.method_call.object = node;
                n->as.method_call.name = prop_name;
                int capacity = 4;
                n->as.method_call.args = fig_alloc(sizeof(FigNode*) * capacity);
                n->as.method_call.arg_count = 0;
                if (!check(p, TK_RPAREN)) {
                    do {
                        /* 17.3.2: trailing comma in method arguments */
                        if (check(p, TK_RPAREN)) {
                            p->had_error = 1;
                            fig_error_report(p->source, p->filename,
                                p->current.line, p->current.col,
                                "trailing comma not allowed in arguments");
                            break;
                        }
                        if (n->as.method_call.arg_count >= capacity) {
                            capacity *= 2;
                            n->as.method_call.args = fig_realloc(
                                n->as.method_call.args,
                                sizeof(FigNode*) * capacity);
                        }
                        if (match(p, TK_DOTDOTDOT)) {
                            int sline = p->previous.line;
                            int scol = p->previous.col;
                            FigNode *sp = new_node(NODE_SPREAD, sline, scol);
                            sp->as.spread.operand = parse_expression(p);
                            n->as.method_call.args[n->as.method_call.arg_count++] = sp;
                        } else {
                            n->as.method_call.args[n->as.method_call.arg_count++] =
                                parse_expression(p);
                        }
                    } while (match(p, TK_COMMA));
                }
                expect(p, TK_RPAREN, "expected ')' after method arguments");
                node = n;
            } else {
                FigNode *n = new_node(NODE_DOT_ACCESS, line, col);
                n->as.dot.object = node;
                n->as.dot.name = prop_name;
                node = n;
            }
        }
    }
    /* Postfix ++/-- on any lvalue (ident, dot, index) */
    if (check(p, TK_PLUSPLUS) || check(p, TK_MINUSMINUS)) {
        parser_advance(p);
        FigTokenType op = p->previous.type;
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *n = new_node(NODE_INCDEC, line, col);
        n->as.incdec.target = node;
        n->as.incdec.op = op;
        return n;
    }
    return node;
}

static FigNode *parse_unary(FigParser *p) {
    if (match(p, TK_AWAIT)) {
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *expr = parse_unary(p);
        FigNode *n = new_node(NODE_AWAIT, line, col);
        n->as.await_expr.expr = expr;
        return n;
    }
    if (match(p, TK_SPAWN)) {
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *expr;
        if (check(p, TK_LBRACE)) {
            /* spawn { block } — anonymous async block */
            parser_advance(p);
            expr = parse_block(p);
        } else {
            expr = parse_unary(p);
        }
        FigNode *n = new_node(NODE_SPAWN, line, col);
        n->as.await_expr.expr = expr;
        return n;
    }
    if (match(p, TK_MINUS) || match(p, TK_PLUS) || match(p, TK_NOT)) {
        FigTokenType op = p->previous.type;
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *operand = parse_unary(p);
        FigNode *n = new_node(NODE_UNARY, line, col);
        n->as.unary.op = op;
        n->as.unary.operand = operand;
        return n;
    }
    /* Prefix ++/-- on lvalue */
    if (match(p, TK_PLUSPLUS) || match(p, TK_MINUSMINUS)) {
        FigTokenType op = p->previous.type;
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *target = parse_postfix(p);
        FigNode *n = new_node(NODE_INCDEC, line, col);
        n->as.incdec.target = target;
        n->as.incdec.op = op;
        return n;
    }
    return parse_postfix(p);
}

static FigNode *parse_factor(FigParser *p) {
    FigNode *left = parse_unary(p);
    while (check(p, TK_STAR) || check(p, TK_SLASH) || check(p, TK_PERCENT)) {
        parser_advance(p);
        FigTokenType op = p->previous.type;
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *right = parse_unary(p);
        FigNode *n = new_node(NODE_BINARY, line, col);
        n->as.binary.left = left;
        n->as.binary.right = right;
        n->as.binary.op = op;
        left = n;
    }
    return left;
}

static FigNode *parse_term(FigParser *p) {
    FigNode *left = parse_factor(p);
    while (check(p, TK_PLUS) || check(p, TK_MINUS)) {
        parser_advance(p);
        FigTokenType op = p->previous.type;
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *right = parse_factor(p);
        FigNode *n = new_node(NODE_BINARY, line, col);
        n->as.binary.left = left;
        n->as.binary.right = right;
        n->as.binary.op = op;
        left = n;
    }
    return left;
}

static FigNode *parse_comparison(FigParser *p) {
    FigNode *left = parse_term(p);
    while (check(p, TK_EQEQ) || check(p, TK_NEQ) ||
           check(p, TK_GT) || check(p, TK_LT) ||
           check(p, TK_GE) || check(p, TK_LE)) {
        parser_advance(p);
        FigTokenType op = p->previous.type;
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *right = parse_term(p);
        FigNode *n = new_node(NODE_BINARY, line, col);
        n->as.binary.left = left;
        n->as.binary.right = right;
        n->as.binary.op = op;
        left = n;
    }
    return left;
}

static FigNode *parse_logical_and(FigParser *p) {
    FigNode *left = parse_comparison(p);
    while (check(p, TK_AND)) {
        parser_advance(p);
        FigTokenType op = p->previous.type;
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *right = parse_comparison(p);
        FigNode *n = new_node(NODE_BINARY, line, col);
        n->as.binary.left = left;
        n->as.binary.right = right;
        n->as.binary.op = op;
        left = n;
    }
    return left;
}

static FigNode *parse_logical_or(FigParser *p) {
    FigNode *left = parse_logical_and(p);
    while (check(p, TK_OR)) {
        parser_advance(p);
        FigTokenType op = p->previous.type;
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *right = parse_logical_and(p);
        FigNode *n = new_node(NODE_BINARY, line, col);
        n->as.binary.left = left;
        n->as.binary.right = right;
        n->as.binary.op = op;
        left = n;
    }
    return left;
}

/*
** parse_try — handles all try variants:
**   try <expr> onerror(e) { ... }
**   try { ... } onerror(e) { ... }
**   try { ... } onerror { ... }
**   try? <expr>
*/
static FigNode *parse_try(FigParser *p) {
    int line = p->previous.line;  /* line of 'try' */
    int col = p->previous.col;

    /* try? — fast try (silent suppression) */
    if (match(p, TK_QUESTION)) {
        FigNode *body = parse_logical_or(p);
        FigNode *n = new_node(NODE_TRY_ONERROR, line, col);
        n->as.try_stmt.body = body;
        n->as.try_stmt.handler = NULL;
        n->as.try_stmt.error_var = NULL;
        n->as.try_stmt.is_fast = 1;
        return n;
    }

    /* try { block } or try <expr> */
    FigNode *body;
    if (check(p, TK_LBRACE)) {
        parser_advance(p);  /* consume '{' */
        body = parse_block(p);
    } else {
        body = parse_expression(p);
    }

    /* Expect 'onerror' */
    skip_newlines(p);
    expect(p, TK_ONERROR, "expected 'onerror' after try body");

    /* Optional error variable: onerror(e) or onerror */
    char *error_var = NULL;
    if (match(p, TK_LPAREN)) {
        expect(p, TK_IDENT, "expected error variable name");
        error_var = fig_token_text(&p->previous);
        expect(p, TK_RPAREN, "expected ')' after error variable");
    }

    skip_newlines(p);
    expect(p, TK_LBRACE, "expected '{' after onerror");
    FigNode *handler = parse_block(p);

    FigNode *n = new_node(NODE_TRY_ONERROR, line, col);
    n->as.try_stmt.body = body;
    n->as.try_stmt.handler = handler;
    n->as.try_stmt.error_var = error_var;
    n->as.try_stmt.is_fast = 0;
    return n;
}

static FigNode *parse_expression(FigParser *p) {
    /* match as expression: let x = match ... */
    if (match(p, TK_MATCH)) {
        return parse_match(p);
    }
    /* try as expression: let x = try { ... } onerror { return v } */
    FigNode *node;
    if (match(p, TK_TRY)) {
        node = parse_try(p);
    } else {
        node = parse_logical_or(p);
    }
    /* Null coalescing: expr ?? fallback */
    while (check(p, TK_QUESTION_QUESTION)) {
        parser_advance(p);
        int qline = p->previous.line;
        int qcol = p->previous.col;
        FigNode *right = parse_logical_or(p);
        FigNode *c = new_node(NODE_COALESCE, qline, qcol);
        c->as.coalesce.left = node;
        c->as.coalesce.right = right;
        node = c;
    }
    if (check(p, TK_QUESTION)) {
        parser_advance(p);  /* consume '?' */
        int qline = p->previous.line;
        int qcol = p->previous.col;
        FigNode *then_expr = parse_expression(p);  /* right-associative */
        expect(p, TK_COLON, "expected ':' in ternary expression");
        FigNode *else_expr = parse_expression(p);   /* right-associative */
        FigNode *n = new_node(NODE_TERNARY, qline, qcol);
        n->as.ternary.condition = node;
        n->as.ternary.then_expr = then_expr;
        n->as.ternary.else_expr = else_expr;
        return n;
    }
    return node;
}

/* --- Statement parsing --- */

/* Forward declaration for recursive patterns */
static FigNode *parse_destr_pattern(FigParser *p);

static FigNode *parse_destr_list(FigParser *p) {
    int line = p->previous.line;  /* line of '[' */
    int col = p->previous.col;
    FigNode **elements = NULL;
    int count = 0;
    int cap = 0;
    char *rest_name = NULL;

    while (!check(p, TK_RBRACKET) && !check(p, TK_EOF)) {
        if (match(p, TK_DOTDOTDOT)) {
            /* rest element: ...name */
            expect(p, TK_IDENT, "expected identifier after '...'");
            rest_name = fig_token_text(&p->previous);
            break;
        }
        FigNode *elem = parse_destr_pattern(p);
        if (count >= cap) {
            cap = cap ? cap * 2 : 4;
            elements = fig_realloc(elements, sizeof(FigNode *) * cap);
        }
        elements[count++] = elem;
        if (!check(p, TK_RBRACKET)) {
            expect(p, TK_COMMA, "expected ',' or ']' in list pattern");
        }
    }
    expect(p, TK_RBRACKET, "expected ']' after list pattern");

    FigNode *n = new_node(NODE_DESTR_LIST, line, col);
    n->as.destr_list.elements = elements;
    n->as.destr_list.count = count;
    n->as.destr_list.rest_name = rest_name;
    return n;
}

static FigNode *parse_destr_obj(FigParser *p) {
    int line = p->previous.line;  /* line of '{' */
    int col = p->previous.col;
    char **keys = NULL;
    FigNode **patterns = NULL;
    int count = 0;
    int cap = 0;
    char *rest_name = NULL;

    while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
        if (match(p, TK_DOTDOTDOT)) {
            /* rest element: ...name */
            expect(p, TK_IDENT, "expected identifier after '...'");
            rest_name = fig_token_text(&p->previous);
            break;
        }
        expect(p, TK_IDENT, "expected property name in object pattern");
        char *key = fig_token_text(&p->previous);

        FigNode *pat;
        if (match(p, TK_COLON)) {
            /* key: pattern */
            pat = parse_destr_pattern(p);
        } else {
            /* shorthand: {name} => key="name", pattern=NODE_IDENT("name") */
            pat = new_node(NODE_IDENT, p->previous.line, p->previous.col);
            pat->as.name = fig_strdup(key);
        }

        if (count >= cap) {
            cap = cap ? cap * 2 : 4;
            keys = fig_realloc(keys, sizeof(char *) * cap);
            patterns = fig_realloc(patterns, sizeof(FigNode *) * cap);
        }
        keys[count] = key;
        patterns[count] = pat;
        count++;

        if (!check(p, TK_RBRACE)) {
            expect(p, TK_COMMA, "expected ',' or '}' in object pattern");
        }
    }
    expect(p, TK_RBRACE, "expected '}' after object pattern");

    FigNode *n = new_node(NODE_DESTR_OBJ, line, col);
    n->as.destr_obj.keys = keys;
    n->as.destr_obj.patterns = patterns;
    n->as.destr_obj.count = count;
    n->as.destr_obj.rest_name = rest_name;
    return n;
}

static FigNode *parse_destr_pattern(FigParser *p) {
    if (match(p, TK_LBRACKET)) {
        return parse_destr_list(p);
    }
    if (match(p, TK_LBRACE)) {
        return parse_destr_obj(p);
    }
    expect(p, TK_IDENT, "expected identifier, '[' or '{' in pattern");
    FigNode *n = new_node(NODE_IDENT, p->previous.line, p->previous.col);
    n->as.name = fig_token_text(&p->previous);
    return n;
}

static FigNode *parse_let(FigParser *p) {
    int line = p->previous.line;  /* line of 'let' */
    int col = p->previous.col;

    /* Destructuring: let [a, b] = expr  or  let {x, y} = expr */
    if (check(p, TK_LBRACKET) || check(p, TK_LBRACE)) {
        FigNode *pattern = parse_destr_pattern(p);
        expect(p, TK_EQ, "expected '=' after destructuring pattern");
        FigNode *init = parse_expression(p);
        FigNode *n = new_node(NODE_LET_DESTRUCTURE, line, col);
        n->as.destr_let.pattern = pattern;
        n->as.destr_let.init = init;
        return n;
    }

    char *doc = p->pending_doc;
    p->pending_doc = NULL;
    p->pending_doc_len = 0;

    expect(p, TK_IDENT, "expected variable name after 'let'");
    char *name = fig_token_text(&p->previous);
    int name_col = p->previous.col;

    FigNode *init = NULL;
    if (match(p, TK_EQ)) {
        init = parse_expression(p);
    }

    FigNode *n = new_node(NODE_LET, line, col);
    n->as.let.name = name;
    n->as.let.name_col = name_col;
    n->as.let.init = init;
    n->as.let.docstring = doc;
    return n;
}

static FigNode *parse_for(FigParser *p) {
    int line = p->previous.line;  /* line of 'for' */
    int col = p->previous.col;

    /* for-in: for ident in expr { body } */
    /* for-in: for ident1, ident2 in expr { body } */
    if (check(p, TK_IDENT)) {
        FigToken ident_tk = p->current;
        parser_advance(p);  /* consume ident */
        char *var_name2 = NULL;
        if (match(p, TK_COMMA)) {
            /* Two-variable for-in: for i, val in ... */
            if (!check(p, TK_IDENT)) {
                p->had_error = 1;
                fig_error_report(p->source, p->filename,
                                 p->current.line, p->current.col,
                                 "expected identifier after ','");
                return new_node(NODE_NULL_LIT, line, col);
            }
            var_name2 = fig_token_text(&p->current);
            parser_advance(p);  /* consume second ident */
        }
        if (check(p, TK_IN)) {
            parser_advance(p);  /* consume 'in' */
            char *var_name = fig_token_text(&ident_tk);
            FigNode *iterable = parse_expression(p);
            skip_newlines(p);
            expect(p, TK_LBRACE, "expected '{' after for-in expression");
            FigNode *body = parse_block(p);
            FigNode *n = new_node(NODE_FOR_IN, line, col);
            n->as.for_in_stmt.var_name = var_name;
            n->as.for_in_stmt.var_name2 = var_name2;
            n->as.for_in_stmt.iterable = iterable;
            n->as.for_in_stmt.body = body;
            return n;
        }
        if (var_name2) fig_free(var_name2);
        /* Not for-in, must be for(; so the ident was consumed wrong.
           We can't put it back easily, so this means syntax like
           for(ident ...) which isn't valid anyway. Report error. */
        p->had_error = 1;
        fig_error_report(p->source, p->filename,
                         p->current.line, p->current.col,
                         "expected 'in' or '(' after 'for'");
        return new_node(NODE_NULL_LIT, line, col);
    }

    expect(p, TK_LPAREN, "expected '(' after 'for'");

    /* 17.2.2: detect parenthesized for-in: for (x in ...) */
    if (check(p, TK_IDENT)) {
        /* Save state to peek ahead */
        FigToken saved = p->current;
        const char *saved_pos = p->lexer.current;
        int saved_line = p->lexer.line;
        const char *saved_ls = p->lexer.line_start;
        parser_advance(p);
        /* Check for comma (two-var) or 'in' keyword */
        int is_for_in = check(p, TK_IN);
        if (!is_for_in && check(p, TK_COMMA)) {
            parser_advance(p);
            if (check(p, TK_IDENT)) {
                parser_advance(p);
                is_for_in = check(p, TK_IN);
            }
        }
        if (is_for_in) {
            p->had_error = 1;
            fig_error_report(p->source, p->filename,
                line, 0,
                "for-in loops don't use parentheses: "
                "'for x in expr { }'");
            return new_node(NODE_NULL_LIT, line, col);
        }
        /* Restore state — it's a classic for */
        p->current = saved;
        p->lexer.current = saved_pos;
        p->lexer.line = saved_line;
        p->lexer.line_start = saved_ls;
    }

    /* Init clause */
    FigNode *init = NULL;
    if (!check(p, TK_SEMICOLON)) {
        init = parse_statement(p);
    }
    expect(p, TK_SEMICOLON, "expected ';' after for initializer");

    /* Condition clause */
    FigNode *condition = NULL;
    if (!check(p, TK_SEMICOLON)) {
        condition = parse_expression(p);
    }
    expect(p, TK_SEMICOLON, "expected ';' after for condition");

    /* Update clause */
    FigNode *update = NULL;
    if (!check(p, TK_RPAREN)) {
        update = parse_statement(p);
    }
    expect(p, TK_RPAREN, "expected ')' after for clauses");

    skip_newlines(p);
    expect(p, TK_LBRACE, "expected '{' after for header");
    FigNode *body = parse_block(p);

    FigNode *n = new_node(NODE_FOR, line, col);
    n->as.for_stmt.init = init;
    n->as.for_stmt.condition = condition;
    n->as.for_stmt.update = update;
    n->as.for_stmt.body = body;
    return n;
}

/* ---- match expression/statement ---- */
static FigNode *parse_match(FigParser *p) {
    int line = p->previous.line;
    int col = p->previous.col;
    FigNode *subject = parse_expression(p);
    skip_newlines(p);
    expect(p, TK_LBRACE, "expected '{' after match expression");

    int capacity = 4;
    int arm_count = 0;
    /* allocate arms array */
    struct {
        FigNode **patterns;
        int pattern_count;
        int is_wildcard;
        FigNode *body;
    } *arms = fig_alloc(sizeof(*arms) * capacity);

    while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
        skip_newlines(p);
        if (check(p, TK_RBRACE)) break;

        /* Recover from errors inside match arms — without this check
           the loop can spin forever on an unconsumed token. */
        if (p->panic_mode) {
            synchronize(p);
            skip_newlines(p);
            continue;
        }

        if (arm_count >= capacity) {
            capacity *= 2;
            arms = fig_realloc(arms, sizeof(*arms) * capacity);
        }

        /* 17.2.4: detect 'case' keyword from other languages */
        if (check(p, TK_IDENT) && p->current.length == 4 &&
            memcmp(p->current.start, "case", 4) == 0) {
            p->had_error = 1;
            fig_error_report(p->source, p->filename,
                p->current.line, p->current.col,
                "match uses 'pattern => body', not 'case'");
            fig_free(arms);
            return new_node(NODE_NULL_LIT, line, col);
        }

        /* Check for wildcard _ */
        if (check(p, TK_IDENT) && p->current.length == 1 &&
            p->current.start[0] == '_') {
            parser_advance(p);  /* consume _ */
            arms[arm_count].patterns = NULL;
            arms[arm_count].pattern_count = 0;
            arms[arm_count].is_wildcard = 1;
        } else {
            /* Parse comma-separated patterns */
            int pcap = 4;
            int pcount = 0;
            FigNode **pats = fig_alloc(sizeof(FigNode*) * pcap);
            do {
                if (pcount >= pcap) {
                    pcap *= 2;
                    pats = fig_realloc(pats, sizeof(FigNode*) * pcap);
                }
                skip_newlines(p);
                pats[pcount++] = parse_expression(p);
            } while (match(p, TK_COMMA));
            arms[arm_count].patterns = pats;
            arms[arm_count].pattern_count = pcount;
            arms[arm_count].is_wildcard = 0;
        }

        expect(p, TK_ARROW, "expected '=>' after match pattern");
        if (p->panic_mode) {
            synchronize(p);
            skip_newlines(p);
            continue;
        }
        skip_newlines(p);

        /* Body: block { ... } or inline expression */
        if (check(p, TK_LBRACE)) {
            parser_advance(p);
            arms[arm_count].body = parse_block(p);
        } else {
            arms[arm_count].body = parse_expression(p);
        }

        arm_count++;
        skip_newlines(p);
    }
    expect(p, TK_RBRACE, "expected '}' after match body");

    FigNode *n = new_node(NODE_MATCH, line, col);
    n->as.match_stmt.subject = subject;
    n->as.match_stmt.arm_count = arm_count;
    n->as.match_stmt.arms = fig_alloc(sizeof(*n->as.match_stmt.arms) * arm_count);
    for (int i = 0; i < arm_count; i++) {
        n->as.match_stmt.arms[i].patterns = arms[i].patterns;
        n->as.match_stmt.arms[i].pattern_count = arms[i].pattern_count;
        n->as.match_stmt.arms[i].is_wildcard = arms[i].is_wildcard;
        n->as.match_stmt.arms[i].body = arms[i].body;
    }
    fig_free(arms);
    return n;
}

static FigNode *parse_struct(FigParser *p) {
    int line = p->previous.line;
    int col = p->previous.col;
    expect(p, TK_IDENT, "expected struct name after 'struct'");
    char *name = fig_token_text(&p->previous);
    skip_newlines(p);
    expect(p, TK_LBRACE, "expected '{' after struct name");

    int field_cap = 4, field_count = 0;
    char **field_names = fig_alloc(sizeof(char*) * field_cap);
    FigNode **field_defaults = fig_alloc(sizeof(FigNode*) * field_cap);

    int method_cap = 4, method_count = 0;
    FigNode **methods = fig_alloc(sizeof(FigNode*) * method_cap);

    skip_newlines(p);
    while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
        if (match(p, TK_FN)) {
            /* Method: fn name(params) { body } */
            int mline = p->previous.line;
            int mcol = p->previous.col;
            char *doc = p->pending_doc;
            p->pending_doc = NULL;
            p->pending_doc_len = 0;
            expect(p, TK_IDENT, "expected method name after 'fn'");
            char *mname = fig_token_text(&p->previous);
            expect(p, TK_LPAREN, "expected '(' after method name");
            char **params; FigNode **defaults; int *optional; int has_rest = 0;
            int param_count = parse_fn_params(p, &params, &defaults, &optional, &has_rest);
            skip_newlines(p);
            expect(p, TK_LBRACE, "expected '{' after method parameters");
            FigNode *body = parse_block(p);
            FigNode *fn = new_node(NODE_FN_DECL, mline, mcol);
            fn->as.fn.name = mname;
            fn->as.fn.params = params;
            fn->as.fn.defaults = defaults;
            fn->as.fn.optional = optional;
            fn->as.fn.param_count = param_count;
            fn->as.fn.has_rest = has_rest;
            fn->as.fn.body = body;
            fn->as.fn.docstring = doc;
            if (method_count >= method_cap) {
                method_cap *= 2;
                methods = fig_realloc(methods, sizeof(FigNode*) * method_cap);
            }
            methods[method_count++] = fn;
        } else if (match(p, TK_IDENT)) {
            /* Field: name [ = expr ] */
            char *fname = fig_token_text(&p->previous);
            FigNode *def_val = NULL;
            if (match(p, TK_EQ)) {
                def_val = parse_expression(p);
            }
            if (field_count >= field_cap) {
                field_cap *= 2;
                field_names = fig_realloc(field_names, sizeof(char*) * field_cap);
                field_defaults = fig_realloc(field_defaults, sizeof(FigNode*) * field_cap);
            }
            field_names[field_count] = fname;
            field_defaults[field_count] = def_val;
            field_count++;
        } else {
            p->had_error = 1;
            fig_error_report(p->source, p->filename,
                             p->current.line, p->current.col,
                             "expected field or method in struct body");
            break;
        }
        skip_newlines(p);
    }
    expect(p, TK_RBRACE, "expected '}' after struct body");

    FigNode *n = new_node(NODE_STRUCT_DECL, line, col);
    n->as.struct_decl.name = name;
    n->as.struct_decl.field_count = field_count;
    n->as.struct_decl.field_names = field_names;
    n->as.struct_decl.field_defaults = field_defaults;
    n->as.struct_decl.method_count = method_count;
    n->as.struct_decl.methods = methods;
    return n;
}

static FigNode *parse_enum(FigParser *p) {
    int line = p->previous.line;
    int col = p->previous.col;
    expect(p, TK_IDENT, "expected enum name after 'enum'");
    char *name = fig_token_text(&p->previous);
    skip_newlines(p);
    expect(p, TK_LBRACE, "expected '{' after enum name");

    int cap = 8, count = 0;
    char **names = fig_alloc(sizeof(char*) * cap);
    FigNode **values = fig_alloc(sizeof(FigNode*) * cap);

    skip_newlines(p);
    while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
        skip_newlines(p);
        if (check(p, TK_RBRACE)) break;

        expect(p, TK_IDENT, "expected variant name in enum");
        char *vname = fig_token_text(&p->previous);
        FigNode *val = NULL;
        if (match(p, TK_EQ)) {
            val = parse_expression(p);
        }

        if (count >= cap) {
            cap *= 2;
            names = fig_realloc(names, sizeof(char*) * cap);
            values = fig_realloc(values, sizeof(FigNode*) * cap);
        }
        names[count] = vname;
        values[count] = val;
        count++;

        match(p, TK_COMMA);
        skip_newlines(p);
    }
    expect(p, TK_RBRACE, "expected '}' after enum body");

    FigNode *n = new_node(NODE_ENUM_DECL, line, col);
    n->as.enum_decl.name = name;
    n->as.enum_decl.variant_count = count;
    n->as.enum_decl.variant_names = names;
    n->as.enum_decl.variant_values = values;
    return n;
}

static FigNode *parse_use(FigParser *p) {
    int line = p->previous.line;
    int col = p->previous.col;

    if (match(p, TK_STRING)) {
        char *raw_path = fig_token_text(&p->previous);

        /* Check prefix: ./ or ../ → file module, otherwise → third-party */
        int is_local = (raw_path[0] == '.' && (raw_path[1] == '/' ||
                       (raw_path[1] == '.' && raw_path[2] == '/')));

        if (is_local) {
            /* File module: use "./path" */
            const char *base = raw_path;
            const char *slash = strrchr(raw_path, '/');
            if (slash) base = slash + 1;
            char *name = fig_strdup(base);

            FigNode *n = new_node(NODE_USE, line, col);
            n->as.use_stmt.name = name;
            n->as.use_stmt.path = raw_path;
            n->as.use_stmt.is_file = 1;
            n->as.use_stmt.is_third_party = 0;
            return n;
        }

        /* Third-party: use "author/package" */
        const char *slash = strchr(raw_path, '/');
        if (!slash || slash == raw_path || slash[1] == '\0') {
            p->had_error = 1;
            fig_error_report(p->source, p->filename, line, 0,
                "third-party import must be \"author/package\"");
            fig_free(raw_path);
            return new_node(NODE_USE, line, col);
        }

        /* name = part after '/', with '-' → '_' */
        char *name = fig_strdup(slash + 1);
        for (char *c = name; *c; c++) {
            if (*c == '-') *c = '_';
        }

        FigNode *n = new_node(NODE_USE, line, col);
        n->as.use_stmt.name = name;
        n->as.use_stmt.path = raw_path;
        n->as.use_stmt.is_file = 0;
        n->as.use_stmt.is_third_party = 1;
        return n;
    }

    /* Builtin module: use ident */
    expect(p, TK_IDENT, "expected module name or file path after 'use'");
    char *name = fig_token_text(&p->previous);
    FigNode *n = new_node(NODE_USE, line, col);
    n->as.use_stmt.name = name;
    n->as.use_stmt.path = NULL;
    n->as.use_stmt.is_file = 0;
    n->as.use_stmt.is_third_party = 0;
    return n;
}

static FigNode *parse_statement(FigParser *p) {
    if (match(p, TK_LET)) {
        return parse_let(p);
    }
    if (match(p, TK_STRUCT)) {
        return parse_struct(p);
    }
    if (match(p, TK_ENUM)) {
        return parse_enum(p);
    }
    if (match(p, TK_USE)) {
        return parse_use(p);
    }
    if (match(p, TK_TRY)) {
        return parse_try(p);
    }
    if (match(p, TK_THROW)) {
        int line = p->previous.line;
        int col = p->previous.col;
        expect(p, TK_LPAREN, "expected '(' after 'throw'");
        FigNode *expr = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')' after throw expression");
        FigNode *n = new_node(NODE_THROW, line, col);
        n->as.throw_stmt.expr = expr;
        return n;
    }
    if (match(p, TK_FN)) {
        int line = p->previous.line;
        int col = p->previous.col;
        /* Steal pending docstring before nested skip_newlines resets it */
        char *doc = p->pending_doc;
        p->pending_doc = NULL;
        p->pending_doc_len = 0;
        if (check(p, TK_IDENT)) {
            /* Named function declaration: fn name(params) { body } */
            parser_advance(p);
            char *name = fig_token_text(&p->previous);
            expect(p, TK_LPAREN, "expected '(' after function name");
            char **params; FigNode **defaults; int *optional; int has_rest = 0;
            int param_count = parse_fn_params(p, &params, &defaults, &optional, &has_rest);
            skip_newlines(p);
            expect(p, TK_LBRACE, "expected '{' after function parameters");
            FigNode *body = parse_block(p);
            FigNode *n = new_node(NODE_FN_DECL, line, col);
            n->as.fn.name = name;
            n->as.fn.params = params;
            n->as.fn.defaults = defaults;
            n->as.fn.optional = optional;
            n->as.fn.param_count = param_count;
            n->as.fn.has_rest = has_rest;
            n->as.fn.body = body;
            n->as.fn.docstring = doc;
            return n;
        }
        /* Anonymous fn — discard doc */
        if (doc) fig_free(doc);
        expect(p, TK_LPAREN, "expected '(' after 'fn'");
        char **params; FigNode **defaults; int *optional; int has_rest = 0;
        int param_count = parse_fn_params(p, &params, &defaults, &optional, &has_rest);
        skip_newlines(p);
        expect(p, TK_LBRACE, "expected '{' after function parameters");
        FigNode *body = parse_block(p);
        FigNode *n = new_node(NODE_FN_EXPR, line, col);
        n->as.fn.name = NULL;
        n->as.fn.params = params;
        n->as.fn.defaults = defaults;
        n->as.fn.optional = optional;
        n->as.fn.param_count = param_count;
        n->as.fn.has_rest = has_rest;
        n->as.fn.body = body;
        n->as.fn.docstring = NULL;
        return n;
    }
    if (match(p, TK_RETURN)) {
        int line = p->previous.line;
        int col = p->previous.col;
        FigNode *n = new_node(NODE_RETURN, line, col);
        /* Return value is optional — check if there's an expression on same line */
        if (check(p, TK_NEWLINE) || check(p, TK_EOF) || check(p, TK_RBRACE)) {
            n->as.return_stmt.value = NULL;
        } else {
            n->as.return_stmt.value = parse_expression(p);
        }
        return n;
    }
    if (match(p, TK_IF)) {
        return parse_if(p);
    }
    if (match(p, TK_FOR)) {
        return parse_for(p);
    }
    if (match(p, TK_MATCH)) {
        return parse_match(p);
    }
    if (match(p, TK_WHILE)) {
        int line = p->previous.line;
        int col = p->previous.col;
        expect(p, TK_LPAREN, "expected '(' after 'while'");
        FigNode *cond = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')' after while condition");
        skip_newlines(p);
        expect(p, TK_LBRACE, "expected '{' after while condition");
        FigNode *body = parse_block(p);
        FigNode *n = new_node(NODE_WHILE, line, col);
        n->as.while_stmt.condition = cond;
        n->as.while_stmt.body = body;
        return n;
    }
    if (match(p, TK_DO)) {
        int line = p->previous.line;
        int col = p->previous.col;
        skip_newlines(p);
        expect(p, TK_LBRACE, "expected '{' after 'do'");
        FigNode *body = parse_block(p);
        skip_newlines(p);
        expect(p, TK_WHILE, "expected 'while' after do block");
        expect(p, TK_LPAREN, "expected '(' after 'while'");
        FigNode *cond = parse_expression(p);
        expect(p, TK_RPAREN, "expected ')' after while condition");
        FigNode *n = new_node(NODE_DO_WHILE, line, col);
        n->as.while_stmt.condition = cond;
        n->as.while_stmt.body = body;
        return n;
    }
    if (match(p, TK_ASYNC)) {
        int line = p->previous.line;
        int col = p->previous.col;
        char *doc = p->pending_doc;
        p->pending_doc = NULL;
        p->pending_doc_len = 0;
        expect(p, TK_FN, "expected 'fn' after 'async'");
        expect(p, TK_IDENT, "expected function name after 'async fn'");
        char *name = fig_token_text(&p->previous);
        expect(p, TK_LPAREN, "expected '(' after function name");
        char **params; FigNode **defaults; int *optional; int has_rest = 0;
        int param_count = parse_fn_params(p, &params, &defaults, &optional, &has_rest);
        skip_newlines(p);
        expect(p, TK_LBRACE, "expected '{' after function parameters");
        FigNode *body = parse_block(p);
        FigNode *n = new_node(NODE_ASYNC_FN, line, col);
        n->as.fn.name = name;
        n->as.fn.params = params;
        n->as.fn.defaults = defaults;
        n->as.fn.optional = optional;
        n->as.fn.param_count = param_count;
        n->as.fn.has_rest = has_rest;
        n->as.fn.body = body;
        n->as.fn.docstring = doc;
        return n;
    }
    if (match(p, TK_SELECT)) {
        int line = p->previous.line;
        int col = p->previous.col;
        skip_newlines(p);
        expect(p, TK_LBRACE, "expected '{' after 'select'");
        skip_newlines(p);
        int cap = 4;
        int count = 0;
        char **var_names = fig_alloc(sizeof(char *) * cap);
        FigNode **exprs = fig_alloc(sizeof(FigNode *) * cap);
        while (!check(p, TK_RBRACE) && !check(p, TK_EOF)) {
            skip_newlines(p);
            /* Each branch: let name = await expr */
            expect(p, TK_LET, "expected 'let' in select branch");
            expect(p, TK_IDENT, "expected variable name in select branch");
            char *vname = fig_token_text(&p->previous);
            expect(p, TK_EQ, "expected '=' in select branch");
            expect(p, TK_AWAIT, "expected 'await' in select branch");
            FigNode *expr = parse_expression(p);
            if (count >= cap) {
                cap *= 2;
                var_names = fig_realloc(var_names, sizeof(char *) * cap);
                exprs = fig_realloc(exprs, sizeof(FigNode *) * cap);
            }
            var_names[count] = vname;
            exprs[count] = expr;
            count++;
            skip_newlines(p);
        }
        expect(p, TK_RBRACE, "expected '}' to close select");
        FigNode *n = new_node(NODE_SELECT, line, col);
        n->as.select_stmt.branch_count = count;
        n->as.select_stmt.branches = fig_alloc(sizeof(*n->as.select_stmt.branches) * count);
        for (int i = 0; i < count; i++) {
            n->as.select_stmt.branches[i].var_name = var_names[i];
            n->as.select_stmt.branches[i].expr = exprs[i];
        }
        fig_free(var_names);
        fig_free(exprs);
        return n;
    }
    if (match(p, TK_BREAK)) {
        return new_node(NODE_BREAK, p->previous.line, p->previous.col);
    }
    if (match(p, TK_CONTINUE)) {
        return new_node(NODE_CONTINUE, p->previous.line, p->previous.col);
    }

    /* 17.1: detect foreign keywords and suggest FigC equivalents */
    if (check(p, TK_IDENT)) {
        const char *s = p->current.start;
        int len = p->current.length;
        struct { const char *foreign; const char *figc; } kw_map[] = {
            {"var",      "let"},    {"const",    "let"},
            {"func",     "fn"},     {"function", "fn"},
            {"def",      "fn"},     {"class",    "struct"},
            {"switch",   "match"},  {"import",   "use"},
            {"require",  "use"},    {"foreach",  "for"},
            {NULL, NULL}
        };
        for (int i = 0; kw_map[i].foreign; i++) {
            int flen = (int)strlen(kw_map[i].foreign);
            if (len == flen && memcmp(s, kw_map[i].foreign, flen) == 0) {
                p->had_error = 1;
                fig_error_report(p->source, p->filename,
                    p->current.line, p->current.col,
                    "unknown keyword '%s', did you mean '%s'?",
                    kw_map[i].foreign, kw_map[i].figc);
                parser_advance(p);
                return new_node(NODE_NULL_LIT, p->previous.line, p->previous.col);
            }
        }
        /* 17.2.3: detect 'new Struct()' */
        if (len == 3 && memcmp(s, "new", 3) == 0) {
            p->had_error = 1;
            fig_error_report(p->source, p->filename,
                p->current.line, p->current.col,
                "FigC doesn't use 'new' — call struct directly: "
                "Struct()");
            parser_advance(p);
            return new_node(NODE_NULL_LIT, p->previous.line, p->previous.col);
        }
    }

    /* Parse expression first */
    FigNode *expr = parse_expression(p);

    /* If it's an ident followed by assignment op, convert to NODE_ASSIGN */
    if (expr->type == NODE_IDENT &&
        (check(p, TK_EQ) || check(p, TK_PLUS_EQ) || check(p, TK_MINUS_EQ) ||
         check(p, TK_STAR_EQ) || check(p, TK_SLASH_EQ) || check(p, TK_PERCENT_EQ))) {
        parser_advance(p);
        FigTokenType op = p->previous.type;
        int line = expr->line;
        int col = expr->col;
        char *name = expr->as.name;
        expr->as.name = NULL;
        fig_node_free(expr);
        FigNode *value = parse_expression(p);
        FigNode *n = new_node(NODE_ASSIGN, line, col);
        n->as.assign.name = name;
        n->as.assign.op = op;
        n->as.assign.value = value;
        return n;
    }

    /* If it's an index access followed by assignment op, convert to NODE_INDEX_ASSIGN */
    if (expr->type == NODE_INDEX &&
        (check(p, TK_EQ) || check(p, TK_PLUS_EQ) || check(p, TK_MINUS_EQ) ||
         check(p, TK_STAR_EQ) || check(p, TK_SLASH_EQ) || check(p, TK_PERCENT_EQ))) {
        parser_advance(p);
        FigTokenType op = p->previous.type;
        int line = expr->line;
        int col = expr->col;
        FigNode *value = parse_expression(p);
        FigNode *n = new_node(NODE_INDEX_ASSIGN, line, col);
        n->as.index_assign.object = expr->as.index.object;
        n->as.index_assign.index = expr->as.index.index;
        n->as.index_assign.value = value;
        n->as.index_assign.op = op;
        /* Free only the INDEX wrapper, not its children */
        expr->as.index.object = NULL;
        expr->as.index.index = NULL;
        fig_node_free(expr);
        return n;
    }

    /* If it's a dot access followed by assignment op, convert to NODE_DOT_ASSIGN */
    if (expr->type == NODE_DOT_ACCESS &&
        (check(p, TK_EQ) || check(p, TK_PLUS_EQ) || check(p, TK_MINUS_EQ) ||
         check(p, TK_STAR_EQ) || check(p, TK_SLASH_EQ) || check(p, TK_PERCENT_EQ))) {
        parser_advance(p);
        FigTokenType op = p->previous.type;
        int line = expr->line;
        int col = expr->col;
        FigNode *value = parse_expression(p);
        FigNode *n = new_node(NODE_DOT_ASSIGN, line, col);
        n->as.dot_assign.object = expr->as.dot.object;
        n->as.dot_assign.name = expr->as.dot.name;
        n->as.dot_assign.value = value;
        n->as.dot_assign.op = op;
        expr->as.dot.object = NULL;
        expr->as.dot.name = NULL;
        fig_node_free(expr);
        return n;
    }

    return expr;
}

/* --- Public API --- */

FigNode *fig_parse(const char *source, const char *filename, FigParser *parser) {
    fig_lexer_init(&parser->lexer, source);
    parser->source = source;
    parser->filename = filename;
    parser->had_error = 0;
    parser->panic_mode = 0;
    parser->depth = 0;
    parser->error_msg[0] = '\0';
    parser->pending_doc = NULL;
    parser->pending_doc_len = 0;
    parser_advance(parser);

    FigNode *prog = new_node(NODE_PROGRAM, 1, 1);
    int capacity = 64;
    prog->as.program.stmts = fig_alloc(sizeof(FigNode*) * capacity);
    prog->as.program.count = 0;
    prog->as.program.capacity = capacity;

    skip_newlines(parser);

    while (!check(parser, TK_EOF)) {
        FigNode *stmt = parse_statement(parser);

        if (parser->panic_mode) {
            synchronize(parser);
            fig_node_free(stmt);
            skip_newlines(parser);
            continue;
        }

        if (prog->as.program.count >= prog->as.program.capacity) {
            prog->as.program.capacity *= 2;
            prog->as.program.stmts = fig_realloc(prog->as.program.stmts,
                sizeof(FigNode*) * prog->as.program.capacity);
        }
        prog->as.program.stmts[prog->as.program.count++] = stmt;

        /* 17.3.1: detect unnecessary semicolons */
        if (check(parser, TK_SEMICOLON)) {
            fig_warning_report(parser->source, parser->filename,
                parser->current.line, parser->current.col,
                "unnecessary ';' — FigC uses newlines as "
                "statement separators");
            parser_advance(parser);
        }

        skip_newlines(parser);
    }

    if (parser->pending_doc) {
        fig_free(parser->pending_doc);
        parser->pending_doc = NULL;
    }

    return prog;
}

void fig_node_free(FigNode *node) {
    if (!node) return;
    switch (node->type) {
        case NODE_PROGRAM:
            for (int i = 0; i < node->as.program.count; i++) {
                fig_node_free(node->as.program.stmts[i]);
            }
            fig_free(node->as.program.stmts);
            break;
        case NODE_LET:
            fig_free(node->as.let.name);
            fig_node_free(node->as.let.init);
            if (node->as.let.docstring) fig_free(node->as.let.docstring);
            break;
        case NODE_CALL:
            fig_free(node->as.call.name);
            for (int i = 0; i < node->as.call.arg_count; i++) {
                fig_node_free(node->as.call.args[i]);
            }
            fig_free(node->as.call.args);
            break;
        case NODE_BINARY:
            fig_node_free(node->as.binary.left);
            fig_node_free(node->as.binary.right);
            break;
        case NODE_UNARY:
            fig_node_free(node->as.unary.operand);
            break;
        case NODE_STRING_LIT:
            fig_free(node->as.string_val);
            break;
        case NODE_FSTRING:
            for (int i = 0; i < node->as.fstring.part_count; i++) {
                fig_node_free(node->as.fstring.parts[i]);
            }
            fig_free(node->as.fstring.parts);
            break;
        case NODE_IDENT:
            fig_free(node->as.name);
            break;
        case NODE_ASSIGN:
            fig_free(node->as.assign.name);
            fig_node_free(node->as.assign.value);
            break;
        case NODE_INCDEC:
            fig_node_free(node->as.incdec.target);
            break;
        case NODE_INT_LIT:
        case NODE_FLOAT_LIT:
        case NODE_BOOL_LIT:
        case NODE_NULL_LIT:
            break;
        case NODE_LIST_LIT:
            for (int i = 0; i < node->as.list.count; i++) {
                fig_node_free(node->as.list.elements[i]);
            }
            fig_free(node->as.list.elements);
            break;
        case NODE_INDEX:
            fig_node_free(node->as.index.object);
            fig_node_free(node->as.index.index);
            break;
        case NODE_SLICE:
            fig_node_free(node->as.slice.object);
            fig_node_free(node->as.slice.start);
            fig_node_free(node->as.slice.stop);
            fig_node_free(node->as.slice.step);
            break;
        case NODE_LIST_COMP:
            fig_node_free(node->as.list_comp.expr);
            fig_free(node->as.list_comp.var_name);
            fig_node_free(node->as.list_comp.iterable);
            fig_node_free(node->as.list_comp.condition);
            break;
        case NODE_INDEX_ASSIGN:
            fig_node_free(node->as.index_assign.object);
            fig_node_free(node->as.index_assign.index);
            fig_node_free(node->as.index_assign.value);
            break;
        case NODE_OBJECT_LIT:
            for (int i = 0; i < node->as.object.count; i++) {
                fig_free(node->as.object.keys[i]);
                fig_node_free(node->as.object.values[i]);
            }
            fig_free(node->as.object.keys);
            fig_free(node->as.object.values);
            break;
        case NODE_DOT_ACCESS:
            fig_node_free(node->as.dot.object);
            fig_free(node->as.dot.name);
            break;
        case NODE_DOT_ASSIGN:
            fig_node_free(node->as.dot_assign.object);
            fig_free(node->as.dot_assign.name);
            fig_node_free(node->as.dot_assign.value);
            break;
        case NODE_IF:
            fig_node_free(node->as.if_stmt.condition);
            fig_node_free(node->as.if_stmt.then_block);
            for (int i = 0; i < node->as.if_stmt.elif_count; i++) {
                fig_node_free(node->as.if_stmt.elif_conditions[i]);
                fig_node_free(node->as.if_stmt.elif_blocks[i]);
            }
            fig_free(node->as.if_stmt.elif_conditions);
            fig_free(node->as.if_stmt.elif_blocks);
            fig_node_free(node->as.if_stmt.else_block);
            break;
        case NODE_BLOCK:
            for (int i = 0; i < node->as.block.count; i++) {
                fig_node_free(node->as.block.stmts[i]);
            }
            fig_free(node->as.block.stmts);
            break;
        case NODE_TERNARY:
            fig_node_free(node->as.ternary.condition);
            fig_node_free(node->as.ternary.then_expr);
            fig_node_free(node->as.ternary.else_expr);
            break;
        case NODE_WHILE:
        case NODE_DO_WHILE:
            fig_node_free(node->as.while_stmt.condition);
            fig_node_free(node->as.while_stmt.body);
            break;
        case NODE_BREAK:
        case NODE_CONTINUE:
            break;
        case NODE_FOR:
            fig_node_free(node->as.for_stmt.init);
            fig_node_free(node->as.for_stmt.condition);
            fig_node_free(node->as.for_stmt.update);
            fig_node_free(node->as.for_stmt.body);
            break;
        case NODE_FOR_IN:
            fig_free(node->as.for_in_stmt.var_name);
            if (node->as.for_in_stmt.var_name2)
                fig_free(node->as.for_in_stmt.var_name2);
            fig_node_free(node->as.for_in_stmt.iterable);
            fig_node_free(node->as.for_in_stmt.body);
            break;
        case NODE_MATCH:
            fig_node_free(node->as.match_stmt.subject);
            for (int i = 0; i < node->as.match_stmt.arm_count; i++) {
                for (int j = 0; j < node->as.match_stmt.arms[i].pattern_count; j++) {
                    fig_node_free(node->as.match_stmt.arms[i].patterns[j]);
                }
                fig_free(node->as.match_stmt.arms[i].patterns);
                fig_node_free(node->as.match_stmt.arms[i].body);
            }
            fig_free(node->as.match_stmt.arms);
            break;
        case NODE_FN_DECL:
        case NODE_FN_EXPR:
            if (node->as.fn.name) fig_free(node->as.fn.name);
            for (int i = 0; i < node->as.fn.param_count; i++) {
                fig_free(node->as.fn.params[i]);
                fig_node_free(node->as.fn.defaults[i]);
            }
            fig_free(node->as.fn.params);
            fig_free(node->as.fn.defaults);
            fig_free(node->as.fn.optional);
            fig_node_free(node->as.fn.body);
            if (node->as.fn.docstring) fig_free(node->as.fn.docstring);
            break;
        case NODE_RETURN:
            fig_node_free(node->as.return_stmt.value);
            break;
        case NODE_STRUCT_DECL:
            fig_free(node->as.struct_decl.name);
            for (int i = 0; i < node->as.struct_decl.field_count; i++) {
                fig_free(node->as.struct_decl.field_names[i]);
                fig_node_free(node->as.struct_decl.field_defaults[i]);
            }
            fig_free(node->as.struct_decl.field_names);
            fig_free(node->as.struct_decl.field_defaults);
            for (int i = 0; i < node->as.struct_decl.method_count; i++) {
                fig_node_free(node->as.struct_decl.methods[i]);
            }
            fig_free(node->as.struct_decl.methods);
            break;
        case NODE_METHOD_CALL:
            fig_node_free(node->as.method_call.object);
            fig_free(node->as.method_call.name);
            for (int i = 0; i < node->as.method_call.arg_count; i++) {
                fig_node_free(node->as.method_call.args[i]);
            }
            fig_free(node->as.method_call.args);
            break;
        case NODE_ENUM_DECL:
            fig_free(node->as.enum_decl.name);
            for (int i = 0; i < node->as.enum_decl.variant_count; i++) {
                fig_free(node->as.enum_decl.variant_names[i]);
                fig_node_free(node->as.enum_decl.variant_values[i]);
            }
            fig_free(node->as.enum_decl.variant_names);
            fig_free(node->as.enum_decl.variant_values);
            break;
        case NODE_USE:
            fig_free(node->as.use_stmt.name);
            if (node->as.use_stmt.path) fig_free(node->as.use_stmt.path);
            break;
        case NODE_ASYNC_FN:
            if (node->as.fn.name) fig_free(node->as.fn.name);
            for (int i = 0; i < node->as.fn.param_count; i++) {
                fig_free(node->as.fn.params[i]);
                fig_node_free(node->as.fn.defaults[i]);
            }
            fig_free(node->as.fn.params);
            fig_free(node->as.fn.defaults);
            fig_free(node->as.fn.optional);
            fig_node_free(node->as.fn.body);
            if (node->as.fn.docstring) fig_free(node->as.fn.docstring);
            break;
        case NODE_AWAIT:
        case NODE_SPAWN:
            fig_node_free(node->as.await_expr.expr);
            break;
        case NODE_SELECT:
            for (int i = 0; i < node->as.select_stmt.branch_count; i++) {
                fig_free(node->as.select_stmt.branches[i].var_name);
                fig_node_free(node->as.select_stmt.branches[i].expr);
            }
            fig_free(node->as.select_stmt.branches);
            break;
        case NODE_TRY_ONERROR:
            fig_node_free(node->as.try_stmt.body);
            fig_node_free(node->as.try_stmt.handler);
            if (node->as.try_stmt.error_var)
                fig_free(node->as.try_stmt.error_var);
            break;
        case NODE_COALESCE:
            fig_node_free(node->as.coalesce.left);
            fig_node_free(node->as.coalesce.right);
            break;
        case NODE_THROW:
            fig_node_free(node->as.throw_stmt.expr);
            break;
        case NODE_SPREAD:
            fig_node_free(node->as.spread.operand);
            break;
        case NODE_LET_DESTRUCTURE:
            fig_node_free(node->as.destr_let.pattern);
            fig_node_free(node->as.destr_let.init);
            break;
        case NODE_DESTR_LIST:
            for (int i = 0; i < node->as.destr_list.count; i++) {
                fig_node_free(node->as.destr_list.elements[i]);
            }
            fig_free(node->as.destr_list.elements);
            if (node->as.destr_list.rest_name)
                fig_free(node->as.destr_list.rest_name);
            break;
        case NODE_DESTR_OBJ:
            for (int i = 0; i < node->as.destr_obj.count; i++) {
                fig_free(node->as.destr_obj.keys[i]);
                fig_node_free(node->as.destr_obj.patterns[i]);
            }
            fig_free(node->as.destr_obj.keys);
            fig_free(node->as.destr_obj.patterns);
            if (node->as.destr_obj.rest_name)
                fig_free(node->as.destr_obj.rest_name);
            break;
    }
    fig_free(node);
}
