#include "interpreter.h"

#include <stdlib.h>

#include "value.h"

typedef struct {
    Value *slots;
    FILE *output;
    Diagnostic *diagnostic;
} Interpreter;

static bool execution_error(Interpreter *interpreter, Token token,
                            const char *category, const char *message)
{
    *interpreter->diagnostic = (Diagnostic){token.position, category, message};
    return false;
}

static bool evaluate(Interpreter *interpreter, const AstNode *node, Value *result);

static bool evaluate_integer(Interpreter *interpreter, Token token, bool negative,
                             Value *result)
{
    *result = (Value){.type = TYPE_INT};
    if (!value_parse_int(token, negative, &result->as.integer)) {
        return execution_error(interpreter, token, "Runtime Error", "integer literal out of range");
    }
    return true;
}

static bool evaluate_literal(Interpreter *interpreter, Token token, Value *result)
{
    if (token.kind == TOKEN_INTEGER) {
        return evaluate_integer(interpreter, token, false, result);
    }
    if (token.kind == TOKEN_STRING) {
        *result = (Value){.type = TYPE_STRING, .as.string = token};
    } else {
        *result = (Value){.type = TYPE_BOOL, .as.boolean = token.kind == TOKEN_TRUE};
    }
    return true;
}

static bool evaluate_unary(Interpreter *interpreter, const AstNode *node, Value *result)
{
    const AstNode *operand = node->as.unary.operand;
    if (operand->kind == AST_LITERAL && operand->token.kind == TOKEN_INTEGER) {
        return evaluate_integer(interpreter, operand->token, true, result);
    }

    if (!evaluate(interpreter, operand, result)) {
        return false;
    }
    if (result->as.integer == INT64_MIN) {
        return execution_error(interpreter, node->token, "Runtime Error", "integer overflow");
    }
    result->as.integer = -result->as.integer;
    return true;
}

static bool evaluate_binary(Interpreter *interpreter, const AstNode *node, Value *result)
{
    Value left, right;
    if (!evaluate(interpreter, node->as.binary.left, &left) ||
        !evaluate(interpreter, node->as.binary.right, &right)) {
        return false;
    }

    *result = (Value){.type = TYPE_BOOL};
    switch (node->token.kind) {
    case TOKEN_EQUAL:
        result->as.boolean = value_equal(left, right);
        break;
    case TOKEN_NOT_EQUAL:
        result->as.boolean = !value_equal(left, right);
        break;
    case TOKEN_LESS:
        result->as.boolean = left.as.integer < right.as.integer;
        break;
    case TOKEN_LESS_EQUAL:
        result->as.boolean = left.as.integer <= right.as.integer;
        break;
    case TOKEN_GREATER:
        result->as.boolean = left.as.integer > right.as.integer;
        break;
    case TOKEN_GREATER_EQUAL:
        result->as.boolean = left.as.integer >= right.as.integer;
        break;
    default: {
        *result = (Value){.type = TYPE_INT};
        const char *error = value_arithmetic(node->token.kind, left.as.integer,
                                             right.as.integer, &result->as.integer);
        if (error) {
            return execution_error(interpreter, node->token, "Runtime Error", error);
        }
        break;
    }
    }
    return true;
}

static bool evaluate_print(Interpreter *interpreter, const AstNode *node, Value *result)
{
    const AstNode *arguments = node->as.call.arguments;
    size_t count = 0;
    for (const AstNode *argument = arguments; argument; argument = argument->next) {
        ++count;
    }

    Value *values = count ? calloc(count, sizeof(*values)) : NULL;
    if (count && !values) {
        return execution_error(interpreter, node->token, "Internal Error",
                               "not enough memory to evaluate print arguments");
    }

    size_t index = 0;
    for (const AstNode *argument = arguments; argument; argument = argument->next) {
        if (!evaluate(interpreter, argument, &values[index++])) {
            free(values);
            return false;
        }
    }

    for (index = 0; index < count; ++index) {
        if (index > 0) {
            fputc(' ', interpreter->output);
        }
        value_print(interpreter->output, values[index]);
    }
    fputc('\n', interpreter->output);
    free(values);

    if (ferror(interpreter->output)) {
        return execution_error(interpreter, node->token, "Runtime Error", "could not write output");
    }
    *result = (Value){.type = TYPE_UNIT};
    return true;
}

static bool evaluate(Interpreter *interpreter, const AstNode *node, Value *result)
{
    switch (node->kind) {
    case AST_LITERAL:
        return evaluate_literal(interpreter, node->token, result);
    case AST_IDENTIFIER:
        *result = interpreter->slots[node->binding_slot];
        return true;
    case AST_UNARY:
        return evaluate_unary(interpreter, node, result);
    case AST_BINARY:
        return evaluate_binary(interpreter, node, result);
    case AST_CALL:
        return evaluate_print(interpreter, node, result);
    default:
        return execution_error(interpreter, node->token, "Internal Error", "expected expression");
    }
}

static bool execute_statements(Interpreter *interpreter, const AstNode *node);

static bool execute(Interpreter *interpreter, const AstNode *node)
{
    Value value;
    switch (node->kind) {
    case AST_LET:
        return evaluate(interpreter, node->as.let.initializer,
                        &interpreter->slots[node->binding_slot]);
    case AST_ASSIGN:
        return evaluate(interpreter, node->as.assign.value,
                        &interpreter->slots[node->binding_slot]);
    case AST_BLOCK:
        return execute_statements(interpreter, node->as.block.statements);
    case AST_IF: {
        if (!evaluate(interpreter, node->as.conditional.condition, &value)) {
            return false;
        }
        const AstNode *branch = value.as.boolean
            ? node->as.conditional.then_block : node->as.conditional.else_block;
        return !branch || execute(interpreter, branch);
    }
    case AST_WHILE:
        for (;;) {
            if (!evaluate(interpreter, node->as.loop.condition, &value)) {
                return false;
            }
            if (!value.as.boolean) {
                return true;
            }
            if (!execute(interpreter, node->as.loop.body)) {
                return false;
            }
        }
    default:
        return evaluate(interpreter, node, &value);
    }
}

static bool execute_statements(Interpreter *interpreter, const AstNode *node)
{
    for (; node; node = node->next) {
        if (!execute(interpreter, node)) {
            return false;
        }
    }
    return true;
}

bool interpret(const Ast *ast, size_t slot_count, FILE *output, Diagnostic *diagnostic)
{
    Value *slots = slot_count ? calloc(slot_count, sizeof(*slots)) : NULL;
    if (slot_count && !slots) {
        *diagnostic = (Diagnostic){
            ast->statements->token.position, "Internal Error", "not enough memory for variables"
        };
        return false;
    }

    Interpreter interpreter = {slots, output, diagnostic};
    bool success = execute_statements(&interpreter, ast->statements);
    free(slots);
    return success;
}
