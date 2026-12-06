#ifndef NITLANG_TYPE_H
#define NITLANG_TYPE_H

typedef enum {
    TYPE_INVALID,
    TYPE_INT,
    TYPE_BOOL,
    TYPE_STRING,
    TYPE_UNIT,
    TYPE_LIST,
    TYPE_FUNCTION,
    TYPE_OBJECT,
    TYPE_REFERENCE,
} Type;

#endif
