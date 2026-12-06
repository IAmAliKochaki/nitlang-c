#include "value.h"

#include <inttypes.h>

#include "heap.h"

static const char overflow[] = "integer overflow";

static bool value_parse_int(Token token, bool negative, int64_t *result)
{
    uint64_t limit = (uint64_t)INT64_MAX + (negative ? 1u : 0u);
    uint64_t magnitude = 0;
    for (size_t index = 0; index < token.length; ++index) {
        unsigned digit = (unsigned)(token.text[index] - '0');
        if (magnitude > (limit - digit) / 10) {
            return false;
        }
        magnitude = magnitude * 10 + digit;
    }

    if (magnitude > (uint64_t)INT64_MAX) {
        *result = INT64_MIN;
    } else {
        *result = negative ? -(int64_t)magnitude : (int64_t)magnitude;
    }
    return true;
}

static bool multiplication_overflows(int64_t left, int64_t right)
{
    if (left > 0) {
        return right > INT64_MAX / left || right < INT64_MIN / left;
    }
    if (left < 0 && right > 0) {
        return left < INT64_MIN / right;
    }
    if (left < 0 && right < 0) {
        return left < INT64_MAX / right;
    }
    return false;
}

static const char *value_arithmetic(TokenKind operator, int64_t left, int64_t right,
                             int64_t *result)
{
    switch (operator) {
    case TOKEN_PLUS:
        if ((right > 0 && left > INT64_MAX - right) ||
            (right < 0 && left < INT64_MIN - right)) {
            return overflow;
        }
        *result = left + right;
        return NULL;
    case TOKEN_MINUS:
        if ((right < 0 && left > INT64_MAX + right) ||
            (right > 0 && left < INT64_MIN + right)) {
            return overflow;
        }
        *result = left - right;
        return NULL;
    case TOKEN_STAR:
        if (multiplication_overflows(left, right)) {
            return overflow;
        }
        *result = left * right;
        return NULL;
    case TOKEN_SLASH:
        if (right == 0) {
            return "division by zero";
        }
        if (left == INT64_MIN && right == -1) {
            return overflow;
        }
        *result = left / right;
        return NULL;
    default:
        return "invalid arithmetic operator";
    }
}

typedef struct {
    const char *next;
    const char *end;
} StringReader;

static StringReader string_reader(Token string)
{
    return (StringReader){string.text + 1, string.text + string.length - 1};
}

static int read_byte(StringReader *reader)
{
    if (reader->next == reader->end) {
        return EOF;
    }
    unsigned char byte = (unsigned char)*reader->next++;
    if (byte != '\\') {
        return byte;
    }

    byte = (unsigned char)*reader->next++;
    switch (byte) {
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    default: return byte;
    }
}

static bool string_equal(Token first, Token second)
{
    StringReader left = string_reader(first);
    StringReader right = string_reader(second);
    for (;;) {
        int byte = read_byte(&left);
        if (byte != read_byte(&right)) {
            return false;
        }
        if (byte == EOF) {
            return true;
        }
    }
}

bool value_equal(Value left, Value right)
{
    switch (left.type) {
    case TYPE_INT: return left.as.integer == right.as.integer;
    case TYPE_BOOL: return left.as.boolean == right.as.boolean;
    case TYPE_STRING: return string_equal(left.as.string, right.as.string);
    default: return false;
    }
}

static void value_print(FILE *output, Value value)
{
    switch (value.type) {
    case TYPE_INT:
        fprintf(output, "%" PRId64, value.as.integer);
        break;
    case TYPE_BOOL:
        fputs(value.as.boolean ? "true" : "false", output);
        break;
    case TYPE_STRING: {
        StringReader reader = string_reader(value.as.string);
        int byte;
        while ((byte = read_byte(&reader)) != EOF) {
            fputc(byte, output);
        }
        break;
    }
    case TYPE_LIST:
        fputc('[', output);
        for (size_t index = 0; index < value.as.list->count; ++index) {
            if (index > 0) {
                fputs(", ", output);
            }
            value_print(output, value.as.list->items[index]);
        }
        fputc(']', output);
        break;
    default:
        break;
    }
}

const char *value_literal(Token token, bool negative, Value *result)
{
    switch (token.kind) {
    case TOKEN_INTEGER:
        *result = (Value){.type = TYPE_INT};
        if (!value_parse_int(token, negative, &result->as.integer)) {
            return "integer literal out of range";
        }
        break;
    case TOKEN_STRING:
        *result = (Value){.type = TYPE_STRING, .as.string = token};
        break;
    case TOKEN_TRUE:
    case TOKEN_FALSE:
        *result = (Value){.type = TYPE_BOOL, .as.boolean = token.kind == TOKEN_TRUE};
        break;
    default:
        return "invalid literal";
    }
    return NULL;
}

const char *value_negate(Value operand, Value *result)
{
    if (operand.as.integer == INT64_MIN) {
        return overflow;
    }
    *result = (Value){.type = TYPE_INT, .as.integer = -operand.as.integer};
    return NULL;
}

const char *value_binary(TokenKind operator, Value left, Value right, Value *result)
{
    switch (operator) {
    case TOKEN_EQUAL:
        *result = (Value){.type = TYPE_BOOL, .as.boolean = value_equal(left, right)};
        return NULL;
    case TOKEN_NOT_EQUAL:
        *result = (Value){.type = TYPE_BOOL, .as.boolean = !value_equal(left, right)};
        return NULL;
    case TOKEN_LESS:
        *result = (Value){.type = TYPE_BOOL, .as.boolean = left.as.integer < right.as.integer};
        return NULL;
    case TOKEN_LESS_EQUAL:
        *result = (Value){.type = TYPE_BOOL, .as.boolean = left.as.integer <= right.as.integer};
        return NULL;
    case TOKEN_GREATER:
        *result = (Value){.type = TYPE_BOOL, .as.boolean = left.as.integer > right.as.integer};
        return NULL;
    case TOKEN_GREATER_EQUAL:
        *result = (Value){.type = TYPE_BOOL, .as.boolean = left.as.integer >= right.as.integer};
        return NULL;
    default:
        *result = (Value){.type = TYPE_INT};
        return value_arithmetic(operator, left.as.integer, right.as.integer, &result->as.integer);
    }
}

bool value_print_line(FILE *output, const Value *values, size_t count)
{
    for (size_t index = 0; index < count; ++index) {
        if (index > 0) {
            fputc(' ', output);
        }
        value_print(output, values[index]);
    }
    fputc('\n', output);
    return !ferror(output);
}
