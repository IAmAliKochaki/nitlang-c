#include "typecheck.h"

#include <string.h>

#include "arena.h"
#include "type.h"

typedef struct CheckedType CheckedType;
typedef struct ParameterType ParameterType;

struct ParameterType {
    const CheckedType *type;
    ParameterType *next;
};

struct CheckedType {
    Type kind;
    unsigned depth;
    const CheckedType *inner;  /* Element, referenced type, or return type. */
    const ParameterType *parameters;
};

static const CheckedType int_type = {.kind = TYPE_INT, .depth = 1};
static const CheckedType bool_type = {.kind = TYPE_BOOL, .depth = 1};
static const CheckedType string_type = {.kind = TYPE_STRING, .depth = 1};
static const CheckedType unit_type = {.kind = TYPE_UNIT, .depth = 1};

typedef struct Binding Binding;
struct Binding {
    const AstNode *declaration;
    const CheckedType *type;
    Binding *next;
};

typedef struct Scope Scope;
struct Scope {
    const Scope *parent;
    const AstNode *owner;
    Binding *bindings;
    size_t slots;
};

typedef struct {
    Arena arena;
    CheckedType *function_type;
    Diagnostic *diagnostic;
} Checker;

enum { MAX_TYPE_DEPTH = 256 };

static const CheckedType *type_error(Checker *checker, Token token, const char *message)
{
    *checker->diagnostic = (Diagnostic){token.position, "Type Error", message};
    return NULL;
}

static void memory_error(Checker *checker, Token token)
{
    *checker->diagnostic = (Diagnostic){
        token.position, "Internal Error", "not enough memory for type checking"
    };
}

static bool set_inner(Checker *checker, CheckedType *type, const CheckedType *inner,
                      Token token)
{
    unsigned depth = inner ? inner->depth + 1 : 1;
    for (const ParameterType *parameter = type->parameters; parameter; parameter = parameter->next) {
        if (depth <= parameter->type->depth) {
            depth = parameter->type->depth + 1;
        }
    }
    if (depth > MAX_TYPE_DEPTH) {
        type_error(checker, token, "type is too deeply nested");
        return false;
    }
    type->inner = inner;
    type->depth = depth;
    return true;
}

static CheckedType *new_type(Checker *checker, Type kind, const CheckedType *inner,
                             Token token)
{
    CheckedType *type = arena_alloc(&checker->arena, sizeof(*type));
    if (!type) {
        memory_error(checker, token);
        return NULL;
    }
    *type = (CheckedType){.kind = kind};
    return set_inner(checker, type, inner, token) ? type : NULL;
}

static bool same_name(Token first, Token second)
{
    return first.length == second.length &&
           memcmp(first.text, second.text, first.length) == 0;
}

static const CheckedType *annotation_type(Checker *checker, const AstNode *annotation);

static bool parameter_types(Checker *checker, const AstNode *nodes, ParameterType **tail)
{
    for (const AstNode *node = nodes; node; node = node->next) {
        const AstNode *annotation = node->kind == AST_PARAMETER ? node->as.parameter.annotation : node;
        const CheckedType *type = annotation_type(checker, annotation);
        if (!type) {
            return false;
        }
        ParameterType *parameter = arena_alloc(&checker->arena, sizeof(*parameter));
        if (!parameter) {
            memory_error(checker, node->token);
            return false;
        }
        *parameter = (ParameterType){.type = type};
        *tail = parameter;
        tail = &parameter->next;
    }
    return true;
}

static CheckedType *signature_type(Checker *checker, Token token, const AstNode *nodes,
                                   const CheckedType *returns)
{
    ParameterType *parameters = NULL;
    if (!parameter_types(checker, nodes, &parameters)) {
        return NULL;
    }

    CheckedType *type = arena_alloc(&checker->arena, sizeof(*type));
    if (!type) {
        memory_error(checker, token);
        return NULL;
    }
    *type = (CheckedType){.kind = TYPE_FUNCTION, .parameters = parameters};
    return set_inner(checker, type, returns, token) ? type : NULL;
}

