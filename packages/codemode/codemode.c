#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "codemode/pi_codemode.h"
#include "base/pi_util.h"
#include "tui/pi_fuzzy.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    TK_EOF = 0,
    TK_IDENT,
    TK_NUMBER,
    TK_STRING,
    TK_TEMPLATE,
    TK_PUNCT
} token_type_t;

typedef struct {
    token_type_t type;
    char *text;
    double number;
} token_t;

typedef struct {
    const char *input;
    size_t len;
    size_t pos;
    int line;
    char *error;
} lexer_t;

static void token_free(token_t *token) {
    free(token->text);
    token->text = NULL;
}

static void skip_space(lexer_t *lexer) {
    while (lexer->pos < lexer->len) {
        char c = lexer->input[lexer->pos];
        if (c == '\n') { lexer->line++; lexer->pos++; continue; }
        if (isspace((unsigned char)c)) { lexer->pos++; continue; }
        if (c == '/' && lexer->pos + 1 < lexer->len && lexer->input[lexer->pos + 1] == '/') {
            lexer->pos += 2;
            while (lexer->pos < lexer->len && lexer->input[lexer->pos] != '\n') lexer->pos++;
            continue;
        }
        if (c == '/' && lexer->pos + 1 < lexer->len && lexer->input[lexer->pos + 1] == '*') {
            lexer->pos += 2;
            while (lexer->pos + 1 < lexer->len &&
                   !(lexer->input[lexer->pos] == '*' && lexer->input[lexer->pos + 1] == '/')) {
                if (lexer->input[lexer->pos] == '\n') lexer->line++;
                lexer->pos++;
            }
            if (lexer->pos + 1 < lexer->len) lexer->pos += 2;
            continue;
        }
        break;
    }
}

static char *lex_string(lexer_t *lexer, char quote) {
    lexer->pos++;
    pi_buf_t buf;
    pi_buf_init(&buf);
    while (lexer->pos < lexer->len) {
        char c = lexer->input[lexer->pos++];
        if (c == quote) return pi_buf_steal(&buf);
        if (c == '\n') {
            lexer->error = pi_strdup("Unterminated string literal");
            pi_buf_free(&buf);
            return NULL;
        }
        if (c == '\\' && lexer->pos < lexer->len) {
            char e = lexer->input[lexer->pos++];
            switch (e) {
                case 'n': pi_buf_append_char(&buf, '\n'); break;
                case 't': pi_buf_append_char(&buf, '\t'); break;
                case 'r': pi_buf_append_char(&buf, '\r'); break;
                case 'b': pi_buf_append_char(&buf, '\b'); break;
                case 'f': pi_buf_append_char(&buf, '\f'); break;
                case 'v': pi_buf_append_char(&buf, '\v'); break;
                case '0': pi_buf_append_char(&buf, '\0'); break;
                case '\\': pi_buf_append_char(&buf, '\\'); break;
                case '"': pi_buf_append_char(&buf, '"'); break;
                case '\'': pi_buf_append_char(&buf, '\''); break;
                case '`': pi_buf_append_char(&buf, '`'); break;
                case 'x': {
                    if (lexer->pos + 1 < lexer->len) {
                        char hex[3] = {lexer->input[lexer->pos], lexer->input[lexer->pos + 1], '\0'};
                        pi_buf_append_char(&buf, (char)strtol(hex, NULL, 16));
                        lexer->pos += 2;
                    }
                    break;
                }
                case 'u': {
                    if (lexer->pos + 3 < lexer->len) {
                        char hex[5];
                        memcpy(hex, lexer->input + lexer->pos, 4);
                        hex[4] = '\0';
                        unsigned cp = (unsigned)strtoul(hex, NULL, 16);
                        lexer->pos += 4;
                        if (cp < 0x80) pi_buf_append_char(&buf, (char)cp);
                        else if (cp < 0x800) {
                            pi_buf_append_char(&buf, (char)(0xC0 | (cp >> 6)));
                            pi_buf_append_char(&buf, (char)(0x80 | (cp & 0x3F)));
                        } else {
                            pi_buf_append_char(&buf, (char)(0xE0 | (cp >> 12)));
                            pi_buf_append_char(&buf, (char)(0x80 | ((cp >> 6) & 0x3F)));
                            pi_buf_append_char(&buf, (char)(0x80 | (cp & 0x3F)));
                        }
                    }
                    break;
                }
                default: pi_buf_append_char(&buf, e); break;
            }
        } else {
            pi_buf_append_char(&buf, c);
        }
    }
    lexer->error = pi_strdup("Unterminated string literal");
    pi_buf_free(&buf);
    return NULL;
}

static char *lex_template(lexer_t *lexer) {
    lexer->pos++;
    pi_buf_t buf;
    pi_buf_init(&buf);
    int depth = 0;
    while (lexer->pos < lexer->len) {
        char c = lexer->input[lexer->pos];
        if (c == '\\' && lexer->pos + 1 < lexer->len) {
            char e = lexer->input[lexer->pos + 1];
            lexer->pos += 2;
            if (e == 'n') pi_buf_append_char(&buf, '\n');
            else if (e == 't') pi_buf_append_char(&buf, '\t');
            else if (e == '`') pi_buf_append_char(&buf, '`');
            else if (e == '$') pi_buf_append_char(&buf, '$');
            else { pi_buf_append_char(&buf, '\\'); pi_buf_append_char(&buf, e); }
            continue;
        }
        if (c == '`' && depth == 0) {
            lexer->pos++;
            return pi_buf_steal(&buf);
        }
        if (c == '$' && lexer->pos + 1 < lexer->len && lexer->input[lexer->pos + 1] == '{') {
            depth++;
            pi_buf_append_char(&buf, c);
            pi_buf_append_char(&buf, '{');
            lexer->pos += 2;
            continue;
        }
        if (depth > 0 && c == '}') depth--;
        if (c == '\n') lexer->line++;
        pi_buf_append_char(&buf, c);
        lexer->pos++;
    }
    lexer->error = pi_strdup("Unterminated template literal");
    pi_buf_free(&buf);
    return NULL;
}

static void lexer_next(lexer_t *lexer, token_t *token) {
    memset(token, 0, sizeof(*token));
    skip_space(lexer);
    if (lexer->pos >= lexer->len) {
        token->type = TK_EOF;
        token->text = pi_strdup("");
        return;
    }
    char c = lexer->input[lexer->pos];
    if (isalpha((unsigned char)c) || c == '_' || c == '$') {
        size_t start = lexer->pos++;
        while (lexer->pos < lexer->len &&
               (isalnum((unsigned char)lexer->input[lexer->pos]) || lexer->input[lexer->pos] == '_' ||
                lexer->input[lexer->pos] == '$')) lexer->pos++;
        token->type = TK_IDENT;
        token->text = pi_strndup(lexer->input + start, lexer->pos - start);
        return;
    }
    if (isdigit((unsigned char)c) || (c == '.' && lexer->pos + 1 < lexer->len && isdigit((unsigned char)lexer->input[lexer->pos + 1]))) {
        size_t start = lexer->pos;
        if (c == '0' && lexer->pos + 1 < lexer->len && (lexer->input[lexer->pos + 1] == 'x' || lexer->input[lexer->pos + 1] == 'X')) {
            lexer->pos += 2;
            while (lexer->pos < lexer->len && isxdigit((unsigned char)lexer->input[lexer->pos])) lexer->pos++;
            token->type = TK_NUMBER;
            token->number = (double)strtoull(lexer->input + start + 2, NULL, 16);
            token->text = pi_strndup(lexer->input + start, lexer->pos - start);
            return;
        }
        while (lexer->pos < lexer->len && (isdigit((unsigned char)lexer->input[lexer->pos]) || lexer->input[lexer->pos] == '.')) lexer->pos++;
        if (lexer->pos < lexer->len && (lexer->input[lexer->pos] == 'e' || lexer->input[lexer->pos] == 'E')) {
            lexer->pos++;
            if (lexer->pos < lexer->len && (lexer->input[lexer->pos] == '+' || lexer->input[lexer->pos] == '-')) lexer->pos++;
            while (lexer->pos < lexer->len && isdigit((unsigned char)lexer->input[lexer->pos])) lexer->pos++;
        }
        token->type = TK_NUMBER;
        token->text = pi_strndup(lexer->input + start, lexer->pos - start);
        token->number = strtod(token->text, NULL);
        return;
    }
    if (c == '"' || c == '\'') {
        token->type = TK_STRING;
        token->text = lex_string(lexer, c);
        return;
    }
    if (c == '`') {
        token->type = TK_TEMPLATE;
        token->text = lex_template(lexer);
        return;
    }
    static const char *multi[] = {"...", "===", "!==", "==", "!=", "<=", ">=", "&&", "||", "=>", "++", "--", "+=", "-=", "*=", "/=", "%=", "??", "?.", NULL};
    for (size_t i = 0; multi[i] != NULL; ++i) {
        size_t mlen = strlen(multi[i]);
        if (lexer->pos + mlen <= lexer->len && memcmp(lexer->input + lexer->pos, multi[i], mlen) == 0) {
            token->type = TK_PUNCT;
            token->text = pi_strdup(multi[i]);
            lexer->pos += mlen;
            return;
        }
    }
    token->type = TK_PUNCT;
    token->text = pi_strndup(&c, 1);
    lexer->pos++;
}

typedef enum {
    N_PROGRAM, N_BLOCK, N_VAR, N_EXPRSTMT, N_RETURN, N_IF, N_WHILE, N_FOR, N_FOROF,
    N_BREAK, N_CONTINUE, N_THROW, N_TRY, N_FUNC, N_FUNCDECL,
    N_NUMBER, N_STRING, N_BOOL, N_NULL, N_UNDEFINED, N_IDENT,
    N_ARRAY, N_OBJECT, N_MEMBER, N_INDEX, N_CALL, N_UNARY, N_BINARY,
    N_TERNARY, N_ASSIGN, N_TEMPLATE, N_NEW, N_THIS, N_ARROW, N_SPREAD, N_VALUE
} node_kind_t;

typedef struct js_node js_node_t;

typedef struct {
    char *key;
    js_node_t *value;
} js_prop_t;

struct js_node {
    node_kind_t kind;
    double number;
    int boolean;
    char *text;
    char *op;
    js_node_t *a;
    js_node_t *b;
    js_node_t *c;
    js_node_t *extra;
    js_node_t **list;
    char **names;
    size_t count;
    size_t cap;
    js_prop_t *props;
    size_t prop_count;
    size_t prop_cap;
    pi_json *literal;
};

static js_node_t *node_new(node_kind_t kind) {
    js_node_t *node = pi_malloc(sizeof(*node));
    memset(node, 0, sizeof(*node));
    node->kind = kind;
    return node;
}

static void node_list_push(js_node_t *node, js_node_t *child) {
    if (node->count == node->cap) {
        size_t cap = node->cap == 0 ? 4 : node->cap * 2;
        node->list = pi_realloc(node->list, cap * sizeof(js_node_t *));
        node->cap = cap;
    }
    node->list[node->count++] = child;
}

static void node_names_push(js_node_t *node, char *name) {
    node->names = pi_realloc(node->names, (node->count + 1) * sizeof(char *));
    node->names[node->count] = name;
}

static void node_prop_push(js_node_t *node, char *key, js_node_t *value) {
    if (node->prop_count == node->prop_cap) {
        size_t cap = node->prop_cap == 0 ? 4 : node->prop_cap * 2;
        node->props = pi_realloc(node->props, cap * sizeof(js_prop_t));
        node->prop_cap = cap;
    }
    node->props[node->prop_count].key = key;
    node->props[node->prop_count].value = value;
    node->prop_count++;
}

static void node_free(js_node_t *node) {
    if (node == NULL) return;
    free(node->text);
    free(node->op);
    pi_json_free(node->literal);
    node_free(node->a);
    node_free(node->b);
    node_free(node->c);
    node_free(node->extra);
    if (node->list != NULL) {
        for (size_t i = 0; i < node->count; ++i) node_free(node->list[i]);
    }
    free(node->list);
    if (node->names != NULL) {
        bool has_param_names = node->kind == N_FUNC || node->kind == N_FUNCDECL || node->kind == N_ARROW;
        if (has_param_names) {
            for (size_t i = 0; i < node->count; ++i) free(node->names[i]);
        }
        free(node->names);
    }
    for (size_t i = 0; i < node->prop_count; ++i) {
        free(node->props[i].key);
        node_free(node->props[i].value);
    }
    free(node->props);
    free(node);
}

typedef struct {
    lexer_t lexer;
    token_t current;
    token_t previous;
    char *error;
} parser_t;

static void parser_advance(parser_t *parser) {
    token_free(&parser->previous);
    parser->previous = parser->current;
    parser->current.text = NULL;
    lexer_next(&parser->lexer, &parser->current);
}

static bool parser_check(parser_t *parser, const char *text) {
    return parser->current.type == TK_PUNCT && parser->current.text != NULL && strcmp(parser->current.text, text) == 0;
}

static bool parser_check_ident(parser_t *parser, const char *text) {
    return parser->current.type == TK_IDENT && strcmp(parser->current.text, text) == 0;
}

static bool parser_expect(parser_t *parser, const char *text) {
    if (parser_check(parser, text)) {
        parser_advance(parser);
        return true;
    }
    if (parser->error == NULL) {
        parser->error = pi_asprintf("Expected '%s' at line %d", text, parser->lexer.line);
    }
    return false;
}

static js_node_t *parse_expression(parser_t *parser);

static void parse_param_name(parser_t *parser, js_node_t *fn) {
    bool rest = parser_check(parser, "...");
    if (rest) parser_advance(parser);
    if (parser->current.type == TK_IDENT) {
        char *name = rest ? pi_asprintf("...%s", parser->current.text) : pi_strdup(parser->current.text);
        node_names_push(fn, name);
        fn->count++;
        parser_advance(parser);
    } else if (rest && parser->error == NULL) {
        parser->error = pi_strdup("Expected parameter name after '...'");
    }
}

