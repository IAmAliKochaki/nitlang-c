#include "interpreter.h"

#include <stdlib.h>

typedef struct {
    Heap heap;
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

static Reference location(Interpreter *interpreter, const AstNode *node)
{
    Environment *frame = interpreter->heap.current;
    while (frame->owner != node->binding_scope) {
        frame = frame->parent;
    }
    return (Reference){.environment = frame, .slot = node->binding_slot};
}

static Value *cell(Reference reference)
{
    return &reference.environment->cells[reference.slot];
}

static Environment *new_environment(Interpreter *interpreter, Environment *parent,
                                    const AstNode *owner, size_t count, Token token)
{
    Environment *frame = heap_new_environment(&interpreter->heap, parent, owner, count);
    if (!frame) {
        execution_error(interpreter, token, "Internal Error", "not enough memory for variable storage");
    }
    return frame;
}

static List *new_list(Interpreter *interpreter, size_t count, Token token)
{
    List *list = heap_new_list(&interpreter->heap, count);
    if (!list) {
        execution_error(interpreter, token, "Internal Error", "not enough memory for a list");
    }
    return list;
}

static Value capture(const Interpreter *interpreter, const AstNode *node)
{
    return (Value){.type = TYPE_FUNCTION, .as.closure = {
        .function = node, .environment = interpreter->heap.current
    }};
}

static bool evaluate(Interpreter *interpreter, const AstNode *node, Value *result);
static Flow execute(Interpreter *interpreter, const AstNode *node, Value *returned);

static bool evaluate_literal(Interpreter *interpreter, Token token, bool negative, Value *result)
{
    const char *error = value_literal(token, negative, result);
    return !error || execution_error(interpreter, token, "Runtime Error", error);
}

static bool evaluate_unary(Interpreter *interpreter, const AstNode *node, Value *result)
{
    const AstNode *operand = node->as.unary.operand;
    if (operand->kind == AST_LITERAL && operand->token.kind == TOKEN_INTEGER) {
        return evaluate_literal(interpreter, operand->token, true, result);
    }

    Value value;
    if (!evaluate(interpreter, operand, &value)) {
        return false;
    }
    const char *error = value_negate(value, result);
    return !error || execution_error(interpreter, node->token, "Runtime Error", error);
}

static bool evaluate_binary(Interpreter *interpreter, const AstNode *node, Value *result)
{
    Value left, right;
    if (!evaluate(interpreter, node->as.binary.left, &left) ||
        !evaluate(interpreter, node->as.binary.right, &right)) {
        return false;
    }
    const char *error = value_binary(node->token.kind, left, right, result);
    return !error || execution_error(interpreter, node->token, "Runtime Error", error);
}

/* Callers pin the callable and arguments before a frame can allocate. */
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

    Environment *caller = interpreter->heap.current;
    HeapRoot caller_root = {.object = heap_environment_header(caller)};
    heap_pin(&interpreter->heap, &caller_root);
    interpreter->heap.current = frame;
    bool success;
    if (function->kind == AST_LAMBDA) {
        success = evaluate(interpreter, function->as.function.body, result);
    } else {
        *result = (Value){.type = TYPE_UNIT};
        Flow flow = execute(interpreter, function->as.function.body, result);
        success = flow == FLOW_NEXT || flow == FLOW_RETURN;
    }
    interpreter->heap.current = caller;
    heap_unpin(&interpreter->heap, &caller_root);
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
    if (!list) {
        return false;
    }

    HeapRoot root = {.object = &list->header};
    heap_pin(&interpreter->heap, &root);
    bool success = evaluate_values(interpreter, node->as.list.elements, list->items);
    heap_unpin(&interpreter->heap, &root);
    if (success) {
        *result = (Value){.type = TYPE_LIST, .as.list = list};
    }
    return success;
}

static bool apply_map(Interpreter *interpreter, Token token, const Value *arguments, Value *result)
{
    const List *input = arguments[1].as.list;
    List *output = new_list(interpreter, input->count, token);
    if (!output) {
        return false;
    }

    HeapRoot root = {.object = &output->header};
    heap_pin(&interpreter->heap, &root);
    Closure callback = arguments[0].as.closure;
    bool success = true;
    for (size_t index = 0; index < input->count; ++index) {
        if (!invoke(interpreter, callback, &input->items[index], &output->items[index])) {
            success = false;
            break;
        }
    }
    heap_unpin(&interpreter->heap, &root);
    if (success) {
        *result = (Value){.type = TYPE_LIST, .as.list = output};
    }
    return success;
}

static bool apply_print(Interpreter *interpreter, const AstNode *node,
                        const Value *arguments, Value *result)
{
    if (!value_print_line(interpreter->output, arguments, node->as.call.count)) {
        return execution_error(interpreter, node->token, "Runtime Error", "could not write output");
    }
    *result = (Value){.type = TYPE_UNIT};
    return true;
}

