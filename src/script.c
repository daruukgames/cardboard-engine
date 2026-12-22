/*
 * Cardboard Engine - lightweight embedded scripting for game rules, UI
 * actions and event hooks.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <ctype.h>
#include <math.h>

#define SCRIPT_MAX_TOKENS 8192
#define SCRIPT_MAX_FUNCTIONS 64
#define SCRIPT_MAX_PARAMS 8
#define SCRIPT_MAX_HOSTS 64
#define SCRIPT_MAX_DEPTH 64
#define SCRIPT_MAX_STEPS 1000000
#define SCRIPT_ERROR_MAX 160

typedef enum script_token_kind {
    TOK_EOF = 0,
    TOK_NUMBER,
    TOK_IDENT,
    TOK_STRING,
    TOK_PUNCT,
    TOK_OP
} script_token_kind;

typedef struct script_token {
    script_token_kind kind;
    char text[48];
    double number;
    int line;
} script_token;

typedef enum script_node_kind {
    NODE_NUMBER = 0,
    NODE_VAR,
    NODE_UNARY,
    NODE_BINARY,
    NODE_ASSIGN,
    NODE_CALL,
    NODE_BLOCK,
    NODE_IF,
    NODE_WHILE,
    NODE_RETURN,
    NODE_FUNC,
    NODE_EXPR_STMT
} script_node_kind;

typedef struct script_node script_node;

struct script_node {
    script_node_kind kind;
    int line;
    double number;
    char name[48];
    char op[4];
    script_node *left;
    script_node *right;
    script_node *third;
    script_node *next;          /* sibling in blocks / argument lists */
    script_node *args;         /* call arguments */
    char params[SCRIPT_MAX_PARAMS][48];
    int param_count;
};

typedef struct script_var {
    char name[48];
    double value;
    struct script_var *next;
} script_var;

typedef struct script_scope {
    script_var *vars;
    struct script_scope *parent;
} script_scope;

typedef struct script_function {
    char name[48];
    char params[SCRIPT_MAX_PARAMS][48];
    int param_count;
    script_node *body;
} script_function;

typedef struct script_host {
    char name[48];
    ce_script_host_fn fn;
    void *user;
} script_host;

typedef struct script_program_owner {
    script_node *program;
    struct script_program_owner *next;
} script_program_owner;

struct ce_script {
    script_token tokens[SCRIPT_MAX_TOKENS];
    int token_count;
    script_node *program;
    script_program_owner *programs;
    script_function functions[SCRIPT_MAX_FUNCTIONS];
    int function_count;
    script_host hosts[SCRIPT_MAX_HOSTS];
    int host_count;
    script_var *globals;
    int line;
    int steps;
    int depth;
    bool returning;
    double return_value;
    bool failed;
    int error_line;
    char error_message[SCRIPT_ERROR_MAX];
};

static void script_error(ce_script *script, int line, const char *message)
{
    if (script == NULL || script->failed)
        return;
    script->failed = true;
    script->error_line = line;
    snprintf(script->error_message, sizeof(script->error_message), "%s", message);
}

static script_node *node_new(script_node_kind kind, int line)
{
    script_node *node = (script_node *)calloc(1, sizeof(*node));
    if (node != NULL) {
        node->kind = kind;
        node->line = line;
    }
    return node;
}

static void node_free(script_node *node)
{
    while (node != NULL) {
        script_node *next = node->next;
        node_free(node->left);
        node_free(node->right);
        node_free(node->third);
        node_free(node->args);
        free(node);
        node = next;
    }
}

static bool is_ident_start(char c)
{
    return isalpha((unsigned char)c) || c == '_';
}

static bool is_ident_char(char c)
{
    return isalnum((unsigned char)c) || c == '_';
}

