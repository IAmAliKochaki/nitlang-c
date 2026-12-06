#ifndef NITLANG_VALUE_H
#define NITLANG_VALUE_H

#include <stdint.h>
#include <stdio.h>

#include "lexer.h"
#include "type.h"

typedef struct Value Value;
typedef struct List List;
typedef struct Environment Environment;
typedef struct Object Object;

typedef struct {
    const struct AstNode *function;
    Environment *environment;
    Object *receiver;
} Closure;

typedef struct {
    Environment *environment;
    size_t slot;
} Reference;

struct Value {
    Type type;
    union {
        int64_t integer;
        bool boolean;
        Token string;
        List *list;
        Closure closure;
        Reference reference;
        Object *object;
    } as;
};

const char *value_literal(Token token, bool negative, Value *result);
const char *value_negate(Value operand, Value *result);
bool value_equal(Value left, Value right);
const char *value_binary(TokenKind operator, Value left, Value right, Value *result);
bool value_print_line(FILE *output, const Value *values, size_t count);

#endif
