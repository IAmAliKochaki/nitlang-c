#include "parser.h"

enum {
    PRECEDENCE_LOWEST = 1,
    PRECEDENCE_EQUALITY = 1,
    PRECEDENCE_COMPARISON,
    PRECEDENCE_SUM,
    PRECEDENCE_PRODUCT,
    PRECEDENCE_PREFIX,
    PRECEDENCE_CALL,
    MAX_EXPRESSION_DEPTH = 256,
};

typedef struct {
    Lexer lexer;
    Token current;
    Ast *ast;
    ParseResult result;
    unsigned nesting;
} Parser;

static void report(Parser *parser, ParseStatus status, Token token,
                   const char *message)
{
    if (parser->result.status == PARSE_OK) {
        parser->result = (ParseResult){status, token.position, message};
    }
}

static Token advance(Parser *parser)
{
    Token previous = parser->current;
    parser->current = lexer_next(&parser->lexer);
    if (parser->current.kind == TOKEN_ERROR) {
        report(parser, PARSE_SYNTAX_ERROR, parser->current, parser->current.error);
    }
    return previous;
}

static bool expect(Parser *parser, TokenKind kind, const char *message)
{
    if (parser->current.kind != kind) {
        report(parser, PARSE_SYNTAX_ERROR, parser->current, message);
        return false;
    }
    advance(parser);
    return true;
}

static void skip_newlines(Parser *parser)
{
    while (parser->current.kind == TOKEN_NEWLINE) {
        advance(parser);
    }
}

static bool at_separator(const Parser *parser)
{
    return parser->current.kind == TOKEN_NEWLINE ||
           parser->current.kind == TOKEN_SEMICOLON;
}

static AstNode *new_node(Parser *parser, AstKind kind, Token token,
                         unsigned child_height)
{
    if (parser->result.status != PARSE_OK) {
        return NULL;
    }
    if (child_height >= MAX_EXPRESSION_DEPTH) {
        report(parser, PARSE_SYNTAX_ERROR, token, "expression is too deeply nested");
        return NULL;
    }

    AstNode *node = ast_new_node(parser->ast, kind, token);
    if (!node) {
        report(parser, PARSE_OUT_OF_MEMORY, token, "not enough memory to build AST");
        return NULL;
    }
    node->height = child_height + 1;
    return node;
}

static unsigned max_height(unsigned first, unsigned second)
{
    return first > second ? first : second;
}

static int precedence(TokenKind kind)
{
    switch (kind) {
    case TOKEN_EQUAL:
    case TOKEN_NOT_EQUAL:
        return PRECEDENCE_EQUALITY;
    case TOKEN_LESS:
    case TOKEN_LESS_EQUAL:
    case TOKEN_GREATER:
    case TOKEN_GREATER_EQUAL:
        return PRECEDENCE_COMPARISON;
    case TOKEN_PLUS:
    case TOKEN_MINUS:
        return PRECEDENCE_SUM;
    case TOKEN_STAR:
    case TOKEN_SLASH:
        return PRECEDENCE_PRODUCT;
    case TOKEN_LEFT_PAREN:
        return PRECEDENCE_CALL;
    default:
        return 0;
    }
}

static AstNode *parse_expression(Parser *parser, int minimum, bool multiline);

static AstNode *parse_prefix(Parser *parser, bool multiline)
{
    Token token = parser->current;
    switch (token.kind) {
    case TOKEN_INTEGER:
    case TOKEN_STRING:
    case TOKEN_TRUE:
    case TOKEN_FALSE:
        advance(parser);
        return new_node(parser, AST_LITERAL, token, 0);
    case TOKEN_IDENTIFIER:
        advance(parser);
        return new_node(parser, AST_IDENTIFIER, token, 0);
    case TOKEN_MINUS: {
        advance(parser);
        AstNode *operand = parse_expression(parser, PRECEDENCE_PREFIX, multiline);
        if (!operand) {
            return NULL;
        }
        AstNode *node = new_node(parser, AST_UNARY, token, operand->height);
        if (node) {
            node->as.unary.operand = operand;
        }
        return node;
    }
    case TOKEN_LEFT_PAREN: {
        advance(parser);
        AstNode *expression = parse_expression(parser, PRECEDENCE_LOWEST, true);
        if (!expression || !expect(parser, TOKEN_RIGHT_PAREN, "expected ')' after expression")) {
            return NULL;
        }
        return expression;
    }
    default:
        report(parser, PARSE_SYNTAX_ERROR, token, "expected expression");
        return NULL;
    }
}