static bool tokenize(ce_script *script, const char *source)
{
    script->token_count = 0;
    const char *p = source;
    int line = 1;
    while (*p != '\0') {
        if (*p == '\n') {
            line++;
            p++;
            continue;
        }
        if (isspace((unsigned char)*p)) {
            p++;
            continue;
        }
        if (*p == '/' && p[1] == '/') {
            while (*p != '\0' && *p != '\n')
                p++;
            continue;
        }
        if (*p == '#') {
            while (*p != '\0' && *p != '\n')
                p++;
            continue;
        }
        if (*p == '/' && p[1] == '*') {
            p += 2;
            while (*p != '\0' && !(*p == '*' && p[1] == '/')) {
                if (*p == '\n')
                    line++;
                p++;
            }
            if (*p == '\0') {
                script_error(script, line, "unterminated comment");
                return false;
            }
            p += 2;
            continue;
        }
        if (script->token_count >= SCRIPT_MAX_TOKENS - 1) {
            script_error(script, line, "script has too many tokens");
            return false;
        }
        script_token *token = &script->tokens[script->token_count];
        memset(token, 0, sizeof(*token));
        token->line = line;
        if (isdigit((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1]))) {
            char *end = NULL;
            token->kind = TOK_NUMBER;
            token->number = strtod(p, &end);
            if (end == p || !isfinite(token->number)) {
                script_error(script, line, "invalid number");
                return false;
            }
            p = end;
        } else if (is_ident_start(*p)) {
            size_t length = 0;
            token->kind = TOK_IDENT;
            while (is_ident_char(*p)) {
                if (length + 1 < sizeof(token->text))
                    token->text[length++] = *p;
                p++;
            }
            token->text[length] = '\0';
        } else if (*p == '"') {
            p++;
            size_t length = 0;
            token->kind = TOK_STRING;
            while (*p != '\0' && *p != '"') {
                char c = *p++;
                if (c == '\\' && *p != '\0') {
                    char escape = *p++;
                    if (escape == 'n') c = '\n';
                    else if (escape == 't') c = '\t';
                    else c = escape;
                }
                if (length + 1 < sizeof(token->text))
                    token->text[length++] = c;
                if (c == '\n')
                    line++;
            }
            if (*p != '"') {
                script_error(script, line, "unterminated string");
                return false;
            }
            p++;
            token->text[length] = '\0';
        } else {
            const char *two = NULL;
            if ((p[0] == '=' && p[1] == '=') || (p[0] == '!' && p[1] == '=') ||
                (p[0] == '<' && p[1] == '=') || (p[0] == '>' && p[1] == '=') ||
                (p[0] == '&' && p[1] == '&') || (p[0] == '|' && p[1] == '|') ||
                (p[0] == '+' && p[1] == '=') || (p[0] == '-' && p[1] == '=') ||
                (p[0] == '*' && p[1] == '=') || (p[0] == '/' && p[1] == '='))
                two = p;
            if (two != NULL) {
                token->kind = TOK_OP;
                token->text[0] = p[0];
                token->text[1] = p[1];
                token->text[2] = '\0';
                p += 2;
            } else if (strchr("+-*/%<>=!", *p) != NULL) {
                token->kind = TOK_OP;
                token->text[0] = *p;
                token->text[1] = '\0';
                p++;
            } else if (strchr("(){}[],;", *p) != NULL) {
                token->kind = TOK_PUNCT;
                token->text[0] = *p;
                token->text[1] = '\0';
                p++;
            } else {
                script_error(script, line, "unexpected character");
                return false;
            }
        }
        script->token_count++;
    }
    script_token *eof = &script->tokens[script->token_count++];
    memset(eof, 0, sizeof(*eof));
    eof->kind = TOK_EOF;
    eof->line = line;
    return true;
}

typedef struct script_parser {
    ce_script *script;
    int pos;
} script_parser;

static const script_token *peek(script_parser *parser)
{
    return &parser->script->tokens[parser->pos];
}

static const script_token *advance(script_parser *parser)
{
    const script_token *token = &parser->script->tokens[parser->pos];
    if (token->kind != TOK_EOF)
        parser->pos++;
    return token;
}

static bool is_punct(const script_token *token, const char *text)
{
    return token->kind == TOK_PUNCT && strcmp(token->text, text) == 0;
}

static bool is_op(const script_token *token, const char *text)
{
    return (token->kind == TOK_OP) && strcmp(token->text, text) == 0;
}

static bool is_keyword(const script_token *token, const char *text)
{
    return token->kind == TOK_IDENT && strcmp(token->text, text) == 0;
}

static bool expect_punct(script_parser *parser, const char *text)
{
    if (!is_punct(peek(parser), text)) {
        char message[64];
        snprintf(message, sizeof(message), "expected '%s'", text);
        script_error(parser->script, peek(parser)->line, message);
        return false;
    }
    advance(parser);
    return true;
}

static script_node *parse_expression(script_parser *parser, int min_precedence);

