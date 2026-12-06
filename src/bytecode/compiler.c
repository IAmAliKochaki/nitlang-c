#include "compiler.h"

#include <stdint.h>

typedef struct Scope Scope;
struct Scope {
    const Scope *parent;
    const AstNode *owner;
    size_t base;
    size_t count;
};

typedef struct {
    Bytecode *bytecode;
    const Scope *scope;
    Diagnostic *diagnostic;
} Compiler;

static bool report(Compiler *compiler, SourcePosition position, const char *category,
                   const char *message)
{
    *compiler->diagnostic = (Diagnostic){position, category, message};
    return false;
}

static bool emit(Compiler *compiler, OpCode opcode, size_t operand, SourcePosition position)
{
    if (!bytecode_emit(compiler->bytecode, (Instruction){opcode, operand, position})) {
        return report(compiler, position, "Internal Error", "not enough memory for bytecode");
    }
    return true;
}

static bool emit_binding(Compiler *compiler, const AstNode *node, OpCode opcode)
{
    for (const Scope *scope = compiler->scope; scope; scope = scope->parent) {
        if (scope->owner == node->binding_scope && node->binding_slot < scope->count) {
            return emit(compiler, opcode, scope->base + node->binding_slot, node->token.position);
        }
    }
    return report(compiler, node->token.position, "Internal Error", "unresolved bytecode binding");
}

static bool emit_literal(Compiler *compiler, Token token, bool negative)
{
    size_t index;
    if (!bytecode_add_literal(compiler->bytecode, (Literal){token, negative}, &index)) {
        return report(compiler, token.position, "Internal Error", "not enough memory for bytecode constants");
    }
    return emit(compiler, BC_CONSTANT, index, token.position);
}

static bool compile_expression(Compiler *compiler, const AstNode *node);
static bool compile_statement(Compiler *compiler, const AstNode *node);

typedef bool (*CompileNode)(Compiler *, const AstNode *);

static bool compile_conditional(Compiler *compiler, const AstNode *condition,
                                const AstNode *when_true, const AstNode *when_false,
                                CompileNode compile_branch)
{
    if (!compile_expression(compiler, condition)) {
        return false;
    }

    Bytecode *bytecode = compiler->bytecode;
    size_t false_jump = bytecode->count;
    SourcePosition position = condition->token.position;
    if (!emit(compiler, BC_JUMP_IF_FALSE, 0, position) ||
        !compile_branch(compiler, when_true)) {
        return false;
    }
    if (!when_false) {
        bytecode->code[false_jump].operand = bytecode->count;
        return true;
    }

    size_t end_jump = bytecode->count;
    if (!emit(compiler, BC_JUMP, 0, position)) {
        return false;
    }
    bytecode->code[false_jump].operand = bytecode->count;
    if (!compile_branch(compiler, when_false)) {
        return false;
    }
    bytecode->code[end_jump].operand = bytecode->count;
    return true;
}

static bool compile_expression(Compiler *compiler, const AstNode *node)
{
    SourcePosition position = node->token.position;
    switch (node->kind) {
    case AST_LITERAL:
        return emit_literal(compiler, node->token, false);
    case AST_IDENTIFIER:
        return emit_binding(compiler, node, BC_LOAD);
    case AST_UNARY: {
        const AstNode *operand = node->as.unary.operand;
        if (operand->kind == AST_LITERAL && operand->token.kind == TOKEN_INTEGER) {
            return emit_literal(compiler, operand->token, true);
        }
        return compile_expression(compiler, operand) && emit(compiler, BC_NEGATE, 0, position);
    }
    case AST_BINARY: {
        OpCode opcode = bytecode_binary_opcode(node->token.kind);
        if (opcode == BC_OPCODE_COUNT) {
            return report(compiler, position, "Internal Error", "unknown binary operator");
        }
        return compile_expression(compiler, node->as.binary.left) &&
               compile_expression(compiler, node->as.binary.right) &&
               emit(compiler, opcode, 0, position);
    }
    case AST_IF_EXPRESSION:
        return compile_conditional(compiler, node->as.if_expression.condition,
                                   node->as.if_expression.when_true,
                                   node->as.if_expression.when_false, compile_expression);
    case AST_MATCH:
        return report(compiler, position, "Bytecode Error", "match is outside the VM subset");
    default:
        return report(compiler, position, "Bytecode Error", "expression is outside the VM subset");
    }
}

