#ifndef NITLANG_BYTECODE_COMPILER_H
#define NITLANG_BYTECODE_COMPILER_H

#include "ast.h"
#include "bytecode.h"
#include "diagnostic.h"

/* Compile a desugared, type-checked AST. Destroy the result on either outcome. */
bool compile_bytecode(const Ast *ast, size_t root_slots, Bytecode *bytecode,
                      Diagnostic *diagnostic);

#endif
