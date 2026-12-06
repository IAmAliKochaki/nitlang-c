#include "parser.h"

#include <string.h>

enum {
    PRECEDENCE_LOWEST = 1,
    PRECEDENCE_AND = PRECEDENCE_LOWEST,
    PRECEDENCE_EQUALITY,
    PRECEDENCE_COMPARISON,
    PRECEDENCE_SUM,
    PRECEDENCE_PRODUCT,
    PRECEDENCE_PREFIX,
    PRECEDENCE_CALL,
    MAX_EXPRESSION_DEPTH = 256,
    MAX_BLOCK_DEPTH = 256,
};

typedef struct {
    Lexer lexer;
    Token current;
    Ast *ast;
    ParseResult result;
    unsigned nesting;
    unsigned block_depth;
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
    case TOKEN_AND:
        return PRECEDENCE_AND;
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
    case TOKEN_DOT:
        return PRECEDENCE_CALL;
    default:
        return 0;
    }
}

static AstNode *parse_expression(Parser *parser, int minimum, bool multiline);
static bool parse_parameters(Parser *parser, AstNode **tail);
static AstNode *parse_list(Parser *parser, Token open);
static AstNode *parse_new(Parser *parser);

static AstNode *parse_lambda(Parser *parser, Token keyword, bool multiline)
{
    if (!expect(parser, TOKEN_LEFT_PAREN, "expected '(' after 'lambda'")) {
        return NULL;
    }

    AstNode *parameters = NULL;
    if (!parse_parameters(parser, &parameters) ||
        !expect(parser, TOKEN_RIGHT_PAREN, "expected ')' after parameters") ||
        !expect(parser, TOKEN_ARROW, "expected '->' after lambda parameters")) {
        return NULL;
    }

    skip_newlines(parser);
    AstNode *body = parse_expression(parser, PRECEDENCE_LOWEST, multiline);
    if (!body) {
        return NULL;
    }

    AstNode *lambda = new_node(parser, AST_LAMBDA, keyword, body->height);
    if (lambda) {
        lambda->as.function.parameters = parameters;
        lambda->as.function.body = body;
    }
    return lambda;
}

static AstNode *parse_reference(Parser *parser)
{
    Token name = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected variable name after 'ref'")) {
        return NULL;
    }

    return new_node(parser, AST_REFERENCE, name, 0);
}


static AstNode *parse_match_arm(Parser *parser)
{
    bool negative = parser->current.kind == TOKEN_MINUS;
    if (negative) {
        advance(parser);
    }

    Token pattern = parser->current;
    bool wildcard = pattern.kind == TOKEN_IDENTIFIER &&
                    pattern.length == 1 && pattern.text[0] == '_';
    bool literal = pattern.kind == TOKEN_INTEGER || pattern.kind == TOKEN_STRING ||
                   pattern.kind == TOKEN_TRUE || pattern.kind == TOKEN_FALSE;
    if (negative && pattern.kind != TOKEN_INTEGER) {
        report(parser, PARSE_SYNTAX_ERROR, pattern, "expected integer after '-' in pattern");
        return NULL;
    }
    if (!literal && !wildcard) {
        report(parser, PARSE_SYNTAX_ERROR, pattern, "expected literal pattern or '_'");
        return NULL;
    }
    advance(parser);
    if (!expect(parser, TOKEN_ARROW, "expected '->' after pattern")) {
        return NULL;
    }

    skip_newlines(parser);
    AstNode *body = parse_expression(parser, PRECEDENCE_LOWEST, false);
    if (!body) {
        return NULL;
    }

    AstNode *arm = new_node(parser, AST_MATCH_ARM, pattern, 0);
    if (arm) {
        arm->as.match_arm.body = body;
        arm->as.match_arm.negative = negative;
    }
    return arm;
}