static script_node *parse_primary(script_parser *parser)
{
    const script_token *token = peek(parser);
    int line = token->line;
    if (token->kind == TOK_NUMBER) {
        advance(parser);
        script_node *node = node_new(NODE_NUMBER, line);
        if (node == NULL)
            return NULL;
        node->number = token->number;
        return node;
    }
    if (token->kind == TOK_STRING) {
        advance(parser);
        script_node *node = node_new(NODE_NUMBER, line);
        if (node == NULL)
            return NULL;
        node->number = 0.0;
        return node;
    }
    if (is_keyword(token, "true") || is_keyword(token, "false")) {
        advance(parser);
        script_node *node = node_new(NODE_NUMBER, line);
        if (node == NULL)
            return NULL;
        node->number = is_keyword(token, "true") ? 1.0 : 0.0;
        return node;
    }
    if (token->kind == TOK_IDENT) {
        advance(parser);
        if (is_punct(peek(parser), "(")) {
            advance(parser);
            script_node *node = node_new(NODE_CALL, line);
            if (node == NULL)
                return NULL;
            snprintf(node->name, sizeof(node->name), "%s", token->text);
            script_node **tail = &node->args;
            if (!is_punct(peek(parser), ")")) {
                for (;;) {
                    script_node *arg = parse_expression(parser, 0);
                    if (arg == NULL) {
                        node_free(node);
                        return NULL;
                    }
                    *tail = arg;
                    tail = &arg->next;
                    if (is_punct(peek(parser), ",")) {
                        advance(parser);
                        continue;
                    }
                    break;
                }
            }
            if (!expect_punct(parser, ")")) {
                node_free(node);
                return NULL;
            }
            return node;
        }
        script_node *node = node_new(NODE_VAR, line);
        if (node == NULL)
            return NULL;
        snprintf(node->name, sizeof(node->name), "%s", token->text);
        return node;
    }
    if (is_punct(token, "(")) {
        advance(parser);
        script_node *node = parse_expression(parser, 0);
        if (node == NULL || !expect_punct(parser, ")")) {
            node_free(node);
            return NULL;
        }
        return node;
    }
    if (is_op(token, "-") || is_op(token, "!")) {
        advance(parser);
        script_node *operand = parse_primary(parser);
        if (operand == NULL)
            return NULL;
        script_node *node = node_new(NODE_UNARY, line);
        if (node == NULL) {
            node_free(operand);
            return NULL;
        }
        snprintf(node->op, sizeof(node->op), "%s", token->text);
        node->left = operand;
        return node;
    }
    script_error(parser->script, line, "expected expression");
    return NULL;
}

static int precedence(const script_token *token)
{
    if (token->kind != TOK_OP)
        return -1;
    if (strcmp(token->text, "||") == 0) return 1;
    if (strcmp(token->text, "&&") == 0) return 2;
    if (strcmp(token->text, "==") == 0 || strcmp(token->text, "!=") == 0) return 3;
    if (strcmp(token->text, "<") == 0 || strcmp(token->text, "<=") == 0 ||
        strcmp(token->text, ">") == 0 || strcmp(token->text, ">=") == 0) return 4;
    if (strcmp(token->text, "+") == 0 || strcmp(token->text, "-") == 0) return 5;
    if (strcmp(token->text, "*") == 0 || strcmp(token->text, "/") == 0 ||
        strcmp(token->text, "%") == 0) return 6;
    return -1;
}

static script_node *parse_expression(script_parser *parser, int min_precedence)
{
    script_node *left = parse_primary(parser);
    if (left == NULL)
        return NULL;
    while (left->kind == NODE_VAR && is_op(peek(parser), "=")) {
        advance(parser);
        script_node *value = parse_expression(parser, 1);
        if (value == NULL) {
            node_free(left);
            return NULL;
        }
        script_node *assign = node_new(NODE_ASSIGN, left->line);
        if (assign == NULL) {
            node_free(left);
            node_free(value);
            return NULL;
        }
        snprintf(assign->name, sizeof(assign->name), "%s", left->name);
        assign->left = value;
        node_free(left);
        left = assign;
    }
    for (;;) {
        const script_token *token = peek(parser);
        int prec = precedence(token);
        if (prec < min_precedence)
            break;
        advance(parser);
        script_node *right = parse_expression(parser, prec + 1);
        if (right == NULL) {
            node_free(left);
            return NULL;
        }
        script_node *binary = node_new(NODE_BINARY, token->line);
        if (binary == NULL) {
            node_free(left);
            node_free(right);
            return NULL;
        }
        snprintf(binary->op, sizeof(binary->op), "%s", token->text);
        binary->left = left;
        binary->right = right;
        left = binary;
    }
    if (is_op(peek(parser), "+=") || is_op(peek(parser), "-=") ||
        is_op(peek(parser), "*=") || is_op(peek(parser), "/=")) {
        const script_token *token = advance(parser);
        if (left->kind != NODE_VAR) {
            script_error(parser->script, token->line, "invalid assignment target");
            node_free(left);
            return NULL;
        }
        script_node *rhs = parse_expression(parser, 1);
        if (rhs == NULL) {
            node_free(left);
            return NULL;
        }
        script_node *binary = node_new(NODE_BINARY, token->line);
        script_node *target = node_new(NODE_VAR, left->line);
        if (binary == NULL || target == NULL) {
            node_free(binary);
            node_free(target);
            node_free(left);
            node_free(rhs);
            return NULL;
        }
        snprintf(target->name, sizeof(target->name), "%s", left->name);
        binary->op[0] = token->text[0];
        binary->op[1] = '\0';
        binary->left = target;
        binary->right = rhs;
        script_node *assign = node_new(NODE_ASSIGN, left->line);
        if (assign == NULL) {
            node_free(binary);
            node_free(left);
            return NULL;
        }
        snprintf(assign->name, sizeof(assign->name), "%s", left->name);
        assign->left = binary;
        node_free(left);
        left = assign;
    }
    return left;
}

