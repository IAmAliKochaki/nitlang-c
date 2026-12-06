#ifndef NITLANG_SOURCE_H
#define NITLANG_SOURCE_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    size_t line;
    size_t column;
} SourcePosition;

typedef struct {
    char *text;
    size_t length;
} Source;

bool source_read(Source *source, const char *path, const char **error);
void source_destroy(Source *source);

#endif
