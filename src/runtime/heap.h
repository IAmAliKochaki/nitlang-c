#ifndef NITLANG_HEAP_H
#define NITLANG_HEAP_H

#include "value.h"

typedef enum {
    HEAP_ENVIRONMENT,
    HEAP_LIST,
    HEAP_OBJECT,
} HeapKind;

typedef struct HeapObject HeapObject;
struct HeapObject {
    HeapObject *next;
    HeapObject *gray_next;
    size_t bytes;
    HeapKind kind;
    bool marked;
};

struct Environment {
    HeapObject header;
    Environment *parent;
    const struct AstNode *owner;
    size_t count;
    Value cells[];
};

struct List {
    HeapObject header;
    size_t count;
    Value items[];
};

struct Object {
    HeapObject header;
    const struct AstNode *class_decl;
    size_t count;
    Value fields[];
};

typedef struct HeapRoot HeapRoot;
struct HeapRoot {
    HeapObject *object;
    const Value *values;
    size_t count;
    HeapRoot *previous;
};

typedef struct {
    size_t collections;
    size_t reclaimed;
    size_t live_bytes;
    size_t peak_bytes;
} GcStats;

typedef struct {
    Environment *root;
    Environment *current;
    HeapObject *objects;
    HeapRoot *temporary;
    size_t next_collection;
    GcStats stats;
} Heap;

/* Temporary roots live in the caller and must be released in LIFO order. */
void heap_pin(Heap *heap, HeapRoot *root);
void heap_unpin(Heap *heap, HeapRoot *root);
HeapObject *heap_environment_header(Environment *environment);

Environment *heap_new_environment(Heap *heap, Environment *parent,
                                  const struct AstNode *owner, size_t count);
List *heap_new_list(Heap *heap, size_t count);
Object *heap_new_object(Heap *heap, const struct AstNode *class_decl, size_t count);
void heap_destroy(Heap *heap);

#endif
