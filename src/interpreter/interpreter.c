#include "interpreter.h"

#include <stdlib.h>

#include "arena.h"
#include "value.h"

struct Environment {
    Environment *parent;
    const AstNode *owner;
    Value cells[];
};

typedef struct {
    Arena heap;
    Environment *environment;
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
    Environment *frame = interpreter->environment;
    while (frame->owner != node->binding_scope) {
        frame = frame->parent;
    }
    return &frame->cells[node->binding_slot];
}

static Environment *new_environment(Interpreter *interpreter, Environment *parent,
                                    const AstNode *owner, size_t count, Token token)
{
    Environment *frame = NULL;
    if (count <= (SIZE_MAX - sizeof(*frame)) / sizeof(frame->cells[0])) {
        frame = arena_alloc(&interpreter->heap, sizeof(*frame) + count * sizeof(frame->cells[0]));
    }
    if (!frame) {
        execution_error(interpreter, token, "Internal Error", "not enough memory for variable storage");
        return NULL;
    }
    frame->parent = parent;
    frame->owner = owner;
    return frame;
}

static List *new_list(Interpreter *interpreter, size_t count, Token token)
{
    List *list = NULL;
    if (count <= (SIZE_MAX - sizeof(*list)) / sizeof(list->items[0])) {
        list = arena_alloc(&interpreter->heap, sizeof(*list) + count * sizeof(list->items[0]));
    }
    if (!list) {
        execution_error(interpreter, token, "Internal Error", "not enough memory for a list");
        return NULL;
    }
    list->count = count;
    return list;
}