static script_node *parse_statement(script_parser *parser);

static script_node *parse_block(script_parser *parser)
{
    int line = peek(parser)->line;
    if (!expect_punct(parser, "{"))
        return NULL;
    script_node *block = node_new(NODE_BLOCK, line);
    if (block == NULL)
        return NULL;
    script_node **tail = &block->left;
    while (!is_punct(peek(parser), "}")) {
        if (peek(parser)->kind == TOK_EOF) {
            script_error(parser->script, line, "unterminated block");
            node_free(block);
            return NULL;
        }
        script_node *statement = parse_statement(parser);
        if (statement == NULL) {
            node_free(block);
            return NULL;
        }
        *tail = statement;
        tail = &statement->next;
    }
    advance(parser);
    return block;
}

static script_node *parse_statement(script_parser *parser)
{
    const script_token *token = peek(parser);
    int line = token->line;
    if (is_punct(token, ";")) {
        advance(parser);
        script_node *empty = node_new(NODE_BLOCK, line);
        return empty;
    }
    if (is_punct(token, "{"))
        return parse_block(parser);
    if (is_keyword(token, "let") || is_keyword(token, "var")) {
        advance(parser);
        if (peek(parser)->kind != TOK_IDENT) {
            script_error(parser->script, line, "expected variable name");
            return NULL;
        }
        const script_token *name = advance(parser);
        script_node *value = NULL;
        if (is_op(peek(parser), "=")) {
            advance(parser);
            value = parse_expression(parser, 0);
            if (value == NULL)
                return NULL;
        } else {
            value = node_new(NODE_NUMBER, line);
            if (value == NULL)
                return NULL;
            value->number = 0.0;
        }
        script_node *assign = node_new(NODE_ASSIGN, line);
        if (assign == NULL) {
            node_free(value);
            return NULL;
        }
        snprintf(assign->name, sizeof(assign->name), "%s", name->text);
        assign->left = value;
        if (is_punct(peek(parser), ";"))
            advance(parser);
        return assign;
    }
    if (is_keyword(token, "fn")) {
        advance(parser);
        if (peek(parser)->kind != TOK_IDENT) {
            script_error(parser->script, line, "expected function name");
            return NULL;
        }
        const script_token *name = advance(parser);
        script_node *node = node_new(NODE_FUNC, line);
        if (node == NULL)
            return NULL;
        snprintf(node->name, sizeof(node->name), "%s", name->text);
        if (!expect_punct(parser, "(")) {
            node_free(node);
            return NULL;
        }
        if (!is_punct(peek(parser), ")")) {
            for (;;) {
                if (peek(parser)->kind != TOK_IDENT) {
                    script_error(parser->script, peek(parser)->line,
                                 "expected parameter name");
                    node_free(node);
                    return NULL;
                }
                if (node->param_count >= SCRIPT_MAX_PARAMS) {
                    script_error(parser->script, peek(parser)->line,
                                 "too many parameters");
                    node_free(node);
                    return NULL;
                }
                snprintf(node->params[node->param_count++],
                         sizeof(node->params[0]), "%s", advance(parser)->text);
                if (is_punct(peek(parser), ",")) {
                    advance(parser);
                    continue;
                }
                break;
            }
        }
        if (!expect_punct(parser, ")") || !expect_punct(parser, "{")) {
            node_free(node);
            return NULL;
        }
        /* parse_block expects to consume the opening brace, so parse its
         * contents inline to keep the header consumed above consistent. */
        script_node *body = node_new(NODE_BLOCK, peek(parser)->line);
        if (body == NULL) {
            node_free(node);
            return NULL;
        }
        script_node **tail = &body->left;
        while (!is_punct(peek(parser), "}")) {
            if (peek(parser)->kind == TOK_EOF) {
                script_error(parser->script, line, "unterminated function");
                node_free(body);
                node_free(node);
                return NULL;
            }
            script_node *statement = parse_statement(parser);
            if (statement == NULL) {
                node_free(body);
                node_free(node);
                return NULL;
            }
            *tail = statement;
            tail = &statement->next;
        }
        advance(parser);
        node->left = body;
        return node;
    }
    if (is_keyword(token, "if")) {
        advance(parser);
        if (!expect_punct(parser, "("))
            return NULL;
        script_node *condition = parse_expression(parser, 0);
        if (condition == NULL || !expect_punct(parser, ")")) {
            node_free(condition);
            return NULL;
        }
        script_node *then_branch = parse_statement(parser);
        if (then_branch == NULL) {
            node_free(condition);
            return NULL;
        }
        script_node *node = node_new(NODE_IF, line);
        if (node == NULL) {
            node_free(condition);
            node_free(then_branch);
            return NULL;
        }
        node->left = condition;
        node->right = then_branch;
        if (is_keyword(peek(parser), "else")) {
            advance(parser);
            node->third = parse_statement(parser);
            if (node->third == NULL) {
                node_free(node);
                return NULL;
            }
        }
        return node;
    }
    if (is_keyword(token, "while")) {
        advance(parser);
        if (!expect_punct(parser, "("))
            return NULL;
        script_node *condition = parse_expression(parser, 0);
        if (condition == NULL || !expect_punct(parser, ")")) {
            node_free(condition);
            return NULL;
        }
        script_node *body = parse_statement(parser);
        if (body == NULL) {
            node_free(condition);
            return NULL;
        }
        script_node *node = node_new(NODE_WHILE, line);
        if (node == NULL) {
            node_free(condition);
            node_free(body);
            return NULL;
        }
        node->left = condition;
        node->right = body;
        return node;
    }
    if (is_keyword(token, "return")) {
        advance(parser);
        script_node *value = NULL;
        if (!is_punct(peek(parser), ";") && !is_punct(peek(parser), "}") &&
            peek(parser)->kind != TOK_EOF) {
            value = parse_expression(parser, 0);
            if (value == NULL)
                return NULL;
        } else {
            value = node_new(NODE_NUMBER, line);
            if (value == NULL)
                return NULL;
            value->number = 0.0;
        }
        if (is_punct(peek(parser), ";"))
            advance(parser);
        script_node *node = node_new(NODE_RETURN, line);
        if (node == NULL) {
            node_free(value);
            return NULL;
        }
        node->left = value;
        return node;
    }
    script_node *expression = parse_expression(parser, 0);
    if (expression == NULL)
        return NULL;
    if (is_punct(peek(parser), ";"))
        advance(parser);
    script_node *statement = node_new(NODE_EXPR_STMT, line);
    if (statement == NULL) {
        node_free(expression);
        return NULL;
    }
    statement->left = expression;
    return statement;
}

