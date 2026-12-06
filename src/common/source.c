#include "source.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool source_append(Source *source, size_t *capacity,
                          const char *chunk, size_t length)
{
    if (length > SIZE_MAX - source->length) {
        return false;
    }

    size_t required = source->length + length;
    if (required > *capacity) {
        size_t next = *capacity <= SIZE_MAX / 2 ? *capacity * 2 : SIZE_MAX;
        if (next < required) {
            next = required;
        }

        char *text = realloc(source->text, next);
        if (!text) {
            return false;
        }
        source->text = text;
        *capacity = next;
    }

    memcpy(source->text + source->length, chunk, length);
    source->length = required;
    return true;
}

bool source_read(Source *source, const char *path, const char **error)
{
    *source = (Source){0};
    *error = NULL;

    FILE *file = fopen(path, "rb");
    if (!file) {
        *error = strerror(errno);
        return false;
    }

    char chunk[4096];
    size_t capacity = 0;
    size_t count;
    while ((count = fread(chunk, 1, sizeof(chunk), file)) > 0) {
        if (!source_append(source, &capacity, chunk, count)) {
            *error = "not enough memory to read source";
            break;
        }
    }

    if (ferror(file) && !*error) {
        *error = "could not read source";
    }
    if (fclose(file) != 0 && !*error) {
        *error = "could not close source file";
    }

    if (*error) {
        source_destroy(source);
        return false;
    }
    return true;
}

void source_destroy(Source *source)
{
    free(source->text);
    *source = (Source){0};
}