static js_node_t *parse_block(parser_t *parser) {
    js_node_t *block = node_new(N_BLOCK);
    if (!parser_expect(parser, "{")) return block;
    while (parser->current.type != TK_EOF && !parser_check(parser, "}") && parser->error == NULL) {
        if (parser_check(parser, ";")) { parser_advance(parser); continue; }
        js_node_t *statement = NULL;
        if (parser_check_ident(parser, "function")) {
            parser_advance(parser);
            js_node_t *fn = node_new(N_FUNCDECL);
            if (parser->current.type == TK_IDENT) {
                fn->text = pi_strdup(parser->current.text);
                parser_advance(parser);
            }
            parser_expect(parser, "(");
            while (!parser_check(parser, ")") && parser->current.type != TK_EOF) {
                parse_param_name(parser, fn);
                if (parser_check(parser, ",")) parser_advance(parser);
                else if (!parser_check(parser, ")")) { parser_expect(parser, ")"); break; }
            }
            parser_expect(parser, ")");
            fn->a = parse_block(parser);
            statement = fn;
        } else if (parser_check_ident(parser, "const") || parser_check_ident(parser, "let") || parser_check_ident(parser, "var")) {
            parser_advance(parser);
            js_node_t *var = node_new(N_VAR);
            if (parser->current.type == TK_IDENT) {
                var->text = pi_strdup(parser->current.text);
                parser_advance(parser);
            } else {
                parser->error = pi_strdup("Expected variable name");
            }
            if (parser->error == NULL && parser_check(parser, "=")) {
                parser_advance(parser);
                var->a = parse_expression(parser);
            }
            if (parser_check(parser, ";")) parser_advance(parser);
            statement = var;
        } else if (parser_check_ident(parser, "return")) {
            parser_advance(parser);
            js_node_t *ret = node_new(N_RETURN);
            if (!parser_check(parser, ";") && !parser_check(parser, "}") && parser->current.type != TK_EOF) {
                ret->a = parse_expression(parser);
            }
            if (parser_check(parser, ";")) parser_advance(parser);
            statement = ret;
        } else if (parser_check_ident(parser, "if")) {
            parser_advance(parser);
            js_node_t *node = node_new(N_IF);
            parser_expect(parser, "(");
            node->a = parse_expression(parser);
            parser_expect(parser, ")");
            if (parser_check(parser, "{")) node->b = parse_block(parser);
            else {
                js_node_t *single = node_new(N_BLOCK);
                node_list_push(single, parse_expression(parser));
                node->b = single;
            }
            if (parser_check_ident(parser, "else")) {
                parser_advance(parser);
                if (parser_check(parser, "{")) node->c = parse_block(parser);
                else {
                    js_node_t *single = node_new(N_BLOCK);
                    js_node_t *expr = parse_expression(parser);
                    node_list_push(single, expr);
                    node->c = single;
                }
            }
            statement = node;
        } else if (parser_check_ident(parser, "while")) {
            parser_advance(parser);
            js_node_t *node = node_new(N_WHILE);
            parser_expect(parser, "(");
            node->a = parse_expression(parser);
            parser_expect(parser, ")");
            if (parser_check(parser, "{")) node->b = parse_block(parser);
            else {
                js_node_t *single = node_new(N_BLOCK);
                node_list_push(single, parse_expression(parser));
                node->b = single;
            }
            statement = node;
        } else if (parser_check_ident(parser, "for")) {
            parser_advance(parser);
            parser_expect(parser, "(");
            js_node_t *node = node_new(N_FOR);
            bool is_forof = false;
            if (parser_check_ident(parser, "const") || parser_check_ident(parser, "let") || parser_check_ident(parser, "var")) {
                parser_advance(parser);
                js_node_t *var = node_new(N_VAR);
                if (parser->current.type == TK_IDENT) {
                    var->text = pi_strdup(parser->current.text);
                    parser_advance(parser);
                }
                if (parser_check_ident(parser, "of")) {
                    is_forof = true;
                    parser_advance(parser);
                    node->kind = N_FOROF;
                    node->a = var;
                    node->b = parse_expression(parser);
                } else {
                    if (parser_check(parser, "=")) {
                        parser_advance(parser);
                        var->a = parse_expression(parser);
                    }
                    node->a = var;
                    parser_expect(parser, ";");
                    if (!parser_check(parser, ";")) node->b = parse_expression(parser);
                    parser_expect(parser, ";");
                    if (!parser_check(parser, ")")) node->c = parse_expression(parser);
                }
            } else if (parser_check(parser, ";")) {
                parser_advance(parser);
                if (!parser_check(parser, ";")) node->b = parse_expression(parser);
                parser_expect(parser, ";");
                if (!parser_check(parser, ")")) node->c = parse_expression(parser);
            } else {
                node->a = parse_expression(parser);
                if (parser_check_ident(parser, "of")) {
                    is_forof = true;
                    node->kind = N_FOROF;
                    parser_advance(parser);
                    node->b = parse_expression(parser);
                } else {
                    parser_expect(parser, ";");
                    if (!parser_check(parser, ";")) node->b = parse_expression(parser);
                    parser_expect(parser, ";");
                    if (!parser_check(parser, ")")) node->c = parse_expression(parser);
                }
            }
            parser_expect(parser, ")");
            if (parser_check(parser, "{")) node->extra = parse_block(parser);
            else {
                js_node_t *single = node_new(N_BLOCK);
                node_list_push(single, parse_expression(parser));
                node->extra = single;
            }
            node->boolean = is_forof ? 1 : 0;
            statement = node;
        } else if (parser_check_ident(parser, "try")) {
            parser_advance(parser);
            js_node_t *node = node_new(N_TRY);
            node->a = parse_block(parser);
            if (parser_check_ident(parser, "catch")) {
                parser_advance(parser);
                if (parser_check(parser, "(")) {
                    parser_advance(parser);
                    if (parser->current.type == TK_IDENT) {
                        node->text = pi_strdup(parser->current.text);
                        parser_advance(parser);
                    }
                    parser_expect(parser, ")");
                }
                node->b = parse_block(parser);
            }
            statement = node;
        } else if (parser_check_ident(parser, "throw")) {
            parser_advance(parser);
            js_node_t *node = node_new(N_THROW);
            node->a = parse_expression(parser);
            if (parser_check(parser, ";")) parser_advance(parser);
            statement = node;
        } else if (parser_check_ident(parser, "break")) {
            parser_advance(parser);
            if (parser_check(parser, ";")) parser_advance(parser);
            statement = node_new(N_BREAK);
        } else if (parser_check_ident(parser, "continue")) {
            parser_advance(parser);
            if (parser_check(parser, ";")) parser_advance(parser);
            statement = node_new(N_CONTINUE);
        } else if (parser_check(parser, "{")) {
            statement = parse_block(parser);
        } else {
            js_node_t *expr = parse_expression(parser);
            if (parser_check(parser, ";")) parser_advance(parser);
            js_node_t *stmt = node_new(N_EXPRSTMT);
            stmt->a = expr;
            statement = stmt;
        }
        if (statement != NULL) node_list_push(block, statement);
    }
    parser_expect(parser, "}");
    return block;
}

static js_node_t *parse_primary(parser_t *parser) {
    token_t tok = parser->current;
    if (tok.type == TK_NUMBER) {
        js_node_t *node = node_new(N_NUMBER);
        node->number = tok.number;
        parser_advance(parser);
        return node;
    }
    if (tok.type == TK_STRING) {
        js_node_t *node = node_new(N_STRING);
        node->text = pi_strdup(tok.text != NULL ? tok.text : "");
        parser_advance(parser);
        return node;
    }
    if (tok.type == TK_TEMPLATE) {
        js_node_t *node = node_new(N_TEMPLATE);
        node->text = pi_strdup(tok.text != NULL ? tok.text : "");
        parser_advance(parser);
        return node;
    }
    if (tok.type == TK_IDENT) {
        if (strcmp(tok.text, "true") == 0 || strcmp(tok.text, "false") == 0) {
            js_node_t *node = node_new(N_BOOL);
            node->boolean = strcmp(tok.text, "true") == 0;
            parser_advance(parser);
            return node;
        }
        if (strcmp(tok.text, "null") == 0) {
            parser_advance(parser);
            return node_new(N_NULL);
        }
        if (strcmp(tok.text, "undefined") == 0) {
            parser_advance(parser);
            return node_new(N_UNDEFINED);
        }
        if (strcmp(tok.text, "function") == 0) {
            parser_advance(parser);
            js_node_t *fn = node_new(N_FUNC);
            if (parser->current.type == TK_IDENT) {
                fn->text = pi_strdup(parser->current.text);
                parser_advance(parser);
            }
            parser_expect(parser, "(");
            while (!parser_check(parser, ")") && parser->current.type != TK_EOF) {
                parse_param_name(parser, fn);
                if (parser_check(parser, ",")) parser_advance(parser);
                else if (!parser_check(parser, ")")) { parser_expect(parser, ")"); break; }
            }
            parser_expect(parser, ")");
            fn->a = parse_block(parser);
            return fn;
        }
        if (strcmp(tok.text, "new") == 0) {
            parser_advance(parser);
            js_node_t *node = node_new(N_NEW);
            node->a = parse_primary(parser);
            if (parser_check(parser, "(")) {
                parser_advance(parser);
                while (!parser_check(parser, ")") && parser->current.type != TK_EOF) {
                    if (parser_check(parser, "...")) {
                        parser_advance(parser);
                        js_node_t *spread = node_new(N_SPREAD);
                        spread->a = parse_expression(parser);
                        node_list_push(node, spread);
                    } else {
                        node_list_push(node, parse_expression(parser));
                    }
                    if (parser_check(parser, ",")) parser_advance(parser);
                    else break;
                }
                parser_expect(parser, ")");
            }
            return node;
        }
        js_node_t *node = node_new(N_IDENT);
        node->text = pi_strdup(tok.text);
        parser_advance(parser);
        return node;
    }
    if (parser_check(parser, "(")) {
        lexer_t look = parser->lexer;
        token_t look_tok;
        memset(&look_tok, 0, sizeof(look_tok));
        bool arrow = true;
        int depth = 1;
        lexer_next(&look, &look_tok);
        while (look_tok.type != TK_EOF) {
            if (look_tok.type == TK_PUNCT && strcmp(look_tok.text, ")") == 0 && depth == 1) {
                token_free(&look_tok);
                lexer_next(&look, &look_tok);
                if (!(look_tok.type == TK_PUNCT && strcmp(look_tok.text, "=>") == 0)) arrow = false;
                break;
            }
            if (!(look_tok.type == TK_IDENT ||
                  (look_tok.type == TK_PUNCT &&
                   (strcmp(look_tok.text, ",") == 0 || strcmp(look_tok.text, "...") == 0)))) {
                arrow = false;
            }
            token_free(&look_tok);
            lexer_next(&look, &look_tok);
        }
        if (look_tok.type == TK_EOF) arrow = false;
        token_free(&look_tok);
        if (arrow) {
            parser_advance(parser);
            js_node_t *arrow_node = node_new(N_ARROW);
            while (!parser_check(parser, ")") && parser->current.type != TK_EOF) {
                parse_param_name(parser, arrow_node);
                if (parser_check(parser, ",")) parser_advance(parser);
                else break;
            }
            parser_expect(parser, ")");
            parser_expect(parser, "=>");
            if (parser_check(parser, "{")) {
                arrow_node->a = parse_block(parser);
                arrow_node->boolean = 1;
            } else {
                arrow_node->a = parse_expression(parser);
            }
            return arrow_node;
        }
        parser_advance(parser);
        js_node_t *expr = parse_expression(parser);
        parser_expect(parser, ")");
        return expr;
    }
    if (parser_check(parser, "[")) {
        parser_advance(parser);
        js_node_t *array = node_new(N_ARRAY);
        while (!parser_check(parser, "]") && parser->current.type != TK_EOF && parser->error == NULL) {
            if (parser_check(parser, "...")) {
                parser_advance(parser);
                js_node_t *spread = node_new(N_SPREAD);
                spread->a = parse_expression(parser);
                node_list_push(array, spread);
            } else {
                node_list_push(array, parse_expression(parser));
            }
            if (parser_check(parser, ",")) parser_advance(parser);
            else break;
        }
        parser_expect(parser, "]");
        return array;
    }
    if (parser_check(parser, "{")) {
        parser_advance(parser);
        js_node_t *object = node_new(N_OBJECT);
        while (!parser_check(parser, "}") && parser->current.type != TK_EOF && parser->error == NULL) {
            if (parser_check(parser, "...")) {
                parser_advance(parser);
                js_node_t *spread = node_new(N_SPREAD);
                spread->a = parse_expression(parser);
                node_prop_push(object, NULL, spread);
                if (parser_check(parser, ",")) parser_advance(parser);
                else break;
                continue;
            }
            char *key = NULL;
            bool ident_key = parser->current.type == TK_IDENT;
            if (parser->current.type == TK_IDENT || parser->current.type == TK_STRING || parser->current.type == TK_NUMBER) {
                key = pi_strdup(parser->current.text);
                parser_advance(parser);
            } else {
                parser->error = pi_strdup("Expected object key");
                break;
            }
            js_node_t *value = NULL;
            if (parser_check(parser, ":")) {
                parser_advance(parser);
                value = parse_expression(parser);
            } else if (ident_key) {
                value = node_new(N_IDENT);
                value->text = pi_strdup(key);
            } else {
                parser->error = pi_strdup("Expected ':' after object key");
                free(key);
                break;
            }
            node_prop_push(object, key, value);
            if (parser_check(parser, ",")) parser_advance(parser);
            else break;
        }
        parser_expect(parser, "}");
        return object;
    }
    parser->error = pi_asprintf("Unexpected token '%s' at line %d",
                                tok.text != NULL ? tok.text : "", parser->lexer.line);
    if (parser->current.type != TK_EOF) parser_advance(parser);
    return NULL;
}