static void var_free(script_var *var)
{
    while (var != NULL) {
        script_var *next = var->next;
        free(var);
        var = next;
    }
}

static script_var *scope_find_local(script_scope *scope, const char *name)
{
    for (script_var *var = scope->vars; var != NULL; var = var->next)
        if (strcmp(var->name, name) == 0)
            return var;
    return NULL;
}

static script_var *scope_find(script_scope *scope, const char *name)
{
    for (script_scope *current = scope; current != NULL; current = current->parent) {
        script_var *var = scope_find_local(current, name);
        if (var != NULL)
            return var;
    }
    return NULL;
}

static bool scope_set(ce_script *script, script_scope *scope, const char *name,
                      double *value, bool *found)
{
    script_var *var = scope_find(scope, name);
    if (var == NULL) {
        var = (script_var *)calloc(1, sizeof(*var));
        if (var == NULL) {
            script_error(script, script->line, "out of memory");
            return false;
        }
        snprintf(var->name, sizeof(var->name), "%s", name);
        var->next = scope->vars;
        scope->vars = var;
    }
    if (value != NULL)
        var->value = *value;
    if (found != NULL)
        *found = true;
    return true;
}

static bool eval(ce_script *script, script_node *node, script_scope *scope,
                 int call_depth, double *out);

