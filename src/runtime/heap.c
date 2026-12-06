#include "heap.h"

#include <assert.h>
#include <stdlib.h>

enum { MIN_COLLECTION_BYTES = 64 * 1024 };

_Static_assert(TYPE_INVALID == 0, "zeroed heap cells must be safe to trace");

void heap_pin(Heap *heap, HeapRoot *root)
{
    root->previous = heap->temporary;
    heap->temporary = root;
}

void heap_unpin(Heap *heap, HeapRoot *root)
{
    assert(heap->temporary == root);
    heap->temporary = root->previous;
}

HeapObject *heap_environment_header(Environment *environment)
{
    return environment ? &environment->header : NULL;
}

static void mark(HeapObject **gray, HeapObject *object)
{
    if (!object || object->marked) {
        return;
    }
    object->marked = true;
    object->gray_next = *gray;
    *gray = object;
}

static void mark_values(HeapObject **gray, const Value *values, size_t count)
{
    for (size_t index = 0; index < count; ++index) {
        const Value *value = &values[index];
        switch (value->type) {
        case TYPE_LIST:
            mark(gray, &value->as.list->header);
            break;
        case TYPE_OBJECT:
            mark(gray, &value->as.object->header);
            break;
        case TYPE_REFERENCE:
            mark(gray, heap_environment_header(value->as.reference.environment));
            break;
        case TYPE_FUNCTION:
            mark(gray, heap_environment_header(value->as.closure.environment));
            if (value->as.closure.receiver) {
                mark(gray, &value->as.closure.receiver->header);
            }
            break;
        default:
            break;
        }
    }
}

static void trace(Heap *heap)
{
    HeapObject *gray = NULL;
    mark(&gray, heap_environment_header(heap->root));
    mark(&gray, heap_environment_header(heap->current));
    for (const HeapRoot *root = heap->temporary; root; root = root->previous) {
        mark(&gray, root->object);
        mark_values(&gray, root->values, root->count);
    }

    while (gray) {
        HeapObject *object = gray;
        gray = object->gray_next;
        switch (object->kind) {
        case HEAP_ENVIRONMENT: {
            Environment *environment = (Environment *)object;
            mark(&gray, heap_environment_header(environment->parent));
            mark_values(&gray, environment->cells, environment->count);
            break;
        }
        case HEAP_LIST: {
            List *list = (List *)object;
            mark_values(&gray, list->items, list->count);
            break;
        }
        case HEAP_OBJECT: {
            Object *instance = (Object *)object;
            mark_values(&gray, instance->fields, instance->count);
            break;
        }
        }
    }
}

static void collect(Heap *heap)
{
    ++heap->stats.collections;
    trace(heap);

    HeapObject **link = &heap->objects;
    while (*link) {
        HeapObject *object = *link;
        if (object->marked) {
            object->marked = false;
            link = &object->next;
        } else {
            *link = object->next;
            heap->stats.live_bytes -= object->bytes;
            ++heap->stats.reclaimed;
            free(object);
        }
    }

    size_t live = heap->stats.live_bytes;
    heap->next_collection = live <= SIZE_MAX / 2 ? live * 2 : SIZE_MAX;
    if (heap->next_collection < MIN_COLLECTION_BYTES) {
        heap->next_collection = MIN_COLLECTION_BYTES;
    }
}

static void *allocate(Heap *heap, HeapKind kind, size_t header_size, size_t count)
{
    if (count > (SIZE_MAX - header_size) / sizeof(Value)) {
        return NULL;
    }

    size_t bytes = header_size + count * sizeof(Value);
    size_t threshold = heap->next_collection ? heap->next_collection : MIN_COLLECTION_BYTES;
    bool collected = bytes > threshold || heap->stats.live_bytes > threshold - bytes;
    if (collected) {
        collect(heap);
    }
    if (bytes > SIZE_MAX - heap->stats.live_bytes) {
        return NULL;
    }

    HeapObject *object = calloc(1, bytes);
    if (!object && !collected) {
        collect(heap);
        object = calloc(1, bytes);
    }
    if (!object) {
        return NULL;
    }

    *object = (HeapObject){.next = heap->objects, .bytes = bytes, .kind = kind};
    heap->objects = object;
    heap->stats.live_bytes += bytes;
    if (heap->stats.live_bytes > heap->stats.peak_bytes) {
        heap->stats.peak_bytes = heap->stats.live_bytes;
    }
    return object;
}

Environment *heap_new_environment(Heap *heap, Environment *parent,
                                  const struct AstNode *owner, size_t count)
{
    Environment *environment = allocate(heap, HEAP_ENVIRONMENT, sizeof(*environment), count);
    if (environment) {
        environment->parent = parent;
        environment->owner = owner;
        environment->count = count;
    }
    return environment;
}

List *heap_new_list(Heap *heap, size_t count)
{
    List *list = allocate(heap, HEAP_LIST, sizeof(*list), count);
    if (list) {
        list->count = count;
    }
    return list;
}

Object *heap_new_object(Heap *heap, const struct AstNode *class_decl, size_t count)
{
    Object *object = allocate(heap, HEAP_OBJECT, sizeof(*object), count);
    if (object) {
        object->class_decl = class_decl;
        object->count = count;
    }
    return object;
}

void heap_destroy(Heap *heap)
{
    assert(!heap->temporary);
    while (heap->objects) {
        HeapObject *object = heap->objects;
        heap->objects = object->next;
        free(object);
    }
    *heap = (Heap){0};
}
