#ifndef NITLANG_TYPECHECK_H
#define NITLANG_TYPECHECK_H

#include "ast.h"
#include "diagnostic.h"

bool typecheck(Ast *ast, size_t *slot_count, Diagnostic *diagnostic);

#endif