static js_node_t *parse_postfix(parser_t *parser) {
    js_node_t *node = parse_primary(parser);
    bool optional_chain = false;
    while (node != NULL && parser->error == NULL) {
        if (parser_check(parser, "?.")) {
            optional_chain = true;
            parser_advance(parser);
            if (parser->current.type == TK_IDENT) {
                js_node_t *member = node_new(N_MEMBER);
                member->a = node;
                member->text = pi_strdup(parser->current.text);
                member->boolean = 1;
                parser_advance(parser);
                node = member;
                continue;
            }
            if (!parser_check(parser, "[") && !parser_check(parser, "(")) {
                parser->error = pi_strdup("Expected property name after '?.'");
                break;
            }
        }
        if (parser_check(parser, ".")) {
            parser_advance(parser);
            char *name = NULL;
            if (parser->current.type == TK_IDENT) {
                name = pi_strdup(parser->current.text);
                parser_advance(parser);
            } else {
                parser->error = pi_strdup("Expected property name");
                break;
            }
            js_node_t *member = node_new(N_MEMBER);
            member->a = node;
            member->text = name;
            member->boolean = optional_chain ? 1 : 0;
            node = member;
        } else if (parser_check(parser, "[")) {
            parser_advance(parser);
            js_node_t *index = node_new(N_INDEX);
            index->a = node;
            index->b = parse_expression(parser);
            index->boolean = optional_chain ? 1 : 0;
            parser_expect(parser, "]");
            node = index;
        } else if (parser_check(parser, "(")) {
            parser_advance(parser);
            js_node_t *call = node_new(N_CALL);
            call->a = node;
            call->boolean = optional_chain ? 1 : 0;
            while (!parser_check(parser, ")") && parser->current.type != TK_EOF && parser->error == NULL) {
                if (parser_check(parser, "...")) {
                    parser_advance(parser);
                    js_node_t *spread = node_new(N_SPREAD);
                    spread->a = parse_expression(parser);
                    node_list_push(call, spread);
                } else {
                    node_list_push(call, parse_expression(parser));
                }
                if (parser_check(parser, ",")) parser_advance(parser);
                else break;
            }
            parser_expect(parser, ")");
            node = call;
        } else if (parser_check(parser, "++") || parser_check(parser, "--")) {
            js_node_t *unary = node_new(N_UNARY);
            unary->op = pi_strdup(parser->current.text);
            unary->a = node;
            parser_advance(parser);
            node = unary;
        } else {
            break;
        }
    }
    return node;
}

static js_node_t *parse_unary(parser_t *parser) {
    if (parser_check(parser, "!") || parser_check(parser, "-") || parser_check(parser, "+") ||
        parser_check(parser, "~")) {
        char *op = pi_strdup(parser->current.text);
        parser_advance(parser);
        js_node_t *node = node_new(N_UNARY);
        node->op = op;
        node->a = parse_unary(parser);
        return node;
    }
    if (parser_check_ident(parser, "typeof") || parser_check_ident(parser, "await") ||
        parser_check_ident(parser, "void") || parser_check_ident(parser, "delete")) {
        char *op = pi_strdup(parser->current.text);
        parser_advance(parser);
        js_node_t *node = node_new(N_UNARY);
        node->op = op;
        node->a = parse_unary(parser);
        return node;
    }
    return parse_postfix(parser);
}

static int precedence(const char *op) {
    if (op == NULL) return -1;
    if (strcmp(op, "??") == 0) return 1;
    if (strcmp(op, "||") == 0) return 2;
    if (strcmp(op, "&&") == 0) return 3;
    if (strcmp(op, "|") == 0) return 4;
    if (strcmp(op, "^") == 0) return 5;
    if (strcmp(op, "&") == 0) return 6;
    if (strcmp(op, "==") == 0 || strcmp(op, "!=") == 0 || strcmp(op, "===") == 0 || strcmp(op, "!==") == 0) return 7;
    if (strcmp(op, "<") == 0 || strcmp(op, "<=") == 0 || strcmp(op, ">") == 0 || strcmp(op, ">=") == 0 || strcmp(op, "in") == 0) return 8;
    if (strcmp(op, "+") == 0 || strcmp(op, "-") == 0) return 9;
    if (strcmp(op, "*") == 0 || strcmp(op, "/") == 0 || strcmp(op, "%") == 0) return 10;
    return -1;
}

static js_node_t *parse_binary(parser_t *parser, int min_prec) {
    js_node_t *left = parse_unary(parser);
    while (left != NULL && parser->error == NULL) {
        const char *op = parser->current.text != NULL ? parser->current.text : "";
        int prec = precedence(op);
        if (prec < min_prec) break;
        char *op_copy = pi_strdup(op);
        parser_advance(parser);
        js_node_t *right = parse_binary(parser, prec + 1);
        js_node_t *node = node_new(N_BINARY);
        node->op = op_copy;
        node->a = left;
        node->b = right;
        left = node;
    }
    return left;
}

static js_node_t *parse_ternary(parser_t *parser) {
    js_node_t *cond = parse_binary(parser, 1);
    if (parser_check(parser, "?")) {
        parser_advance(parser);
        js_node_t *node = node_new(N_TERNARY);
        node->a = cond;
        node->b = parse_expression(parser);
        parser_expect(parser, ":");
        node->c = parse_expression(parser);
        return node;
    }
    return cond;
}

static js_node_t *parse_assignment(parser_t *parser) {
    js_node_t *left = parse_ternary(parser);
    if (parser_check(parser, "=>") && left != NULL && left->kind == N_IDENT) {
        parser_advance(parser);
        js_node_t *arrow_node = node_new(N_ARROW);
        node_names_push(arrow_node, pi_strdup(left->text));
        arrow_node->count = 1;
        node_free(left);
        if (parser_check(parser, "{")) {
            arrow_node->a = parse_block(parser);
            arrow_node->boolean = 1;
        } else {
            arrow_node->a = parse_expression(parser);
        }
        return arrow_node;
    }
    if (parser_check(parser, "=") || parser_check(parser, "+=") || parser_check(parser, "-=") ||
        parser_check(parser, "*=") || parser_check(parser, "/=") || parser_check(parser, "%=")) {
        char *op = pi_strdup(parser->current.text);
        parser_advance(parser);
        js_node_t *node = node_new(N_ASSIGN);
        node->op = op;
        node->a = left;
        node->b = parse_assignment(parser);
        return node;
    }
    return left;
}

static js_node_t *parse_expression(parser_t *parser) {
    return parse_assignment(parser);
}

static js_node_t *parse_block(parser_t *parser);

static js_node_t *parse_program_text(const char *source, char **error) {
    if (error != NULL) *error = NULL;
    parser_t parser;
    memset(&parser, 0, sizeof(parser));
    char *wrapped = pi_asprintf("{\n%s\n}", source != NULL ? source : "");
    parser.lexer.input = wrapped;
    parser.lexer.len = strlen(wrapped);
    parser.lexer.line = 1;
    lexer_next(&parser.lexer, &parser.current);
    js_node_t *block = NULL;
    if (parser.lexer.error == NULL) block = parse_block(&parser);
    if (parser.lexer.error != NULL) {
        if (error != NULL) *error = pi_strdup(parser.lexer.error);
        free(parser.lexer.error);
    } else if (parser.error != NULL) {
        if (error != NULL) *error = pi_strdup(parser.error);
        free(parser.error);
    }
    token_free(&parser.current);
    token_free(&parser.previous);
    free(wrapped);
    if (block != NULL && (error == NULL || *error == NULL)) {
        block->kind = N_PROGRAM;
        return block;
    }
    node_free(block);
    return NULL;
}

typedef struct js_env js_env_t;
struct js_env {
    js_env_t *parent;
    char **names;
    pi_json **values;
    size_t count;
    size_t cap;
};

typedef struct js_function {
    char *name;
    js_node_t *node;
} js_function_t;

typedef struct {
    const pi_codemode_context_t *context;
    js_env_t *global;
    js_env_t *current;
    js_function_t *functions;
    size_t function_count;
    size_t function_cap;
    pi_json *outputs;
    pi_json *console_lines;
    pi_json *images;
    pi_json *store_dirty;
    int flow;
    pi_json *return_value;
    char *error;
    size_t steps;
    size_t tool_calls;
    uint64_t deadline_ms;
    uint64_t start_ms;
} js_state_t;

static pi_json *js_eval(js_state_t *st, js_node_t *node);
static int js_exec_stmt(js_state_t *st, js_node_t *node);

static js_env_t *env_new(js_env_t *parent) {
    js_env_t *env = pi_malloc(sizeof(*env));
    memset(env, 0, sizeof(*env));
    env->parent = parent;
    return env;
}

static void env_free(js_env_t *env) {
    if (env == NULL) return;
    for (size_t i = 0; i < env->count; ++i) {
        free(env->names[i]);
        pi_json_free(env->values[i]);
    }
    free(env->names);
    free(env->values);
    free(env);
}

static pi_json *env_get(js_env_t *env, const char *name) {
    for (js_env_t *cursor = env; cursor != NULL; cursor = cursor->parent) {
        for (size_t i = 0; i < cursor->count; ++i) {
            if (strcmp(cursor->names[i], name) == 0) {
                return cursor->values[i] != NULL ? pi_json_copy(cursor->values[i]) : NULL;
            }
        }
    }
    return NULL;
}

static void env_define(js_env_t *env, const char *name, const pi_json *value) {
    for (size_t i = 0; i < env->count; ++i) {
        if (strcmp(env->names[i], name) == 0) {
            pi_json_free(env->values[i]);
            env->values[i] = value != NULL ? pi_json_copy(value) : NULL;
            return;
        }
    }
    if (env->count == env->cap) {
        size_t cap = env->cap == 0 ? 16 : env->cap * 2;
        env->names = pi_realloc(env->names, cap * sizeof(char *));
        env->values = pi_realloc(env->values, cap * sizeof(pi_json *));
        env->cap = cap;
    }
    env->names[env->count] = pi_strdup(name);
    env->values[env->count] = value != NULL ? pi_json_copy(value) : NULL;
    env->count++;
}

static void env_assign(js_env_t *env, const char *name, const pi_json *value) {
    for (js_env_t *cursor = env; cursor != NULL; cursor = cursor->parent) {
        for (size_t i = 0; i < cursor->count; ++i) {
            if (strcmp(cursor->names[i], name) == 0) {
                pi_json_free(cursor->values[i]);
                cursor->values[i] = value != NULL ? pi_json_copy(value) : NULL;
                return;
            }
        }
    }
    env_define(env, name, value);
}

static void js_fail(js_state_t *st, const char *message) {
    if (st->error != NULL) return;
    st->error = pi_strdup(message != NULL ? message : "Script error");
}

static bool js_truthy(const pi_json *value) {
    if (value == NULL) return false;
    switch (value->type) {
        case PI_JSON_NULL: return false;
        case PI_JSON_BOOL: return value->u.boolean != 0;
        case PI_JSON_INT: return value->u.integer != 0;
        case PI_JSON_UINT: return value->u.uinteger != 0;
        case PI_JSON_FLOAT: return value->u.real != 0.0 && !isnan(value->u.real);
        case PI_JSON_STRING: return value->u.string.len > 0;
        case PI_JSON_ARRAY:
        case PI_JSON_OBJECT: return true;
    }
    return false;
}

static double js_number(const pi_json *value) {
    if (value == NULL) return NAN;
    switch (value->type) {
        case PI_JSON_BOOL: return value->u.boolean ? 1.0 : 0.0;
        case PI_JSON_INT: return (double)value->u.integer;
        case PI_JSON_UINT: return (double)value->u.uinteger;
        case PI_JSON_FLOAT: return value->u.real;
        case PI_JSON_STRING: return strtod(value->u.string.ptr, NULL);
        case PI_JSON_NULL: return 0.0;
        default: return NAN;
    }
}

static char *js_to_string(const pi_json *value) {
    if (value == NULL) return pi_strdup("undefined");
    switch (value->type) {
        case PI_JSON_NULL: return pi_strdup("null");
        case PI_JSON_BOOL: return pi_strdup(value->u.boolean ? "true" : "false");
        case PI_JSON_INT: return pi_asprintf("%lld", value->u.integer);
        case PI_JSON_UINT: return pi_asprintf("%llu", value->u.uinteger);
        case PI_JSON_FLOAT: {
            if (isfinite(value->u.real) && floor(value->u.real) == value->u.real && fabs(value->u.real) < 1e15) {
                return pi_asprintf("%.0f", value->u.real);
            }
            return pi_asprintf("%.15g", value->u.real);
        }
        case PI_JSON_STRING: return pi_strndup(value->u.string.ptr, value->u.string.len);
        case PI_JSON_ARRAY:
        case PI_JSON_OBJECT: return pi_json_dump(value, -1, NULL);
    }
    return pi_strdup("");
}

static pi_json *js_string_value(const char *text) {
    return pi_json_new_cstr(text != NULL ? text : "");
}

static bool js_is_error_marker(const pi_json *value) {
    return value != NULL && value->type == PI_JSON_OBJECT && pi_json_object_get(value, "__pi_error") != NULL;
}

static pi_json *js_make_error_value(const char *message) {
    pi_json *object = pi_json_new_object();
    pi_json_object_set_cstr(object, "__pi_error", message != NULL ? message : "Error");
    return object;
}

static void js_throw_if_error(js_state_t *st, const pi_json *value) {
    if (js_is_error_marker(value)) {
        const char *msg = pi_json_value_string(value, "__pi_error", "Error");
        js_fail(st, msg);
    }
}

static pi_json *js_eval(js_state_t *st, js_node_t *node);