static AstNode *parse_match(Parser *parser, Token keyword)
{
    AstNode *subject = parse_expression(parser, PRECEDENCE_LOWEST, false);
    if (!subject) {
        return NULL;
    }
    skip_newlines(parser);
    if (!expect(parser, TOKEN_LEFT_BRACE, "expected '{' after match subject")) {
        return NULL;
    }

    AstNode *arms = NULL;
    AstNode **tail = &arms;
    size_t count = 0;
    unsigned height = subject->height;
    skip_newlines(parser);
    while (parser->current.kind != TOKEN_RIGHT_BRACE) {
        AstNode *arm = parse_match_arm(parser);
        if (!arm) {
            return NULL;
        }
        *tail = arm;
        tail = &arm->next;
        ++count;
        height = max_height(height, arm->as.match_arm.body->height);

        if (parser->current.kind == TOKEN_RIGHT_BRACE) {
            break;
        }
        if (parser->current.kind == TOKEN_COMMA || parser->current.kind == TOKEN_SEMICOLON) {
            advance(parser);
        } else if (parser->current.kind != TOKEN_NEWLINE) {
            report(parser, PARSE_SYNTAX_ERROR, parser->current, "expected separator or '}' after match arm");
            return NULL;
        }
        skip_newlines(parser);
    }

    if (!arms) {
        report(parser, PARSE_SYNTAX_ERROR, parser->current, "expected at least one match arm");
        return NULL;
    }
    if (!expect(parser, TOKEN_RIGHT_BRACE, "expected '}' after match arms")) {
        return NULL;
    }

    AstNode *match = new_node(parser, AST_MATCH, keyword, height);
    if (match) {
        match->as.match_expression.subject = subject;
        match->as.match_expression.arms = arms;
        match->as.match_expression.count = count;
    }
    return match;
}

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
    case TOKEN_THIS:
        advance(parser);
        return new_node(parser, AST_THIS, token, 0);
    case TOKEN_NEW:
        advance(parser);
        return parse_new(parser);
    case TOKEN_MATCH:
        advance(parser);
        return parse_match(parser, token);
    case TOKEN_LAMBDA:
        advance(parser);
        return parse_lambda(parser, token, multiline);
    case TOKEN_REF:
        advance(parser);
        return parse_reference(parser);
    case TOKEN_LEFT_BRACKET:
        advance(parser);
        return parse_list(parser, token);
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

static bool parse_items(Parser *parser, TokenKind closing, AstNode **tail,
                        unsigned *height, size_t *count)
{
    skip_newlines(parser);
    if (parser->current.kind == closing) {
        return true;
    }

    for (;;) {
        AstNode *item = parse_expression(parser, PRECEDENCE_LOWEST, true);
        if (!item) {
            return false;
        }
        *height = max_height(*height, item->height);
        ++*count;
        *tail = item;
        tail = &item->next;
        if (parser->current.kind != TOKEN_COMMA) {
            return true;
        }
        advance(parser);
    }
}

static AstNode *parse_list(Parser *parser, Token open)
{
    AstNode *elements = NULL;
    unsigned height = 0;
    size_t count = 0;
    if (!parse_items(parser, TOKEN_RIGHT_BRACKET, &elements, &height, &count) ||
        !expect(parser, TOKEN_RIGHT_BRACKET, "expected ']' after list elements")) {
        return NULL;
    }

    AstNode *list = new_node(parser, AST_LIST, open, height);
    if (list) {
        list->as.list.elements = elements;
        list->as.list.count = count;
    }
    return list;
}

static AstNode *parse_call(Parser *parser, Token open, AstNode *callee)
{
    AstNode *arguments = NULL;
    unsigned height = callee->height;
    size_t count = 0;
    if (!parse_items(parser, TOKEN_RIGHT_PAREN, &arguments, &height, &count) ||
        !expect(parser, TOKEN_RIGHT_PAREN, "expected ')' after arguments")) {
        return NULL;
    }
    AstNode *call = new_node(parser, AST_CALL, open, height);
    if (call) {
        call->as.call.callee = callee;
        call->as.call.arguments = arguments;
        call->as.call.count = count;
    }
    return call;
}

