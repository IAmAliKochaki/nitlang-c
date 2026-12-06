#include "bytecode.h"

#include <stdint.h>
#include <stdlib.h>

typedef struct {
    const char *name;
    bool has_operand;
    TokenKind operator;
} OpInfo;

static const OpInfo ops[BC_OPCODE_COUNT] = {
    [BC_CONSTANT] = {.name = "CONSTANT", .has_operand = true},
    [BC_LOAD] = {.name = "LOAD", .has_operand = true},
    [BC_STORE] = {.name = "STORE", .has_operand = true},
    [BC_POP] = {.name = "POP"},
    [BC_NEGATE] = {.name = "NEGATE"},
    [BC_ADD] = {.name = "ADD", .operator = TOKEN_PLUS},
    [BC_SUBTRACT] = {.name = "SUB", .operator = TOKEN_MINUS},
    [BC_MULTIPLY] = {.name = "MUL", .operator = TOKEN_STAR},
    [BC_DIVIDE] = {.name = "DIV", .operator = TOKEN_SLASH},
    [BC_EQUAL] = {.name = "EQ", .operator = TOKEN_EQUAL},
    [BC_NOT_EQUAL] = {.name = "NE", .operator = TOKEN_NOT_EQUAL},
    [BC_LESS] = {.name = "LT", .operator = TOKEN_LESS},
    [BC_LESS_EQUAL] = {.name = "LE", .operator = TOKEN_LESS_EQUAL},
    [BC_GREATER] = {.name = "GT", .operator = TOKEN_GREATER},
    [BC_GREATER_EQUAL] = {.name = "GE", .operator = TOKEN_GREATER_EQUAL},
    [BC_JUMP] = {.name = "JUMP", .has_operand = true},
    [BC_JUMP_IF_FALSE] = {.name = "JUMP_IF_FALSE", .has_operand = true},
    [BC_PRINT] = {.name = "PRINT", .has_operand = true},
    [BC_HALT] = {.name = "HALT"},
};

static void *grow(void *items, size_t *capacity, size_t element_size)
{
    size_t maximum = SIZE_MAX / element_size;
    if (*capacity == maximum) {
        return NULL;
    }

    size_t next = 16;
    if (*capacity) {
        next = *capacity <= maximum / 2 ? *capacity * 2 : maximum;
    } else if (next > maximum) {
        next = maximum;
    }
    void *allocation = realloc(items, next * element_size);
    if (allocation) {
        *capacity = next;
    }
    return allocation;
}

bool bytecode_emit(Bytecode *bytecode, Instruction instruction)
{
    if (bytecode->count == bytecode->capacity) {
        Instruction *code = grow(bytecode->code, &bytecode->capacity, sizeof(*code));
        if (!code) {
            return false;
        }
        bytecode->code = code;
    }
    bytecode->code[bytecode->count++] = instruction;
    return true;
}

bool bytecode_add_literal(Bytecode *bytecode, Literal literal, size_t *index)
{
    if (bytecode->constant_count == bytecode->constant_capacity) {
        Literal *constants = grow(bytecode->constants, &bytecode->constant_capacity, sizeof(*constants));
        if (!constants) {
            return false;
        }
        bytecode->constants = constants;
    }
    *index = bytecode->constant_count;
    bytecode->constants[bytecode->constant_count++] = literal;
    return true;
}

OpCode bytecode_binary_opcode(TokenKind operator)
{
    for (OpCode opcode = BC_ADD; opcode <= BC_GREATER_EQUAL; ++opcode) {
        if (ops[opcode].operator == operator) {
            return opcode;
        }
    }
    return BC_OPCODE_COUNT;
}

TokenKind bytecode_binary_operator(OpCode opcode)
{
    return ops[opcode].operator;
}

void bytecode_dump(FILE *output, const Bytecode *bytecode)
{
    fprintf(output, "slots %zu\n", bytecode->slot_count);
    for (size_t index = 0; index < bytecode->count; ++index) {
        const Instruction *instruction = &bytecode->code[index];
        const OpInfo *info = &ops[instruction->opcode];
        fprintf(output, "%04zu  %s", index, info->name);
        if (info->has_operand) {
            fprintf(output, " %zu", instruction->operand);
        }
        if (instruction->opcode == BC_CONSTANT) {
            Literal literal = bytecode->constants[instruction->operand];
            fputs("  ", output);
            if (literal.negative) {
                fputc('-', output);
            }
            fwrite(literal.token.text, 1, literal.token.length, output);
        }
        fputc('\n', output);
    }
}

void bytecode_destroy(Bytecode *bytecode)
{
    free(bytecode->code);
    free(bytecode->constants);
    *bytecode = (Bytecode){0};
}