static const CheckedType *annotation_type(Checker *checker, const AstNode *annotation)
{
    switch (annotation->token.kind) {
    case TOKEN_INT_TYPE: return &int_type;
    case TOKEN_BOOL_TYPE: return &bool_type;
    case TOKEN_STRING_TYPE: return &string_type;
    default:
        break;
    }

    const CheckedType *inner = annotation_type(checker, annotation->as.type.inner);
    if (!inner) {
        return NULL;
    }
    switch (annotation->token.kind) {
    case TOKEN_LEFT_BRACKET: return new_type(checker, TYPE_LIST, inner, annotation->token);
    case TOKEN_REF: return new_type(checker, TYPE_REFERENCE, inner, annotation->token);
    default: return signature_type(checker, annotation->token, annotation->as.type.parameters, inner);
    }
}

static bool same_type(const CheckedType *left, const CheckedType *right)
{
    if (left == right) {
        return true;
    }
    if (!left || !right || left->kind != right->kind) {
        return false;
    }
    if (left->kind == TYPE_FUNCTION) {
        const ParameterType *first = left->parameters;
        const ParameterType *second = right->parameters;
        while (first && second) {
            if (!same_type(first->type, second->type)) {
                return false;
            }
            first = first->next;
            second = second->next;
        }
        if (first || second) {
            return false;
        }
    }
    return same_type(left->inner, right->inner);
}

/* Empty list literals can take a known element type from their context. */
static bool assignable(const CheckedType *expected, const CheckedType *actual)
{
    while (expected && actual && expected->kind == TYPE_LIST && actual->kind == TYPE_LIST) {
        if (!actual->inner) {
            return true;
        }
        expected = expected->inner;
        actual = actual->inner;
    }
    return same_type(expected, actual);
}

static const Binding *find_local(const Scope *scope, Token name)
{
    for (const Binding *binding = scope->bindings; binding; binding = binding->next) {
        if (same_name(name, binding->declaration->token)) {
            return binding;
        }
    }
    return NULL;
}

static const Binding *resolve(const Scope *scope, Token name)
{
    for (; scope; scope = scope->parent) {
        const Binding *binding = find_local(scope, name);
        if (binding) {
            return binding;
        }
    }
    return NULL;
}

static const CheckedType *bind_reference(AstNode *node, const Binding *binding)
{
    node->binding_slot = binding->declaration->binding_slot;
    node->binding_scope = binding->declaration->binding_scope;
    return binding->type;
}

static bool define(Checker *checker, Scope *scope, AstNode *node, const CheckedType *type)
{
    if (find_local(scope, node->token)) {
        type_error(checker, node->token, "name already declared in this scope");
        return false;
    }
    Binding *binding = arena_alloc(&checker->arena, sizeof(*binding));
    if (!binding) {
        memory_error(checker, node->token);
        return false;
    }

    node->binding_slot = scope->slots++;
    node->binding_scope = scope->owner;
    *binding = (Binding){node, type, scope->bindings};
    scope->bindings = binding;
    return true;
}

static const CheckedType *check_expression(Checker *checker, const Scope *scope, AstNode *node);
static bool check_condition(Checker *checker, const Scope *scope, AstNode *condition);

