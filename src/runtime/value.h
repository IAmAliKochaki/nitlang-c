#ifndef NITLANG_VALUE_H
#define NITLANG_VALUE_H

#include <stdint.h>
#include <stdio.h>

#include "lexer.h"
#include "type.h"

typedef struct {
    Type type;
    union {
        int64_t integer;
        bool boolean;
        Token string;
    } as;
} Value;

bool value_parse_int(Token token, bool negative, int64_t *result);
const char *value_arithmetic(TokenKind operator, int64_t left, int64_t right,
                             int64_t *result);
bool value_equal(Value left, Value right);
void value_print(FILE *output, Value value);

#endif