static AstNode *parse_new(Parser *parser)
{
    Token name = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected class name after 'new'") ||
        !expect(parser, TOKEN_LEFT_PAREN, "expected '(' after class name")) {
        return NULL;
    }

    AstNode *arguments = NULL;
    unsigned height = 0;
    size_t count = 0;
    if (!parse_items(parser, TOKEN_RIGHT_PAREN, &arguments, &height, &count) ||
        !expect(parser, TOKEN_RIGHT_PAREN, "expected ')' after constructor arguments")) {
        return NULL;
    }

    AstNode *construction = new_node(parser, AST_NEW, name, height);
    if (construction) {
        construction->as.construct.arguments = arguments;
        construction->as.construct.count = count;
    }
    return construction;
}

static AstNode *parse_member(Parser *parser, AstNode *receiver)
{
    Token name = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected member name after '.'")) {
        return NULL;
    }

    AstNode *member = new_node(parser, AST_MEMBER, name, receiver->height);
    if (member) {
        member->as.member.receiver = receiver;
    }
    return member;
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
        if (operator.kind == TOKEN_DOT) {
            left = parse_member(parser, left);
            continue;
        }

        skip_newlines(parser);
        AstNode *right = parse_expression(parser, next_precedence + 1, multiline);
        if (!right) {
            return NULL;
        }
        unsigned height = max_height(left->height, right->height);
        AstKind kind = operator.kind == TOKEN_AND ? AST_AND : AST_BINARY;
        AstNode *binary = new_node(parser, kind, operator, height);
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

static AstNode *parse_annotation(Parser *parser);

static AstNode *parse_annotation_body(Parser *parser)
{
    Token token = parser->current;
    AstNode *parameters = NULL;
    AstNode *inner = NULL;

    switch (token.kind) {
    case TOKEN_INT_TYPE:
    case TOKEN_BOOL_TYPE:
    case TOKEN_STRING_TYPE:
    case TOKEN_IDENTIFIER:
        advance(parser);
        break;
    case TOKEN_LEFT_BRACKET:
        advance(parser);
        skip_newlines(parser);
        inner = parse_annotation(parser);
        skip_newlines(parser);
        if (!inner || !expect(parser, TOKEN_RIGHT_BRACKET, "expected ']' after list element type")) {
            return NULL;
        }
        break;
    case TOKEN_REF:
        advance(parser);
        inner = parse_annotation(parser);
        if (!inner) {
            return NULL;
        }
        break;
    case TOKEN_LEFT_PAREN: {
        advance(parser);
        skip_newlines(parser);
        AstNode **tail = &parameters;
        if (parser->current.kind != TOKEN_RIGHT_PAREN) {
            for (;;) {
                AstNode *parameter = parse_annotation(parser);
                if (!parameter) {
                    return NULL;
                }
                *tail = parameter;
                tail = &parameter->next;
                skip_newlines(parser);
                if (parser->current.kind != TOKEN_COMMA) {
                    break;
                }
                advance(parser);
                skip_newlines(parser);
            }
        }
        if (!expect(parser, TOKEN_RIGHT_PAREN, "expected ')' after function parameter types") ||
            !expect(parser, TOKEN_ARROW, "expected '->' after function parameter types")) {
            return NULL;
        }
        inner = parse_annotation(parser);
        if (!inner) {
            return NULL;
        }
        break;
    }
    default:
        report(parser, PARSE_SYNTAX_ERROR, token, "expected type annotation");
        return NULL;
    }

    AstNode *annotation = new_node(parser, AST_TYPE, token, 0);
    if (annotation) {
        annotation->as.type.parameters = parameters;
        annotation->as.type.inner = inner;
    }
    return annotation;
}

