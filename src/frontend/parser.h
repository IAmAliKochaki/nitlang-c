#ifndef NITLANG_PARSER_H
#define NITLANG_PARSER_H

#include "ast.h"

typedef enum {
    PARSE_OK,
    PARSE_SYNTAX_ERROR,
    PARSE_OUT_OF_MEMORY,
} ParseStatus;

typedef struct {
    ParseStatus status;
    SourcePosition position;
    const char *message;
} ParseResult;

/* Initializes ast. The caller destroys it after success or failure. */
ParseResult parse_source(const Source *source, Ast *ast);

#endif
