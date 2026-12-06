#include <stdio.h>
#include <string.h>

#include "compiler.h"
#include "desugar.h"
#include "interpreter.h"
#include "parser.h"
#include "source.h"
#include "typecheck.h"
#include "vm.h"

int main(int argc, char **argv)
{
    bool dump_ast = argc == 3 && strcmp(argv[1], "--ast") == 0;
    bool dump_core = argc == 3 && strcmp(argv[1], "--core-ast") == 0;
    bool dump_bytecode = argc == 3 && strcmp(argv[1], "--bytecode") == 0;
    bool show_gc = argc == 3 && strcmp(argv[1], "--gc-stats") == 0;
    bool run_vm = argc == 3 && strcmp(argv[1], "--vm") == 0;
    bool run = argc == 2 && argv[1][0] != '-';
    if (!dump_ast && !dump_core && !dump_bytecode && !show_gc && !run_vm && !run) {
        fprintf(stderr, "Usage: %s [--ast | --core-ast | --bytecode | --vm | --gc-stats] FILE.nit\n", argv[0]);
        return 2;
    }

    const char *path = argv[run ? 1 : 2];
    const char *error;
    Source source;
    if (!source_read(&source, path, &error)) {
        fprintf(stderr, "%s: Input Error: %s\n", path, error);
        return 1;
    }

    Ast ast;
    ParseResult result = parse_source(&source, &ast);
    Diagnostic diagnostic = {0};
    Token uncaught_exception = {0};
    bool success = false;
    if (result.status != PARSE_OK) {
        const char *category = result.status == PARSE_SYNTAX_ERROR
            ? "Syntax Error" : "Internal Error";
        diagnostic = (Diagnostic){result.position, category, result.message};
    } else if (dump_ast) {
        ast_dump(stdout, &ast);
        success = true;
    } else if (desugar(&ast, &diagnostic)) {
        if (dump_core) {
            ast_dump(stdout, &ast);
            success = true;
        } else {
            size_t slot_count;
            if (typecheck(&ast, &slot_count, &diagnostic)) {
                if (run || show_gc) {
                    GcStats stats;
                    success = interpret(&ast, slot_count, stdout, &diagnostic, &uncaught_exception,
                                        show_gc ? &stats : NULL);
                    if (show_gc && success) {
                        fprintf(stderr, "GC collections=%zu reclaimed=%zu heap_bytes=%zu peak_bytes=%zu\n",
                                stats.collections, stats.reclaimed, stats.live_bytes, stats.peak_bytes);
                    }
                } else {
                    Bytecode bytecode;
                    if (compile_bytecode(&ast, slot_count, &bytecode, &diagnostic)) {
                        if (dump_bytecode) {
                            bytecode_dump(stdout, &bytecode);
                            success = true;
                        } else {
                            success = vm_run(&bytecode, stdout, &diagnostic);
                        }
                    }
                    bytecode_destroy(&bytecode);
                }
            }
        }
    }

    if (!success) {
        fprintf(stderr, "%s:%zu:%zu: %s: %s", path, diagnostic.position.line,
                diagnostic.position.column, diagnostic.category, diagnostic.message);
        if (uncaught_exception.kind == TOKEN_STRING) {
            fputs(": ", stderr);
            fwrite(uncaught_exception.text, 1, uncaught_exception.length, stderr);
        }
        fputc('\n', stderr);
    } else if (fflush(stdout) != 0) {
        fprintf(stderr, "%s: Runtime Error: could not write output\n", path);
        success = false;
    }
    ast_destroy(&ast);
    source_destroy(&source);
    return success ? 0 : 1;
}