static AstNode *parse_annotation(Parser *parser)
{
    if (parser->nesting == MAX_EXPRESSION_DEPTH) {
        report(parser, PARSE_SYNTAX_ERROR, parser->current, "type annotation is too deeply nested");
        return NULL;
    }
    ++parser->nesting;
    AstNode *annotation = parse_annotation_body(parser);
    --parser->nesting;
    return annotation;
}

static AstNode *parse_let(Parser *parser)
{
    advance(parser);
    Token name = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected variable name after 'let'")) {
        return NULL;
    }

    AstNode *annotation = NULL;
    if (parser->current.kind == TOKEN_COLON) {
        advance(parser);
        annotation = parse_annotation(parser);
        if (!annotation) {
            return NULL;
        }
    }

    skip_newlines(parser);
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

static TokenKind next_non_newline(const Parser *parser)
{
    Lexer lookahead = parser->lexer;
    Token token = parser->current;
    while (token.kind == TOKEN_NEWLINE) {
        token = lexer_next(&lookahead);
    }
    return token.kind;
}

static void parse_statements(Parser *parser, TokenKind end, AstNode **tail);

static AstNode *parse_block(Parser *parser)
{
    Token open = parser->current;
    if (parser->block_depth == MAX_BLOCK_DEPTH) {
        report(parser, PARSE_SYNTAX_ERROR, open, "block is too deeply nested");
        return NULL;
    }
    if (!expect(parser, TOKEN_LEFT_BRACE, "expected '{' to start block")) {
        return NULL;
    }
    AstNode *block = new_node(parser, AST_BLOCK, open, 0);
    if (!block) {
        return NULL;
    }

    ++parser->block_depth;
    parse_statements(parser, TOKEN_RIGHT_BRACE, &block->as.block.statements);
    --parser->block_depth;
    if (!expect(parser, TOKEN_RIGHT_BRACE, "expected '}' to end block")) {
        return NULL;
    }
    return block;
}

static AstNode *parse_assignment(Parser *parser, Token name)
{
    advance(parser);
    Token operator = advance(parser);
    skip_newlines(parser);
    AstNode *value = parse_expression(parser, PRECEDENCE_LOWEST, false);
    if (!value) {
        return NULL;
    }

    AstKind kind = operator.kind == TOKEN_ASSIGN ? AST_ASSIGN : AST_REF_WRITE;
    AstNode *assignment = new_node(parser, kind, name, 0);
    if (assignment) {
        assignment->as.assign.value = value;
    }
    return assignment;
}

static AstNode *parse_if(Parser *parser)
{
    Token keyword = advance(parser);
    AstNode *condition = parse_expression(parser, PRECEDENCE_LOWEST, false);
    if (!condition) {
        return NULL;
    }
    skip_newlines(parser);
    if (!expect(parser, TOKEN_THEN, "expected 'then' after condition")) {
        return NULL;
    }
    skip_newlines(parser);
    AstNode *then_block = parse_block(parser);
    if (!then_block) {
        return NULL;
    }

    AstNode *else_block = NULL;
    if (next_non_newline(parser) == TOKEN_ELSE) {
        skip_newlines(parser);
        advance(parser);
        skip_newlines(parser);
        else_block = parse_block(parser);
        if (!else_block) {
            return NULL;
        }
    }

    AstNode *conditional = new_node(parser, AST_IF, keyword, 0);
    if (conditional) {
        conditional->as.conditional.condition = condition;
        conditional->as.conditional.then_block = then_block;
        conditional->as.conditional.else_block = else_block;
    }
    return conditional;
}