static pi_json *js_call_tool(js_state_t *st, const char *name, js_node_t **args_nodes, size_t arg_count, js_node_t *args_array_node) {
    const pi_codemode_context_t *ctx = st->context;
    if (ctx == NULL || ctx->call_tool == NULL) {
        js_fail(st, "No tool runtime available");
        return NULL;
    }
    char *tool_name = NULL;
    if (ctx->tools != NULL && ctx->tools->type == PI_JSON_ARRAY) {
        char *query_lower = pi_str_lower(name);
        char *qcompact = pi_malloc(strlen(query_lower) + 1);
        size_t qi = 0;
        for (size_t k = 0; query_lower[k] != '\0'; ++k) {
            if (isalnum((unsigned char)query_lower[k])) qcompact[qi++] = query_lower[k];
        }
        qcompact[qi] = '\0';
        for (size_t i = 0; i < ctx->tools->u.array.count; ++i) {
            const pi_json *t = ctx->tools->u.array.items[i];
            const char *n = pi_json_value_string(t, "name", "");
            char *lower = pi_str_lower(n);
            char *compact = pi_malloc(strlen(lower) + 1);
            size_t ci = 0;
            for (size_t k = 0; lower[k] != '\0'; ++k) {
                if (isalnum((unsigned char)lower[k])) compact[ci++] = lower[k];
            }
            compact[ci] = '\0';
            if (strcmp(lower, query_lower) == 0 || strcmp(compact, qcompact) == 0 ||
                (qi > 0 && strstr(compact, qcompact) != NULL)) {
                tool_name = pi_strdup(n);
                free(lower); free(compact);
                break;
            }
            free(lower); free(compact);
        }
        free(qcompact);
        free(query_lower);
    }
    if (tool_name == NULL) tool_name = pi_strdup(name);
    pi_json *args = pi_json_new_object();
    if (args_array_node != NULL) {
        pi_json *value = js_eval(st, args_array_node);
        if (value != NULL && value->type == PI_JSON_OBJECT) {
            pi_json_free(args);
            args = value;
        } else if (value != NULL && value->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < value->u.array.count; ++i) {
                pi_json_array_push(args, pi_json_copy(value->u.array.items[i]));
            }
            pi_json_free(value);
        } else {
            pi_json_free(value);
        }
    } else {
        for (size_t i = 0; i < arg_count; ++i) {
            pi_json *value = js_eval(st, args_nodes[i]);
            if (value != NULL) {
                if (i == 0 && value->type == PI_JSON_OBJECT) {
                    pi_json_free(args);
                    args = value;
                    continue;
                }
                if (arg_count == 1) {
                    pi_json_free(args);
                    args = value;
                } else {
                    pi_json_object_set_int(args, "arg", (long long)i);
                    pi_json_free(value);
                }
            }
        }
    }
    st->tool_calls++;
    pi_json *result = NULL;
    char *error = NULL;
    int rc = ctx->call_tool(tool_name, args, &result, &error, ctx->user_data);
    pi_json_free(args);
    free(tool_name);
    if (rc != 0 || error != NULL) {
        pi_json *err = js_make_error_value(error != NULL ? error : "Tool call failed");
        free(error);
        if (result != NULL) pi_json_free(result);
        return err;
    }
    free(error);
    if (result == NULL) return pi_json_new_null();
    return result;
}

static const char *js_tools_chain(js_node_t *node, char **parts, size_t *count) {
    if (node == NULL) return NULL;
    if (node->kind == N_IDENT && strcmp(node->text, "tools") == 0) return "tools";
    if (node->kind == N_MEMBER) {
        const char *base = js_tools_chain(node->a, parts, count);
        if (base == NULL) return NULL;
        if (*count < 8) parts[(*count)++] = node->text;
        return base;
    }
    return NULL;
}

static pi_json *js_call_builtin(js_state_t *st, const char *name, js_node_t **args, size_t arg_count) {
    if (strcmp(name, "text") == 0) {
        for (size_t i = 0; i < arg_count; ++i) {
            pi_json *v = js_eval(st, args[i]);
            char *text = NULL;
            if (v != NULL && v->type == PI_JSON_STRING) text = pi_strndup(v->u.string.ptr, v->u.string.len);
            else text = v != NULL ? pi_json_dump(v, -1, NULL) : pi_strdup("undefined");
            pi_json_array_push_cstr(st->outputs, text != NULL ? text : "");
            free(text);
            pi_json_free(v);
        }
        return NULL;
    }
    if (strcmp(name, "exit") == 0) {
        st->flow = 1;
        return NULL;
    }
    if (strcmp(name, "store") == 0) {
        if (st->context != NULL && st->context->store != NULL && arg_count >= 2) {
            pi_json *key = js_eval(st, args[0]);
            pi_json *value = js_eval(st, args[1]);
            char *k = js_to_string(key);
            if (value == NULL) pi_json_object_remove(st->context->store, k);
            else pi_json_object_set(st->context->store, k, pi_json_copy(value));
            if (st->store_dirty != NULL) pi_json_array_push_cstr(st->store_dirty, k);
            free(k);
            pi_json_free(key);
            pi_json_free(value);
        }
        return NULL;
    }
    if (strcmp(name, "load") == 0) {
        pi_json *key = arg_count > 0 ? js_eval(st, args[0]) : NULL;
        char *k = js_to_string(key);
        pi_json *value = st->context != NULL && st->context->store != NULL
            ? pi_json_copy(pi_json_object_get(st->context->store, k)) : NULL;
        free(k);
        pi_json_free(key);
        return value;
    }
    if (strcmp(name, "image") == 0) {
        if (arg_count > 0) {
            pi_json *v = js_eval(st, args[0]);
            if (v != NULL) pi_json_array_push(st->images, pi_json_copy(v));
            pi_json_free(v);
        }
        return NULL;
    }
    if (strcmp(name, "parseInt") == 0 || strcmp(name, "parseFloat") == 0) {
        pi_json *v = arg_count > 0 ? js_eval(st, args[0]) : NULL;
        char *text = js_to_string(v);
        double n = strcmp(name, "parseInt") == 0 ? (double)strtoll(text, NULL, 10) : strtod(text, NULL);
        free(text);
        pi_json_free(v);
        return pi_json_new_float(n);
    }
    if (strcmp(name, "isNaN") == 0) {
        pi_json *v = arg_count > 0 ? js_eval(st, args[0]) : NULL;
        double n = js_number(v);
        pi_json_free(v);
        return pi_json_new_bool(isnan(n));
    }
    if (strcmp(name, "api") == 0) {
        pi_buf_t buf;
        pi_buf_init(&buf);
        if (arg_count == 0) {
            pi_buf_append(&buf, pi_codemode_render_declarations(st->context != NULL ? st->context->tools : NULL));
        } else {
            pi_json *v = js_eval(st, args[0]);
            char *query = js_to_string(v);
            pi_json_free(v);
            const pi_json *tools = st->context != NULL ? st->context->tools : NULL;
            if (tools != NULL && tools->type == PI_JSON_ARRAY) {
                for (size_t i = 0; i < tools->u.array.count; ++i) {
                    const pi_json *tool = tools->u.array.items[i];
                    const char *n = pi_json_value_string(tool, "name", "");
                    const char *d = pi_json_value_string(tool, "description", "");
                    if (query[0] == '\0' || strstr(n, query) != NULL || strstr(d, query) != NULL) {
                        pi_buf_appendf(&buf, "%s: %s\n", n, d);
                    }
                }
            }
            free(query);
        }
        char *result = pi_buf_steal(&buf);
        pi_json *out = js_string_value(result);
        free(result);
        return out;
    }
    if (strcmp(name, "searchTools") == 0) {
        pi_json *query = arg_count > 0 ? js_eval(st, args[0]) : NULL;
        char *q = js_to_string(query);
        pi_json_free(query);
        pi_json *results = pi_json_new_array();
        const pi_json *tools = st->context != NULL ? st->context->tools : NULL;
        if (tools != NULL && tools->type == PI_JSON_ARRAY) {
            for (size_t i = 0; i < tools->u.array.count; ++i) {
                const pi_json *tool = tools->u.array.items[i];
                const char *tn = pi_json_value_string(tool, "name", "");
                const char *td = pi_json_value_string(tool, "description", "");
                char *combined = pi_asprintf("%s %s", tn, td);
                bool match = q[0] == '\0' || pi_fuzzy_match(q, combined).matches;
                free(combined);
                if (match) {
                    pi_json *entry = pi_json_new_object();
                    pi_json_object_set_cstr(entry, "name", tn);
                    pi_json_object_set_cstr(entry, "description", td);
                    pi_json_array_push(results, entry);
                    if (results->u.array.count >= 8) break;
                }
            }
        }
        free(q);
        return results;
    }
    if (strcmp(name, "describeTool") == 0) {
        pi_json *v = arg_count > 0 ? js_eval(st, args[0]) : NULL;
        char *query = js_to_string(v);
        pi_json_free(v);
        char *result = pi_codemode_render_declarations(st->context != NULL ? st->context->tools : NULL);
        char *out = pi_asprintf("%s\n\n%s", query, result != NULL ? result : "");
        free(result);
        free(query);
        pi_json *value = js_string_value(out);
        free(out);
        return value;
    }
    if (strcmp(name, "describeNamespace") == 0) {
        return pi_json_new_null();
    }
    if (strcmp(name, "String") == 0) {
        pi_json *v = arg_count > 0 ? js_eval(st, args[0]) : NULL;
        char *s = js_to_string(v);
        pi_json_free(v);
        pi_json *out = js_string_value(s);
        free(s);
        return out;
    }
    if (strcmp(name, "Number") == 0) {
        pi_json *v = arg_count > 0 ? js_eval(st, args[0]) : NULL;
        double n = js_number(v);
        pi_json_free(v);
        return pi_json_new_float(n);
    }
    if (strcmp(name, "Boolean") == 0) {
        pi_json *v = arg_count > 0 ? js_eval(st, args[0]) : NULL;
        bool b = js_truthy(v);
        pi_json_free(v);
        return pi_json_new_bool(b);
    }
    if (strcmp(name, "require") == 0) {
        js_fail(st, "require is not available in codemode");
        return NULL;
    }
    js_fail(st, "Unknown function");
    return NULL;
}

static size_t utf8_codepoints_dummy(const char *text, size_t len);

static pi_json *js_eval_member(js_state_t *st, js_node_t *node, pi_json **out_object) {
    const char *parts[8];
    size_t part_count = 0;
    if (js_tools_chain(node, (char **)parts, &part_count) != NULL) {
        if (out_object != NULL) *out_object = NULL;
        return NULL;
    }
    pi_json *object = js_eval(st, node->a);
    js_throw_if_error(st, object);
    if (st->error != NULL) {
        pi_json_free(object);
        return NULL;
    }
    if (out_object != NULL) *out_object = object;
    if (object == NULL) return NULL;
    if (object->type == PI_JSON_OBJECT) {
        return pi_json_copy(pi_json_object_get(object, node->text));
    }
    if (object->type == PI_JSON_ARRAY && strcmp(node->text, "length") == 0) {
        return pi_json_new_int((long long)object->u.array.count);
    }
    if (object->type == PI_JSON_STRING && strcmp(node->text, "length") == 0) {
        return pi_json_new_int((long long)utf8_codepoints_dummy(object->u.string.ptr, object->u.string.len));
    }
    return NULL;
}

static size_t utf8_codepoints_dummy(const char *text, size_t len) {
    size_t count = 0;
    for (size_t i = 0; i < len; ++i) {
        if (((unsigned char)text[i] & 0xC0) != 0x80) count++;
    }
    return count;
}

static pi_json *js_invoke_ast(js_state_t *st, js_node_t *fn, pi_json **args, size_t arg_count) {
    js_env_t *scope = env_new(st->global);
    js_env_t *saved = st->current;
    st->current = scope;
    for (size_t p = 0; p < fn->count; ++p) {
        const char *name = fn->names != NULL ? fn->names[p] : NULL;
        if (name == NULL) continue;
        if (strncmp(name, "...", 3) == 0) {
            pi_json *rest = pi_json_new_array();
            for (size_t a = p; a < arg_count; ++a) {
                pi_json_array_push(rest, args[a] != NULL ? pi_json_copy(args[a]) : pi_json_new_null());
            }
            env_define(scope, name + 3, rest);
            pi_json_free(rest);
            break;
        }
        env_define(scope, name, p < arg_count ? args[p] : NULL);
    }
    int saved_flow = st->flow;
    st->flow = 0;
    pi_json *saved_return = st->return_value;
    st->return_value = NULL;
    pi_json *result = NULL;
    if (fn->kind == N_ARROW && !fn->boolean) {
        result = js_eval(st, fn->a);
    } else {
        js_exec_stmt(st, fn->a);
        result = st->return_value;
        st->return_value = NULL;
    }
    st->return_value = saved_return;
    st->flow = saved_flow;
    st->current = saved;
    env_free(scope);
    return result;
}

static bool js_builtin_function_name(const char *name) {
    static const char *names[] = {
        "text", "exit", "store", "load", "image", "parseInt", "parseFloat", "isNaN",
        "api", "searchTools", "describeTool", "describeNamespace", "String", "Number",
        "Boolean", "require", NULL
    };
    for (size_t i = 0; names[i] != NULL; ++i) {
        if (strcmp(name, names[i]) == 0) return true;
    }
    return false;
}

static bool js_ident_callable(js_state_t *st, const char *name) {
    for (size_t i = 0; i < st->function_count; ++i) {
        if (strcmp(st->functions[i].name, name) == 0) return true;
    }
    if (js_builtin_function_name(name)) return true;
    pi_json *value = env_get(st->current, name);
    bool callable = value != NULL && value->type != PI_JSON_NULL;
    pi_json_free(value);
    return callable;
}

