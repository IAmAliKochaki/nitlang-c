#include "desugar.h"

#include <string.h>

typedef struct {
    Ast *ast;
    Diagnostic *diagnostic;
} Desugar;

static Token generated(Token origin, TokenKind kind, const char *text)
{
    return (Token){.kind = kind, .position = origin.position, .text = text, .length = strlen(text)};
}

static AstNode *make_node(Desugar *lowering, AstKind kind, Token token)
{
    if (lowering->diagnostic->message) {
        return NULL;
    }

    AstNode *node = ast_new_node(lowering->ast, kind, token);
    if (!node) {
        *lowering->diagnostic = (Diagnostic){
            token.position, "Internal Error", "not enough memory to desugar AST"
        };
    }
    return node;
}

static AstNode *make_binary(Desugar *lowering, Token operator, AstNode *left, AstNode *right)
{
    AstNode *binary = make_node(lowering, AST_BINARY, operator);
    if (binary) {
        binary->as.binary.left = left;
        binary->as.binary.right = right;
    }
    return binary;
}

static AstNode *make_let(Desugar *lowering, Token name, AstNode *initializer, bool require_int)
{
    AstNode *declaration = make_node(lowering, AST_LET, name);
    if (!declaration) {
        return NULL;
    }
    declaration->as.let.initializer = initializer;
    if (require_int) {
        Token int_type = generated(initializer->token, TOKEN_INT_TYPE, "int");
        declaration->as.let.annotation = make_node(lowering, AST_TYPE, int_type);
        if (!declaration->as.let.annotation) {
            return NULL;
        }
    }
    return declaration;
}

static bool lower_and(Desugar *lowering, AstNode *node)
{
    Token origin = node->token;
    Token false_token = generated(origin, TOKEN_FALSE, "false");
    AstNode *otherwise = make_node(lowering, AST_LITERAL, false_token);
    if (!otherwise) {
        return false;
    }

    AstNode *left = node->as.binary.left;
    AstNode *right = node->as.binary.right;
    node->kind = AST_IF_EXPRESSION;
    node->token = generated(origin, TOKEN_IF, "if");
    node->as.if_expression.condition = left;
    node->as.if_expression.when_true = right;
    node->as.if_expression.when_false = otherwise;
    return true;
}

static bool lower_for(Desugar *lowering, AstNode *node)
{
    Token origin = node->token;
    /* The lexer cannot produce identifiers starting with '@'. Each loop owns
       its own block, so nested loops can reuse these two hidden names. */
    Token cursor = generated(origin, TOKEN_IDENTIFIER, "@range.cursor");
    Token limit = generated(origin, TOKEN_IDENTIFIER, "@range.end");
    AstNode *start = make_let(lowering, cursor, node->as.for_loop.start, true);
    AstNode *end = make_let(lowering, limit, node->as.for_loop.end, true);

    AstNode *current = make_node(lowering, AST_IDENTIFIER, cursor);
    AstNode *bound = make_node(lowering, AST_IDENTIFIER, limit);
    Token less = generated(origin, TOKEN_LESS, "<");
    AstNode *condition = make_binary(lowering, less, current, bound);

    AstNode *index_value = make_node(lowering, AST_IDENTIFIER, cursor);
    AstNode *index = make_let(lowering, node->as.for_loop.variable, index_value, false);
    AstNode *previous = make_node(lowering, AST_IDENTIFIER, cursor);
    AstNode *one = make_node(lowering, AST_LITERAL, generated(origin, TOKEN_INTEGER, "1"));
    Token plus = generated(origin, TOKEN_PLUS, "+");
    AstNode *increment = make_binary(lowering, plus, previous, one);
    AstNode *step = make_node(lowering, AST_ASSIGN, cursor);

    AstNode *iteration = make_node(lowering, AST_BLOCK, generated(origin, TOKEN_LEFT_BRACE, "{"));
    AstNode *loop = make_node(lowering, AST_WHILE, generated(origin, TOKEN_WHILE, "while"));
    if (!loop) {
        return false;
    }

    AstNode *body = node->as.for_loop.body;
    step->as.assign.value = increment;
    index->next = body;
    body->next = step;
    iteration->as.block.statements = index;
    loop->as.loop.condition = condition;
    loop->as.loop.body = iteration;

    start->next = end;
    end->next = loop;
    node->kind = AST_BLOCK;
    node->token = generated(origin, TOKEN_LEFT_BRACE, "{");
    node->as.block.statements = start;
    return true;
}