static AstNode *parse_while(Parser *parser)
{
    Token keyword = advance(parser);
    AstNode *condition = parse_expression(parser, PRECEDENCE_LOWEST, false);
    if (!condition) {
        return NULL;
    }
    skip_newlines(parser);
    if (!expect(parser, TOKEN_DO, "expected 'do' after condition")) {
        return NULL;
    }
    skip_newlines(parser);
    AstNode *body = parse_block(parser);
    if (!body) {
        return NULL;
    }

    AstNode *loop = new_node(parser, AST_WHILE, keyword, 0);
    if (loop) {
        loop->as.loop.condition = condition;
        loop->as.loop.body = body;
    }
    return loop;
}

static bool expect_range(Parser *parser)
{
    Token name = parser->current;
    static const char range[] = "range";
    if (name.kind != TOKEN_IDENTIFIER || name.length != sizeof(range) - 1 ||
        memcmp(name.text, range, sizeof(range) - 1) != 0) {
        report(parser, PARSE_SYNTAX_ERROR, name, "expected 'range' after 'in'");
        return false;
    }
    advance(parser);
    return true;
}

static AstNode *parse_for(Parser *parser)
{
    Token keyword = advance(parser);
    Token variable = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected loop variable after 'for'") ||
        !expect(parser, TOKEN_IN, "expected 'in' after loop variable") ||
        !expect_range(parser) ||
        !expect(parser, TOKEN_LEFT_PAREN, "expected '(' after 'range'")) {
        return NULL;
    }

    AstNode *start = parse_expression(parser, PRECEDENCE_LOWEST, true);
    if (!start || !expect(parser, TOKEN_COMMA, "expected ',' after range start")) {
        return NULL;
    }
    AstNode *end = parse_expression(parser, PRECEDENCE_LOWEST, true);
    if (!end || !expect(parser, TOKEN_RIGHT_PAREN, "expected ')' after range end")) {
        return NULL;
    }

    skip_newlines(parser);
    AstNode *body = parse_block(parser);
    if (!body) {
        return NULL;
    }

    AstNode *loop = new_node(parser, AST_FOR, keyword, 0);
    if (loop) {
        loop->as.for_loop.variable = variable;
        loop->as.for_loop.start = start;
        loop->as.for_loop.end = end;
        loop->as.for_loop.body = body;
    }
    return loop;
}

static bool parse_parameters(Parser *parser, AstNode **tail)
{
    skip_newlines(parser);
    if (parser->current.kind == TOKEN_RIGHT_PAREN) {
        return true;
    }

    for (;;) {
        Token name = parser->current;
        if (!expect(parser, TOKEN_IDENTIFIER, "expected parameter name")) {
            return false;
        }
        skip_newlines(parser);
        if (!expect(parser, TOKEN_COLON, "expected ':' after parameter name")) {
            return false;
        }

        skip_newlines(parser);
        AstNode *annotation = parse_annotation(parser);
        if (!annotation) {
            return false;
        }

        AstNode *parameter = new_node(parser, AST_PARAMETER, name, 0);
        if (!parameter) {
            return false;
        }
        parameter->as.parameter.annotation = annotation;
        *tail = parameter;
        tail = &parameter->next;

        skip_newlines(parser);
        if (parser->current.kind != TOKEN_COMMA) {
            return true;
        }
        advance(parser);
        skip_newlines(parser);
    }
}

static AstNode *parse_function(Parser *parser)
{
    advance(parser);
    Token name = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected function name after 'func'") ||
        !expect(parser, TOKEN_LEFT_PAREN, "expected '(' after function name")) {
        return NULL;
    }

    AstNode *parameters = NULL;
    if (!parse_parameters(parser, &parameters) ||
        !expect(parser, TOKEN_RIGHT_PAREN, "expected ')' after parameters")) {
        return NULL;
    }

    AstNode *annotation = NULL;
    skip_newlines(parser);
    if (parser->current.kind == TOKEN_COLON) {
        advance(parser);
        annotation = parse_annotation(parser);
        if (!annotation) {
            return NULL;
        }
        skip_newlines(parser);
    }
    if (!expect(parser, TOKEN_ASSIGN, "expected '=' before function body")) {
        return NULL;
    }

    skip_newlines(parser);
    AstNode *body = parse_block(parser);
    if (!body) {
        return NULL;
    }

    AstNode *function = new_node(parser, AST_FUNCTION, name, 0);
    if (function) {
        function->as.function.parameters = parameters;
        function->as.function.return_annotation = annotation;
        function->as.function.body = body;
    }
    return function;
}

