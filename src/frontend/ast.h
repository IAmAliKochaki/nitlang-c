#ifndef NITLANG_AST_H
#define NITLANG_AST_H

#include <stdio.h>

#include "lexer.h"

typedef enum {
    AST_LET,
    AST_ASSIGN,
    AST_BLOCK,
    AST_IF,
    AST_WHILE,
    AST_LITERAL,
    AST_IDENTIFIER,
    AST_UNARY,
    AST_BINARY,
    AST_CALL,
} AstKind;

typedef struct AstNode AstNode;

struct AstNode {
    AstKind kind;
    Token token;
    unsigned height;
    size_t binding_slot;  /* Resolved for declarations, reads, and assignments. */
    AstNode *next;
    AstNode *allocation_next;
    union {
        struct {
            Token annotation;
            AstNode *initializer;
        } let;
        struct {
            AstNode *value;
        } assign;
        struct {
            AstNode *statements;
        } block;
        struct {
            AstNode *condition;
            AstNode *then_block;
            AstNode *else_block;
        } conditional;
        struct {
            AstNode *condition;
            AstNode *body;
        } loop;
        struct {
            AstNode *operand;
        } unary;
        struct {
            AstNode *left;
            AstNode *right;
        } binary;
        struct {
            AstNode *callee;
            AstNode *arguments;
        } call;
    } as;
};

typedef struct {
    AstNode *statements;
    AstNode *allocations;
} Ast;

/* Tokens borrow text from the source, which must outlive the AST. */
AstNode *ast_new_node(Ast *ast, AstKind kind, Token token);
void ast_destroy(Ast *ast);
void ast_dump(FILE *output, const Ast *ast);

#endif
