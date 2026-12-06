#include "typecheck.h"

#include <stdlib.h>
#include <string.h>

#include "type.h"

typedef struct Binding Binding;
struct Binding {
    Token name;
    Type type;
    const AstNode *declaration;
    Binding *next;
};

typedef struct Scope Scope;
struct Scope {
    Binding *bindings;
    const Scope *parent;
};

typedef struct {
    size_t next_global_slot;
    size_t next_local_slot;
    Type return_type;
    Diagnostic *diagnostic;
} Checker;

static Type type_error(Checker *checker, Token token, const char *message)
{
    *checker->diagnostic = (Diagnostic){token.position, "Type Error", message};
    return TYPE_INVALID;
}

static bool same_name(Token first, Token second)
{
    return first.length == second.length &&
           memcmp(first.text, second.text, first.length) == 0;
}

static const Binding *find_local(const Scope *scope, Token name)
{
    for (const Binding *binding = scope->bindings; binding; binding = binding->next) {
        if (same_name(name, binding->name)) {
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

static Type annotation_type(Token annotation)
{
    switch (annotation.kind) {
    case TOKEN_INT_TYPE: return TYPE_INT;
    case TOKEN_BOOL_TYPE: return TYPE_BOOL;
    case TOKEN_STRING_TYPE: return TYPE_STRING;
    default: return TYPE_UNIT;
    }
}

static void bind_reference(AstNode *node, const Binding *binding)
{
    node->binding_slot = binding->declaration->binding_slot;
    node->binding_global = binding->declaration->binding_global;
}

static bool define(Checker *checker, Scope *scope, AstNode *node, Type type)
{
    if (find_local(scope, node->token)) {
        type_error(checker, node->token, "name already declared in this scope");
        return false;
    }

    Binding *binding = malloc(sizeof(*binding));
    if (!binding) {
        *checker->diagnostic = (Diagnostic){
            node->token.position, "Internal Error", "not enough memory to record binding"
        };
        return false;
    }

    if (node->kind != AST_FUNCTION) {
        node->binding_global = checker->return_type == TYPE_INVALID;
        node->binding_slot = node->binding_global
            ? checker->next_global_slot++ : checker->next_local_slot++;
    }
    *binding = (Binding){node->token, type, node, scope->bindings};
    scope->bindings = binding;
    return true;
}

static void destroy_scope(Scope *scope)
{
    while (scope->bindings) {
        Binding *binding = scope->bindings;
        scope->bindings = binding->next;
        free(binding);
    }
}

static Type check_expression(Checker *checker, const Scope *scope, AstNode *node);

static Type check_binary(Checker *checker, const Scope *scope, AstNode *node)
{
    Type left = check_expression(checker, scope, node->as.binary.left);
    if (left == TYPE_INVALID) {
        return TYPE_INVALID;
    }
    Type right = check_expression(checker, scope, node->as.binary.right);
    if (right == TYPE_INVALID) {
        return TYPE_INVALID;
    }

    switch (node->token.kind) {
    case TOKEN_EQUAL:
    case TOKEN_NOT_EQUAL:
        if (left != right || left == TYPE_UNIT) {
            return type_error(checker, node->token, "equality requires two values of the same type");
        }
        return TYPE_BOOL;
    case TOKEN_LESS:
    case TOKEN_LESS_EQUAL:
    case TOKEN_GREATER:
    case TOKEN_GREATER_EQUAL:
        if (left != TYPE_INT || right != TYPE_INT) {
            return type_error(checker, node->token, "ordering requires int operands");
        }
        return TYPE_BOOL;
    default:
        if (left != TYPE_INT || right != TYPE_INT) {
            return type_error(checker, node->token, "arithmetic requires int operands");
        }
        return TYPE_INT;
    }
}

static Type check_user_arguments(Checker *checker, const Scope *scope, AstNode *call,
                                 const Binding *binding)
{
    AstNode *argument = call->as.call.arguments;
    const AstNode *parameter = binding->declaration->as.function.parameters;
    while (argument && parameter) {
        Type actual = check_expression(checker, scope, argument);
        if (actual == TYPE_INVALID) {
            return TYPE_INVALID;
        }
        if (actual != annotation_type(parameter->as.parameter.annotation)) {
            return type_error(checker, argument->token, "argument type does not match parameter");
        }
        argument = argument->next;
        parameter = parameter->next;
    }
    if (argument || parameter) {
        return type_error(checker, call->as.call.callee->token, "wrong number of arguments");
    }

    call->as.call.target = binding->declaration;
    return binding->type;
}

static Type check_call(Checker *checker, const Scope *scope, AstNode *node)
{
    AstNode *callee = node->as.call.callee;
    if (callee->kind != AST_IDENTIFIER) {
        return type_error(checker, node->token, "expected a callable name");
    }

    Token name = callee->token;
    const Binding *binding = resolve(scope, name);
    if (binding) {
        if (binding->declaration->kind != AST_FUNCTION) {
            return type_error(checker, name, "variable is not callable");
        }
        return check_user_arguments(checker, scope, node, binding);
    }

    Token builtin = {.text = "print", .length = sizeof("print") - 1};
    if (!same_name(name, builtin)) {
        return type_error(checker, name, "undefined callable");
    }

    for (AstNode *argument = node->as.call.arguments; argument; argument = argument->next) {
        Type type = check_expression(checker, scope, argument);
        if (type == TYPE_INVALID) {
            return TYPE_INVALID;
        }
        if (type == TYPE_UNIT) {
            return type_error(checker, argument->token, "print argument must produce a value");
        }
    }
    return TYPE_UNIT;
}

static Type check_expression(Checker *checker, const Scope *scope, AstNode *node)
{
    switch (node->kind) {
    case AST_LITERAL:
        switch (node->token.kind) {
        case TOKEN_INTEGER: return TYPE_INT;
        case TOKEN_STRING: return TYPE_STRING;
        default: return TYPE_BOOL;
        }
    case AST_IDENTIFIER: {
        const Binding *binding = resolve(scope, node->token);
        if (!binding) {
            return type_error(checker, node->token, "undefined identifier");
        }
        if (binding->declaration->kind == AST_FUNCTION) {
            return type_error(checker, node->token, "function name must be called");
        }
        bind_reference(node, binding);
        return binding->type;
    }
    case AST_UNARY: {
        Type operand = check_expression(checker, scope, node->as.unary.operand);
        if (operand == TYPE_INVALID) {
            return TYPE_INVALID;
        }
        if (operand != TYPE_INT) {
            return type_error(checker, node->token, "unary '-' requires an int operand");
        }
        return TYPE_INT;
    }
    case AST_BINARY:
        return check_binary(checker, scope, node);
    case AST_CALL:
        return check_call(checker, scope, node);
    default:
        return type_error(checker, node->token, "expected expression");
    }
}

static bool check_let(Checker *checker, Scope *scope, AstNode *node)
{
    AstNode *initializer = node->as.let.initializer;
    Type value = check_expression(checker, scope, initializer);
    if (value == TYPE_INVALID) {
        return false;
    }

    Type declared = annotation_type(node->as.let.annotation);
    if (value == TYPE_UNIT || (declared != TYPE_UNIT && declared != value)) {
        type_error(checker, initializer->token, "initializer does not match the variable type");
        return false;
    }

    return define(checker, scope, node, value);
}

static bool check_assignment(Checker *checker, const Scope *scope, AstNode *node)
{
    const Binding *binding = resolve(scope, node->token);
    if (!binding) {
        type_error(checker, node->token, "assignment to undefined identifier");
        return false;
    }

    if (binding->declaration->kind == AST_FUNCTION) {
        type_error(checker, node->token, "cannot assign to a function");
        return false;
    }

    AstNode *value = node->as.assign.value;
    Type assigned = check_expression(checker, scope, value);
    if (assigned == TYPE_INVALID) {
        return false;
    }
    if (assigned != binding->type) {
        type_error(checker, value->token, "assignment does not match the variable type");
        return false;
    }

    bind_reference(node, binding);
    return true;
}

static bool check_condition(Checker *checker, const Scope *scope, AstNode *condition)
{
    Type type = check_expression(checker, scope, condition);
    if (type == TYPE_INVALID) {
        return false;
    }
    if (type != TYPE_BOOL) {
        type_error(checker, condition->token, "condition must have type bool");
        return false;
    }
    return true;
}

static bool check_statements(Checker *checker, const Scope *parent, AstNode *statement);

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

static bool check_function(Checker *checker, Scope *scope, AstNode *node)
{
    if (scope->parent) {
        type_error(checker, node->token, "function declarations must be at the top level");
        return false;
    }

    Type return_type = annotation_type(node->as.function.return_annotation);
    if (!define(checker, scope, node, return_type)) {
        return false;
    }

    checker->next_local_slot = 0;
    checker->return_type = return_type;
    Scope parameters = {.parent = scope};
    bool valid = true;
    for (AstNode *parameter = node->as.function.parameters; parameter;
         parameter = parameter->next) {
        if (!define(checker, &parameters, parameter,
                    annotation_type(parameter->as.parameter.annotation))) {
            valid = false;
            break;
        }
    }

    AstNode *body = node->as.function.body;
    if (valid) {
        valid = check_statements(checker, &parameters, body->as.block.statements);
    }
    if (valid && return_type != TYPE_UNIT && can_fall_through(body)) {
        type_error(checker, node->token, "function can reach its end without returning a value");
        valid = false;
    }

    node->as.function.local_count = checker->next_local_slot;
    checker->return_type = TYPE_INVALID;
    destroy_scope(&parameters);
    return valid;
}

static bool check_return(Checker *checker, const Scope *scope, AstNode *node)
{
    if (checker->return_type == TYPE_INVALID) {
        type_error(checker, node->token, "return is only allowed inside a function");
        return false;
    }

    AstNode *value = node->as.return_statement.value;
    if (value) {
        Type actual = check_expression(checker, scope, value);
        if (actual == TYPE_INVALID) {
            return false;
        }
        if (actual == TYPE_UNIT || actual != checker->return_type) {
            type_error(checker, value->token, "return value does not match the function return type");
            return false;
        }
    } else if (checker->return_type != TYPE_UNIT) {
        type_error(checker, node->token, "return requires a value");
        return false;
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
        return check_assignment(checker, scope, node);
    case AST_BLOCK:
        return check_statements(checker, scope, node->as.block.statements);
    case AST_IF:
        return check_condition(checker, scope, node->as.conditional.condition) &&
               check_statement(checker, scope, node->as.conditional.then_block) &&
               (!node->as.conditional.else_block ||
                check_statement(checker, scope, node->as.conditional.else_block));
    case AST_WHILE:
        return check_condition(checker, scope, node->as.loop.condition) &&
               check_statement(checker, scope, node->as.loop.body);
    default:
        return check_expression(checker, scope, node) != TYPE_INVALID;
    }
}

static bool check_statements(Checker *checker, const Scope *parent, AstNode *statement)
{
    Scope scope = {.parent = parent};
    bool valid = true;
    for (; statement; statement = statement->next) {
        if (!check_statement(checker, &scope, statement)) {
            valid = false;
            break;
        }
    }

    destroy_scope(&scope);
    return valid;
}

bool typecheck(Ast *ast, size_t *slot_count, Diagnostic *diagnostic)
{
    Checker checker = {.diagnostic = diagnostic};
    if (!check_statements(&checker, NULL, ast->statements)) {
        return false;
    }
    *slot_count = checker.next_global_slot;
    return true;
}
