#ifndef NITLANG_BYTECODE_H
#define NITLANG_BYTECODE_H

#include <stdio.h>

#include "lexer.h"

typedef enum {
    BC_CONSTANT,
    BC_LOAD,
    BC_STORE,
    BC_POP,
    BC_NEGATE,
    BC_ADD,
    BC_SUBTRACT,
    BC_MULTIPLY,
    BC_DIVIDE,
    BC_EQUAL,
    BC_NOT_EQUAL,
    BC_LESS,
    BC_LESS_EQUAL,
    BC_GREATER,
    BC_GREATER_EQUAL,
    BC_JUMP,
    BC_JUMP_IF_FALSE,
    BC_PRINT,
    BC_HALT,
    BC_OPCODE_COUNT,
} OpCode;

typedef struct {
    OpCode opcode;
    size_t operand;
    SourcePosition position;
} Instruction;

typedef struct {
    Token token;
    bool negative;
} Literal;

typedef struct {
    Instruction *code;
    size_t count;
    size_t capacity;
    Literal *constants;
    size_t constant_count;
    size_t constant_capacity;
    size_t slot_count;
} Bytecode;

bool bytecode_emit(Bytecode *bytecode, Instruction instruction);
bool bytecode_add_literal(Bytecode *bytecode, Literal literal, size_t *index);
OpCode bytecode_binary_opcode(TokenKind operator);
TokenKind bytecode_binary_operator(OpCode opcode);
void bytecode_dump(FILE *output, const Bytecode *bytecode);
void bytecode_destroy(Bytecode *bytecode);

#endif
