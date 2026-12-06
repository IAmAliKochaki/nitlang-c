#ifndef NITLANG_VM_H
#define NITLANG_VM_H

#include "bytecode.h"
#include "diagnostic.h"

bool vm_run(const Bytecode *bytecode, FILE *output, Diagnostic *diagnostic);

#endif