static bool lower_node(Desugar *lowering, AstNode *node);

static bool lower_nodes(Desugar *lowering, AstNode *node)
{
    for (; node; node = node->next) {
        if (!lower_node(lowering, node)) {
            return false;
        }
    }
    return true;
}

static bool lower_node(Desugar *lowering, AstNode *node)
{
    if (!node) {
        return true;
    }

    switch (node->kind) {
    case AST_AND:
        return lower_node(lowering, node->as.binary.left) &&
               lower_node(lowering, node->as.binary.right) &&
               lower_and(lowering, node);
    case AST_FOR:
        return lower_node(lowering, node->as.for_loop.start) &&
               lower_node(lowering, node->as.for_loop.end) &&
               lower_node(lowering, node->as.for_loop.body) &&
               lower_for(lowering, node);
    case AST_IF_EXPRESSION:
        return lower_node(lowering, node->as.if_expression.condition) &&
               lower_node(lowering, node->as.if_expression.when_true) &&
               lower_node(lowering, node->as.if_expression.when_false);
    case AST_MATCH:
        return lower_node(lowering, node->as.match_expression.subject) &&
               lower_nodes(lowering, node->as.match_expression.arms);
    case AST_MATCH_ARM:
        return lower_node(lowering, node->as.match_arm.body);
    case AST_CLASS:
        return lower_nodes(lowering, node->as.class_decl.members);
    case AST_NEW:
        return lower_nodes(lowering, node->as.construct.arguments);
    case AST_MEMBER:
        return lower_node(lowering, node->as.member.receiver);
    case AST_FIELD_ASSIGN:
        return lower_node(lowering, node->as.assign.member) &&
               lower_node(lowering, node->as.assign.value);
    case AST_FIELD:
    case AST_LET:
        return lower_node(lowering, node->as.let.initializer);
    case AST_ASSIGN:
    case AST_REF_WRITE:
        return lower_node(lowering, node->as.assign.value);
    case AST_FUNCTION:
    case AST_LAMBDA:
        return lower_node(lowering, node->as.function.body);
    case AST_TRY:
        return lower_node(lowering, node->as.try_statement.body) &&
               lower_node(lowering, node->as.try_statement.handler);
    case AST_THROW:
        return lower_node(lowering, node->as.throw_statement.value);
    case AST_RETURN:
        return lower_node(lowering, node->as.return_statement.value);
    case AST_BLOCK:
        return lower_nodes(lowering, node->as.block.statements);
    case AST_LIST:
        return lower_nodes(lowering, node->as.list.elements);
    case AST_IF:
        return lower_node(lowering, node->as.conditional.condition) &&
               lower_node(lowering, node->as.conditional.then_block) &&
               lower_node(lowering, node->as.conditional.else_block);
    case AST_WHILE:
        return lower_node(lowering, node->as.loop.condition) &&
               lower_node(lowering, node->as.loop.body);
    case AST_UNARY:
        return lower_node(lowering, node->as.unary.operand);
    case AST_BINARY:
        return lower_node(lowering, node->as.binary.left) &&
               lower_node(lowering, node->as.binary.right);
    case AST_CALL:
        return lower_node(lowering, node->as.call.callee) &&
               lower_nodes(lowering, node->as.call.arguments);
    case AST_LITERAL:
    case AST_IDENTIFIER:
    case AST_THIS:
    case AST_REFERENCE:
    case AST_PARAMETER:
    case AST_TYPE:
        return true;
    }
    return false;
}

bool desugar(Ast *ast, Diagnostic *diagnostic)
{
    *diagnostic = (Diagnostic){0};
    Desugar lowering = {ast, diagnostic};
    return lower_nodes(&lowering, ast->statements);
}