static pi_json *js_eval_call_impl(js_state_t *st, js_node_t *node) {
    js_node_t *callee = node->a;
    if (callee->kind == N_MEMBER) {
        char *chain_parts[8];
        size_t part_count = 0;
        const char *base = js_tools_chain(callee, chain_parts, &part_count);
        if (base != NULL) {
            char *joined = NULL;
            if (part_count == 1) joined = pi_strdup(chain_parts[0]);
            else {
                pi_buf_t buf;
                pi_buf_init(&buf);
                for (size_t i = 0; i < part_count; ++i) {
                    if (i > 0) pi_buf_append(&buf, "__");
                    pi_buf_append(&buf, chain_parts[i]);
                }
                joined = pi_buf_steal(&buf);
            }
            pi_json *result = js_call_tool(st, joined, node->list, node->count, node->count == 1 ? node->list[0] : NULL);
            free(joined);
            return result;
        }
        pi_json *object = NULL;
        pi_json *property = NULL;
        if (callee->a->kind == N_IDENT && strcmp(callee->a->text, "console") == 0) {
            pi_buf_t line;
            pi_buf_init(&line);
            for (size_t i = 0; i < node->count; ++i) {
                pi_json *v = js_eval(st, node->list[i]);
                char *s = NULL;
                if (v != NULL && v->type == PI_JSON_STRING) s = pi_strndup(v->u.string.ptr, v->u.string.len);
                else if (v != NULL) s = pi_json_dump(v, -1, NULL);
                else s = pi_strdup("undefined");
                if (i > 0) pi_buf_append_char(&line, ' ');
                pi_buf_append(&line, s != NULL ? s : "");
                free(s);
                pi_json_free(v);
            }
            pi_json_array_push_cstr(st->console_lines, pi_buf_cstr(&line));
            pi_buf_free(&line);
            return NULL;
        }
        const char *method = callee->text;
        if (callee->a->kind == N_IDENT && strcmp(callee->a->text, "JSON") == 0) {
            if (strcmp(method, "stringify") == 0 && node->count > 0) {
                pi_json *v = js_eval(st, node->list[0]);
                if (js_is_error_marker(v)) { pi_json_free(v); return NULL; }
                char *out = pi_json_dump(v, -1, NULL);
                pi_json_free(v);
                pi_json *result = js_string_value(out != NULL ? out : "");
                free(out);
                return result;
            }
            if (strcmp(method, "parse") == 0 && node->count > 0) {
                pi_json *v = js_eval(st, node->list[0]);
                char *text = js_to_string(v);
                pi_json_free(v);
                char *error = NULL;
                pi_json *parsed = pi_json_parse(text, strlen(text), &error);
                free(text);
                if (parsed == NULL) {
                    js_fail(st, error != NULL ? error : "JSON parse error");
                    free(error);
                    return NULL;
                }
                free(error);
                return parsed;
            }
            return NULL;
        }
        if (callee->a->kind == N_IDENT && strcmp(callee->a->text, "Object") == 0) {
            if (node->count > 0) {
                pi_json *v = js_eval(st, node->list[0]);
                if (strcmp(method, "keys") == 0) {
                    pi_json *out = pi_json_new_array();
                    if (v != NULL && v->type == PI_JSON_OBJECT) {
                        for (size_t i = 0; i < v->u.object.count; ++i) pi_json_array_push_cstr(out, v->u.object.pairs[i].key);
                    }
                    pi_json_free(v);
                    return out;
                }
                if (strcmp(method, "values") == 0) {
                    pi_json *out = pi_json_new_array();
                    if (v != NULL && v->type == PI_JSON_OBJECT) {
                        for (size_t i = 0; i < v->u.object.count; ++i) pi_json_array_push(out, pi_json_copy(v->u.object.pairs[i].value));
                    }
                    pi_json_free(v);
                    return out;
                }
                if (strcmp(method, "entries") == 0) {
                    pi_json *out = pi_json_new_array();
                    if (v != NULL && v->type == PI_JSON_OBJECT) {
                        for (size_t i = 0; i < v->u.object.count; ++i) {
                            pi_json *pair = pi_json_new_array();
                            pi_json_array_push_cstr(pair, v->u.object.pairs[i].key);
                            pi_json_array_push(pair, pi_json_copy(v->u.object.pairs[i].value));
                            pi_json_array_push(out, pair);
                        }
                    }
                    pi_json_free(v);
                    return out;
                }
                pi_json_free(v);
            }
            return NULL;
        }
        if (callee->a->kind == N_IDENT && strcmp(callee->a->text, "Array") == 0 && strcmp(method, "isArray") == 0) {
            pi_json *v = node->count > 0 ? js_eval(st, node->list[0]) : NULL;
            bool is_array = v != NULL && v->type == PI_JSON_ARRAY;
            pi_json_free(v);
            return pi_json_new_bool(is_array);
        }
        if (callee->a->kind == N_IDENT && strcmp(callee->a->text, "Promise") == 0) {
            if (strcmp(method, "allSettled") == 0 || strcmp(method, "all") == 0) {
                pi_json *input = node->count > 0 ? js_eval(st, node->list[0]) : NULL;
                if (input == NULL || input->type != PI_JSON_ARRAY) {
                    pi_json_free(input);
                    return pi_json_new_array();
                }
                pi_json *out = pi_json_new_array();
                for (size_t i = 0; i < input->u.array.count; ++i) {
                    const pi_json *item = input->u.array.items[i];
                    if (strcmp(method, "allSettled") == 0) {
                        pi_json *entry = pi_json_new_object();
                        if (js_is_error_marker(item)) {
                            pi_json_object_set_cstr(entry, "status", "rejected");
                            pi_json *reason = pi_json_new_object();
                            pi_json_object_set_cstr(reason, "name", "Error");
                            pi_json_object_set_cstr(reason, "message", pi_json_value_string(item, "__pi_error", "Error"));
                            pi_json_object_set(entry, "reason", reason);
                        } else {
                            pi_json_object_set_cstr(entry, "status", "fulfilled");
                            pi_json_object_set(entry, "value", pi_json_copy(item));
                        }
                        pi_json_array_push(out, entry);
                    } else {
                        if (js_is_error_marker(item)) {
                            js_fail(st, pi_json_value_string(item, "__pi_error", "Tool call failed"));
                        } else {
                            pi_json_array_push(out, pi_json_copy(item));
                        }
                    }
                }
                pi_json_free(input);
                return out;
            }
            if (strcmp(method, "resolve") == 0) {
                if (node->count > 0) return js_eval(st, node->list[0]);
                return NULL;
            }
            return NULL;
        }
        if (callee->a->kind == N_IDENT && strcmp(callee->a->text, "Number") == 0 && strcmp(method, "isNaN") == 0) {
            pi_json *v = node->count > 0 ? js_eval(st, node->list[0]) : NULL;
            double n = js_number(v);
            pi_json_free(v);
            return pi_json_new_bool(isnan(n));
        }
        property = js_eval_member(st, callee, &object);
        (void)property;
        if (object != NULL && object->type == PI_JSON_ARRAY) {
            if (strcmp(method, "join") == 0) {
                char *sep = pi_strdup(",");
                if (node->count > 0) {
                    pi_json *s = js_eval(st, node->list[0]);
                    free(sep);
                    sep = js_to_string(s);
                    pi_json_free(s);
                }
                pi_buf_t buf;
                pi_buf_init(&buf);
                for (size_t i = 0; i < object->u.array.count; ++i) {
                    if (i > 0) pi_buf_append(&buf, sep);
                    char *s = js_to_string(object->u.array.items[i]);
                    pi_buf_append(&buf, s);
                    free(s);
                }
                free(sep);
                pi_json_free(object);
                pi_json *result = js_string_value(pi_buf_cstr(&buf));
                pi_buf_free(&buf);
                return result;
            }
            if (strcmp(method, "slice") == 0) {
                long long start = 0;
                if (node->count > 0) {
                    pi_json *s = js_eval(st, node->list[0]);
                    start = (long long)js_number(s);
                    pi_json_free(s);
                }
                long long end = (long long)object->u.array.count;
                if (node->count > 1) {
                    pi_json *e = js_eval(st, node->list[1]);
                    end = (long long)js_number(e);
                    pi_json_free(e);
                }
                if (start < 0) start += (long long)object->u.array.count;
                if (end < 0) end += (long long)object->u.array.count;
                if (start < 0) start = 0;
                if (end > (long long)object->u.array.count) end = (long long)object->u.array.count;
                pi_json *out = pi_json_new_array();
                for (long long i = start; i < end; ++i) pi_json_array_push(out, pi_json_copy(object->u.array.items[i]));
                pi_json_free(object);
                return out;
            }
            if (strcmp(method, "push") == 0) {
                for (size_t i = 0; i < node->count; ++i) {
                    pi_json *v = js_eval(st, node->list[i]);
                    pi_json_array_push(object, pi_json_copy(v));
                    pi_json_free(v);
                }
                pi_json *len = pi_json_new_int((long long)object->u.array.count);
                pi_json_free(object);
                return len;
            }
            if (strcmp(method, "pop") == 0) {
                pi_json *out = NULL;
                if (object->u.array.count > 0) {
                    out = object->u.array.items[object->u.array.count - 1];
                    object->u.array.count--;
                } else out = pi_json_new_null();
                pi_json_free(object);
                return out;
            }
            if (strcmp(method, "map") == 0 || strcmp(method, "filter") == 0 ||
                strcmp(method, "forEach") == 0 || strcmp(method, "find") == 0 ||
                strcmp(method, "some") == 0 || strcmp(method, "every") == 0 ||
                strcmp(method, "reduce") == 0) {
                if (node->count < 1) {
                    pi_json_free(object);
                    return strcmp(method, "map") == 0 || strcmp(method, "filter") == 0 ? pi_json_new_array() : NULL;
                }
                js_node_t *callback = node->list[0];
                pi_json *mapped = (strcmp(method, "map") == 0 || strcmp(method, "filter") == 0) ? pi_json_new_array() : NULL;
                pi_json *reduced = NULL;
                if (strcmp(method, "reduce") == 0 && node->count > 1) {
                    reduced = js_eval(st, node->list[1]);
                }
                bool reduce_has_acc = reduced != NULL;
                bool some = false, every = true;
                for (size_t i = 0; i < object->u.array.count && st->error == NULL; ++i) {
                    if (strcmp(method, "reduce") == 0 && !reduce_has_acc) {
                        reduced = pi_json_copy(object->u.array.items[i]);
                        reduce_has_acc = true;
                        continue;
                    }
                    pi_json *args[4];
                    pi_json *index_arg = pi_json_new_int((long long)i);
                    if (strcmp(method, "reduce") == 0) {
                        args[0] = reduced;
                        args[1] = object->u.array.items[i];
                        args[2] = index_arg;
                        args[3] = object;
                    } else {
                        args[0] = object->u.array.items[i];
                        args[1] = index_arg;
                        args[2] = object;
                        args[3] = NULL;
                    }
                    size_t argc = strcmp(method, "reduce") == 0 ? 4 : 3;
                    pi_json *ret = js_invoke_ast(st, callback, args, argc);
                    pi_json_free(index_arg);
                    if (strcmp(method, "reduce") == 0) {
                        pi_json_free(reduced);
                        reduced = ret;
                    } else if (strcmp(method, "map") == 0) {
                        pi_json_array_push(mapped, ret != NULL ? ret : pi_json_new_null());
                    } else if (strcmp(method, "filter") == 0) {
                        if (js_truthy(ret)) pi_json_array_push(mapped, pi_json_copy(object->u.array.items[i]));
                        pi_json_free(ret);
                    } else if (strcmp(method, "forEach") == 0) {
                        pi_json_free(ret);
                    } else if (strcmp(method, "find") == 0) {
                        bool truthy = js_truthy(ret);
                        pi_json_free(ret);
                        if (truthy) {
                            pi_json *found = pi_json_copy(object->u.array.items[i]);
                            pi_json_free(object);
                            return found;
                        }
                    } else if (strcmp(method, "some") == 0) {
                        some = js_truthy(ret);
                        pi_json_free(ret);
                        if (some) break;
                    } else if (strcmp(method, "every") == 0) {
                        every = js_truthy(ret);
                        pi_json_free(ret);
                        if (!every) break;
                    }
                }
                pi_json_free(object);
                if (strcmp(method, "map") == 0 || strcmp(method, "filter") == 0) return mapped;
                if (strcmp(method, "reduce") == 0) return reduced;
                if (strcmp(method, "some") == 0) return pi_json_new_bool(some);
                if (strcmp(method, "every") == 0) return pi_json_new_bool(every);
                pi_json_free(mapped);
                return NULL;
            }
            if (strcmp(method, "includes") == 0 && node->count > 0) {
                pi_json *v = js_eval(st, node->list[0]);
                bool found = false;
                for (size_t i = 0; i < object->u.array.count; ++i) {
                    if (pi_json_equal(object->u.array.items[i], v)) { found = true; break; }
                }
                pi_json_free(v);
                pi_json_free(object);
                return pi_json_new_bool(found);
            }
            if (strcmp(method, "indexOf") == 0 && node->count > 0) {
                pi_json *v = js_eval(st, node->list[0]);
                long long found = -1;
                for (size_t i = 0; i < object->u.array.count; ++i) {
                    if (pi_json_equal(object->u.array.items[i], v)) { found = (long long)i; break; }
                }
                pi_json_free(v);
                pi_json_free(object);
                return pi_json_new_int(found);
            }
            pi_json_free(object);
            return NULL;
        }
        if (object != NULL && object->type == PI_JSON_STRING) {
            char *text = pi_strndup(object->u.string.ptr, object->u.string.len);
            pi_json_free(object);
            if (strcmp(method, "toUpperCase") == 0) {
                for (char *p = text; *p; ++p) *p = (char)toupper((unsigned char)*p);
                pi_json *out = js_string_value(text);
                free(text);
                return out;
            }
            if (strcmp(method, "toLowerCase") == 0) {
                for (char *p = text; *p; ++p) *p = (char)tolower((unsigned char)*p);
                pi_json *out = js_string_value(text);
                free(text);
                return out;
            }
            if (strcmp(method, "trim") == 0) {
                char *t = pi_str_trim_dup(text);
                pi_json *out = js_string_value(t);
                free(t);
                free(text);
                return out;
            }
            if (strcmp(method, "split") == 0) {
                char *sep = pi_strdup("");
                if (node->count > 0) {
                    pi_json *s = js_eval(st, node->list[0]);
                    free(sep);
                    sep = js_to_string(s);
                    pi_json_free(s);
                }
                pi_json *out = pi_json_new_array();
                if (sep[0] == '\0') {
                    size_t len = strlen(text);
                    for (size_t i = 0; i < len; ++i) {
                        char ch[2] = {text[i], '\0'};
                        pi_json_array_push_cstr(out, ch);
                    }
                } else {
                    const char *cursor = text;
                    size_t slen = strlen(sep);
                    for (;;) {
                        const char *hit = strstr(cursor, sep);
                        if (hit == NULL) {
                            pi_json_array_push_cstr(out, cursor);
                            break;
                        }
                        char *part = pi_strndup(cursor, (size_t)(hit - cursor));
                        pi_json_array_push_cstr(out, part);
                        free(part);
                        cursor = hit + slen;
                    }
                }
                free(sep);
                free(text);
                return out;
            }
            if (strcmp(method, "slice") == 0) {
                long long len = (long long)strlen(text);
                long long start = 0, end = len;
                if (node->count > 0) {
                    pi_json *s = js_eval(st, node->list[0]);
                    start = (long long)js_number(s);
                    pi_json_free(s);
                }
                if (node->count > 1) {
                    pi_json *e = js_eval(st, node->list[1]);
                    end = (long long)js_number(e);
                    pi_json_free(e);
                }
                if (start < 0) start += len;
                if (end < 0) end += len;
                if (start < 0) start = 0;
                if (end > len) end = len;
                if (end < start) end = start;
                char *part = pi_strndup(text + start, (size_t)(end - start));
                pi_json *out = js_string_value(part);
                free(part);
                free(text);
                return out;
            }
            if (strcmp(method, "includes") == 0 || strcmp(method, "startsWith") == 0 || strcmp(method, "endsWith") == 0) {
                pi_json *v = node->count > 0 ? js_eval(st, node->list[0]) : NULL;
                char *needle = js_to_string(v);
                bool result = false;
                if (strcmp(method, "includes") == 0) result = strstr(text, needle) != NULL;
                else if (strcmp(method, "startsWith") == 0) result = pi_str_startswith(text, needle);
                else result = pi_str_endswith(text, needle);
                free(needle);
                pi_json_free(v);
                free(text);
                return pi_json_new_bool(result);
            }
            if (strcmp(method, "indexOf") == 0) {
                pi_json *v = node->count > 0 ? js_eval(st, node->list[0]) : NULL;
                char *needle = js_to_string(v);
                const char *hit = strstr(text, needle);
                long long index = hit != NULL ? (long long)(hit - text) : -1;
                free(needle);
                pi_json_free(v);
                free(text);
                return pi_json_new_int(index);
            }
            if (strcmp(method, "replace") == 0 && node->count >= 2) {
                pi_json *a = js_eval(st, node->list[0]);
                pi_json *b = js_eval(st, node->list[1]);
                char *needle = js_to_string(a);
                char *repl = js_to_string(b);
                char *replaced = pi_str_replace_all(text, needle, repl);
                pi_json *out = js_string_value(replaced);
                free(needle);
                free(repl);
                free(replaced);
                pi_json_free(a);
                pi_json_free(b);
                free(text);
                return out;
            }
            if (strcmp(method, "repeat") == 0 && node->count > 0) {
                pi_json *v = js_eval(st, node->list[0]);
                int n = (int)js_number(v);
                pi_json_free(v);
                pi_buf_t buf;
                pi_buf_init(&buf);
                for (int i = 0; i < n; ++i) pi_buf_append(&buf, text);
                pi_json *out = js_string_value(pi_buf_cstr(&buf));
                pi_buf_free(&buf);
                free(text);
                return out;
            }
            free(text);
            return NULL;
        }
        if (object != NULL && (object->type == PI_JSON_FLOAT || object->type == PI_JSON_INT || object->type == PI_JSON_UINT)) {
            double number = js_number(object);
            pi_json_free(object);
            if (strcmp(method, "toFixed") == 0) {
                int digits = 0;
                if (node->count > 0) {
                    pi_json *v = js_eval(st, node->list[0]);
                    digits = (int)js_number(v);
                    pi_json_free(v);
                }
                char buf[128];
                snprintf(buf, sizeof(buf), "%.*f", digits, number);
                return js_string_value(buf);
            }
            return NULL;
        }
        pi_json_free(object);
        return NULL;
    }
    if (callee->kind == N_IDENT) {
        const char *name = callee->text;
        if (node->boolean && !js_ident_callable(st, name)) return NULL;
        for (size_t i = 0; i < st->function_count; ++i) {
            if (strcmp(st->functions[i].name, name) == 0) {
                pi_json **args = node->count > 0 ? pi_malloc(node->count * sizeof(pi_json *)) : NULL;
                for (size_t a = 0; a < node->count; ++a) args[a] = js_eval(st, node->list[a]);
                pi_json *result = js_invoke_ast(st, st->functions[i].node, args, node->count);
                for (size_t a = 0; a < node->count; ++a) pi_json_free(args[a]);
                free(args);
                return result;
            }
        }
        return js_call_builtin(st, name, node->list, node->count);
    }
    if (callee->kind == N_FUNC) {
        pi_json **args = node->count > 0 ? pi_malloc(node->count * sizeof(pi_json *)) : NULL;
        for (size_t a = 0; a < node->count; ++a) args[a] = js_eval(st, node->list[a]);
        pi_json *result = js_invoke_ast(st, callee, args, node->count);
        for (size_t a = 0; a < node->count; ++a) pi_json_free(args[a]);
        free(args);
        return result;
    }
    pi_json *callee_value = js_eval(st, callee);
    if (node->boolean && (callee_value == NULL || callee_value->type == PI_JSON_NULL)) {
        pi_json_free(callee_value);
        return NULL;
    }
    pi_json_free(callee_value);
    if (st->error == NULL) {
        js_fail(st, "Value is not a function");
    }
    return NULL;
}

