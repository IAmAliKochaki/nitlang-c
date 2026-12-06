#ifndef NITLANG_AST_H
#define NITLANG_AST_H

#include <stdio.h>

#include "lexer.h"

typedef enum {
    AST_LET,
    AST_FUNCTION,
    AST_CLASS,
    AST_FIELD,
    AST_NEW,
    AST_MEMBER,
    AST_FIELD_ASSIGN,
    AST_THIS,
    AST_LAMBDA,
    AST_MATCH,
    AST_MATCH_ARM,
    AST_LIST,
    AST_REFERENCE,
    AST_REF_WRITE,
    AST_PARAMETER,
    AST_TYPE,
    AST_RETURN,
    AST_TRY,
    AST_THROW,
    AST_ASSIGN,
    AST_BLOCK,
    AST_IF,
    AST_IF_EXPRESSION,
    AST_WHILE,
    AST_LITERAL,
    AST_IDENTIFIER,
    AST_UNARY,
    AST_BINARY,
    AST_AND,
    AST_FOR,
    AST_CALL,
} AstKind;

typedef enum {
    BUILTIN_NONE,
    BUILTIN_PRINT,
    BUILTIN_MAP,
} Builtin;

typedef struct AstNode AstNode;

struct AstNode {
    AstKind kind;
    Token token;
    unsigned height;
    /* Resolved by the type checker for variable declarations and uses. */
    size_t binding_slot;
    const AstNode *binding_scope;  /* NULL identifies the program scope. */
    size_t scope_slots;  /* Used by blocks and function parameter scopes. */
    AstNode *next;
    AstNode *allocation_next;
    union {
        struct {
            AstNode *annotation;
            AstNode *initializer;
        } let;
        struct {
            AstNode *parameters;
            AstNode *return_annotation;
            AstNode *body;
        } function;
        struct {
            Token parent_name;
            AstNode *members;
            const AstNode *parent;
            const AstNode *constructor;
            size_t field_count;
        } class_decl;
        struct {
            AstNode *receiver;
            bool method;
        } member;
        struct {
            AstNode *arguments;
            size_t count;
            const AstNode *target;
        } construct;
        struct {
            AstNode *elements;
            size_t count;
        } list;
        struct {
            AstNode *subject;
            AstNode *arms;
            size_t count;
        } match_expression;
        struct {
            AstNode *body;
            bool negative;
        } match_arm;
        struct {
            AstNode *annotation;
        } parameter;
        struct {
            AstNode *parameters;
            AstNode *inner;
        } type;
        struct {
            AstNode *value;
        } return_statement;
        struct {
            AstNode *body;
            AstNode *handler;
        } try_statement;
        struct {
            AstNode *value;
        } throw_statement;
        struct {
            AstNode *value;
            AstNode *member;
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
            Token variable;
            AstNode *start;
            AstNode *end;
            AstNode *body;
        } for_loop;
        struct {
            AstNode *condition;
            AstNode *when_true;
            AstNode *when_false;
        } if_expression;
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
            size_t count;
            Builtin builtin;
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