static const CheckedType *check_binary(Checker *checker, const Scope *scope, AstNode *node)
{
    const CheckedType *left = check_expression(checker, scope, node->as.binary.left);
    if (!left) {
        return NULL;
    }
    const CheckedType *right = check_expression(checker, scope, node->as.binary.right);
    if (!right) {
        return NULL;
    }

    switch (node->token.kind) {
    case TOKEN_EQUAL:
    case TOKEN_NOT_EQUAL:
        if (left != right || (left != &int_type && left != &bool_type && left != &string_type)) {
            return type_error(checker, node->token,
                              "equality requires two values of the same type (int, bool, or string)");
        }
        return &bool_type;
    case TOKEN_LESS:
    case TOKEN_LESS_EQUAL:
    case TOKEN_GREATER:
    case TOKEN_GREATER_EQUAL:
        if (left != &int_type || right != &int_type) {
            return type_error(checker, node->token, "ordering requires int operands");
        }
        return &bool_type;
    default:
        if (left != &int_type || right != &int_type) {
            return type_error(checker, node->token, "arithmetic requires int operands");
        }
        return &int_type;
    }
}

static bool printable(const CheckedType *type)
{
    while (type && type->kind == TYPE_LIST) {
        type = type->inner;
    }
    return !type || type == &int_type || type == &bool_type || type == &string_type;
}

static const CheckedType *check_print(Checker *checker, const Scope *scope, AstNode *node)
{
    for (AstNode *argument = node->as.call.arguments; argument; argument = argument->next) {
        const CheckedType *type = check_expression(checker, scope, argument);
        if (!type) {
            return NULL;
        }
        if (type == &unit_type) {
            return type_error(checker, argument->token, "print argument must produce a value");
        }
        if (!printable(type)) {
            return type_error(checker, argument->token, "print expects a primitive value or list of printable values");
        }
    }
    node->as.call.builtin = BUILTIN_PRINT;
    return &unit_type;
}

static const CheckedType *check_map(Checker *checker, const Scope *scope, AstNode *node)
{
    if (node->as.call.count != 2) {
        return type_error(checker, node->as.call.callee->token, "map expects a function and a list");
    }
    AstNode *function = node->as.call.arguments;
    AstNode *list = function->next;
    const CheckedType *callback = check_expression(checker, scope, function);
    if (!callback) {
        return NULL;
    }
    if (callback->kind != TYPE_FUNCTION || !callback->parameters ||
        callback->parameters->next || callback->inner == &unit_type) {
        return type_error(checker, function->token, "map expects a one-parameter function that returns a value");
    }

    const CheckedType *input = check_expression(checker, scope, list);
    if (!input) {
        return NULL;
    }
    if (input->kind != TYPE_LIST) {
        return type_error(checker, list->token, "map expects a list as its second argument");
    }
    if (input->inner && !assignable(callback->parameters->type, input->inner)) {
        return type_error(checker, list->token, "list element type does not match map parameter");
    }

    node->as.call.builtin = BUILTIN_MAP;
    return new_type(checker, TYPE_LIST, callback->inner, node->token);
}

static const CheckedType *check_call(Checker *checker, const Scope *scope, AstNode *call)
{
    AstNode *callee = call->as.call.callee;
    if (callee->kind == AST_IDENTIFIER && !resolve(scope, callee->token)) {
        Token print = {.text = "print", .length = sizeof("print") - 1};
        Token map = {.text = "map", .length = sizeof("map") - 1};
        if (same_name(callee->token, print)) {
            return check_print(checker, scope, call);
        }
        if (same_name(callee->token, map)) {
            return check_map(checker, scope, call);
        }
        return type_error(checker, callee->token, "undefined callable");
    }

    const CheckedType *function = check_expression(checker, scope, callee);
    if (!function) {
        return NULL;
    }
    if (function->kind != TYPE_FUNCTION) {
        return type_error(checker, callee->token, "value is not callable");
    }

    AstNode *argument = call->as.call.arguments;
    const ParameterType *parameter = function->parameters;
    while (argument && parameter) {
        const CheckedType *actual = check_expression(checker, scope, argument);
        if (!actual) {
            return NULL;
        }
        if (!assignable(parameter->type, actual)) {
            return type_error(checker, argument->token, "argument type does not match parameter");
        }
        argument = argument->next;
        parameter = parameter->next;
    }
    if (argument || parameter) {
        return type_error(checker, callee->token, "wrong number of arguments");
    }

    call->as.call.builtin = BUILTIN_NONE;
    return function->inner;
}