static pi_json *js_eval_call(js_state_t *st, js_node_t *node) {
    bool has_spread = false;
    if (node != NULL && node->list != NULL) {
        for (size_t i = 0; i < node->count; ++i) {
            if (node->list[i] != NULL && node->list[i]->kind == N_SPREAD) {
                has_spread = true;
                break;
            }
        }
    }
    if (!has_spread) return js_eval_call_impl(st, node);
    js_node_t expanded = *node;
    expanded.list = NULL;
    expanded.count = 0;
    expanded.cap = 0;
    size_t cap = node->count + 4;
    expanded.list = pi_malloc(cap * sizeof(js_node_t *));
    js_node_t **synthetic = NULL;
    size_t synthetic_count = 0, synthetic_cap = 0;
    bool failed = false;
    for (size_t i = 0; i < node->count && !failed; ++i) {
        js_node_t *child = node->list[i];
        if (child == NULL || child->kind != N_SPREAD) {
            if (expanded.count == cap) {
                cap *= 2;
                expanded.list = pi_realloc(expanded.list, cap * sizeof(js_node_t *));
            }
            expanded.list[expanded.count++] = child;
            continue;
        }
        pi_json *value = js_eval(st, child->a);
        if (st->error != NULL) { pi_json_free(value); failed = true; break; }
        js_throw_if_error(st, value);
        if (st->error != NULL) { pi_json_free(value); failed = true; break; }
        if (value == NULL || value->type == PI_JSON_NULL) {
            pi_json_free(value);
            js_fail(st, "Spread value is not iterable");
            failed = true;
            break;
        }
        if (value->type == PI_JSON_ARRAY) {
            for (size_t j = 0; j < value->u.array.count; ++j) {
                if (synthetic_count == synthetic_cap) {
                    synthetic_cap = synthetic_cap == 0 ? 4 : synthetic_cap * 2;
                    synthetic = pi_realloc(synthetic, synthetic_cap * sizeof(js_node_t *));
                }
                js_node_t *item = node_new(N_VALUE);
                item->literal = pi_json_copy(value->u.array.items[j]);
                synthetic[synthetic_count++] = item;
                if (expanded.count == cap) {
                    cap *= 2;
                    expanded.list = pi_realloc(expanded.list, cap * sizeof(js_node_t *));
                }
                expanded.list[expanded.count++] = item;
            }
        } else if (value->type == PI_JSON_STRING) {
            for (size_t j = 0; j < value->u.string.len; ++j) {
                char ch[2] = {value->u.string.ptr[j], '\0'};
                if (synthetic_count == synthetic_cap) {
                    synthetic_cap = synthetic_cap == 0 ? 4 : synthetic_cap * 2;
                    synthetic = pi_realloc(synthetic, synthetic_cap * sizeof(js_node_t *));
                }
                js_node_t *item = node_new(N_VALUE);
                item->literal = js_string_value(ch);
                synthetic[synthetic_count++] = item;
                if (expanded.count == cap) {
                    cap *= 2;
                    expanded.list = pi_realloc(expanded.list, cap * sizeof(js_node_t *));
                }
                expanded.list[expanded.count++] = item;
            }
        } else {
            pi_json_free(value);
            js_fail(st, "Spread value is not iterable");
            failed = true;
            break;
        }
        pi_json_free(value);
    }
    pi_json *result = failed ? NULL : js_eval_call_impl(st, &expanded);
    for (size_t i = 0; i < synthetic_count; ++i) node_free(synthetic[i]);
    free(synthetic);
    free(expanded.list);
    return result;
}

static pi_json *js_eval_template(js_state_t *st, const char *raw) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    const char *p = raw;
    while (*p != '\0') {
        if (p[0] == '$' && p[1] == '{') {
            const char *start = p + 2;
            const char *end = start;
            int depth = 1;
            while (*end != '\0' && depth > 0) {
                if (*end == '{') depth++;
                else if (*end == '}') depth--;
                if (depth > 0) end++;
            }
            if (depth != 0) {
                char *embedded = pi_strndup(start, (size_t)(end - start));
                char *error = NULL;
                js_node_t *expr = parse_program_text(embedded, &error);
                free(embedded);
                if (expr == NULL) {
                    js_fail(st, error != NULL ? error : "Template parse error");
                    free(error);
                    pi_buf_free(&buf);
                    return NULL;
                }
                js_node_t *statement = expr->count > 0 ? expr->list[0] : NULL;
                pi_json *value = NULL;
                if (statement != NULL && statement->kind == N_EXPRSTMT) value = js_eval(st, statement->a);
                node_free(expr);
                char *text = js_to_string(value);
                pi_buf_append(&buf, text);
                free(text);
                pi_json_free(value);
                if (st->error != NULL) {
                    pi_buf_free(&buf);
                    return NULL;
                }
                p = end + 1;
            } else {
                pi_buf_append_char(&buf, *p++);
            }
        } else {
            pi_buf_append_char(&buf, *p++);
        }
    }
    pi_json *out = js_string_value(pi_buf_cstr(&buf));
    pi_buf_free(&buf);
    return out;
}

static pi_json *js_eval_assignment(js_state_t *st, js_node_t *node) {
    pi_json *right = js_eval(st, node->b);
    if (js_is_error_marker(right)) {
        js_throw_if_error(st, right);
        pi_json_free(right);
        return NULL;
    }
    pi_json *value = right;
    if (strcmp(node->op, "=") != 0) {
        pi_json *left_value = js_eval(st, node->a);
        double l = js_number(left_value);
        double r = js_number(right);
        double result = 0;
        if (strcmp(node->op, "+=") == 0) {
            if (left_value != NULL && left_value->type == PI_JSON_STRING) {
                char *ls = js_to_string(left_value);
                char *rs = js_to_string(right);
                char *joined = pi_asprintf("%s%s", ls, rs);
                free(ls); free(rs);
                pi_json_free(right);
                value = js_string_value(joined);
                free(joined);
            } else {
                result = l + r;
                pi_json_free(right);
                value = pi_json_new_float(result);
            }
        } else if (strcmp(node->op, "-=") == 0) { result = l - r; pi_json_free(right); value = pi_json_new_float(result); }
        else if (strcmp(node->op, "*=") == 0) { result = l * r; pi_json_free(right); value = pi_json_new_float(result); }
        else if (strcmp(node->op, "/=") == 0) { result = l / r; pi_json_free(right); value = pi_json_new_float(result); }
        else if (strcmp(node->op, "%=") == 0) { result = fmod(l, r); pi_json_free(right); value = pi_json_new_float(result); }
        pi_json_free(left_value);
    }
    if (node->a->kind == N_IDENT) {
        env_assign(st->current, node->a->text, value);
        return value;
    }
    if (node->a->kind == N_MEMBER) {
        pi_json *object = js_eval(st, node->a->a);
        if (object != NULL && object->type == PI_JSON_OBJECT) {
            pi_json_object_set(object, node->a->text, pi_json_copy(value));
        }
        pi_json_free(object);
        return value;
    }
    if (node->a->kind == N_INDEX) {
        pi_json *object = js_eval(st, node->a->a);
        pi_json *index = js_eval(st, node->a->b);
        if (object != NULL && object->type == PI_JSON_OBJECT) {
            char *key = js_to_string(index);
            pi_json_object_set(object, key, pi_json_copy(value));
            free(key);
        } else if (object != NULL && object->type == PI_JSON_ARRAY) {
            long long i = (long long)js_number(index);
            while ((long long)object->u.array.count <= i) pi_json_array_push(object, pi_json_new_null());
            if (i >= 0) {
                pi_json_free(object->u.array.items[i]);
                object->u.array.items[i] = pi_json_copy(value);
            }
        }
        pi_json_free(object);
        pi_json_free(index);
        return value;
    }
    pi_json_free(value);
    js_fail(st, "Invalid assignment target");
    return NULL;
}

