#include "parser.h"
#include "util.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

/* Parser state: the tokens and a cursor. */
typedef struct {
    const token_list *tokens;
    size_t pos;
    parse_error *err;
} parser;

static const token *peek(const parser *p)
{
    return p->pos < p->tokens->count ? &p->tokens->items[p->pos] : NULL;
}

static bool at_type(const parser *p, token_type type)
{
    const token *t = peek(p);
    return t != NULL && t->type == type;
}

/* bash's wording: "syntax error near unexpected token `;'". */
static void syntax_error(parser *p)
{
    const token *t = peek(p);
    snprintf(p->err->message, sizeof p->err->message,
             "syntax error near unexpected token `%s'",
             t ? token_type_str(t->type) : "newline");
}

static void command_free(command *cmd)
{
    for (size_t i = 0; i < cmd->nwords; i++)
        word_free(&cmd->words[i]);
    free(cmd->words);
    cmd->words = NULL;
    cmd->nwords = 0;
}

/* command ::= WORD { WORD } */
static bool parse_command(parser *p, command *cmd)
{
    cmd->words = NULL;
    cmd->nwords = 0;
    while (at_type(p, TOK_WORD)) {
        cmd->words = xrealloc(cmd->words, (cmd->nwords + 1) * sizeof *cmd->words);
        cmd->words[cmd->nwords++] = word_copy(&peek(p)->word);
        p->pos++;
    }
    if (cmd->nwords > 0)
        return true;

    const token *t = peek(p);
    if (t != NULL && t->type != TOK_SEMI)
        snprintf(p->err->message, sizeof p->err->message,
                 "`%s' is not supported yet", token_type_str(t->type));
    else
        syntax_error(p);
    return false;
}

static void list_append(command_list *list, command cmd)
{
    list->cmds = xrealloc(list->cmds, (list->ncmds + 1) * sizeof *list->cmds);
    list->cmds[list->ncmds++] = cmd;
}

/* list ::= command { ';' command } [ ';' ] */
static bool parse_list(parser *p, command_list *list)
{
    for (;;) {
        command cmd;
        if (!parse_command(p, &cmd))
            return false;
        list_append(list, cmd);

        if (peek(p) == NULL)
            return true;
        if (!at_type(p, TOK_SEMI)) {
            snprintf(p->err->message, sizeof p->err->message,
                     "`%s' is not supported yet", token_type_str(peek(p)->type));
            return false;
        }
        p->pos++; /* consume ';' */
        if (peek(p) == NULL)
            return true; /* trailing ';' is allowed */
    }
}

parse_result parse(const token_list *tokens, command_list *list, parse_error *err)
{
    list->cmds = NULL;
    list->ncmds = 0;
    if (tokens->count == 0)
        return PARSE_EMPTY;

    parser p = {tokens, 0, err};
    if (!parse_list(&p, list)) {
        command_list_free(list);
        return PARSE_ERROR;
    }
    return PARSE_OK;
}

void command_list_free(command_list *list)
{
    for (size_t i = 0; i < list->ncmds; i++)
        command_free(&list->cmds[i]);
    free(list->cmds);
    list->cmds = NULL;
    list->ncmds = 0;
}
