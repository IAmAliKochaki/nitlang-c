#include "lexer.h"

#include <string.h>

typedef struct {
    const char *word;
    TokenKind kind;
} Keyword;

static const Keyword keywords[] = {
    {"let", TOKEN_LET},
    {"func", TOKEN_FUNC},
    {"class", TOKEN_CLASS},
    {"extends", TOKEN_EXTENDS},
    {"new", TOKEN_NEW},
    {"this", TOKEN_THIS},
    {"lambda", TOKEN_LAMBDA},
    {"match", TOKEN_MATCH},
    {"ref", TOKEN_REF},
    {"return", TOKEN_RETURN},
    {"try", TOKEN_TRY},
    {"catch", TOKEN_CATCH},
    {"throw", TOKEN_THROW},
    {"if", TOKEN_IF},
    {"then", TOKEN_THEN},
    {"else", TOKEN_ELSE},
    {"while", TOKEN_WHILE},
    {"for", TOKEN_FOR},
    {"in", TOKEN_IN},
    {"and", TOKEN_AND},
    {"do", TOKEN_DO},
    {"int", TOKEN_INT_TYPE},
    {"bool", TOKEN_BOOL_TYPE},
    {"string", TOKEN_STRING_TYPE},
    {"true", TOKEN_TRUE},
    {"false", TOKEN_FALSE},
};

void lexer_init(Lexer *lexer, const Source *source)
{
    *lexer = (Lexer){.source = source, .position = {1, 1}};
}

static bool at_end(const Lexer *lexer)
{
    return lexer->offset == lexer->source->length;
}

static char peek(const Lexer *lexer)
{
    return at_end(lexer) ? '\0' : lexer->source->text[lexer->offset];
}

static char advance(Lexer *lexer)
{
    char character = lexer->source->text[lexer->offset++];
    ++lexer->position.column;
    return character;
}

static bool match(Lexer *lexer, char expected)
{
    if (peek(lexer) != expected) {
        return false;
    }
    advance(lexer);
    return true;
}

static Token finish(const Lexer *lexer, Token token, TokenKind kind)
{
    token.kind = kind;
    token.length = (size_t)(lexer->source->text + lexer->offset - token.text);
    return token;
}

static Token fail(const Lexer *lexer, Token token, const char *message)
{
    token.error = message;
    return finish(lexer, token, TOKEN_ERROR);
}

static bool is_digit(char character)
{
    return character >= '0' && character <= '9';
}

static bool is_identifier_start(char character)
{
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') || character == '_';
}

static Token identifier(const Lexer *lexer, Token token)
{
    token = finish(lexer, token, TOKEN_IDENTIFIER);
    for (size_t index = 0; index < sizeof(keywords) / sizeof(keywords[0]); ++index) {
        const Keyword *keyword = &keywords[index];
        if (strlen(keyword->word) == token.length &&
            memcmp(keyword->word, token.text, token.length) == 0) {
            token.kind = keyword->kind;
            break;
        }
    }
    return token;
}

static Token string(Lexer *lexer, Token token)
{
    while (!at_end(lexer) && peek(lexer) != '\n' && peek(lexer) != '\r') {
        char character = advance(lexer);
        if (character == '"') {
            return finish(lexer, token, TOKEN_STRING);
        }
        if (character == '\0') {
            return fail(lexer, token, "unexpected NUL byte in string literal");
        }
        if (character == '\\') {
            char escaped = peek(lexer);
            if (escaped == '\0' || escaped == '\n' || escaped == '\r') {
                break;
            }
            advance(lexer);
            if (strchr("\"\\nrt", escaped) == NULL) {
                return fail(lexer, token, "invalid string escape");
            }
        }
    }
    return fail(lexer, token, "unterminated string literal");
}

static Token newline(Lexer *lexer, Token token, char first)
{
    if (first == '\r') {
        match(lexer, '\n');
    }
    ++lexer->position.line;
    lexer->position.column = 1;
    return finish(lexer, token, TOKEN_NEWLINE);
}

Token lexer_next(Lexer *lexer)
{
    while (peek(lexer) == ' ' || peek(lexer) == '\t') {
        advance(lexer);
    }

    Token token = {.kind = TOKEN_EOF, .position = lexer->position};
    if (at_end(lexer)) {
        return token;
    }

    token.text = lexer->source->text + lexer->offset;
    char character = advance(lexer);
    if (is_digit(character)) {
        while (is_digit(peek(lexer))) {
            advance(lexer);
        }
        return finish(lexer, token, TOKEN_INTEGER);
    }
    if (is_identifier_start(character)) {
        while (is_identifier_start(peek(lexer)) || is_digit(peek(lexer))) {
            advance(lexer);
        }
        return identifier(lexer, token);
    }

    switch (character) {
    case '\n':
    case '\r': return newline(lexer, token, character);
    case '"': return string(lexer, token);
    case ';': return finish(lexer, token, TOKEN_SEMICOLON);
    case '{': return finish(lexer, token, TOKEN_LEFT_BRACE);
    case '}': return finish(lexer, token, TOKEN_RIGHT_BRACE);
    case '[': return finish(lexer, token, TOKEN_LEFT_BRACKET);
    case ']': return finish(lexer, token, TOKEN_RIGHT_BRACKET);
    case '(': return finish(lexer, token, TOKEN_LEFT_PAREN);
    case ')': return finish(lexer, token, TOKEN_RIGHT_PAREN);
    case '.': return finish(lexer, token, TOKEN_DOT);
    case ',': return finish(lexer, token, TOKEN_COMMA);
    case ':':
        return finish(lexer, token, match(lexer, '=') ? TOKEN_WRITE_REFERENCE : TOKEN_COLON);
    case '+': return finish(lexer, token, TOKEN_PLUS);
    case '-':
        return finish(lexer, token, match(lexer, '>') ? TOKEN_ARROW : TOKEN_MINUS);
    case '*': return finish(lexer, token, TOKEN_STAR);
    case '/': return finish(lexer, token, TOKEN_SLASH);
    case '=':
        return finish(lexer, token, match(lexer, '=') ? TOKEN_EQUAL : TOKEN_ASSIGN);
    case '<':
        return finish(lexer, token, match(lexer, '=') ? TOKEN_LESS_EQUAL : TOKEN_LESS);
    case '>':
        return finish(lexer, token, match(lexer, '=') ? TOKEN_GREATER_EQUAL : TOKEN_GREATER);
    case '!':
        if (match(lexer, '=')) {
            return finish(lexer, token, TOKEN_NOT_EQUAL);
        }
        return fail(lexer, token, "expected '=' after '!'");
    default:
        return fail(lexer, token, "unexpected character");
    }
}

bool token_text_equal(Token first, Token second)
{
    return first.length == second.length &&
           (first.length == 0 || memcmp(first.text, second.text, first.length) == 0);
}