static bool eval_call(ce_script *script, script_node *node, script_scope *scope,
                      int call_depth, double *out)
{
    double args[SCRIPT_MAX_PARAMS];
    int arg_count = 0;
    for (script_node *arg = node->args; arg != NULL; arg = arg->next) {
        if (arg_count >= SCRIPT_MAX_PARAMS) {
            script_error(script, node->line, "too many arguments");
            return false;
        }
        if (!eval(script, arg, scope, call_depth, &args[arg_count]))
            return false;
        arg_count++;
    }
    for (int i = 0; i < script->host_count; ++i) {
        if (strcmp(script->hosts[i].name, node->name) == 0) {
            double result = 0.0;
            if (!script->hosts[i].fn(script, node->name, args, arg_count, &result,
                                     script->hosts[i].user)) {
                script_error(script, node->line, "host call failed");
                return false;
            }
            *out = result;
            return true;
        }
    }
    if (strcmp(node->name, "abs") == 0 && arg_count == 1) { *out = fabs(args[0]); return true; }
    if (strcmp(node->name, "floor") == 0 && arg_count == 1) { *out = floor(args[0]); return true; }
    if (strcmp(node->name, "ceil") == 0 && arg_count == 1) { *out = ceil(args[0]); return true; }
    if (strcmp(node->name, "sqrt") == 0 && arg_count == 1) { *out = sqrt(args[0] > 0 ? args[0] : 0); return true; }
    if (strcmp(node->name, "sin") == 0 && arg_count == 1) { *out = sin(args[0]); return true; }
    if (strcmp(node->name, "cos") == 0 && arg_count == 1) { *out = cos(args[0]); return true; }
    if (strcmp(node->name, "min") == 0 && arg_count == 2) { *out = args[0] < args[1] ? args[0] : args[1]; return true; }
    if (strcmp(node->name, "max") == 0 && arg_count == 2) { *out = args[0] > args[1] ? args[0] : args[1]; return true; }
    if (strcmp(node->name, "clamp") == 0 && arg_count == 3) {
        *out = args[0] < args[1] ? args[1] : (args[0] > args[2] ? args[2] : args[0]);
        return true;
    }
    if (strcmp(node->name, "print") == 0)
        { *out = 0.0; return true; }
    for (int i = 0; i < script->function_count; ++i) {
        script_function *fn = &script->functions[i];
        if (strcmp(fn->name, node->name) != 0)
            continue;
        if (arg_count != fn->param_count) {
            script_error(script, node->line, "wrong number of arguments");
            return false;
        }
        if (call_depth >= SCRIPT_MAX_DEPTH) {
            script_error(script, node->line, "call depth exceeded");
            return false;
        }
        script_scope frame;
        memset(&frame, 0, sizeof(frame));
        script_scope globals;
        memset(&globals, 0, sizeof(globals));
        globals.vars = script->globals;
        frame.parent = &globals;
        for (int p = 0; p < fn->param_count; ++p) {
            if (!scope_set(script, &frame, fn->params[p], &args[p], NULL)) {
                var_free(frame.vars);
                return false;
            }
        }
        bool saved_returning = script->returning;
        double saved_value = script->return_value;
        script->returning = false;
        script->return_value = 0.0;
        double ignored = 0.0;
        bool ok = eval(script, fn->body, &frame, call_depth + 1, &ignored);
        double result = script->return_value;
        script->returning = saved_returning;
        script->return_value = saved_value;
        var_free(frame.vars);
        if (!ok)
            return false;
        *out = result;
        return true;
    }
    script_error(script, node->line, "unknown function");
    return false;
}

static bool eval(ce_script *script, script_node *node, script_scope *scope,
                 int call_depth, double *out)
{
    if (script->failed)
        return false;
    script->line = node->line;
    if (++script->steps > SCRIPT_MAX_STEPS) {
        script_error(script, node->line, "step limit exceeded");
        return false;
    }
    switch (node->kind) {
    case NODE_NUMBER:
        *out = node->number;
        return true;
    case NODE_VAR: {
        script_var *var = scope_find(scope, node->name);
        if (var == NULL) {
            script_error(script, node->line, "unknown variable");
            return false;
        }
        *out = var->value;
        return true;
    }
    case NODE_UNARY: {
        double value = 0.0;
        if (!eval(script, node->left, scope, call_depth, &value))
            return false;
        if (strcmp(node->op, "-") == 0)
            *out = -value;
        else
            *out = value == 0.0 ? 1.0 : 0.0;
        return true;
    }
    case NODE_BINARY: {
        double left = 0.0, right = 0.0;
        if (!eval(script, node->left, scope, call_depth, &left))
            return false;
        if (strcmp(node->op, "&&") == 0) {
            if (left == 0.0) { *out = 0.0; return true; }
            if (!eval(script, node->right, scope, call_depth, &right))
                return false;
            *out = right != 0.0 ? 1.0 : 0.0;
            return true;
        }
        if (strcmp(node->op, "||") == 0) {
            if (left != 0.0) { *out = 1.0; return true; }
            if (!eval(script, node->right, scope, call_depth, &right))
                return false;
            *out = right != 0.0 ? 1.0 : 0.0;
            return true;
        }
        if (!eval(script, node->right, scope, call_depth, &right))
            return false;
        if (strcmp(node->op, "+") == 0) *out = left + right;
        else if (strcmp(node->op, "-") == 0) *out = left - right;
        else if (strcmp(node->op, "*") == 0) *out = left * right;
        else if (strcmp(node->op, "/") == 0) {
            if (right == 0.0) {
                script_error(script, node->line, "division by zero");
                return false;
            }
            *out = left / right;
        } else if (strcmp(node->op, "%") == 0) {
            if (right == 0.0) {
                script_error(script, node->line, "division by zero");
                return false;
            }
            *out = fmod(left, right);
        } else if (strcmp(node->op, "==") == 0) *out = left == right ? 1.0 : 0.0;
        else if (strcmp(node->op, "!=") == 0) *out = left != right ? 1.0 : 0.0;
        else if (strcmp(node->op, "<") == 0) *out = left < right ? 1.0 : 0.0;
        else if (strcmp(node->op, "<=") == 0) *out = left <= right ? 1.0 : 0.0;
        else if (strcmp(node->op, ">") == 0) *out = left > right ? 1.0 : 0.0;
        else if (strcmp(node->op, ">=") == 0) *out = left >= right ? 1.0 : 0.0;
        else {
            script_error(script, node->line, "unknown operator");
            return false;
        }
        return true;
    }
    case NODE_ASSIGN: {
        double value = 0.0;
        if (!eval(script, node->left, scope, call_depth, &value))
            return false;
        if (!scope_set(script, scope, node->name, &value, NULL))
            return false;
        *out = value;
        return true;
    }
    case NODE_CALL:
        return eval_call(script, node, scope, call_depth, out);
    case NODE_EXPR_STMT:
        return eval(script, node->left, scope, call_depth, out);
    case NODE_BLOCK: {
        script_scope block;
        memset(&block, 0, sizeof(block));
        block.parent = scope;
        double ignored = 0.0;
        for (script_node *statement = node->left; statement != NULL;
             statement = statement->next) {
            if (!eval(script, statement, &block, call_depth, &ignored) ||
                script->returning) {
                var_free(block.vars);
                return !script->failed;
            }
        }
        var_free(block.vars);
        *out = 0.0;
        return true;
    }
    case NODE_IF: {
        double condition = 0.0;
        if (!eval(script, node->left, scope, call_depth, &condition))
            return false;
        if (condition != 0.0)
            return eval(script, node->right, scope, call_depth, out);
        if (node->third != NULL)
            return eval(script, node->third, scope, call_depth, out);
        *out = 0.0;
        return true;
    }
    case NODE_WHILE:
        for (;;) {
            double condition = 0.0;
            if (!eval(script, node->left, scope, call_depth, &condition))
                return false;
            if (condition == 0.0)
                break;
            double ignored = 0.0;
            if (!eval(script, node->right, scope, call_depth, &ignored) ||
                script->returning) {
                if (script->failed)
                    return false;
                break;
            }
        }
        *out = 0.0;
        return true;
    case NODE_RETURN:
        if (call_depth == 0) {
            script_error(script, node->line, "return outside function");
            return false;
        }
        if (!eval(script, node->left, scope, call_depth, &script->return_value))
            return false;
        script->returning = true;
        *out = script->return_value;
        return true;
    case NODE_FUNC:
        *out = 0.0;
        return true;
    }
    script_error(script, node->line, "invalid node");
    return false;
}

