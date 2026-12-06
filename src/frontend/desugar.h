#ifndef NITLANG_DESUGAR_H
#define NITLANG_DESUGAR_H

#include "ast.h"
#include "diagnostic.h"

/* Convert surface nodes to core nodes in place before semantic analysis. */
bool desugar(Ast *ast, Diagnostic *diagnostic);

#endif
