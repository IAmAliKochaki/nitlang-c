CFLAGS ?= -std=c17 -O2 -Wall -Wextra -Wpedantic

SOURCES = src/main.c src/common/source.c src/frontend/lexer.c \
          src/frontend/parser.c src/frontend/ast.c
OBJECTS = $(patsubst src/%.c,build/%.o,$(SOURCES))
HEADERS = -Isrc/common -Isrc/frontend

.PHONY: all clean test

all: nitlang

nitlang: $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/%.o: src/%.c
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(HEADERS) $(CFLAGS) -MMD -MP -c $< -o $@

test: nitlang
	sh tests/frontend.sh ./nitlang

clean:
	rm -rf build nitlang

-include $(OBJECTS:.o=.d)