ce_script *ce_script_create(void)
{
    return (ce_script *)calloc(1, sizeof(ce_script));
}

void ce_script_destroy(ce_script *script)
{
    if (script == NULL)
        return;
    script_program_owner *owner = script->programs;
    while (owner != NULL) {
        script_program_owner *next = owner->next;
        node_free(owner->program);
        free(owner);
        owner = next;
    }
    var_free(script->globals);
    free(script);
}

bool ce_script_register_host(ce_script *script, const char *name,
                             ce_script_host_fn fn, void *user)
{
    if (script == NULL || name == NULL || name[0] == '\0' || fn == NULL ||
        strlen(name) >= sizeof(script->hosts[0].name))
        return false;
    for (int i = 0; i < script->host_count; ++i) {
        if (strcmp(script->hosts[i].name, name) == 0) {
            script->hosts[i].fn = fn;
            script->hosts[i].user = user;
            return true;
        }
    }
    if (script->host_count >= SCRIPT_MAX_HOSTS)
        return false;
    script_host *host = &script->hosts[script->host_count++];
    snprintf(host->name, sizeof(host->name), "%s", name);
    host->fn = fn;
    host->user = user;
    return true;
}

static bool exec_source(ce_script *script, const char *source)
{
    if (script == NULL || source == NULL)
        return false;
    script->failed = false;
    script->error_line = 0;
    script->error_message[0] = '\0';
    script->returning = false;
    script->return_value = 0.0;
    script->steps = 0;

    if (!tokenize(script, source))
        return false;
    script_parser parser;
    parser.script = script;
    parser.pos = 0;
    script_node *program = node_new(NODE_BLOCK, 1);
    if (program == NULL) {
        script_error(script, 1, "out of memory");
        return false;
    }
    script_node **tail = &program->left;
    while (peek(&parser)->kind != TOK_EOF) {
        script_node *statement = parse_statement(&parser);
        if (statement == NULL) {
            node_free(program);
            return false;
        }
        if (statement->kind == NODE_FUNC) {
            /* Redefining a function replaces the previous binding; its old
             * body stays owned by the earlier program until destroy. */
            script_function *fn = NULL;
            for (int i = 0; i < script->function_count; ++i) {
                if (strcmp(script->functions[i].name, statement->name) == 0) {
                    fn = &script->functions[i];
                    break;
                }
            }
            if (fn == NULL) {
                if (script->function_count >= SCRIPT_MAX_FUNCTIONS) {
                    script_error(script, statement->line, "too many functions");
                    node_free(statement);
                    node_free(program);
                    return false;
                }
                fn = &script->functions[script->function_count++];
            }
            snprintf(fn->name, sizeof(fn->name), "%s", statement->name);
            fn->param_count = statement->param_count;
            for (int i = 0; i < statement->param_count; ++i)
                snprintf(fn->params[i], sizeof(fn->params[i]), "%s",
                         statement->params[i]);
            fn->body = statement->left;
            statement->left = NULL;
            node_free(statement);
            continue;
        }
        *tail = statement;
        tail = &statement->next;
    }
    script_program_owner *owner =
        (script_program_owner *)calloc(1, sizeof(*owner));
    if (owner == NULL) {
        script_error(script, 1, "out of memory");
        node_free(program);
        return false;
    }
    owner->program = program;
    owner->next = script->programs;
    script->programs = owner;
    script->program = program;
    script_scope globals;
    memset(&globals, 0, sizeof(globals));
    globals.vars = script->globals;
    double ignored = 0.0;
    bool ok = true;
    /* Top-level statements execute directly in the persistent global scope so
     * declarations survive for later exec/call operations. */
    for (script_node *statement = program->left; statement != NULL;
         statement = statement->next) {
        if (!eval(script, statement, &globals, 0, &ignored) || script->failed) {
            ok = false;
            break;
        }
    }
    script->globals = globals.vars;
    return ok && !script->failed;
}

