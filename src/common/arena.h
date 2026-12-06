#ifndef NITLANG_ARENA_H
#define NITLANG_ARENA_H

#include <stddef.h>

typedef struct ArenaAllocation ArenaAllocation;

typedef struct {
    ArenaAllocation *first;
} Arena;

void *arena_alloc(Arena *arena, size_t size);
void arena_destroy(Arena *arena);

#endif