static pi_json *js_eval_binary(js_state_t *st, js_node_t *node) {
    const char *op = node->op;
    if (strcmp(op, "&&") == 0) {
        pi_json *left = js_eval(st, node->a);
        if (!js_truthy(left)) return left;
        pi_json_free(left);
        return js_eval(st, node->b);
    }
    if (strcmp(op, "||") == 0) {
        pi_json *left = js_eval(st, node->a);
        if (js_truthy(left)) return left;
        pi_json_free(left);
        return js_eval(st, node->b);
    }
    if (strcmp(op, "??") == 0) {
        pi_json *left = js_eval(st, node->a);
        if (left == NULL || left->type == PI_JSON_NULL) {
            pi_json_free(left);
            return js_eval(st, node->b);
        }
        return left;
    }
    pi_json *left = js_eval(st, node->a);
    pi_json *right = js_eval(st, node->b);
    if (st->error != NULL) {
        pi_json_free(left);
        pi_json_free(right);
        return NULL;
    }
    js_throw_if_error(st, left);
    js_throw_if_error(st, right);
    if (st->error != NULL) {
        pi_json_free(left);
        pi_json_free(right);
        return NULL;
    }
    pi_json *result = NULL;
    if (strcmp(op, "+") == 0) {
        if ((left != NULL && left->type == PI_JSON_STRING) || (right != NULL && right->type == PI_JSON_STRING)) {
            char *ls = js_to_string(left);
            char *rs = js_to_string(right);
            char *joined = pi_asprintf("%s%s", ls, rs);
            free(ls); free(rs);
            result = js_string_value(joined);
            free(joined);
        } else result = pi_json_new_float(js_number(left) + js_number(right));
    } else if (strcmp(op, "-") == 0) result = pi_json_new_float(js_number(left) - js_number(right));
    else if (strcmp(op, "*") == 0) result = pi_json_new_float(js_number(left) * js_number(right));
    else if (strcmp(op, "/") == 0) result = pi_json_new_float(js_number(left) / js_number(right));
    else if (strcmp(op, "%") == 0) result = pi_json_new_float(fmod(js_number(left), js_number(right)));
    else if (strcmp(op, "==") == 0 || strcmp(op, "===") == 0) result = pi_json_new_bool(pi_json_equal(left, right) ||
        (left != NULL && right != NULL && (left->type == PI_JSON_INT || left->type == PI_JSON_FLOAT) &&
         (right->type == PI_JSON_INT || right->type == PI_JSON_FLOAT) && js_number(left) == js_number(right)));
    else if (strcmp(op, "!=") == 0 || strcmp(op, "!==") == 0) result = pi_json_new_bool(!(pi_json_equal(left, right) ||
        (left != NULL && right != NULL && (left->type == PI_JSON_INT || left->type == PI_JSON_FLOAT) &&
         (right->type == PI_JSON_INT || right->type == PI_JSON_FLOAT) && js_number(left) == js_number(right))));
    else if (strcmp(op, "<") == 0) {
        if (left != NULL && right != NULL && left->type == PI_JSON_STRING && right->type == PI_JSON_STRING)
            result = pi_json_new_bool(strcmp(left->u.string.ptr, right->u.string.ptr) < 0);
        else result = pi_json_new_bool(js_number(left) < js_number(right));
    } else if (strcmp(op, "<=") == 0) result = pi_json_new_bool(js_number(left) <= js_number(right));
    else if (strcmp(op, ">") == 0) result = pi_json_new_bool(js_number(left) > js_number(right));
    else if (strcmp(op, ">=") == 0) result = pi_json_new_bool(js_number(left) >= js_number(right));
    else if (strcmp(op, "in") == 0) {
        char *key = js_to_string(left);
        bool found = right != NULL && right->type == PI_JSON_OBJECT && pi_json_has(right, key);
        free(key);
        result = pi_json_new_bool(found);
    } else {
        pi_json_free(left);
        pi_json_free(right);
        js_fail(st, "Unsupported operator");
        return NULL;
    }
    pi_json_free(left);
    pi_json_free(right);
    return result;
}

static pi_json *js_eval_unary(js_state_t *st, js_node_t *node) {
    if (strcmp(node->op, "typeof") == 0) {
        pi_json *value = js_eval(st, node->a);
        const char *type = "undefined";
        if (value != NULL) {
            switch (value->type) {
                case PI_JSON_NULL: type = "object"; break;
                case PI_JSON_BOOL: type = "boolean"; break;
                case PI_JSON_INT:
                case PI_JSON_UINT:
                case PI_JSON_FLOAT: type = "number"; break;
                case PI_JSON_STRING: type = "string"; break;
                case PI_JSON_ARRAY:
                case PI_JSON_OBJECT: type = "object"; break;
            }
        }
        pi_json_free(value);
        return js_string_value(type);
    }
    pi_json *value = js_eval(st, node->a);
    if (strcmp(node->op, "await") == 0) {
        js_throw_if_error(st, value);
        return value;
    }
    if (strcmp(node->op, "void") == 0) {
        pi_json_free(value);
        return NULL;
    }
    if (strcmp(node->op, "!") == 0) {
        bool result = !js_truthy(value);
        pi_json_free(value);
        return pi_json_new_bool(result);
    }
    if (strcmp(node->op, "-") == 0) {
        double n = -js_number(value);
        pi_json_free(value);
        return pi_json_new_float(n);
    }
    if (strcmp(node->op, "+") == 0) {
        double n = js_number(value);
        pi_json_free(value);
        return pi_json_new_float(n);
    }
    if (strcmp(node->op, "++") == 0 || strcmp(node->op, "--") == 0) {
        if (node->a->kind == N_IDENT) {
            pi_json *old = env_get(st->current, node->a->text);
            double n = js_number(old) + (strcmp(node->op, "++") == 0 ? 1 : -1);
            pi_json_free(old);
            pi_json *new_value = pi_json_new_float(n);
            env_assign(st->current, node->a->text, new_value);
            pi_json_free(value);
            return new_value;
        }
        pi_json_free(value);
        return NULL;
    }
    pi_json_free(value);
    return NULL;
}

static pi_json *js_eval(js_state_t *st, js_node_t *node) {
    if (node == NULL || st->error != NULL || st->flow != 0) return NULL;
    st->steps++;
    if (st->deadline_ms > 0 && pi_monotonic_ms() > st->deadline_ms) {
        js_fail(st, "Script timed out");
        return NULL;
    }
    if (st->steps > 20000000) {
        js_fail(st, "Script step limit exceeded");
        return NULL;
    }
    switch (node->kind) {
        case N_NUMBER:
            if (isfinite(node->number) && floor(node->number) == node->number &&
                fabs(node->number) < 9007199254740992.0) {
                return pi_json_new_int((long long)node->number);
            }
            return pi_json_new_float(node->number);
        case N_STRING: return js_string_value(node->text);
        case N_BOOL: return pi_json_new_bool(node->boolean);
        case N_NULL: return pi_json_new_null();
        case N_UNDEFINED: return NULL;
        case N_VALUE: return node->literal != NULL ? pi_json_copy(node->literal) : NULL;
        case N_SPREAD: return NULL;
        case N_TEMPLATE: return js_eval_template(st, node->text);
        case N_IDENT: {
            if (strcmp(node->text, "undefined") == 0) return NULL;
            if (strcmp(node->text, "NaN") == 0) return pi_json_new_float(NAN);
            if (strcmp(node->text, "Infinity") == 0) return pi_json_new_float(INFINITY);
            pi_json *value = env_get(st->current, node->text);
            if (value == NULL && strcmp(node->text, "ALL_TOOLS") == 0) {
                pi_json *array = pi_json_new_array();
                const pi_json *tools = st->context != NULL ? st->context->tools : NULL;
                if (tools != NULL && tools->type == PI_JSON_ARRAY) {
                    for (size_t i = 0; i < tools->u.array.count; ++i) {
                        const pi_json *t = tools->u.array.items[i];
                        pi_json *entry = pi_json_new_object();
                        pi_json_object_set_cstr(entry, "name", pi_json_value_string(t, "name", ""));
                        pi_json_object_set_cstr(entry, "description", pi_json_value_string(t, "description", ""));
                        pi_json_array_push(array, entry);
                    }
                }
                return array;
            }
            return value;
        }
        case N_ARRAY: {
            pi_json *array = pi_json_new_array();
            for (size_t i = 0; i < node->count; ++i) {
                js_node_t *item = node->list[i];
                if (item != NULL && item->kind == N_SPREAD) {
                    pi_json *spread = js_eval(st, item->a);
                    if (st->error != NULL) { pi_json_free(spread); pi_json_free(array); return NULL; }
                    js_throw_if_error(st, spread);
                    if (st->error != NULL) { pi_json_free(spread); pi_json_free(array); return NULL; }
                    if (spread != NULL && spread->type == PI_JSON_ARRAY) {
                        for (size_t j = 0; j < spread->u.array.count; ++j) {
                            pi_json_array_push(array, pi_json_copy(spread->u.array.items[j]));
                        }
                    } else if (spread != NULL && spread->type == PI_JSON_STRING) {
                        for (size_t j = 0; j < spread->u.string.len; ++j) {
                            char ch[2] = {spread->u.string.ptr[j], '\0'};
                            pi_json_array_push(array, js_string_value(ch));
                        }
                    } else if (spread != NULL && spread->type != PI_JSON_NULL) {
                        js_fail(st, "Spread value is not iterable");
                    }
                    pi_json_free(spread);
                    if (st->error != NULL) { pi_json_free(array); return NULL; }
                    continue;
                }
                pi_json *value = js_eval(st, item);
                if (st->error != NULL) { pi_json_free(value); pi_json_free(array); return NULL; }
                if (value != NULL) pi_json_array_push(array, value); else pi_json_array_push(array, pi_json_new_null());
            }
            return array;
        }
        case N_OBJECT: {
            pi_json *object = pi_json_new_object();
            for (size_t i = 0; i < node->prop_count; ++i) {
                if (node->props[i].key == NULL) {
                    js_node_t *spread_node = node->props[i].value;
                    pi_json *spread = spread_node != NULL && spread_node->kind == N_SPREAD
                        ? js_eval(st, spread_node->a) : NULL;
                    if (st->error != NULL) { pi_json_free(spread); pi_json_free(object); return NULL; }
                    js_throw_if_error(st, spread);
                    if (st->error != NULL) { pi_json_free(spread); pi_json_free(object); return NULL; }
                    if (spread != NULL && spread->type == PI_JSON_OBJECT) {
                        for (size_t j = 0; j < spread->u.object.count; ++j) {
                            pi_json_object_set(object, spread->u.object.pairs[j].key,
                                               pi_json_copy(spread->u.object.pairs[j].value));
                        }
                    }
                    pi_json_free(spread);
                    continue;
                }
                pi_json *value = js_eval(st, node->props[i].value);
                if (st->error != NULL) { pi_json_free(value); pi_json_free(object); return NULL; }
                if (value != NULL) pi_json_object_set(object, node->props[i].key, value);
            }
            return object;
        }
        case N_MEMBER: {
            pi_json *object = NULL;
            pi_json *value = js_eval_member(st, node, &object);
            pi_json_free(object);
            js_throw_if_error(st, value);
            return value;
        }
        case N_INDEX: {
            pi_json *object = js_eval(st, node->a);
            if (st->error != NULL) { pi_json_free(object); return NULL; }
            js_throw_if_error(st, object);
            if (st->error != NULL) { pi_json_free(object); return NULL; }
            if (node->boolean && (object == NULL || object->type == PI_JSON_NULL)) {
                pi_json_free(object);
                return NULL;
            }
            pi_json *index = js_eval(st, node->b);
            if (st->error != NULL) { pi_json_free(object); pi_json_free(index); return NULL; }
            pi_json *value = NULL;
            if (object != NULL && object->type == PI_JSON_OBJECT) {
                char *key = js_to_string(index);
                value = pi_json_copy(pi_json_object_get(object, key));
                free(key);
            } else if (object != NULL && object->type == PI_JSON_ARRAY) {
                long long i = (long long)js_number(index);
                if (i >= 0 && (size_t)i < object->u.array.count) value = pi_json_copy(object->u.array.items[i]);
            } else if (object != NULL && object->type == PI_JSON_STRING) {
                long long i = (long long)js_number(index);
                if (i >= 0 && (size_t)i < object->u.string.len) {
                    char ch[2] = {object->u.string.ptr[i], '\0'};
                    value = js_string_value(ch);
                }
            }
            pi_json_free(object);
            pi_json_free(index);
            return value;
        }
        case N_CALL: return js_eval_call(st, node);
        case N_NEW: {
            if (node->a->kind == N_IDENT && strcmp(node->a->text, "Error") == 0) {
                pi_buf_t buf;
                pi_buf_init(&buf);
                for (size_t i = 0; i < node->count; ++i) {
                    pi_json *v = js_eval(st, node->list[i]);
                    char *s = js_to_string(v);
                    if (i > 0) pi_buf_append(&buf, " ");
                    pi_buf_append(&buf, s);
                    free(s);
                    pi_json_free(v);
                }
                pi_json *err = pi_json_new_object();
                pi_json_object_set(err, "name", js_string_value("Error"));
                pi_json_object_set(err, "message", js_string_value(pi_buf_cstr(&buf)));
                pi_buf_free(&buf);
                return err;
            }
            return js_eval_call(st, node);
        }
        case N_UNARY: return js_eval_unary(st, node);
        case N_BINARY: return js_eval_binary(st, node);
        case N_TERNARY: {
            pi_json *cond = js_eval(st, node->a);
            bool truthy = js_truthy(cond);
            pi_json_free(cond);
            return js_eval(st, truthy ? node->b : node->c);
        }
        case N_ASSIGN: return js_eval_assignment(st, node);
        case N_FUNC: {
            /* Return a marker object; only direct calls are supported. */
            return pi_json_new_object();
        }
        default:
            return NULL;
    }
}

