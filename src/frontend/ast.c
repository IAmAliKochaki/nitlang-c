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

static void write_node(FILE *output, const AstNode *node);

static void write_annotation(FILE *output, const AstNode *annotation)
{
    if (annotation) {
        fputc(':', output);
        write_node(output, annotation);
    }
}

static void write_parameters(FILE *output, const AstNode *first)
{
    fputc('(', output);
    for (const AstNode *parameter = first; parameter; parameter = parameter->next) {
        if (parameter != first) {
            fputc(' ', output);
        }
        write_node(output, parameter);
    }
    fputc(')', output);
}

static void write_arguments(FILE *output, const AstNode *argument)
{
    for (; argument; argument = argument->next) {
        fputc(' ', output);
        write_node(output, argument);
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
    case AST_CLASS:
        fputs("(class ", output);
        write_token(output, node->token);
        if (node->as.class_decl.parent_name.kind != TOKEN_EOF) {
            fputs(" extends ", output);
            write_token(output, node->as.class_decl.parent_name);
        }
        write_arguments(output, node->as.class_decl.members);
        break;
    case AST_FIELD:
        fputs("(field ", output);
        write_token(output, node->token);
        write_annotation(output, node->as.let.annotation);
        if (node->as.let.initializer) {
            fputc(' ', output);
            write_node(output, node->as.let.initializer);
        }
        break;
    case AST_NEW:
        fputs("(new ", output);
        write_token(output, node->token);
        write_arguments(output, node->as.construct.arguments);
        break;
    case AST_MEMBER:
        fputs("(. ", output);
        write_node(output, node->as.member.receiver);
        fputc(' ', output);
        write_token(output, node->token);
        break;
    case AST_FIELD_ASSIGN:
        fputs("(= ", output);
        write_node(output, node->as.assign.member);
        fputc(' ', output);
        write_node(output, node->as.assign.value);
        break;
    case AST_FUNCTION:
        fputs("(func ", output);
        write_token(output, node->token);
        fputc(' ', output);
        write_parameters(output, node->as.function.parameters);
        write_annotation(output, node->as.function.return_annotation);
        fputc(' ', output);
        write_node(output, node->as.function.body);
        break;
    case AST_MATCH:
        fputs("(match ", output);
        write_node(output, node->as.match_expression.subject);
        write_arguments(output, node->as.match_expression.arms);
        break;
    case AST_MATCH_ARM:
        fputs("(arm ", output);
        if (node->as.match_arm.negative) {
            fputc('-', output);
        }
        write_token(output, node->token);
        fputc(' ', output);
        write_node(output, node->as.match_arm.body);
        break;
    case AST_LAMBDA:
        fputs("(lambda ", output);
        write_parameters(output, node->as.function.parameters);
        fputc(' ', output);
        write_node(output, node->as.function.body);
        break;
    case AST_LIST:
        fputs("(list", output);
        for (const AstNode *element = node->as.list.elements; element; element = element->next) {
            fputc(' ', output);
            write_node(output, element);
        }
        break;
    case AST_REFERENCE:
        fputs("(ref ", output);
        write_token(output, node->token);
        break;
    case AST_TYPE:
        switch (node->token.kind) {
        case TOKEN_LEFT_BRACKET:
            fputc('[', output);
            write_node(output, node->as.type.inner);
            fputc(']', output);
            break;
        case TOKEN_REF:
            fputs("ref ", output);
            write_node(output, node->as.type.inner);
            break;
        case TOKEN_LEFT_PAREN:
            write_parameters(output, node->as.type.parameters);
            fputs("->", output);
            write_node(output, node->as.type.inner);
            break;
        default:
            write_token(output, node->token);
            break;
        }
        return;
    case AST_PARAMETER:
        write_token(output, node->token);
        write_annotation(output, node->as.parameter.annotation);
        return;
    case AST_TRY:
        fputs("(try ", output);
        write_node(output, node->as.try_statement.body);
        fputs(" (catch ", output);
        write_token(output, node->token);
        fputc(' ', output);
        write_node(output, node->as.try_statement.handler);
        fputc(')', output);
        break;
    case AST_THROW:
        fputs("(throw ", output);
        write_node(output, node->as.throw_statement.value);
        break;
    case AST_RETURN:
        fputs("(return", output);
        if (node->as.return_statement.value) {
            fputc(' ', output);
            write_node(output, node->as.return_statement.value);
        }
        break;
    case AST_ASSIGN:
    case AST_REF_WRITE:
        fputs(node->kind == AST_ASSIGN ? "(= " : "(:= ", output);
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
    case AST_IF_EXPRESSION:
        fputs("(if-expr ", output);
        write_node(output, node->as.if_expression.condition);
        fputc(' ', output);
        write_node(output, node->as.if_expression.when_true);
        fputc(' ', output);
        write_node(output, node->as.if_expression.when_false);
        break;
    case AST_FOR:
        fputs("(for ", output);
        write_token(output, node->as.for_loop.variable);
        fputs(" (range ", output);
        write_node(output, node->as.for_loop.start);
        fputc(' ', output);
        write_node(output, node->as.for_loop.end);
        fputs(") ", output);
        write_node(output, node->as.for_loop.body);
        break;
    case AST_WHILE:
        fputs("(while ", output);
        write_node(output, node->as.loop.condition);
        fputc(' ', output);
        write_node(output, node->as.loop.body);
        break;
    case AST_LITERAL:
    case AST_IDENTIFIER:
    case AST_THIS:
        write_token(output, node->token);
        return;
    case AST_UNARY:
        fputc('(', output);
        write_token(output, node->token);
        fputc(' ', output);
        write_node(output, node->as.unary.operand);
        break;
    case AST_BINARY:
    case AST_AND:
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
        write_arguments(output, node->as.call.arguments);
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