typedef struct {
    Value *values;
    HeapRoot root;
} Arguments;

static void release_arguments(Interpreter *interpreter, Arguments *arguments)
{
    heap_unpin(&interpreter->heap, &arguments->root);
    free(arguments->values);
}

static bool read_arguments(Interpreter *interpreter, const AstNode *first, size_t count,
                           Token token, Arguments *arguments)
{
    arguments->values = count && count <= SIZE_MAX / sizeof(*arguments->values)
        ? calloc(count, sizeof(*arguments->values)) : NULL;
    if (count && !arguments->values) {
        return execution_error(interpreter, token, "Internal Error",
                               "not enough memory to evaluate arguments");
    }

    arguments->root = (HeapRoot){.values = arguments->values, .count = count};
    heap_pin(&interpreter->heap, &arguments->root);
    if (!evaluate_values(interpreter, first, arguments->values)) {
        release_arguments(interpreter, arguments);
        return false;
    }
    return true;
}

static bool evaluate_call(Interpreter *interpreter, const AstNode *node, Value *result)
{
    Value callee = {0};
    Builtin builtin = node->as.call.builtin;
    if (builtin == BUILTIN_NONE && !evaluate(interpreter, node->as.call.callee, &callee)) {
        return false;
    }

    HeapRoot callee_root = {.values = &callee, .count = 1};
    heap_pin(&interpreter->heap, &callee_root);
    Arguments arguments;
    if (!read_arguments(interpreter, node->as.call.arguments, node->as.call.count,
                        node->token, &arguments)) {
        heap_unpin(&interpreter->heap, &callee_root);
        return false;
    }

    bool success = false;
    switch (builtin) {
    case BUILTIN_NONE:
        success = invoke(interpreter, callee.as.closure, arguments.values, result);
        break;
    case BUILTIN_MAP:
        success = apply_map(interpreter, node->token, arguments.values, result);
        break;
    case BUILTIN_PRINT:
        success = apply_print(interpreter, node, arguments.values, result);
        break;
    }
    release_arguments(interpreter, &arguments);
    heap_unpin(&interpreter->heap, &callee_root);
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
    return (Closure){.function = method, .environment = interpreter->heap.root, .receiver = receiver};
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

static bool initialize_own_fields(Interpreter *interpreter, Object *object, const AstNode *class_decl)
{
    Environment *caller = interpreter->heap.current;
    HeapRoot caller_root = {.object = heap_environment_header(caller)};
    heap_pin(&interpreter->heap, &caller_root);
    Environment *frame = NULL;
    bool success = true;
    for (const AstNode *field = class_decl->as.class_decl.members; field; field = field->next) {
        if (field->kind != AST_FIELD || !field->as.let.initializer) {
            continue;
        }
        if (!frame) {
            frame = new_environment(interpreter, interpreter->heap.root, class_decl, 1, class_decl->token);
            if (!frame) {
                success = false;
                break;
            }
            frame->cells[0] = (Value){.type = TYPE_OBJECT, .as.object = object};
            interpreter->heap.current = frame;
        }
        Value value;
        if (!evaluate(interpreter, field->as.let.initializer, &value)) {
            success = false;
            break;
        }
        object->fields[field->binding_slot] = value;
    }
    interpreter->heap.current = caller;
    heap_unpin(&interpreter->heap, &caller_root);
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
    Arguments arguments;
    if (!read_arguments(interpreter, node->as.construct.arguments, node->as.construct.count,
                        node->token, &arguments)) {
        return false;
    }

    const AstNode *class_decl = node->as.construct.target;
    Object *object = heap_new_object(&interpreter->heap, class_decl, class_decl->as.class_decl.field_count);
    if (!object) {
        release_arguments(interpreter, &arguments);
        return execution_error(interpreter, node->token, "Internal Error", "not enough memory for an object");
    }

    HeapRoot root = {.object = &object->header};
    heap_pin(&interpreter->heap, &root);
    bool success = initialize_fields(interpreter, object, class_decl);
    const AstNode *constructor = class_decl->as.class_decl.constructor;
    if (success && constructor) {
        Value ignored;
        success = invoke(interpreter, bind_method(interpreter, object, constructor),
                         arguments.values, &ignored);
    }
    heap_unpin(&interpreter->heap, &root);
    release_arguments(interpreter, &arguments);
    if (success) {
        *result = (Value){.type = TYPE_OBJECT, .as.object = object};
    }
    return success;
}

static bool evaluate_match(Interpreter *interpreter, const AstNode *node, Value *result)
{
    Value subject;
    if (!evaluate(interpreter, node->as.match_expression.subject, &subject)) {
        return false;
    }
    for (const AstNode *arm = node->as.match_expression.arms; arm; arm = arm->next) {
        if (arm->token.kind == TOKEN_IDENTIFIER) {
            return evaluate(interpreter, arm->as.match_arm.body, result);
        }

        Value pattern;
        const char *error = value_literal(arm->token, arm->as.match_arm.negative, &pattern);
        if (error) {
            return execution_error(interpreter, arm->token, "Internal Error", error);
        }
        if (value_equal(subject, pattern)) {
            return evaluate(interpreter, arm->as.match_arm.body, result);
        }
    }
    return execution_error(interpreter, node->token, "Internal Error", "no arm in exhaustive match");
}

static bool evaluate_expression(Interpreter *interpreter, const AstNode *node, Value *result)
{
    switch (node->kind) {
    case AST_LITERAL:
        return evaluate_literal(interpreter, node->token, false, result);
    case AST_NEW:
        return evaluate_new(interpreter, node, result);
    case AST_MEMBER:
        return evaluate_member(interpreter, node, result);
    case AST_THIS:
    case AST_IDENTIFIER:
        *result = *cell(location(interpreter, node));
        return true;
    case AST_UNARY:
        return evaluate_unary(interpreter, node, result);
    case AST_BINARY:
        return evaluate_binary(interpreter, node, result);
    case AST_IF_EXPRESSION:
        return evaluate_if_expression(interpreter, node, result);
    case AST_CALL:
        return evaluate_call(interpreter, node, result);
    case AST_MATCH:
        return evaluate_match(interpreter, node, result);
    case AST_LIST:
        return evaluate_list(interpreter, node, result);
    case AST_LAMBDA:
        *result = capture(interpreter, node);
        return true;
    case AST_REFERENCE:
        *result = (Value){.type = TYPE_REFERENCE, .as.reference = location(interpreter, node)};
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
    Reference destination = location(interpreter, node);
    if (node->kind == AST_REF_WRITE) {
        destination = cell(destination)->as.reference;
    }

    HeapRoot root = {.object = heap_environment_header(destination.environment)};
    heap_pin(&interpreter->heap, &root);
    Value evaluated;
    bool success = evaluate(interpreter, value, &evaluated);
    heap_unpin(&interpreter->heap, &root);
    if (!success) {
        return failed_expression(interpreter);
    }
    *cell(destination) = evaluated;
    return FLOW_NEXT;
}

static Flow store_field(Interpreter *interpreter, const AstNode *node)
{
    const AstNode *field = node->as.assign.member;
    Object *receiver;
    if (!read_receiver(interpreter, field, &receiver)) {
        return failed_expression(interpreter);
    }

    HeapRoot root = {.object = &receiver->header};
    heap_pin(&interpreter->heap, &root);
    Value value;
    bool success = evaluate(interpreter, node->as.assign.value, &value);
    heap_unpin(&interpreter->heap, &root);
    if (!success) {
        return failed_expression(interpreter);
    }
    receiver->fields[field->binding_slot] = value;
    return FLOW_NEXT;
}

static Flow execute_block(Interpreter *interpreter, const AstNode *node, Value *returned)
{
    Environment *parent = interpreter->heap.current;
    if (node->scope_slots) {
        Environment *frame = new_environment(interpreter, parent, node, node->scope_slots, node->token);
        if (!frame) {
            return FLOW_ERROR;
        }
        interpreter->heap.current = frame;
    }

    Flow flow = execute_statements(interpreter, node->as.block.statements, returned);
    interpreter->heap.current = parent;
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
    Environment *parent = interpreter->heap.current;
    Environment *handler = new_environment(interpreter, parent, node, node->scope_slots, node->token);
    if (!handler) {
        return FLOW_ERROR;
    }

    handler->cells[node->binding_slot] = (Value){.type = TYPE_STRING, .as.string = exception};
    interpreter->heap.current = handler;
    flow = execute(interpreter, node->as.try_statement.handler, returned);
    interpreter->heap.current = parent;
    return flow;
}

static Flow execute_statement(Interpreter *interpreter, const AstNode *node, Value *returned)
{
    Value value;
    switch (node->kind) {
    case AST_CLASS:
        return FLOW_NEXT;
    case AST_FUNCTION:
        *cell(location(interpreter, node)) = capture(interpreter, node);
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
               Token *uncaught_exception, GcStats *gc_stats)
{
    *uncaught_exception = (Token){0};
    if (gc_stats) {
        *gc_stats = (GcStats){0};
    }
    Interpreter interpreter = {.output = output, .diagnostic = diagnostic};
    if (slot_count) {
        interpreter.heap.current = new_environment(&interpreter, NULL, NULL, slot_count,
                                                  ast->statements->token);
        interpreter.heap.root = interpreter.heap.current;
        if (!interpreter.heap.current) {
            heap_destroy(&interpreter.heap);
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
    if (gc_stats) {
        *gc_stats = interpreter.heap.stats;
    }
    heap_destroy(&interpreter.heap);
    return flow == FLOW_NEXT;
}
