/*
 * tokenizer.h - split a command line into words and operators.
 *
 * Quoting is resolved here: the text of a WORD token is what the program
 * will see, with quotes and backslashes already removed.
 *
 *   'single'   everything literal until the next '
 *   "double"   literal except \" and \\ (backslash before anything else stays)
 *   \c         outside quotes: c is taken literally (a trailing \ stays a \)
 *
 * Operators are recognised even without spaces around them ("ls|wc").
 */
#ifndef MYSH_TOKENIZER_H
#define MYSH_TOKENIZER_H

#include <stddef.h>

typedef enum {
    TOK_WORD,
    TOK_PIPE,     /* |  */
    TOK_LESS,     /* <  */
    TOK_GREAT,    /* >  */
    TOK_DGREAT,   /* >> */
    TOK_ERRGREAT, /* 2> (only when "2" starts a token) */
    TOK_AMP,      /* &  */
    TOK_SEMI,     /* ;  */
    TOK_AND_IF,   /* && */
    TOK_OR_IF,    /* || */
} token_type;

typedef struct {
    token_type type;
    char *text; /* WORD: the unquoted text (may be ""). Operators: NULL. */
} token;

typedef struct {
    token *items;
    size_t count;
    size_t cap;
} token_list;

typedef enum {
    TOKENIZE_OK = 0,
    TOKENIZE_UNTERMINATED_SQUOTE,
    TOKENIZE_UNTERMINATED_DQUOTE,
} tokenize_result;

/*
 * Tokenize line into *out (which this function initialises). On error *out
 * is left empty, so token_list_free is always safe to call.
 */
tokenize_result tokenize(const char *line, token_list *out);

void token_list_free(token_list *list);

/* "word" for TOK_WORD, otherwise the operator's spelling ("|", "&&", ...). */
const char *token_type_str(token_type type);

/* Human-readable message for a tokenize error. */
const char *tokenize_strerror(tokenize_result result);

#endif