static bool define_parameters(Checker *checker, Scope *scope, AstNode *function,
                              const ParameterType *type)
{
    for (AstNode *parameter = function->as.function.parameters;
         parameter; parameter = parameter->next, type = type->next) {
        if (!define(checker, scope, parameter, type->type)) {
            return false;
        }
    }
    function->scope_slots = scope->slots;
    return true;
}

static const CheckedType *check_lambda(Checker *checker, const Scope *parent, AstNode *node)
{
    CheckedType *type = signature_type(checker, node->token, node->as.function.parameters, NULL);
    Scope scope = {.parent = parent, .owner = node};
    if (!type || !define_parameters(checker, &scope, node, type->parameters)) {
        return NULL;
    }

    const CheckedType *result = check_expression(checker, &scope, node->as.function.body);
    return result && set_inner(checker, type, result, node->token) ? type : NULL;
}

static const CheckedType *check_list(Checker *checker, const Scope *scope, AstNode *node)
{
    const CheckedType *element = NULL;
    for (AstNode *item = node->as.list.elements; item; item = item->next) {
        const CheckedType *type = check_expression(checker, scope, item);
        if (!type) {
            return NULL;
        }
        if (type == &unit_type || (element && !assignable(element, type) && !assignable(type, element))) {
            return type_error(checker, item->token, "list elements must have one common value type");
        }
        if (!element || assignable(type, element)) {
            element = type;
        }
    }
    return new_type(checker, TYPE_LIST, element, node->token);
}

static const Binding *check_location(Checker *checker, const Scope *scope, Token name,
                                     const char *undefined_message)
{
    const Binding *binding = resolve(scope, name);
    if (!binding) {
        type_error(checker, name, undefined_message);
    } else if (binding->declaration->kind == AST_FUNCTION) {
        type_error(checker, name, "function declarations are not writable locations");
        return NULL;
    }
    return binding;
}

static const CheckedType *check_if_expression(Checker *checker, const Scope *scope,
                                              const AstNode *node)
{
    if (!check_condition(checker, scope, node->as.if_expression.condition)) {
        return NULL;
    }

    AstNode *when_true = node->as.if_expression.when_true;
    const CheckedType *first = check_expression(checker, scope, when_true);
    if (!first) {
        return NULL;
    }
    const CheckedType *second = check_expression(checker, scope, node->as.if_expression.when_false);
    if (!second) {
        return NULL;
    }
    if (!same_type(first, second) || first == &unit_type) {
        return type_error(checker, when_true->token, "conditional branches must have the same value type");
    }
    return first;
}

static const CheckedType *check_expression(Checker *checker, const Scope *scope, AstNode *node)
{
    switch (node->kind) {
    case AST_LITERAL:
        switch (node->token.kind) {
        case TOKEN_INTEGER: return &int_type;
        case TOKEN_STRING: return &string_type;
        default: return &bool_type;
        }
    case AST_IDENTIFIER: {
        const Binding *binding = resolve(scope, node->token);
        if (!binding) {
            return type_error(checker, node->token, "undefined identifier");
        }
        if (binding->type->kind == TYPE_FUNCTION && !binding->type->inner) {
            return type_error(checker, node->token, "recursive function needs an explicit return type");
        }
        return bind_reference(node, binding);
    }
    case AST_UNARY: {
        const CheckedType *operand = check_expression(checker, scope, node->as.unary.operand);
        if (!operand) {
            return NULL;
        }
        if (operand != &int_type) {
            return type_error(checker, node->token, "unary '-' requires an int operand");
        }
        return &int_type;
    }
    case AST_BINARY:
        return check_binary(checker, scope, node);
    case AST_IF_EXPRESSION:
        return check_if_expression(checker, scope, node);
    case AST_CALL:
        return check_call(checker, scope, node);
    case AST_LIST:
        return check_list(checker, scope, node);
    case AST_LAMBDA:
        return check_lambda(checker, scope, node);
    case AST_REFERENCE: {
        const Binding *binding = check_location(checker, scope, node->token, "reference to undefined identifier");
        if (!binding) {
            return NULL;
        }
        return new_type(checker, TYPE_REFERENCE, bind_reference(node, binding), node->token);
    }
    default:
        return type_error(checker, node->token, "expected expression");
    }
}

