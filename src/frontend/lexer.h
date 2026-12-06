#ifndef NITLANG_LEXER_H
#define NITLANG_LEXER_H

#include "source.h"

typedef enum {
    TOKEN_EOF,
    TOKEN_ERROR,
    TOKEN_NEWLINE,
    TOKEN_SEMICOLON,
    TOKEN_IDENTIFIER,
    TOKEN_INTEGER,
    TOKEN_STRING,
    TOKEN_TRUE,
    TOKEN_FALSE,
    TOKEN_LET,
    TOKEN_FUNC,
    TOKEN_CLASS,
    TOKEN_EXTENDS,
    TOKEN_NEW,
    TOKEN_THIS,
    TOKEN_LAMBDA,
    TOKEN_MATCH,
    TOKEN_REF,
    TOKEN_RETURN,
    TOKEN_TRY,
    TOKEN_CATCH,
    TOKEN_THROW,
    TOKEN_IF,
    TOKEN_THEN,
    TOKEN_ELSE,
    TOKEN_WHILE,
    TOKEN_FOR,
    TOKEN_IN,
    TOKEN_AND,
    TOKEN_DO,
    TOKEN_LEFT_BRACE,
    TOKEN_RIGHT_BRACE,
    TOKEN_INT_TYPE,
    TOKEN_BOOL_TYPE,
    TOKEN_STRING_TYPE,
    TOKEN_LEFT_BRACKET,
    TOKEN_RIGHT_BRACKET,
    TOKEN_LEFT_PAREN,
    TOKEN_RIGHT_PAREN,
    TOKEN_COMMA,
    TOKEN_DOT,
    TOKEN_COLON,
    TOKEN_PLUS,
    TOKEN_MINUS,
    TOKEN_ARROW,
    TOKEN_STAR,
    TOKEN_SLASH,
    TOKEN_ASSIGN,
    TOKEN_WRITE_REFERENCE,
    TOKEN_EQUAL,
    TOKEN_NOT_EQUAL,
    TOKEN_LESS,
    TOKEN_LESS_EQUAL,
    TOKEN_GREATER,
    TOKEN_GREATER_EQUAL,
} TokenKind;

typedef struct {
    TokenKind kind;
    SourcePosition position;
    const char *text;
    size_t length;
    const char *error;
} Token;

typedef struct {
    const Source *source;
    size_t offset;
    SourcePosition position;
} Lexer;

void lexer_init(Lexer *lexer, const Source *source);
Token lexer_next(Lexer *lexer);
bool token_text_equal(Token first, Token second);

#endif
