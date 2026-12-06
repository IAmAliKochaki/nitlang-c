#include <stdio.h>
#include <string.h>

#include "parser.h"
#include "source.h"

int main(int argc, char **argv)
{
    if (argc != 3 || strcmp(argv[1], "--ast") != 0) {
        fprintf(stderr, "Usage: %s --ast FILE.nit\n", argv[0]);
        return 2;
    }

    const char *path = argv[2];
    const char *error;
    Source source;
    if (!source_read(&source, path, &error)) {
        fprintf(stderr, "%s: Input Error: %s\n", path, error);
        return 1;
    }

    Ast ast;
    ParseResult result = parse_source(&source, &ast);
    if (result.status == PARSE_OK) {
        ast_dump(stdout, &ast);
    } else {
        const char *category = result.status == PARSE_SYNTAX_ERROR
            ? "Syntax Error" : "Internal Error";
        fprintf(stderr, "%s:%zu:%zu: %s: %s\n", path,
                result.position.line, result.position.column, category, result.message);
    }

    ast_destroy(&ast);
    source_destroy(&source);
    return result.status == PARSE_OK ? 0 : 1;
}
