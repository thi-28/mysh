#include "tokenizer.h"
#include "util.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* Operators, longest first so ">>" wins over ">" and "&&" over "&". */
static const struct {
    const char *text;
    token_type type;
} operators[] = {
    {"&&", TOK_AND_IF},
    {"||", TOK_OR_IF},
    {">>", TOK_DGREAT},
    {"2>", TOK_ERRGREAT},
    {"|", TOK_PIPE},
    {"&", TOK_AMP},
    {";", TOK_SEMI},
    {"<", TOK_LESS},
    {">", TOK_GREAT},
};

#define N_OPERATORS (sizeof operators / sizeof operators[0])

static bool is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\n';
}

/* Characters that end an unquoted word. "2" is not one: it only forms "2>"
 * at the start of a token, so "a2>f" is the word "a2" followed by ">". */
static bool is_operator_char(char c)
{
    return c != '\0' && strchr("|&;<>", c) != NULL;
}

/* If an operator starts at s, store its type and return its length; else 0. */
static size_t match_operator(const char *s, token_type *type)
{
    for (size_t i = 0; i < N_OPERATORS; i++) {
        size_t len = strlen(operators[i].text);
        if (strncmp(s, operators[i].text, len) == 0) {
            *type = operators[i].type;
            return len;
        }
    }
    return 0;
}

static void push_token(token_list *list, token_type type, char *text)
{
    if (list->count == list->cap) {
        list->cap = list->cap ? list->cap * 2 : 8;
        list->items = xrealloc(list->items, list->cap * sizeof *list->items);
    }
    list->items[list->count].type = type;
    list->items[list->count].text = text;
    list->count++;
}

/* 'text': copy everything up to the closing quote. *p points past the opening '. */
static tokenize_result read_single_quoted(const char **p, strbuf *sb)
{
    const char *s = *p;
    while (*s != '\'') {
        if (*s == '\0')
            return TOKENIZE_UNTERMINATED_SQUOTE;
        sb_putc(sb, *s++);
    }
    *p = s + 1;
    return TOKENIZE_OK;
}

/* "text": \" and \\ are escapes; any other backslash is kept as-is. */
static tokenize_result read_double_quoted(const char **p, strbuf *sb)
{
    const char *s = *p;
    while (*s != '"') {
        if (*s == '\0')
            return TOKENIZE_UNTERMINATED_DQUOTE;
        if (s[0] == '\\' && (s[1] == '"' || s[1] == '\\'))
            s++;
        sb_putc(sb, *s++);
    }
    *p = s + 1;
    return TOKENIZE_OK;
}

/*
 * Read one word starting at *p. Quoted pieces and unquoted pieces that touch
 * each other join into one word: "a"'b'c is the single word abc.
 */
static tokenize_result read_word(const char **p, strbuf *sb)
{
    const char *s = *p;
    tokenize_result r = TOKENIZE_OK;

    while (r == TOKENIZE_OK && *s && !is_blank(*s) && !is_operator_char(*s)) {
        if (*s == '\'') {
            s++;
            r = read_single_quoted(&s, sb);
        } else if (*s == '"') {
            s++;
            r = read_double_quoted(&s, sb);
        } else if (*s == '\\') {
            s++;
            if (*s)
                sb_putc(sb, *s++);
            else
                sb_putc(sb, '\\'); /* lone trailing backslash: keep it */
        } else {
            sb_putc(sb, *s++);
        }
    }
    *p = s;
    return r;
}

tokenize_result tokenize(const char *line, token_list *out)
{
    out->items = NULL;
    out->count = out->cap = 0;

    const char *p = line;
    for (;;) {
        while (is_blank(*p))
            p++;
        if (*p == '\0')
            return TOKENIZE_OK;

        token_type type;
        size_t len = match_operator(p, &type);
        if (len > 0) {
            push_token(out, type, NULL);
            p += len;
            continue;
        }

        strbuf sb = STRBUF_INIT;
        tokenize_result r = read_word(&p, &sb);
        if (r != TOKENIZE_OK) {
            sb_free(&sb);
            token_list_free(out);
            return r;
        }
        push_token(out, TOK_WORD, sb_take(&sb));
    }
}

void token_list_free(token_list *list)
{
    for (size_t i = 0; i < list->count; i++)
        free(list->items[i].text);
    free(list->items);
    list->items = NULL;
    list->count = list->cap = 0;
}

const char *token_type_str(token_type type)
{
    if (type == TOK_WORD)
        return "word";
    for (size_t i = 0; i < N_OPERATORS; i++)
        if (operators[i].type == type)
            return operators[i].text;
    return "?";
}

const char *tokenize_strerror(tokenize_result result)
{
    switch (result) {
    case TOKENIZE_OK:
        return "no error";
    case TOKENIZE_UNTERMINATED_SQUOTE:
        return "syntax error: unterminated single quote";
    case TOKENIZE_UNTERMINATED_DQUOTE:
        return "syntax error: unterminated double quote";
    }
    return "syntax error";
}
