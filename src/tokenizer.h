/*
 * tokenizer.h - split a command line into words and operators.
 *
 * Quoting is resolved here: the text of a WORD token is what the program
 * will see, with quotes and backslashes already removed.
 *
 *   'single'   everything literal until the next '
 *   "double"   literal except \" \\ \$ (backslash before anything else stays);
 *              $VAR still expands later
 *   \c         outside quotes: c is taken literally (a trailing \ stays a \)
 *
 * Expansion ($VAR, ~) happens later, at execution time, so each word also
 * remembers how every character was quoted.
 *
 * Operators are recognised even without spaces around them ("ls|wc").
 */
#ifndef MYSH_TOKENIZER_H
#define MYSH_TOKENIZER_H

#include <stdbool.h>
#include <stddef.h>

/* How one character of a word was written. Decides what expansion may do. */
#define Q_NONE '-'    /* unquoted: $ and ~ expand */
#define Q_DOUBLE '"'  /* inside "...": $ expands, ~ does not */
#define Q_LITERAL '\'' /* inside '...' or after a backslash: never expands */

typedef struct {
    char *text;  /* quotes removed */
    char *quote; /* quote[i] is Q_NONE, Q_DOUBLE or Q_LITERAL for text[i] */
    bool quoted; /* any quoting at all: keeps "" and "$EMPTY" as an argument */
} word;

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
    word word; /* WORD only. For operators word.text and word.quote are NULL. */
    size_t start, end; /* where it was in the line: source[start..end) */
} token;

typedef struct {
    token *items;
    size_t count;
    size_t cap;
    char *source; /* copy of the line, so the parser can keep a command's text */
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

void word_free(word *w);
word word_copy(const word *w);

/* "word" for TOK_WORD, otherwise the operator's spelling ("|", "&&", ...). */
const char *token_type_str(token_type type);

/* Human-readable message for a tokenize error. */
const char *tokenize_strerror(tokenize_result result);

#endif