static AstNode *parse_call(Parser *parser, Token open, AstNode *callee)
{
    AstNode *arguments = NULL;
    AstNode **tail = &arguments;
    unsigned height = callee->height;

    skip_newlines(parser);
    if (parser->current.kind != TOKEN_RIGHT_PAREN) {
        for (;;) {
            AstNode *argument = parse_expression(parser, PRECEDENCE_LOWEST, true);
            if (!argument) {
                return NULL;
            }
            height = max_height(height, argument->height);
            *tail = argument;
            tail = &argument->next;
            if (parser->current.kind != TOKEN_COMMA) {
                break;
            }
            advance(parser);
        }
    }

    if (!expect(parser, TOKEN_RIGHT_PAREN, "expected ')' after arguments")) {
        return NULL;
    }
    AstNode *call = new_node(parser, AST_CALL, open, height);
    if (call) {
        call->as.call.callee = callee;
        call->as.call.arguments = arguments;
    }
    return call;
}

static AstNode *parse_expression_body(Parser *parser, int minimum, bool multiline)
{
    if (multiline) {
        skip_newlines(parser);
    }
    AstNode *left = parse_prefix(parser, multiline);
    while (left && parser->result.status == PARSE_OK) {
        if (multiline) {
            skip_newlines(parser);
        }
        int next_precedence = precedence(parser->current.kind);
        if (next_precedence < minimum) {
            break;
        }

        Token operator = advance(parser);
        if (operator.kind == TOKEN_LEFT_PAREN) {
            left = parse_call(parser, operator, left);
            continue;
        }

        skip_newlines(parser);
        AstNode *right = parse_expression(parser, next_precedence + 1, multiline);
        if (!right) {
            return NULL;
        }
        unsigned height = max_height(left->height, right->height);
        AstNode *binary = new_node(parser, AST_BINARY, operator, height);
        if (!binary) {
            return NULL;
        }
        binary->as.binary.left = left;
        binary->as.binary.right = right;
        left = binary;
    }
    return left;
}

static AstNode *parse_expression(Parser *parser, int minimum, bool multiline)
{
    if (parser->nesting == MAX_EXPRESSION_DEPTH) {
        report(parser, PARSE_SYNTAX_ERROR, parser->current, "expression is too deeply nested");
        return NULL;
    }
    ++parser->nesting;
    AstNode *expression = parse_expression_body(parser, minimum, multiline);
    --parser->nesting;
    return expression;
}

static AstNode *parse_let(Parser *parser)
{
    advance(parser);
    Token name = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected variable name after 'let'")) {
        return NULL;
    }

    Token annotation = {0};
    if (parser->current.kind == TOKEN_COLON) {
        advance(parser);
        annotation = parser->current;
        switch (annotation.kind) {
        case TOKEN_INT_TYPE:
        case TOKEN_BOOL_TYPE:
        case TOKEN_STRING_TYPE:
            advance(parser);
            break;
        default:
            report(parser, PARSE_SYNTAX_ERROR, annotation, "expected int, bool, or string");
            return NULL;
        }
    }

    if (!expect(parser, TOKEN_ASSIGN, "expected '=' in variable declaration")) {
        return NULL;
    }
    skip_newlines(parser);
    AstNode *initializer = parse_expression(parser, PRECEDENCE_LOWEST, false);
    if (!initializer) {
        return NULL;
    }

    AstNode *statement = new_node(parser, AST_LET, name, 0);
    if (statement) {
        statement->as.let.annotation = annotation;
        statement->as.let.initializer = initializer;
    }
    return statement;
}

ParseResult parse_source(const Source *source, Ast *ast)
{
    *ast = (Ast){0};
    Parser parser = {.ast = ast};
    lexer_init(&parser.lexer, source);
    advance(&parser);

    AstNode **tail = &ast->statements;
    while (parser.result.status == PARSE_OK && parser.current.kind != TOKEN_EOF) {
        if (at_separator(&parser)) {
            advance(&parser);
            continue;
        }

        AstNode *statement = parser.current.kind == TOKEN_LET
            ? parse_let(&parser)
            : parse_expression(&parser, PRECEDENCE_LOWEST, false);
        if (!statement) {
            break;
        }
        *tail = statement;
        tail = &statement->next;

        if (parser.current.kind != TOKEN_EOF && !at_separator(&parser)) {
            report(&parser, PARSE_SYNTAX_ERROR, parser.current, "expected end of statement");
        }
    }

    return parser.result;
}
