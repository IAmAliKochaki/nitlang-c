#include "ast.h"

#include <stdlib.h>

AstNode *ast_new_node(Ast *ast, AstKind kind, Token token)
{
    AstNode *node = calloc(1, sizeof(*node));
    if (node) {
        node->kind = kind;
        node->token = token;
        node->height = 1;
        node->allocation_next = ast->allocations;
        ast->allocations = node;
    }
    return node;
}

void ast_destroy(Ast *ast)
{
    while (ast->allocations) {
        AstNode *node = ast->allocations;
        ast->allocations = node->allocation_next;
        free(node);
    }
    ast->statements = NULL;
}

static void write_token(FILE *output, Token token)
{
    fwrite(token.text, 1, token.length, output);
}

static void write_annotation(FILE *output, Token annotation)
{
    if (annotation.kind != TOKEN_EOF) {
        fputc(':', output);
        write_token(output, annotation);
    }
}

static void write_node(FILE *output, const AstNode *node)
{
    switch (node->kind) {
    case AST_LET:
        fputs("(let ", output);
        write_token(output, node->token);
        write_annotation(output, node->as.let.annotation);
        fputc(' ', output);
        write_node(output, node->as.let.initializer);
        break;
    case AST_FUNCTION:
        fputs("(func ", output);
        write_token(output, node->token);
        fputs(" (", output);
        for (const AstNode *parameter = node->as.function.parameters;
             parameter; parameter = parameter->next) {
            if (parameter != node->as.function.parameters) {
                fputc(' ', output);
            }
            write_node(output, parameter);
        }
        fputc(')', output);
        write_annotation(output, node->as.function.return_annotation);
        fputc(' ', output);
        write_node(output, node->as.function.body);
        break;
    case AST_PARAMETER:
        write_token(output, node->token);
        write_annotation(output, node->as.parameter.annotation);
        return;
    case AST_RETURN:
        fputs("(return", output);
        if (node->as.return_statement.value) {
            fputc(' ', output);
            write_node(output, node->as.return_statement.value);
        }
        break;
    case AST_ASSIGN:
        fputs("(= ", output);
        write_token(output, node->token);
        fputc(' ', output);
        write_node(output, node->as.assign.value);
        break;
    case AST_BLOCK:
        fputs("(block", output);
        for (const AstNode *statement = node->as.block.statements;
             statement; statement = statement->next) {
            fputc(' ', output);
            write_node(output, statement);
        }
        break;
    case AST_IF:
        fputs("(if ", output);
        write_node(output, node->as.conditional.condition);
        fputc(' ', output);
        write_node(output, node->as.conditional.then_block);
        if (node->as.conditional.else_block) {
            fputc(' ', output);
            write_node(output, node->as.conditional.else_block);
        }
        break;
    case AST_WHILE:
        fputs("(while ", output);
        write_node(output, node->as.loop.condition);
        fputc(' ', output);
        write_node(output, node->as.loop.body);
        break;
    case AST_LITERAL:
    case AST_IDENTIFIER:
        write_token(output, node->token);
        return;
    case AST_UNARY:
        fputc('(', output);
        write_token(output, node->token);
        fputc(' ', output);
        write_node(output, node->as.unary.operand);
        break;
    case AST_BINARY:
        fputc('(', output);
        write_token(output, node->token);
        fputc(' ', output);
        write_node(output, node->as.binary.left);
        fputc(' ', output);
        write_node(output, node->as.binary.right);
        break;
    case AST_CALL:
        fputs("(call ", output);
        write_node(output, node->as.call.callee);
        for (const AstNode *argument = node->as.call.arguments;
             argument; argument = argument->next) {
            fputc(' ', output);
            write_node(output, argument);
        }
        break;
    }
    fputc(')', output);
}

void ast_dump(FILE *output, const Ast *ast)
{
    fputs("(program", output);
    for (const AstNode *statement = ast->statements;
         statement; statement = statement->next) {
        fputs("\n  ", output);
        write_node(output, statement);
    }
    fputs(")\n", output);
}