static AstNode *parse_field(Parser *parser)
{
    advance(parser);
    Token name = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected field name after 'let'") ||
        !expect(parser, TOKEN_COLON, "expected ':' after field name")) {
        return NULL;
    }

    AstNode *annotation = parse_annotation(parser);
    if (!annotation) {
        return NULL;
    }

    AstNode *initializer = NULL;
    if (parser->current.kind == TOKEN_ASSIGN) {
        advance(parser);
        skip_newlines(parser);
        initializer = parse_expression(parser, PRECEDENCE_LOWEST, false);
        if (!initializer) {
            return NULL;
        }
    }

    AstNode *field = new_node(parser, AST_FIELD, name, 0);
    if (field) {
        field->as.let.annotation = annotation;
        field->as.let.initializer = initializer;
    }
    return field;
}

static AstNode *parse_class(Parser *parser)
{
    advance(parser);
    Token name = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected class name")) {
        return NULL;
    }

    Token parent = {0};
    if (parser->current.kind == TOKEN_EXTENDS) {
        advance(parser);
        parent = parser->current;
        if (!expect(parser, TOKEN_IDENTIFIER, "expected superclass name after 'extends'")) {
            return NULL;
        }
    }

    skip_newlines(parser);
    if (!expect(parser, TOKEN_LEFT_BRACE, "expected '{' to start class")) {
        return NULL;
    }

    AstNode *members = NULL;
    AstNode **tail = &members;
    while (parser->result.status == PARSE_OK && parser->current.kind != TOKEN_RIGHT_BRACE) {
        if (at_separator(parser)) {
            advance(parser);
            continue;
        }
        if (parser->current.kind == TOKEN_EOF) {
            break;
        }

        AstNode *member;
        if (parser->current.kind == TOKEN_LET) {
            member = parse_field(parser);
        } else if (parser->current.kind == TOKEN_FUNC) {
            member = parse_function(parser);
        } else {
            report(parser, PARSE_SYNTAX_ERROR, parser->current, "expected field or method declaration");
            return NULL;
        }

        if (!member) {
            return NULL;
        }
        *tail = member;
        tail = &member->next;
        if (!at_separator(parser) && parser->current.kind != TOKEN_RIGHT_BRACE &&
            parser->current.kind != TOKEN_EOF) {
            report(parser, PARSE_SYNTAX_ERROR, parser->current, "expected end of member declaration");
            return NULL;
        }
    }
    if (!expect(parser, TOKEN_RIGHT_BRACE, "expected '}' to end class")) {
        return NULL;
    }

    AstNode *class_decl = new_node(parser, AST_CLASS, name, 0);
    if (class_decl) {
        class_decl->as.class_decl.parent_name = parent;
        class_decl->as.class_decl.members = members;
    }
    return class_decl;
}

static AstNode *parse_return(Parser *parser)
{
    Token keyword = advance(parser);
    AstNode *value = NULL;
    if (!at_separator(parser) && parser->current.kind != TOKEN_RIGHT_BRACE &&
        parser->current.kind != TOKEN_EOF) {
        value = parse_expression(parser, PRECEDENCE_LOWEST, false);
        if (!value) {
            return NULL;
        }
    }

    AstNode *node = new_node(parser, AST_RETURN, keyword, 0);
    if (node) {
        node->as.return_statement.value = value;
    }
    return node;
}