static int js_exec_stmt(js_state_t *st, js_node_t *node);
static int js_exec_block(js_state_t *st, js_node_t *block);

static int js_exec_block_in_scope(js_state_t *st, js_node_t *block) {
    if (block == NULL) return 0;
    js_env_t *scope = env_new(st->current);
    js_env_t *saved = st->current;
    st->current = scope;
    int flow = js_exec_block(st, block);
    st->current = saved;
    env_free(scope);
    return flow;
}

static int js_exec_block(js_state_t *st, js_node_t *block) {
    if (block == NULL) return 0;
    for (size_t i = 0; i < block->count; ++i) {
        js_exec_stmt(st, block->list[i]);
        if (st->error != NULL || st->flow != 0) break;
    }
    return st->flow;
}

static int js_exec_stmt(js_state_t *st, js_node_t *node) {
    if (node == NULL || st->error != NULL) return 0;
    switch (node->kind) {
        case N_BLOCK:
            return js_exec_block_in_scope(st, node);
        case N_VAR: {
            pi_json *value = node->a != NULL ? js_eval(st, node->a) : NULL;
            if (st->error != NULL) { pi_json_free(value); return 0; }
            env_define(st->current, node->text, value);
            pi_json_free(value);
            return 0;
        }
        case N_EXPRSTMT: {
            pi_json *value = js_eval(st, node->a);
            if (st->error == NULL) js_throw_if_error(st, value);
            pi_json_free(value);
            return 0;
        }
        case N_RETURN: {
            pi_json *value = node->a != NULL ? js_eval(st, node->a) : NULL;
            if (st->error == NULL) js_throw_if_error(st, value);
            if (st->error != NULL) { pi_json_free(value); return 0; }
            st->return_value = value;
            st->flow = 1;
            return 1;
        }
        case N_IF: {
            pi_json *cond = js_eval(st, node->a);
            bool truthy = js_truthy(cond);
            pi_json_free(cond);
            if (st->error != NULL) return 0;
            if (truthy) return js_exec_block_in_scope(st, node->b);
            if (node->c != NULL) return js_exec_block_in_scope(st, node->c);
            return 0;
        }
        case N_WHILE: {
            int iterations = 0;
            while (st->error == NULL && st->flow == 0 && iterations++ < 1000000) {
                pi_json *cond = js_eval(st, node->a);
                bool truthy = js_truthy(cond);
                pi_json_free(cond);
                if (st->error != NULL || !truthy) break;
                int flow = js_exec_block_in_scope(st, node->b);
                if (flow == 2) { st->flow = 0; continue; }
                if (flow == 3) { st->flow = 0; break; }
                if (flow != 0) return flow;
            }
            return st->flow;
        }
        case N_FOROF: {
            pi_json *iterable = js_eval(st, node->b);
            if (st->error != NULL) { pi_json_free(iterable); return 0; }
            js_throw_if_error(st, iterable);
            if (iterable != NULL && iterable->type == PI_JSON_ARRAY) {
                for (size_t i = 0; i < iterable->u.array.count && st->error == NULL && st->flow == 0; ++i) {
                    env_define(st->current, node->a->text, iterable->u.array.items[i]);
                    int flow = js_exec_block_in_scope(st, node->extra);
                    if (flow == 2) { st->flow = 0; continue; }
                    if (flow == 3) { st->flow = 0; break; }
                    if (flow != 0) break;
                }
            } else if (iterable != NULL && iterable->type == PI_JSON_STRING) {
                for (size_t i = 0; i < iterable->u.string.len && st->error == NULL && st->flow == 0; ++i) {
                    char ch[2] = {iterable->u.string.ptr[i], '\0'};
                    pi_json *v = js_string_value(ch);
                    env_define(st->current, node->a->text, v);
                    pi_json_free(v);
                    int flow = js_exec_block_in_scope(st, node->extra);
                    if (flow == 2) { st->flow = 0; continue; }
                    if (flow == 3) { st->flow = 0; break; }
                    if (flow != 0) break;
                }
            }
            pi_json_free(iterable);
            return st->flow;
        }
        case N_FOR: {
            js_env_t *scope = env_new(st->current);
            js_env_t *saved = st->current;
            st->current = scope;
            if (node->a != NULL) js_exec_stmt(st, node->a);
            int iterations = 0;
            while (st->error == NULL && st->flow == 0 && iterations++ < 1000000) {
                if (node->b != NULL) {
                    pi_json *cond = js_eval(st, node->b);
                    bool truthy = js_truthy(cond);
                    pi_json_free(cond);
                    if (st->error != NULL || !truthy) break;
                }
                int flow = js_exec_block_in_scope(st, node->extra);
                if (flow == 2) { st->flow = 0; }
                else if (flow == 3) { st->flow = 0; break; }
                else if (flow != 0) break;
                if (node->c != NULL) {
                    pi_json *step = js_eval(st, node->c);
                    pi_json_free(step);
                }
            }
            st->current = saved;
            env_free(scope);
            return st->flow;
        }
        case N_BREAK:
            st->flow = 2;
            return 2;
        case N_CONTINUE:
            st->flow = 3;
            return 3;
        case N_THROW: {
            pi_json *value = js_eval(st, node->a);
            char *text = js_to_string(value);
            pi_json_free(value);
            if (st->error == NULL) js_fail(st, text);
            free(text);
            return 0;
        }
        case N_TRY: {
            js_exec_block_in_scope(st, node->a);
            if (st->error != NULL && node->b != NULL) {
                char *message = pi_strdup(st->error);
                free(st->error);
                st->error = NULL;
                pi_json *err_obj = pi_json_new_object();
                pi_json_object_set_cstr(err_obj, "name", "Error");
                pi_json_object_set_cstr(err_obj, "message", message);
                if (node->text != NULL) env_define(st->current, node->text, err_obj);
                pi_json_free(err_obj);
                free(message);
                js_exec_block_in_scope(st, node->b);
            }
            return st->flow;
        }
        case N_FUNCDECL: {
            if (st->function_count == st->function_cap) {
                size_t cap = st->function_cap == 0 ? 8 : st->function_cap * 2;
                st->functions = pi_realloc(st->functions, cap * sizeof(js_function_t));
                st->function_cap = cap;
            }
            st->functions[st->function_count].name = pi_strdup(node->text != NULL ? node->text : "");
            st->functions[st->function_count].node = node;
            st->function_count++;
            return 0;
        }
        default:
            return 0;
    }
}

void pi_codemode_result_init(pi_codemode_result_t *result) {
    memset(result, 0, sizeof(*result));
    result->details = pi_json_new_object();
}

void pi_codemode_result_free(pi_codemode_result_t *result) {
    if (result == NULL) return;
    free(result->text);
    pi_json_free(result->details);
    memset(result, 0, sizeof(*result));
}

static char *format_number_value(const pi_json *value) {
    if (value != NULL && value->type == PI_JSON_STRING) return pi_strndup(value->u.string.ptr, value->u.string.len);
    return js_to_string(value);
}

int pi_codemode_run(const char *script, const pi_codemode_context_t *context,
                    pi_codemode_result_t *result, char **error) {
    pi_codemode_result_init(result);
    if (error != NULL) *error = NULL;
    uint64_t start = pi_monotonic_ms();
    result->wall_time_ms = 0;
    if (script == NULL) {
        result->text = pi_strdup("Script failed\nScript error: missing script");
        result->is_error = true;
        if (error != NULL) *error = pi_strdup("missing script");
        return -1;
    }
    long max_output_tokens = 10000;
    uint64_t timeout_ms = 0;
    const char *first_line_end = strchr(script, '\n');
    if (pi_str_startswith(script, "// @options:")) {
        size_t line_len = first_line_end != NULL ? (size_t)(first_line_end - script) : strlen(script);
        char *line = pi_strndup(script + 13, line_len - 13);
        char *perr = NULL;
        pi_json *opts = pi_json_parse(line, strlen(line), &perr);
        free(perr);
        if (opts != NULL) {
            max_output_tokens = (long)pi_json_value_int(opts, "max_output_tokens", 10000);
            timeout_ms = (uint64_t)pi_json_value_int(opts, "timeout_ms", 0);
            pi_json_free(opts);
        }
        free(line);
        script = first_line_end != NULL ? first_line_end + 1 : "";
    }
    char *parse_error = NULL;
    js_node_t *program = parse_program_text(script, &parse_error);
    if (program == NULL) {
        result->is_error = true;
        char *msg = pi_strdup(parse_error != NULL ? parse_error : "Parse error");
        result->text = pi_asprintf("Script failed in 0ms\nScript error: %s", msg);
        if (error != NULL) *error = pi_strdup(msg);
        free(msg);
        free(parse_error);
        return -1;
    }
    js_state_t st;
    memset(&st, 0, sizeof(st));
    st.context = context;
    st.global = env_new(NULL);
    st.current = st.global;
    st.outputs = pi_json_new_array();
    st.console_lines = pi_json_new_array();
    st.images = pi_json_new_array();
    st.store_dirty = pi_json_new_array();
    st.start_ms = start;
    if (timeout_ms > 0) st.deadline_ms = start + timeout_ms;
    for (size_t i = 0; i < program->count && st.error == NULL && st.flow == 0; ++i) {
        js_exec_stmt(&st, program->list[i]);
    }
    if (st.flow == 1 && st.return_value != NULL) {
        char *text = format_number_value(st.return_value);
        pi_json_array_push_cstr(st.outputs, text != NULL ? text : "");
        free(text);
    }
    double wall = (double)(pi_monotonic_ms() - start);
    result->wall_time_ms = wall;
    result->tool_calls = st.tool_calls;
    pi_buf_t out;
    pi_buf_init(&out);
    if (st.error == NULL) {
        pi_buf_appendf(&out, "Script completed in %.0fms\n", wall);
    } else {
        pi_buf_appendf(&out, "Script failed in %.0fms\n", wall);
    }
    size_t output_count = st.outputs->u.array.count;
    for (size_t i = 0; i < output_count; ++i) {
        const pi_json *item = st.outputs->u.array.items[i];
        const char *text = item != NULL && item->type == PI_JSON_STRING ? item->u.string.ptr : "";
        if (output_count > 1) pi_buf_appendf(&out, "==> text %zu/%zu <==\n", i + 1, output_count);
        pi_buf_append(&out, text);
        if (text[0] == '\0' || text[strlen(text) - 1] != '\n') pi_buf_append_char(&out, '\n');
    }
    if (st.images->u.array.count > 0) {
        pi_buf_appendf(&out, "[%zu image(s) generated]\n", st.images->u.array.count);
        pi_json_object_set(result->details, "images", pi_json_copy(st.images));
    }
    if (st.console_lines->u.array.count > 0) {
        pi_buf_append(&out, "<console_output>\n");
        for (size_t i = 0; i < st.console_lines->u.array.count; ++i) {
            const pi_json *line_item = st.console_lines->u.array.items[i];
            pi_buf_append(&out, line_item != NULL && line_item->type == PI_JSON_STRING ? line_item->u.string.ptr : "");
            pi_buf_append_char(&out, '\n');
        }
        pi_buf_append(&out, "</console_output>\n");
    }
    if (st.error != NULL) {
        pi_buf_appendf(&out, "Script error: %s\n", st.error);
        result->is_error = true;
        if (error != NULL) *error = pi_strdup(st.error);
    }
    if (max_output_tokens > 0) {
        size_t max_chars = (size_t)max_output_tokens * 4;
        if (out.len > max_chars && max_chars > 200) {
            size_t head = max_chars / 2;
            size_t tail = max_chars - head - 40;
            pi_buf_t truncated;
            pi_buf_init(&truncated);
            pi_buf_append_n(&truncated, out.data, head);
            pi_buf_append(&truncated, "\n... (output truncated) ...\n");
            pi_buf_append_n(&truncated, out.data + out.len - tail, tail);
            pi_buf_free(&out);
            out = truncated;
        }
    }
    result->text = pi_buf_steal(&out);
    if (st.store_dirty->u.array.count > 0) {
        pi_json_object_set(result->details, "storeKeys", pi_json_copy(st.store_dirty));
    }
    for (size_t i = 0; i < st.function_count; ++i) free(st.functions[i].name);
    free(st.functions);
    pi_json_free(st.outputs);
    pi_json_free(st.console_lines);
    pi_json_free(st.images);
    pi_json_free(st.store_dirty);
    pi_json_free(st.return_value);
    free(st.error);
    env_free(st.global);
    node_free(program);
    return result->is_error ? -1 : 0;
}

char *pi_codemode_to_identifier(const char *name) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    if (name == NULL || name[0] == '\0') return pi_strdup("_");
    bool valid_first = isalpha((unsigned char)name[0]) || name[0] == '_' || name[0] == '$';
    if (!valid_first) pi_buf_append_char(&buf, '_');
    for (const char *p = name; *p != '\0'; ++p) {
        if (isalnum((unsigned char)*p) || *p == '_' || *p == '$') pi_buf_append_char(&buf, *p);
        else pi_buf_append_char(&buf, '_');
    }
    return pi_buf_steal(&buf);
}

char *pi_codemode_render_declarations(const pi_json *tools) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_buf_append(&buf, "declare const tools: {\n");
    if (tools != NULL && tools->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < tools->u.array.count; ++i) {
            const pi_json *tool = tools->u.array.items[i];
            if (tool == NULL || tool->type != PI_JSON_OBJECT) continue;
            char *ident = pi_codemode_to_identifier(pi_json_value_string(tool, "name", ""));
            pi_buf_appendf(&buf, "  %s(args: unknown): Promise<unknown>;\n", ident);
            free(ident);
        }
    }
    pi_buf_append(&buf, "};");
    return pi_buf_steal(&buf);
}