bool ce_script_exec(ce_script *script, const char *source)
{
    if (script == NULL || source == NULL) {
        if (script != NULL)
            script_error(script, 0, "invalid arguments");
        return false;
    }
    return exec_source(script, source);
}

bool ce_script_call(ce_script *script, const char *function, const double *args,
                    int arg_count, double *result_out)
{
    if (script == NULL || function == NULL || arg_count < 0 || arg_count > SCRIPT_MAX_PARAMS ||
        (arg_count > 0 && args == NULL)) {
        if (script != NULL)
            script_error(script, 0, "invalid arguments");
        return false;
    }
    script->failed = false;
    script->error_line = 0;
    script->error_message[0] = '\0';
    script->steps = 0;
    for (int i = 0; i < script->function_count; ++i) {
        script_function *fn = &script->functions[i];
        if (strcmp(fn->name, function) != 0)
            continue;
        if (arg_count != fn->param_count) {
            script_error(script, 0, "wrong number of arguments");
            return false;
        }
        script_scope frame;
        memset(&frame, 0, sizeof(frame));
        for (int p = 0; p < fn->param_count; ++p) {
            double value = args[p];
            if (!scope_set(script, &frame, fn->params[p], &value, NULL)) {
                var_free(frame.vars);
                return false;
            }
        }
        /* Chain to a scope wrapping globals so callers see global variables
         * without the frame being able to clobber the script's globals list. */
        script_scope globals;
        memset(&globals, 0, sizeof(globals));
        globals.vars = script->globals;
        frame.parent = &globals;
        script->returning = false;
        script->return_value = 0.0;
        double ignored = 0.0;
        bool ok = eval(script, fn->body, &frame, 1, &ignored);
        double value = script->return_value;
        script->returning = false;
        var_free(frame.vars);
        if (!ok || script->failed) {
            script->globals = globals.vars;
            return false;
        }
        script->globals = globals.vars;
        if (result_out != NULL)
            *result_out = value;
        return true;
    }
    script_error(script, 0, "unknown function");
    return false;
}

bool ce_script_get_number(const ce_script *script, const char *name, double *out)
{
    if (script == NULL || name == NULL)
        return false;
    for (script_var *var = script->globals; var != NULL; var = var->next) {
        if (strcmp(var->name, name) == 0) {
            if (out != NULL)
                *out = var->value;
            return true;
        }
    }
    return false;
}

bool ce_script_set_number(ce_script *script, const char *name, double value)
{
    if (script == NULL || name == NULL || name[0] == '\0' ||
        strlen(name) >= sizeof(script->globals[0].name))
        return false;
    for (script_var *var = script->globals; var != NULL; var = var->next) {
        if (strcmp(var->name, name) == 0) {
            var->value = value;
            return true;
        }
    }
    script_var *var = (script_var *)calloc(1, sizeof(*var));
    if (var == NULL)
        return false;
    snprintf(var->name, sizeof(var->name), "%s", name);
    var->value = value;
    var->next = script->globals;
    script->globals = var;
    return true;
}

int ce_script_error_line(const ce_script *script)
{
    return script != NULL ? script->error_line : 0;
}

const char *ce_script_error_message(const ce_script *script)
{
    return script != NULL ? script->error_message : "no script";
}