static bool compile_block(Compiler *compiler, const AstNode *node)
{
    size_t base = compiler->bytecode->slot_count;
    if (node->scope_slots > SIZE_MAX - base) {
        return report(compiler, node->token.position, "Internal Error", "too many bytecode slots");
    }

    const Scope *parent = compiler->scope;
    Scope scope = {.parent = parent, .owner = node, .base = base, .count = node->scope_slots};
    compiler->bytecode->slot_count += scope.count;
    compiler->scope = &scope;
    bool success = true;
    for (const AstNode *statement = node->as.block.statements;
         statement; statement = statement->next) {
        if (!compile_statement(compiler, statement)) {
            success = false;
            break;
        }
    }
    compiler->scope = parent;
    return success;
}

static bool compile_while(Compiler *compiler, const AstNode *node)
{
    Bytecode *bytecode = compiler->bytecode;
    size_t head = bytecode->count;
    const AstNode *condition = node->as.loop.condition;
    if (!compile_expression(compiler, condition)) {
        return false;
    }

    size_t exit_jump = bytecode->count;
    if (!emit(compiler, BC_JUMP_IF_FALSE, 0, condition->token.position) ||
        !compile_statement(compiler, node->as.loop.body) ||
        !emit(compiler, BC_JUMP, head, node->token.position)) {
        return false;
    }
    bytecode->code[exit_jump].operand = bytecode->count;
    return true;
}

static bool compile_print(Compiler *compiler, const AstNode *node)
{
    for (const AstNode *argument = node->as.call.arguments; argument; argument = argument->next) {
        if (!compile_expression(compiler, argument)) {
            return false;
        }
    }
    return emit(compiler, BC_PRINT, node->as.call.count, node->token.position);
}

static bool compile_statement(Compiler *compiler, const AstNode *node)
{
    switch (node->kind) {
    case AST_LET:
        return compile_expression(compiler, node->as.let.initializer) &&
               emit_binding(compiler, node, BC_STORE);
    case AST_ASSIGN:
        return compile_expression(compiler, node->as.assign.value) &&
               emit_binding(compiler, node, BC_STORE);
    case AST_BLOCK:
        return compile_block(compiler, node);
    case AST_IF:
        return compile_conditional(compiler, node->as.conditional.condition,
                                   node->as.conditional.then_block,
                                   node->as.conditional.else_block, compile_statement);
    case AST_WHILE:
        return compile_while(compiler, node);
    case AST_CALL:
        if (node->as.call.builtin == BUILTIN_PRINT) {
            return compile_print(compiler, node);
        }
        return report(compiler, node->token.position, "Bytecode Error", "only print calls are supported by the VM");
    case AST_FUNCTION:
    case AST_CLASS:
    case AST_FIELD_ASSIGN:
    case AST_REF_WRITE:
    case AST_RETURN:
    case AST_TRY:
    case AST_THROW:
        return report(compiler, node->token.position, "Bytecode Error", "statement is outside the VM subset");
    default:
        return compile_expression(compiler, node) &&
               emit(compiler, BC_POP, 0, node->token.position);
    }
}

bool compile_bytecode(const Ast *ast, size_t root_slots, Bytecode *bytecode,
                      Diagnostic *diagnostic)
{
    *bytecode = (Bytecode){.slot_count = root_slots};
    Scope root = {.count = root_slots};
    Compiler compiler = {.bytecode = bytecode, .scope = &root, .diagnostic = diagnostic};
    SourcePosition last = {1, 1};
    for (const AstNode *statement = ast->statements; statement; statement = statement->next) {
        if (!compile_statement(&compiler, statement)) {
            return false;
        }
        last = statement->token.position;
    }
    return emit(&compiler, BC_HALT, 0, last);
}
