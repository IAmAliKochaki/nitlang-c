#include "interpreter.h"

#include <stdlib.h>

#include "value.h"

typedef struct {
    Value *globals;
    Value *locals;
    FILE *output;
    Diagnostic *diagnostic;
    unsigned depth;
} Interpreter;

typedef enum {
    FLOW_NEXT,
    FLOW_RETURN,
    FLOW_ERROR,
} Flow;

enum { MAX_EXECUTION_DEPTH = 1024 };

static bool execution_error(Interpreter *interpreter, Token token,
                            const char *category, const char *message)
{
    *interpreter->diagnostic = (Diagnostic){token.position, category, message};
    return false;
}

static bool enter_node(Interpreter *interpreter, Token token)
{
    if (interpreter->depth == MAX_EXECUTION_DEPTH) {
        return execution_error(interpreter, token, "Runtime Error",
                               "execution nesting limit exceeded");
    }
    ++interpreter->depth;
    return true;
}

static Value *variable(Interpreter *interpreter, const AstNode *node)
{
    Value *slots = node->binding_global ? interpreter->globals : interpreter->locals;
    return &slots[node->binding_slot];
}

static bool evaluate(Interpreter *interpreter, const AstNode *node, Value *result);
static Flow execute(Interpreter *interpreter, const AstNode *node, Value *returned);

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

static bool evaluate_function_call(Interpreter *interpreter, const AstNode *call,
                                   Value *result)
{
    const AstNode *function = call->as.call.target;
    size_t count = function->as.function.local_count;
    Value *locals = count ? calloc(count, sizeof(*locals)) : NULL;
    if (count && !locals) {
        return execution_error(interpreter, call->token, "Internal Error",
                               "not enough memory for function locals");
    }

    /* Evaluate arguments left to right with the caller's locals still active. */
    const AstNode *argument = call->as.call.arguments;
    for (const AstNode *parameter = function->as.function.parameters;
         parameter; parameter = parameter->next, argument = argument->next) {
        if (!evaluate(interpreter, argument, &locals[parameter->binding_slot])) {
            free(locals);
            return false;
        }
    }

    Value *caller_locals = interpreter->locals;
    interpreter->locals = locals;
    Value returned = {.type = TYPE_UNIT};
    Flow flow = execute(interpreter, function->as.function.body, &returned);
    interpreter->locals = caller_locals;
    free(locals);
    if (flow == FLOW_ERROR) {
        return false;
    }

    *result = returned;
    return true;
}

static bool evaluate_expression(Interpreter *interpreter, const AstNode *node, Value *result)
{
    switch (node->kind) {
    case AST_LITERAL:
        return evaluate_literal(interpreter, node->token, result);
    case AST_IDENTIFIER:
        *result = *variable(interpreter, node);
        return true;
    case AST_UNARY:
        return evaluate_unary(interpreter, node, result);
    case AST_BINARY:
        return evaluate_binary(interpreter, node, result);
    case AST_CALL:
        if (node->as.call.target) {
            return evaluate_function_call(interpreter, node, result);
        }
        return evaluate_print(interpreter, node, result);
    default:
        return execution_error(interpreter, node->token, "Internal Error", "expected expression");
    }
}

static bool evaluate(Interpreter *interpreter, const AstNode *node, Value *result)
{
    if (!enter_node(interpreter, node->token)) {
        return false;
    }
    bool success = evaluate_expression(interpreter, node, result);
    --interpreter->depth;
    return success;
}

static Flow execute_statements(Interpreter *interpreter, const AstNode *node, Value *returned);

static Flow store_variable(Interpreter *interpreter, const AstNode *node, const AstNode *value)
{
    Value evaluated;
    if (!evaluate(interpreter, value, &evaluated)) {
        return FLOW_ERROR;
    }
    *variable(interpreter, node) = evaluated;
    return FLOW_NEXT;
}

static Flow execute_statement(Interpreter *interpreter, const AstNode *node, Value *returned)
{
    Value value;
    switch (node->kind) {
    case AST_FUNCTION:
        return FLOW_NEXT;
    case AST_RETURN:
        if (node->as.return_statement.value &&
            !evaluate(interpreter, node->as.return_statement.value, returned)) {
            return FLOW_ERROR;
        }
        return FLOW_RETURN;
    case AST_LET:
        return store_variable(interpreter, node, node->as.let.initializer);
    case AST_ASSIGN:
        return store_variable(interpreter, node, node->as.assign.value);
    case AST_BLOCK:
        return execute_statements(interpreter, node->as.block.statements, returned);
    case AST_IF: {
        if (!evaluate(interpreter, node->as.conditional.condition, &value)) {
            return FLOW_ERROR;
        }
        const AstNode *branch = value.as.boolean
            ? node->as.conditional.then_block : node->as.conditional.else_block;
        return branch ? execute(interpreter, branch, returned) : FLOW_NEXT;
    }
    case AST_WHILE:
        for (;;) {
            if (!evaluate(interpreter, node->as.loop.condition, &value)) {
                return FLOW_ERROR;
            }
            if (!value.as.boolean) {
                return FLOW_NEXT;
            }
            Flow flow = execute(interpreter, node->as.loop.body, returned);
            if (flow != FLOW_NEXT) {
                return flow;
            }
        }
    default:
        return evaluate(interpreter, node, &value) ? FLOW_NEXT : FLOW_ERROR;
    }
}

static Flow execute(Interpreter *interpreter, const AstNode *node, Value *returned)
{
    if (!enter_node(interpreter, node->token)) {
        return FLOW_ERROR;
    }
    Flow flow = execute_statement(interpreter, node, returned);
    --interpreter->depth;
    return flow;
}

static Flow execute_statements(Interpreter *interpreter, const AstNode *node, Value *returned)
{
    for (; node; node = node->next) {
        Flow flow = execute(interpreter, node, returned);
        if (flow != FLOW_NEXT) {
            return flow;
        }
    }
    return FLOW_NEXT;
}

bool interpret(const Ast *ast, size_t slot_count, FILE *output, Diagnostic *diagnostic)
{
    Value *globals = slot_count ? calloc(slot_count, sizeof(*globals)) : NULL;
    if (slot_count && !globals) {
        *diagnostic = (Diagnostic){
            ast->statements->token.position, "Internal Error", "not enough memory for variables"
        };
        return false;
    }

    Interpreter interpreter = {.globals = globals, .output = output, .diagnostic = diagnostic};
    Value discarded;
    Flow flow = execute_statements(&interpreter, ast->statements, &discarded);
    free(globals);
    return flow != FLOW_ERROR;
}