static Value capture(const Interpreter *interpreter, const AstNode *node)
{
    return (Value){.type = TYPE_FUNCTION, .as.closure = {node, interpreter->environment}};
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

static bool invoke(Interpreter *interpreter, Closure closure, const Value *arguments,
                   Value *result)
{
    const AstNode *function = closure.function;
    Environment *frame = closure.environment;
    if (function->scope_slots) {
        frame = new_environment(interpreter, frame, function, function->scope_slots, function->token);
        if (!frame) {
            return false;
        }
    }

    size_t index = 0;
    for (const AstNode *parameter = function->as.function.parameters;
         parameter; parameter = parameter->next) {
        frame->cells[parameter->binding_slot] = arguments[index++];
    }

    Environment *caller = interpreter->environment;
    interpreter->environment = frame;
    bool success;
    if (function->kind == AST_LAMBDA) {
        success = evaluate(interpreter, function->as.function.body, result);
    } else {
        *result = (Value){.type = TYPE_UNIT};
        success = execute(interpreter, function->as.function.body, result) != FLOW_ERROR;
    }
    interpreter->environment = caller;
    return success;
}

static bool evaluate_values(Interpreter *interpreter, const AstNode *node, Value *values)
{
    for (; node; node = node->next, ++values) {
        if (!evaluate(interpreter, node, values)) {
            return false;
        }
    }
    return true;
}

static bool evaluate_list(Interpreter *interpreter, const AstNode *node, Value *result)
{
    List *list = new_list(interpreter, node->as.list.count, node->token);
    if (!list || !evaluate_values(interpreter, node->as.list.elements, list->items)) {
        return false;
    }
    *result = (Value){.type = TYPE_LIST, .as.list = list};
    return true;
}

static bool apply_map(Interpreter *interpreter, Token token, const Value *arguments, Value *result)
{
    const List *input = arguments[1].as.list;
    List *output = new_list(interpreter, input->count, token);
    if (!output) {
        return false;
    }
    Closure callback = arguments[0].as.closure;
    for (size_t index = 0; index < input->count; ++index) {
        if (!invoke(interpreter, callback, &input->items[index], &output->items[index])) {
            return false;
        }
    }
    *result = (Value){.type = TYPE_LIST, .as.list = output};
    return true;
}

static bool apply_print(Interpreter *interpreter, const AstNode *node,
                        const Value *arguments, Value *result)
{
    for (size_t index = 0; index < node->as.call.count; ++index) {
        if (index > 0) {
            fputc(' ', interpreter->output);
        }
        value_print(interpreter->output, arguments[index]);
    }
    fputc('\n', interpreter->output);

    if (ferror(interpreter->output)) {
        return execution_error(interpreter, node->token, "Runtime Error", "could not write output");
    }
    *result = (Value){.type = TYPE_UNIT};
    return true;
}

static bool evaluate_call(Interpreter *interpreter, const AstNode *node, Value *result)
{
    Value callee;
    Builtin builtin = node->as.call.builtin;
    if (builtin == BUILTIN_NONE && !evaluate(interpreter, node->as.call.callee, &callee)) {
        return false;
    }

    size_t count = node->as.call.count;
    Value *arguments = count && count <= SIZE_MAX / sizeof(*arguments)
        ? malloc(count * sizeof(*arguments)) : NULL;
    if (count && !arguments) {
        return execution_error(interpreter, node->token, "Internal Error",
                               "not enough memory to evaluate arguments");
    }

    bool success = evaluate_values(interpreter, node->as.call.arguments, arguments);
    if (success) {
        switch (builtin) {
        case BUILTIN_NONE:
            success = invoke(interpreter, callee.as.closure, arguments, result);
            break;
        case BUILTIN_MAP:
            success = apply_map(interpreter, node->token, arguments, result);
            break;
        case BUILTIN_PRINT:
            success = apply_print(interpreter, node, arguments, result);
            break;
        }
    }
    free(arguments);
    return success;
}

static bool evaluate_if_expression(Interpreter *interpreter, const AstNode *node, Value *result)
{
    Value condition;
    if (!evaluate(interpreter, node->as.if_expression.condition, &condition)) {
        return false;
    }

    const AstNode *branch = condition.as.boolean
        ? node->as.if_expression.when_true : node->as.if_expression.when_false;
    return evaluate(interpreter, branch, result);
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
    case AST_IF_EXPRESSION:
        return evaluate_if_expression(interpreter, node, result);
    case AST_CALL:
        return evaluate_call(interpreter, node, result);
    case AST_LIST:
        return evaluate_list(interpreter, node, result);
    case AST_LAMBDA:
        *result = capture(interpreter, node);
        return true;
    case AST_REFERENCE:
        *result = (Value){.type = TYPE_REFERENCE, .as.reference = variable(interpreter, node)};
        return true;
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
    Value *destination = variable(interpreter, node);
    if (node->kind == AST_REF_WRITE) {
        destination = destination->as.reference;
    }

    Value evaluated;
    if (!evaluate(interpreter, value, &evaluated)) {
        return FLOW_ERROR;
    }
    *destination = evaluated;
    return FLOW_NEXT;
}

static Flow execute_block(Interpreter *interpreter, const AstNode *node, Value *returned)
{
    Environment *parent = interpreter->environment;
    if (node->scope_slots) {
        Environment *frame = new_environment(interpreter, parent, node, node->scope_slots, node->token);
        if (!frame) {
            return FLOW_ERROR;
        }
        interpreter->environment = frame;
    }

    Flow flow = execute_statements(interpreter, node->as.block.statements, returned);
    interpreter->environment = parent;
    return flow;
}

static Flow execute_statement(Interpreter *interpreter, const AstNode *node, Value *returned)
{
    Value value;
    switch (node->kind) {
    case AST_FUNCTION:
        *variable(interpreter, node) = capture(interpreter, node);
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
    case AST_REF_WRITE:
        return store_variable(interpreter, node, node->as.assign.value);
    case AST_BLOCK:
        return execute_block(interpreter, node, returned);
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
    Interpreter interpreter = {.output = output, .diagnostic = diagnostic};
    if (slot_count) {
        interpreter.environment = new_environment(&interpreter, NULL, NULL, slot_count,
                                                  ast->statements->token);
        if (!interpreter.environment) {
            arena_destroy(&interpreter.heap);
            return false;
        }
    }

    Value discarded;
    Flow flow = execute_statements(&interpreter, ast->statements, &discarded);
    arena_destroy(&interpreter.heap);
    return flow != FLOW_ERROR;
}
