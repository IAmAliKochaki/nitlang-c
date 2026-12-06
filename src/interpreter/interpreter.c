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
    Environment *root;
    FILE *output;
    Diagnostic *diagnostic;
    Token exception;
    unsigned depth;
} Interpreter;

typedef enum {
    FLOW_NEXT,
    FLOW_RETURN,
    FLOW_THROW,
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
    return (Value){.type = TYPE_FUNCTION, .as.closure = {
        .function = node, .environment = interpreter->environment
    }};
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

    if (closure.receiver) {
        frame->cells[0] = (Value){.type = TYPE_OBJECT, .as.object = closure.receiver};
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
        Flow flow = execute(interpreter, function->as.function.body, result);
        success = flow == FLOW_NEXT || flow == FLOW_RETURN;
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

static bool read_arguments(Interpreter *interpreter, const AstNode *first, size_t count,
                           Token token, Value **result)
{
    Value *arguments = count && count <= SIZE_MAX / sizeof(*arguments)
        ? malloc(count * sizeof(*arguments)) : NULL;
    if (count && !arguments) {
        return execution_error(interpreter, token, "Internal Error",
                               "not enough memory to evaluate arguments");
    }
    if (!evaluate_values(interpreter, first, arguments)) {
        free(arguments);
        return false;
    }

    *result = arguments;
    return true;
}

static bool evaluate_call(Interpreter *interpreter, const AstNode *node, Value *result)
{
    Value callee;
    Builtin builtin = node->as.call.builtin;
    if (builtin == BUILTIN_NONE && !evaluate(interpreter, node->as.call.callee, &callee)) {
        return false;
    }

    Value *arguments;
    if (!read_arguments(interpreter, node->as.call.arguments, node->as.call.count,
                        node->token, &arguments)) {
        return false;
    }

    bool success = false;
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

static bool read_receiver(Interpreter *interpreter, const AstNode *member, Object **receiver)
{
    Value value;
    if (!evaluate(interpreter, member->as.member.receiver, &value)) {
        return false;
    }
    *receiver = value.as.object;
    return true;
}

static const AstNode *find_method(const AstNode *class_decl, Token name)
{
    for (; class_decl; class_decl = class_decl->as.class_decl.parent) {
        for (const AstNode *member = class_decl->as.class_decl.members;
             member; member = member->next) {
            if (member->kind == AST_FUNCTION && token_text_equal(member->token, name)) {
                return member;
            }
        }
    }
    return NULL;
}

static Closure bind_method(const Interpreter *interpreter, Object *receiver,
                           const AstNode *method)
{
    return (Closure){.function = method, .environment = interpreter->root, .receiver = receiver};
}

static bool evaluate_member(Interpreter *interpreter, const AstNode *member, Value *result)
{
    Object *receiver;
    if (!read_receiver(interpreter, member, &receiver)) {
        return false;
    }
    if (member->as.member.method) {
        const AstNode *method = find_method(receiver->class_decl, member->token);
        if (!method) {
            return execution_error(interpreter, member->token, "Internal Error", "no method implementation");
        }
        *result = (Value){.type = TYPE_FUNCTION, .as.closure = bind_method(interpreter, receiver, method)};
        return true;
    }

    Value field = receiver->fields[member->binding_slot];
    if (field.type == TYPE_INVALID) {
        return execution_error(interpreter, member->token, "Runtime Error", "field is not initialized");
    }
    *result = field;
    return true;
}

static Object *new_object(Interpreter *interpreter, const AstNode *class_decl, Token token)
{
    Object *object = NULL;
    size_t count = class_decl->as.class_decl.field_count;
    if (count <= (SIZE_MAX - sizeof(*object)) / sizeof(object->fields[0])) {
        object = arena_alloc(&interpreter->heap, sizeof(*object) + count * sizeof(object->fields[0]));
    }
    if (!object) {
        execution_error(interpreter, token, "Internal Error", "not enough memory for an object");
        return NULL;
    }
    object->class_decl = class_decl;
    for (size_t index = 0; index < count; ++index) {
        object->fields[index] = (Value){.type = TYPE_INVALID};
    }
    return object;
}

static bool initialize_own_fields(Interpreter *interpreter, Object *object, const AstNode *class_decl)
{
    Environment *caller = interpreter->environment;
    Environment *frame = NULL;
    bool success = true;
    for (const AstNode *field = class_decl->as.class_decl.members; field; field = field->next) {
        if (field->kind != AST_FIELD || !field->as.let.initializer) {
            continue;
        }
        if (!frame) {
            frame = new_environment(interpreter, interpreter->root, class_decl, 1, class_decl->token);
            if (!frame) {
                return false;
            }
            frame->cells[0] = (Value){.type = TYPE_OBJECT, .as.object = object};
            interpreter->environment = frame;
        }
        Value value;
        if (!evaluate(interpreter, field->as.let.initializer, &value)) {
            success = false;
            break;
        }
        object->fields[field->binding_slot] = value;
    }
    interpreter->environment = caller;
    return success;
}

static bool initialize_fields(Interpreter *interpreter, Object *object, const AstNode *class_decl)
{
    if (!enter_node(interpreter, class_decl->token)) {
        return false;
    }
    const AstNode *parent = class_decl->as.class_decl.parent;
    bool success = (!parent || initialize_fields(interpreter, object, parent)) &&
                   initialize_own_fields(interpreter, object, class_decl);
    --interpreter->depth;
    return success;
}

static bool evaluate_new(Interpreter *interpreter, const AstNode *node, Value *result)
{
    Value *arguments;
    if (!read_arguments(interpreter, node->as.construct.arguments, node->as.construct.count,
                        node->token, &arguments)) {
        return false;
    }

    const AstNode *class_decl = node->as.construct.target;
    Object *object = new_object(interpreter, class_decl, node->token);
    bool success = object && initialize_fields(interpreter, object, class_decl);
    const AstNode *constructor = class_decl->as.class_decl.constructor;
    if (success && constructor) {
        Value ignored;
        success = invoke(interpreter, bind_method(interpreter, object, constructor), arguments, &ignored);
    }
    free(arguments);

    if (success) {
        *result = (Value){.type = TYPE_OBJECT, .as.object = object};
    }
    return success;
}

static bool evaluate_expression(Interpreter *interpreter, const AstNode *node, Value *result)
{
    switch (node->kind) {
    case AST_LITERAL:
        return evaluate_literal(interpreter, node->token, result);
    case AST_NEW:
        return evaluate_new(interpreter, node, result);
    case AST_MEMBER:
        return evaluate_member(interpreter, node, result);
    case AST_THIS:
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

/* A failed expression can carry a language exception through any call. */
static Flow failed_expression(const Interpreter *interpreter)
{
    return interpreter->exception.kind == TOKEN_STRING ? FLOW_THROW : FLOW_ERROR;
}

static Flow store_variable(Interpreter *interpreter, const AstNode *node, const AstNode *value)
{
    Value *destination = variable(interpreter, node);
    if (node->kind == AST_REF_WRITE) {
        destination = destination->as.reference;
    }

    Value evaluated;
    if (!evaluate(interpreter, value, &evaluated)) {
        return failed_expression(interpreter);
    }
    *destination = evaluated;
    return FLOW_NEXT;
}

static Flow store_field(Interpreter *interpreter, const AstNode *node)
{
    const AstNode *field = node->as.assign.member;
    Object *receiver;
    Value value;
    if (!read_receiver(interpreter, field, &receiver) ||
        !evaluate(interpreter, node->as.assign.value, &value)) {
        return failed_expression(interpreter);
    }
    receiver->fields[field->binding_slot] = value;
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

static Flow execute_throw(Interpreter *interpreter, const AstNode *node)
{
    Value value;
    if (!evaluate(interpreter, node->as.throw_statement.value, &value)) {
        return failed_expression(interpreter);
    }
    interpreter->exception = value.as.string;
    interpreter->exception.position = node->token.position;
    return FLOW_THROW;
}

static Flow execute_try(Interpreter *interpreter, const AstNode *node, Value *returned)
{
    Flow flow = execute(interpreter, node->as.try_statement.body, returned);
    if (flow != FLOW_THROW) {
        return flow;
    }

    Token exception = interpreter->exception;
    interpreter->exception = (Token){0};
    Environment *parent = interpreter->environment;
    Environment *handler = new_environment(interpreter, parent, node, node->scope_slots, node->token);
    if (!handler) {
        return FLOW_ERROR;
    }

    handler->cells[node->binding_slot] = (Value){.type = TYPE_STRING, .as.string = exception};
    interpreter->environment = handler;
    flow = execute(interpreter, node->as.try_statement.handler, returned);
    interpreter->environment = parent;
    return flow;
}

static Flow execute_statement(Interpreter *interpreter, const AstNode *node, Value *returned)
{
    Value value;
    switch (node->kind) {
    case AST_CLASS:
        return FLOW_NEXT;
    case AST_FUNCTION:
        *variable(interpreter, node) = capture(interpreter, node);
        return FLOW_NEXT;
    case AST_TRY:
        return execute_try(interpreter, node, returned);
    case AST_THROW:
        return execute_throw(interpreter, node);
    case AST_RETURN:
        if (node->as.return_statement.value &&
            !evaluate(interpreter, node->as.return_statement.value, returned)) {
            return failed_expression(interpreter);
        }
        return FLOW_RETURN;
    case AST_LET:
        return store_variable(interpreter, node, node->as.let.initializer);
    case AST_ASSIGN:
    case AST_REF_WRITE:
        return store_variable(interpreter, node, node->as.assign.value);
    case AST_FIELD_ASSIGN:
        return store_field(interpreter, node);
    case AST_BLOCK:
        return execute_block(interpreter, node, returned);
    case AST_IF: {
        if (!evaluate(interpreter, node->as.conditional.condition, &value)) {
            return failed_expression(interpreter);
        }
        const AstNode *branch = value.as.boolean
            ? node->as.conditional.then_block : node->as.conditional.else_block;
        return branch ? execute(interpreter, branch, returned) : FLOW_NEXT;
    }
    case AST_WHILE:
        for (;;) {
            if (!evaluate(interpreter, node->as.loop.condition, &value)) {
                return failed_expression(interpreter);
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
        return evaluate(interpreter, node, &value) ? FLOW_NEXT : failed_expression(interpreter);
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

bool interpret(const Ast *ast, size_t slot_count, FILE *output, Diagnostic *diagnostic,
               Token *uncaught_exception)
{
    *uncaught_exception = (Token){0};
    Interpreter interpreter = {.output = output, .diagnostic = diagnostic};
    if (slot_count) {
        interpreter.environment = new_environment(&interpreter, NULL, NULL, slot_count,
                                                  ast->statements->token);
        interpreter.root = interpreter.environment;
        if (!interpreter.environment) {
            arena_destroy(&interpreter.heap);
            return false;
        }
    }

    Value discarded;
    Flow flow = execute_statements(&interpreter, ast->statements, &discarded);
    if (flow == FLOW_THROW) {
        Token exception = interpreter.exception;
        *diagnostic = (Diagnostic){exception.position, "Runtime Error", "uncaught exception"};
        *uncaught_exception = exception;
    }
    arena_destroy(&interpreter.heap);
    return flow == FLOW_NEXT;
}