/* True if execution can continue after this statement. */
static bool can_fall_through(const AstNode *node)
{
    switch (node->kind) {
    case AST_RETURN:
        return false;
    case AST_BLOCK:
        for (const AstNode *statement = node->as.block.statements;
             statement; statement = statement->next) {
            if (!can_fall_through(statement)) {
                return false;
            }
        }
        return true;
    case AST_IF: {
        const AstNode *condition = node->as.conditional.condition;
        const AstNode *otherwise = node->as.conditional.else_block;
        if (condition->token.kind == TOKEN_TRUE) {
            return can_fall_through(node->as.conditional.then_block);
        }
        if (condition->token.kind == TOKEN_FALSE) {
            return !otherwise || can_fall_through(otherwise);
        }
        return can_fall_through(node->as.conditional.then_block) || !otherwise ||
               can_fall_through(otherwise);
    }
    case AST_WHILE:
        return node->as.loop.condition->token.kind != TOKEN_TRUE;
    default:
        return true;
    }
}

static bool check_statement(Checker *checker, Scope *scope, AstNode *node);

static bool returns_value(const AstNode *node)
{
    switch (node->kind) {
    case AST_RETURN:
        return node->as.return_statement.value != NULL;
    case AST_BLOCK:
        for (const AstNode *statement = node->as.block.statements;
             statement; statement = statement->next) {
            if (returns_value(statement)) {
                return true;
            }
        }
        return false;
    case AST_IF: {
        const AstNode *otherwise = node->as.conditional.else_block;
        return returns_value(node->as.conditional.then_block) ||
               (otherwise && returns_value(otherwise));
    }
    case AST_WHILE:
        return returns_value(node->as.loop.body);
    default:
        return false;
    }
}

static bool check_function(Checker *checker, Scope *scope, AstNode *node)
{
    const AstNode *annotation = node->as.function.return_annotation;
    AstNode *body = node->as.function.body;
    const CheckedType *returns = NULL;
    if (annotation) {
        returns = annotation_type(checker, annotation);
        if (!returns) {
            return false;
        }
    } else if (!returns_value(body)) {
        returns = &unit_type;
    }
    CheckedType *type = signature_type(checker, node->token, node->as.function.parameters, returns);
    if (!type || !define(checker, scope, node, type)) {
        return false;
    }

    Scope parameters = {.parent = scope, .owner = node};
    if (!define_parameters(checker, &parameters, node, type->parameters)) {
        return false;
    }

    CheckedType *enclosing_type = checker->function_type;
    checker->function_type = type;
    bool valid = check_statement(checker, &parameters, body);
    checker->function_type = enclosing_type;
    if (!valid) {
        return false;
    }
    if (!type->inner) {
        return set_inner(checker, type, &unit_type, node->token);
    }
    if (type->inner != &unit_type && can_fall_through(body)) {
        type_error(checker, node->token, "function can reach its end without returning a value");
        return false;
    }
    return true;
}

static bool check_return(Checker *checker, const Scope *scope, AstNode *node)
{
    CheckedType *function = checker->function_type;
    if (!function) {
        type_error(checker, node->token, "return is only allowed inside a function");
        return false;
    }

    AstNode *value = node->as.return_statement.value;
    const CheckedType *actual = value ? check_expression(checker, scope, value) : &unit_type;
    if (!actual) {
        return false;
    }
    if ((value && actual == &unit_type) || (function->inner && !assignable(function->inner, actual))) {
        if (value) {
            type_error(checker, value->token, "return value does not match the function return type");
        } else {
            type_error(checker, node->token, "return requires a value");
        }
        return false;
    }
    return function->inner || set_inner(checker, function, actual, node->token);
}

