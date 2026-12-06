#ifndef NITLANG_INTERPRETER_H
#define NITLANG_INTERPRETER_H

#include "ast.h"
#include "diagnostic.h"

/* Execute an AST with binding slots assigned by typecheck(). */
bool interpret(const Ast *ast, size_t slot_count, FILE *output, Diagnostic *diagnostic,
               Token *uncaught_exception);

#endif
