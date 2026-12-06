#include "typecheck.h"

#include "arena.h"
#include "type.h"
#include "value.h"

typedef struct CheckedType CheckedType;
typedef struct ParameterType ParameterType;
typedef struct ClassInfo ClassInfo;
typedef struct Member Member;

struct ParameterType {
    const CheckedType *type;
    ParameterType *next;
};

struct CheckedType {
    Type kind;
    unsigned depth;
    const CheckedType *inner;  /* Element, referenced type, or return type. */
    const ParameterType *parameters;
    const ClassInfo *class_info;
};

struct Member {
    AstNode *declaration;
    union {
        const CheckedType *field;
        CheckedType *method;
    } type;
    Member *next;
};

struct ClassInfo {
    AstNode *declaration;
    const ClassInfo *parent;
    CheckedType type;
    Member *members;
    const Member *constructor;
    size_t field_count;
    ClassInfo *next;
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
    const CheckedType *receiver;
    Binding *bindings;
    size_t slots;
};

typedef struct {
    Arena arena;
    CheckedType *function_type;
    ClassInfo *classes;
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

static const ClassInfo *find_class(const Checker *checker, Token name)
{
    for (const ClassInfo *class_info = checker->classes; class_info; class_info = class_info->next) {
        if (token_text_equal(class_info->declaration->token, name)) {
            return class_info;
        }
    }
    return NULL;
}

static const Member *find_own_member(const ClassInfo *class_info, Token name)
{
    for (const Member *member = class_info->members; member; member = member->next) {
        if (token_text_equal(member->declaration->token, name)) {
            return member;
        }
    }
    return NULL;
}

static const Member *find_member(const ClassInfo *class_info, Token name)
{
    for (; class_info; class_info = class_info->parent) {
        const Member *member = find_own_member(class_info, name);
        if (member) {
            return member;
        }
    }
    return NULL;
}

static bool is_constructor(Token name)
{
    Token init = {.text = "init", .length = sizeof("init") - 1};
    return token_text_equal(name, init);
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
    case TOKEN_IDENTIFIER: {
        const ClassInfo *class_info = find_class(checker, annotation->token);
        if (!class_info) {
            return type_error(checker, annotation->token, "unknown class in type annotation");
        }
        return &class_info->type;
    }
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
    if (left->kind == TYPE_OBJECT) {
        return left->class_info == right->class_info;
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
    if (expected && actual && expected->kind == TYPE_OBJECT && actual->kind == TYPE_OBJECT) {
        for (const ClassInfo *class_info = actual->class_info; class_info; class_info = class_info->parent) {
            if (class_info == expected->class_info) {
                return true;
            }
        }
        return false;
    }
    return same_type(expected, actual);
}

static const Binding *find_local(const Scope *scope, Token name)
{
    for (const Binding *binding = scope->bindings; binding; binding = binding->next) {
        if (token_text_equal(name, binding->declaration->token)) {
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

static bool check_arguments(Checker *checker, const Scope *scope, AstNode *argument,
                            const ParameterType *parameter, Token callee)
{
    while (argument && parameter) {
        const CheckedType *actual = check_expression(checker, scope, argument);
        if (!actual) {
            return false;
        }
        if (!assignable(parameter->type, actual)) {
            type_error(checker, argument->token, "argument type does not match parameter");
            return false;
        }
        argument = argument->next;
        parameter = parameter->next;
    }
    if (argument || parameter) {
        type_error(checker, callee, "wrong number of arguments");
        return false;
    }
    return true;
}

static const CheckedType *check_call(Checker *checker, const Scope *scope, AstNode *call)
{
    AstNode *callee = call->as.call.callee;
    if (callee->kind == AST_IDENTIFIER && !resolve(scope, callee->token)) {
        Token print = {.text = "print", .length = sizeof("print") - 1};
        Token map = {.text = "map", .length = sizeof("map") - 1};
        if (token_text_equal(callee->token, print)) {
            return check_print(checker, scope, call);
        }
        if (token_text_equal(callee->token, map)) {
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

    if (!check_arguments(checker, scope, call->as.call.arguments, function->parameters, callee->token)) {
        return NULL;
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

static const CheckedType *check_this(Checker *checker, const Scope *scope, AstNode *node)
{
    for (; scope; scope = scope->parent) {
        if (scope->receiver) {
            node->binding_scope = scope->owner;
            node->binding_slot = 0;
            return scope->receiver;
        }
    }
    return type_error(checker, node->token, "'this' is only available in a class");
}

static const CheckedType *check_new(Checker *checker, const Scope *scope, AstNode *node)
{
    const ClassInfo *class_info = find_class(checker, node->token);
    if (!class_info) {
        return type_error(checker, node->token, "unknown class after 'new'");
    }
    const Member *constructor = class_info->constructor;
    const ParameterType *parameters = constructor ? constructor->type.method->parameters : NULL;
    if (!check_arguments(checker, scope, node->as.construct.arguments, parameters, node->token)) {
        return NULL;
    }
    node->as.construct.target = class_info->declaration;
    return &class_info->type;
}

static const CheckedType *check_member(Checker *checker, const Scope *scope, AstNode *node)
{
    const CheckedType *receiver = check_expression(checker, scope, node->as.member.receiver);
    if (!receiver) {
        return NULL;
    }
    if (receiver->kind != TYPE_OBJECT) {
        return type_error(checker, node->token, "member access requires an object");
    }
    if (is_constructor(node->token)) {
        return type_error(checker, node->token, "a constructor can only be called with 'new'");
    }
    const Member *member = find_member(receiver->class_info, node->token);
    if (!member) {
        return type_error(checker, node->token, "unknown member on the receiver's type");
    }
    node->as.member.method = member->declaration->kind == AST_FUNCTION;
    if (node->as.member.method) {
        if (!member->type.method->inner) {
            return type_error(checker, node->token, "method needs an explicit return type here");
        }
        return member->type.method;
    }
    node->binding_slot = member->declaration->binding_slot;
    return member->type.field;
}

static bool check_pattern(Checker *checker, const AstNode *arm, const CheckedType *subject,
                          Value *seen, size_t *count)
{
    if (arm->token.kind == TOKEN_IDENTIFIER) {
        if (arm->next) {
            type_error(checker, arm->token, "wildcard pattern must be last");
            return false;
        }
        return true;
    }

    Value literal;
    const char *error = value_literal(arm->token, arm->as.match_arm.negative, &literal);
    if (error) {
        type_error(checker, arm->token, error);
        return false;
    }
    if (literal.type != subject->kind) {
        type_error(checker, arm->token, "pattern type does not match the subject");
        return false;
    }

    for (size_t index = 0; index < *count; ++index) {
        if (value_equal(seen[index], literal)) {
            type_error(checker, arm->token, "duplicate match pattern");
            return false;
        }
    }
    seen[(*count)++] = literal;
    return true;
}

static const CheckedType *check_match(Checker *checker, const Scope *scope, const AstNode *node)
{
    const CheckedType *subject = check_expression(checker, scope, node->as.match_expression.subject);
    if (!subject) {
        return NULL;
    }
    if (subject != &int_type && subject != &bool_type && subject != &string_type) {
        return type_error(checker, node->token, "match subject must be int, bool, or string");
    }

    size_t arm_count = node->as.match_expression.count;
    Value *seen = arm_count <= SIZE_MAX / sizeof(*seen)
        ? arena_alloc(&checker->arena, arm_count * sizeof(*seen)) : NULL;
    if (!seen) {
        memory_error(checker, node->token);
        return NULL;
    }

    size_t literal_count = 0;
    bool wildcard = false;
    const CheckedType *result = NULL;
    for (const AstNode *arm = node->as.match_expression.arms; arm; arm = arm->next) {
        if (!check_pattern(checker, arm, subject, seen, &literal_count)) {
            return NULL;
        }
        wildcard = arm->token.kind == TOKEN_IDENTIFIER;
        AstNode *body = arm->as.match_arm.body;
        const CheckedType *type = check_expression(checker, scope, body);
        if (!type) {
            return NULL;
        }
        if (!result || assignable(type, result)) {
            result = type;
        } else if (!assignable(result, type)) {
            return type_error(checker, body->token, "match arms must have compatible result types");
        }
    }

    if (!wildcard && !(subject == &bool_type && literal_count == 2)) {
        return type_error(checker, node->token, "non-exhaustive match requires a wildcard arm");
    }
    return result;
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
    case AST_THIS:
        return check_this(checker, scope, node);
    case AST_NEW:
        return check_new(checker, scope, node);
    case AST_MEMBER:
        return check_member(checker, scope, node);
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
    case AST_MATCH:
        return check_match(checker, scope, node);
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

/* Calls and constructors may propagate exceptions from code outside this
   subtree. Evaluating a lambda or a declaration does not execute its body. */
static bool can_throw(const AstNode *node)
{
    if (!node) {
        return false;
    }

    switch (node->kind) {
    case AST_THROW:
    case AST_NEW:
        return true;
    case AST_CALL:
        if (node->as.call.builtin != BUILTIN_PRINT) {
            return true;
        }
        for (const AstNode *argument = node->as.call.arguments; argument; argument = argument->next) {
            if (can_throw(argument)) {
                return true;
            }
        }
        return false;
    case AST_TRY:
        return can_throw(node->as.try_statement.body) && can_throw(node->as.try_statement.handler);
    case AST_BLOCK:
        for (const AstNode *statement = node->as.block.statements;
             statement; statement = statement->next) {
            if (can_throw(statement)) {
                return true;
            }
        }
        return false;
    case AST_MATCH:
        if (can_throw(node->as.match_expression.subject)) {
            return true;
        }
        for (const AstNode *arm = node->as.match_expression.arms; arm; arm = arm->next) {
            if (can_throw(arm->as.match_arm.body)) {
                return true;
            }
        }
        return false;
    case AST_LIST:
        for (const AstNode *item = node->as.list.elements; item; item = item->next) {
            if (can_throw(item)) {
                return true;
            }
        }
        return false;
    case AST_RETURN:
        return can_throw(node->as.return_statement.value);
    case AST_LET:
        return can_throw(node->as.let.initializer);
    case AST_FIELD_ASSIGN:
        return can_throw(node->as.assign.member) || can_throw(node->as.assign.value);
    case AST_ASSIGN:
    case AST_REF_WRITE:
        return can_throw(node->as.assign.value);
    case AST_MEMBER:
        return can_throw(node->as.member.receiver);
    case AST_IF:
        return can_throw(node->as.conditional.condition) ||
               can_throw(node->as.conditional.then_block) || can_throw(node->as.conditional.else_block);
    case AST_IF_EXPRESSION:
        return can_throw(node->as.if_expression.condition) ||
               can_throw(node->as.if_expression.when_true) || can_throw(node->as.if_expression.when_false);
    case AST_WHILE:
        return can_throw(node->as.loop.condition) || can_throw(node->as.loop.body);
    case AST_UNARY:
        return can_throw(node->as.unary.operand);
    case AST_BINARY:
        return can_throw(node->as.binary.left) || can_throw(node->as.binary.right);
    default:
        return false;
    }
}

/* True if execution can continue after this statement. */
static bool can_fall_through(const AstNode *node)
{
    switch (node->kind) {
    case AST_RETURN:
    case AST_THROW:
        return false;
    case AST_BLOCK:
        for (const AstNode *statement = node->as.block.statements;
             statement; statement = statement->next) {
            if (!can_fall_through(statement)) {
                return false;
            }
        }
        return true;
    case AST_TRY:
        return can_fall_through(node->as.try_statement.body) ||
               (can_throw(node->as.try_statement.body) &&
                can_fall_through(node->as.try_statement.handler));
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
    case AST_TRY:
        return returns_value(node->as.try_statement.body) ||
               returns_value(node->as.try_statement.handler);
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

static CheckedType *declared_signature(Checker *checker, const AstNode *node, bool constructor)
{
    const AstNode *annotation = node->as.function.return_annotation;
    const CheckedType *returns = NULL;
    if (constructor) {
        if (annotation) {
            type_error(checker, annotation->token, "constructor cannot declare a return type");
            return NULL;
        }
        returns = &unit_type;
    } else if (annotation) {
        returns = annotation_type(checker, annotation);
        if (!returns) {
            return NULL;
        }
    } else if (!returns_value(node->as.function.body)) {
        returns = &unit_type;
    }
    return signature_type(checker, node->token, node->as.function.parameters, returns);
}

static bool check_function_body(Checker *checker, const Scope *scope, AstNode *node,
                                CheckedType *type, const CheckedType *receiver)
{
    Scope parameters = {.parent = scope, .owner = node, .receiver = receiver,
                        .slots = receiver ? 1 : 0};
    if (!define_parameters(checker, &parameters, node, type->parameters)) {
        return false;
    }

    AstNode *body = node->as.function.body;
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

static bool check_function(Checker *checker, Scope *scope, AstNode *node)
{
    CheckedType *type = declared_signature(checker, node, false);
    return type && define(checker, scope, node, type) &&
           check_function_body(checker, scope, node, type, NULL);
}

static bool check_field_initializer(Checker *checker, const Scope *scope, const Member *member)
{
    AstNode *initializer = member->declaration->as.let.initializer;
    if (!initializer) {
        return true;
    }
    const CheckedType *value = check_expression(checker, scope, initializer);
    if (!value) {
        return false;
    }
    if (!assignable(member->type.field, value)) {
        type_error(checker, initializer->token, "initializer does not match the field type");
        return false;
    }
    return true;
}

static bool declare_members(Checker *checker, ClassInfo *class_info)
{
    AstNode *node = class_info->declaration;
    Member **tail = &class_info->members;
    for (AstNode *declaration = node->as.class_decl.members;
         declaration; declaration = declaration->next) {
        if (find_own_member(class_info, declaration->token)) {
            type_error(checker, declaration->token, "member already declared in this class");
            return false;
        }
        const Member *inherited = find_member(class_info->parent, declaration->token);
        bool field = declaration->kind == AST_FIELD;
        bool constructor = is_constructor(declaration->token);
        if (field && constructor) {
            type_error(checker, declaration->token, "'init' is reserved for the constructor");
            return false;
        }
        if (inherited && (field || inherited->declaration->kind == AST_FIELD)) {
            type_error(checker, declaration->token, "member conflicts with an inherited field or method");
            return false;
        }

        Member *member = arena_alloc(&checker->arena, sizeof(*member));
        if (!member) {
            memory_error(checker, declaration->token);
            return false;
        }
        *member = (Member){.declaration = declaration};
        if (field) {
            member->type.field = annotation_type(checker, declaration->as.let.annotation);
            if (!member->type.field) {
                return false;
            }
            declaration->binding_slot = class_info->field_count++;
        } else {
            member->type.method = declared_signature(checker, declaration, constructor);
            if (!member->type.method) {
                return false;
            }
            if (constructor) {
                class_info->constructor = member;
            }
        }
        *tail = member;
        tail = &member->next;
    }
    return true;
}

static bool check_class(Checker *checker, const Scope *scope, AstNode *node)
{
    if (scope->parent) {
        type_error(checker, node->token, "classes must be declared at the top level");
        return false;
    }
    if (find_class(checker, node->token)) {
        type_error(checker, node->token, "class already declared");
        return false;
    }

    const ClassInfo *parent = NULL;
    Token parent_name = node->as.class_decl.parent_name;
    if (parent_name.kind != TOKEN_EOF) {
        parent = find_class(checker, parent_name);
        if (!parent) {
            type_error(checker, parent_name, "superclass must be declared before its subclass");
            return false;
        }
    }

    ClassInfo *class_info = arena_alloc(&checker->arena, sizeof(*class_info));
    if (!class_info) {
        memory_error(checker, node->token);
        return false;
    }
    *class_info = (ClassInfo){.declaration = node, .parent = parent, .next = checker->classes,
                             .type = {.kind = TYPE_OBJECT, .depth = 1, .class_info = class_info},
                             .field_count = parent ? parent->field_count : 0,
                             .constructor = parent ? parent->constructor : NULL};
    checker->classes = class_info;
    if (!declare_members(checker, class_info)) {
        return false;
    }

    node->as.class_decl.parent = parent ? parent->declaration : NULL;
    node->as.class_decl.field_count = class_info->field_count;
    node->as.class_decl.constructor = class_info->constructor ? class_info->constructor->declaration : NULL;

    for (const Member *member = class_info->members; member; member = member->next) {
        AstNode *declaration = member->declaration;
        if (declaration->kind != AST_FUNCTION) {
            continue;
        }
        if (!check_function_body(checker, scope, declaration, member->type.method, &class_info->type)) {
            return false;
        }
        const Member *inherited = find_member(parent, declaration->token);
        if (inherited && !is_constructor(declaration->token) &&
            !same_type(inherited->type.method, member->type.method)) {
            type_error(checker, declaration->token, "override must preserve the inherited method signature");
            return false;
        }
    }

    Scope fields = {.parent = scope, .owner = node, .receiver = &class_info->type, .slots = 1};
    for (const Member *member = class_info->members; member; member = member->next) {
        if (member->declaration->kind == AST_FIELD && !check_field_initializer(checker, &fields, member)) {
            return false;
        }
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

static bool check_field_assignment(Checker *checker, const Scope *scope, AstNode *node)
{
    AstNode *member = node->as.assign.member;
    const CheckedType *target = check_member(checker, scope, member);
    if (!target) {
        return false;
    }
    if (member->as.member.method) {
        type_error(checker, member->token, "cannot assign to a method");
        return false;
    }
    AstNode *value = node->as.assign.value;
    const CheckedType *actual = check_expression(checker, scope, value);
    if (!actual) {
        return false;
    }
    if (!assignable(target, actual)) {
        type_error(checker, value->token, "assignment does not match the field type");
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

static bool check_try(Checker *checker, Scope *scope, AstNode *node)
{
    if (!check_statement(checker, scope, node->as.try_statement.body)) {
        return false;
    }

    Scope handler = {.parent = scope, .owner = node};
    if (!define(checker, &handler, node, &string_type)) {
        return false;
    }
    node->scope_slots = handler.slots;
    return check_statement(checker, &handler, node->as.try_statement.handler);
}

static bool check_throw(Checker *checker, const Scope *scope, AstNode *node)
{
    AstNode *value = node->as.throw_statement.value;
    const CheckedType *type = check_expression(checker, scope, value);
    if (!type) {
        return false;
    }
    if (type != &string_type) {
        type_error(checker, value->token, "'throw' requires a string value");
        return false;
    }
    return true;
}

static bool check_statement(Checker *checker, Scope *scope, AstNode *node)
{
    switch (node->kind) {
    case AST_FUNCTION:
        return check_function(checker, scope, node);
    case AST_CLASS:
        return check_class(checker, scope, node);
    case AST_RETURN:
        return check_return(checker, scope, node);
    case AST_TRY:
        return check_try(checker, scope, node);
    case AST_THROW:
        return check_throw(checker, scope, node);
    case AST_LET:
        return check_let(checker, scope, node);
    case AST_ASSIGN:
    case AST_REF_WRITE:
        return check_assignment(checker, scope, node);
    case AST_FIELD_ASSIGN:
        return check_field_assignment(checker, scope, node);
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