static bool check_let(Checker *checker, Scope *scope, AstNode *node)
{
    AstNode *initializer = node->as.let.initializer;
    const CheckedType *value = check_expression(checker, scope, initializer);
    if (!value) {
        return false;
    }

    const AstNode *annotation = node->as.let.annotation;
    const CheckedType *declared = annotation ? annotation_type(checker, annotation) : NULL;
    if (annotation && !declared) {
        return false;
    }
    if (value == &unit_type || (declared && !assignable(declared, value))) {
        type_error(checker, initializer->token, "initializer does not match the variable type");
        return false;
    }
    return define(checker, scope, node, declared ? declared : value);
}

static bool check_assignment(Checker *checker, const Scope *scope, AstNode *node)
{
    const Binding *binding = check_location(checker, scope, node->token,
                                            "assignment to undefined identifier");
    if (!binding) {
        return false;
    }

    const CheckedType *target = bind_reference(node, binding);
    if (node->kind == AST_REF_WRITE) {
        if (target->kind != TYPE_REFERENCE) {
            type_error(checker, node->token, "':=' requires a reference variable");
            return false;
        }
        target = target->inner;
    }

    AstNode *value = node->as.assign.value;
    const CheckedType *actual = check_expression(checker, scope, value);
    if (!actual) {
        return false;
    }
    if (!assignable(target, actual)) {
        type_error(checker, value->token, node->kind == AST_REF_WRITE
                   ? "value does not match the referenced type"
                   : "assignment does not match the variable type");
        return false;
    }
    return true;
}

static bool check_condition(Checker *checker, const Scope *scope, AstNode *condition)
{
    const CheckedType *type = check_expression(checker, scope, condition);
    if (!type) {
        return false;
    }
    if (type != &bool_type) {
        type_error(checker, condition->token, "condition must have type bool");
        return false;
    }
    return true;
}

static bool check_statements(Checker *checker, Scope *scope, AstNode *statement)
{
    for (; statement; statement = statement->next) {
        if (!check_statement(checker, scope, statement)) {
            return false;
        }
    }
    return true;
}

static bool check_statement(Checker *checker, Scope *scope, AstNode *node)
{
    switch (node->kind) {
    case AST_FUNCTION:
        return check_function(checker, scope, node);
    case AST_RETURN:
        return check_return(checker, scope, node);
    case AST_LET:
        return check_let(checker, scope, node);
    case AST_ASSIGN:
    case AST_REF_WRITE:
        return check_assignment(checker, scope, node);
    case AST_BLOCK: {
        Scope block = {.parent = scope, .owner = node};
        bool valid = check_statements(checker, &block, node->as.block.statements);
        node->scope_slots = block.slots;
        return valid;
    }
    case AST_IF:
        return check_condition(checker, scope, node->as.conditional.condition) &&
               check_statement(checker, scope, node->as.conditional.then_block) &&
               (!node->as.conditional.else_block ||
                check_statement(checker, scope, node->as.conditional.else_block));
    case AST_WHILE:
        return check_condition(checker, scope, node->as.loop.condition) &&
               check_statement(checker, scope, node->as.loop.body);
    default:
        return check_expression(checker, scope, node) != NULL;
    }
}

bool typecheck(Ast *ast, size_t *slot_count, Diagnostic *diagnostic)
{
    Checker checker = {.diagnostic = diagnostic};
    Scope root = {0};
    bool valid = check_statements(&checker, &root, ast->statements);
    *slot_count = root.slots;
    arena_destroy(&checker.arena);
    return valid;
}