static AstNode *parse_try(Parser *parser)
{
    advance(parser);
    skip_newlines(parser);
    AstNode *body = parse_block(parser);
    if (!body) {
        return NULL;
    }

    skip_newlines(parser);
    if (!expect(parser, TOKEN_CATCH, "expected 'catch' after try block")) {
        return NULL;
    }
    Token name = parser->current;
    if (!expect(parser, TOKEN_IDENTIFIER, "expected exception name after 'catch'")) {
        return NULL;
    }

    skip_newlines(parser);
    AstNode *handler = parse_block(parser);
    if (!handler) {
        return NULL;
    }

    AstNode *node = new_node(parser, AST_TRY, name, 0);
    if (node) {
        node->as.try_statement.body = body;
        node->as.try_statement.handler = handler;
    }
    return node;
}

static AstNode *parse_throw(Parser *parser)
{
    Token keyword = advance(parser);
    AstNode *value = parse_expression(parser, PRECEDENCE_LOWEST, false);
    if (!value) {
        return NULL;
    }

    AstNode *node = new_node(parser, AST_THROW, keyword, 0);
    if (node) {
        node->as.throw_statement.value = value;
    }
    return node;
}

static AstNode *parse_statement(Parser *parser)
{
    Token token = parser->current;
    switch (token.kind) {
    case TOKEN_LET:
        return parse_let(parser);
    case TOKEN_FUNC:
        return parse_function(parser);
    case TOKEN_CLASS:
        return parse_class(parser);
    case TOKEN_RETURN:
        return parse_return(parser);
    case TOKEN_TRY:
        return parse_try(parser);
    case TOKEN_THROW:
        return parse_throw(parser);
    case TOKEN_IF:
        return parse_if(parser);
    case TOKEN_WHILE:
        return parse_while(parser);
    case TOKEN_FOR:
        return parse_for(parser);
    case TOKEN_LEFT_BRACE:
        return parse_block(parser);
    case TOKEN_IDENTIFIER: {
        Lexer lookahead = parser->lexer;
        TokenKind next = lexer_next(&lookahead).kind;
        if (next == TOKEN_ASSIGN || next == TOKEN_WRITE_REFERENCE) {
            return parse_assignment(parser, token);
        }
        break;
    }
    default:
        break;
    }
    AstNode *expression = parse_expression(parser, PRECEDENCE_LOWEST, false);
    if (!expression || parser->current.kind != TOKEN_ASSIGN) {
        return expression;
    }
    if (expression->kind != AST_MEMBER) {
        report(parser, PARSE_SYNTAX_ERROR, parser->current, "expected field as assignment target");
        return NULL;
    }

    advance(parser);
    skip_newlines(parser);
    AstNode *value = parse_expression(parser, PRECEDENCE_LOWEST, false);
    if (!value) {
        return NULL;
    }
    AstNode *assignment = new_node(parser, AST_FIELD_ASSIGN, expression->token, 0);
    if (assignment) {
        assignment->as.assign.value = value;
        assignment->as.assign.member = expression;
    }
    return assignment;
}

static void parse_statements(Parser *parser, TokenKind end, AstNode **tail)
{
    while (parser->result.status == PARSE_OK &&
           parser->current.kind != TOKEN_EOF && parser->current.kind != end) {
        if (at_separator(parser)) {
            advance(parser);
            continue;
        }

        AstNode *statement = parse_statement(parser);
        if (!statement) {
            break;
        }
        *tail = statement;
        tail = &statement->next;

        if (parser->current.kind != TOKEN_EOF && parser->current.kind != end &&
            !at_separator(parser)) {
            report(parser, PARSE_SYNTAX_ERROR, parser->current, "expected end of statement");
        }
    }
}

ParseResult parse_source(const Source *source, Ast *ast)
{
    *ast = (Ast){0};
    Parser parser = {.ast = ast};
    lexer_init(&parser.lexer, source);
    advance(&parser);
    parse_statements(&parser, TOKEN_EOF, &ast->statements);
    return parser.result;
}
