#ifndef NITLANG_DIAGNOSTIC_H
#define NITLANG_DIAGNOSTIC_H

#include "source.h"

typedef struct {
    SourcePosition position;
    const char *category;
    const char *message;
} Diagnostic;

#endif
