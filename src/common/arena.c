#include "arena.h"

#include <stdint.h>
#include <stdlib.h>

struct ArenaAllocation {
    _Alignas(max_align_t) ArenaAllocation *next;
};

void *arena_alloc(Arena *arena, size_t size)
{
    if (size > SIZE_MAX - sizeof(ArenaAllocation)) {
        return NULL;
    }

    ArenaAllocation *allocation = malloc(sizeof(*allocation) + size);
    if (!allocation) {
        return NULL;
    }
    allocation->next = arena->first;
    arena->first = allocation;
    return allocation + 1;
}

void arena_destroy(Arena *arena)
{
    while (arena->first) {
        ArenaAllocation *allocation = arena->first;
        arena->first = allocation->next;
        free(allocation);
    }
}
