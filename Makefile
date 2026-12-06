CFLAGS ?= -std=c17 -O2 -Wall -Wextra -Wpedantic

SOURCES = src/main.c src/common/source.c src/common/arena.c src/frontend/lexer.c \
          src/frontend/parser.c src/frontend/ast.c src/frontend/desugar.c \
          src/semantic/typecheck.c src/runtime/value.c src/runtime/heap.c src/interpreter/interpreter.c \
          src/bytecode/bytecode.c src/bytecode/compiler.c src/bytecode/vm.c
OBJECTS = $(patsubst src/%.c,build/%.o,$(SOURCES))
HEADERS = -Isrc/common -Isrc/frontend -Isrc/semantic -Isrc/runtime -Isrc/interpreter -Isrc/bytecode

.PHONY: all clean test

all: nitlang

nitlang: $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/%.o: src/%.c
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(HEADERS) $(CFLAGS) -MMD -MP -c $< -o $@

test: nitlang
	sh tests/frontend.sh ./nitlang
	sh tests/interpreter.sh ./nitlang
	sh tests/functions.sh ./nitlang
	sh tests/functional.sh ./nitlang
	sh tests/desugaring.sh ./nitlang
	sh tests/objects.sh ./nitlang
	sh tests/exceptions.sh ./nitlang
	sh tests/bytecode.sh ./nitlang
	sh tests/pattern_matching.sh ./nitlang
	sh tests/garbage_collection.sh ./nitlang

clean:
	rm -rf build nitlang

-include $(OBJECTS:.o=.d)
