#include "parser.h"
#include "util.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    for (size_t i = 0; i < cmd->nredirs; i++)
        word_free(&cmd->redirs[i].target);
    free(cmd->redirs);
    cmd->words = NULL;
    cmd->nwords = 0;
    cmd->redirs = NULL;
    cmd->nredirs = 0;
}

/* Map a redirection operator token to its kind. False if it isn't one. */
static bool redirect_kind_of(token_type type, redirect_kind *kind)
{
    switch (type) {
    case TOK_LESS:
        *kind = REDIR_IN;
        return true;
    case TOK_GREAT:
        *kind = REDIR_OUT;
        return true;
    case TOK_DGREAT:
        *kind = REDIR_APPEND;
        return true;
    case TOK_ERRGREAT:
        *kind = REDIR_ERR;
        return true;
    default:
        return false;
    }
}

/* redirect ::= ( '<' | '>' | '>>' | '2>' ) WORD   (operator already checked) */
static bool parse_redirect(parser *p, command *cmd, redirect_kind kind)
{
    p->pos++; /* the operator */
    if (!at_type(p, TOK_WORD)) {
        syntax_error(p);
        return false;
    }
    cmd->redirs = xrealloc(cmd->redirs, (cmd->nredirs + 1) * sizeof *cmd->redirs);
    cmd->redirs[cmd->nredirs].kind = kind;
    cmd->redirs[cmd->nredirs].target = word_copy(&peek(p)->word);
    cmd->nredirs++;
    p->pos++;
    return true;
}

/* command ::= element { element };  element ::= WORD | redirect */
static bool parse_command(parser *p, command *cmd)
{
    cmd->words = NULL;
    cmd->nwords = 0;
    cmd->redirs = NULL;
    cmd->nredirs = 0;
    for (const token *t = peek(p); t != NULL; t = peek(p)) {
        redirect_kind kind;
        if (t->type == TOK_WORD) {
            cmd->words = xrealloc(cmd->words, (cmd->nwords + 1) * sizeof *cmd->words);
            cmd->words[cmd->nwords++] = word_copy(&t->word);
            p->pos++;
        } else if (redirect_kind_of(t->type, &kind)) {
            if (!parse_redirect(p, cmd, kind)) {
                command_free(cmd);
                return false;
            }
        } else {
            break;
        }
    }
    if (cmd->nwords > 0 || cmd->nredirs > 0)
        return true;
    syntax_error(p); /* an operator (or the end) where a command must be */
    return false;
}

static void pipeline_free(pipeline *pl)
{
    for (size_t i = 0; i < pl->ncmds; i++)
        command_free(&pl->cmds[i]);
    free(pl->cmds);
    free(pl->text);
    pl->cmds = NULL;
    pl->ncmds = 0;
    pl->text = NULL;
}

static void pipeline_append(pipeline *pl, command cmd)
{
    pl->cmds = xrealloc(pl->cmds, (pl->ncmds + 1) * sizeof *pl->cmds);
    pl->cmds[pl->ncmds++] = cmd;
}

/* The source text from token `first` to the token before the cursor. */
static char *source_text(const parser *p, size_t first)
{
    const token_list *t = p->tokens;
    size_t start = t->items[first].start;
    size_t end = t->items[p->pos - 1].end;
    char *text = xmalloc(end - start + 1);
    memcpy(text, t->source + start, end - start);
    text[end - start] = '\0';
    return text;
}

/* pipeline ::= command { '|' command } */
static bool parse_pipeline(parser *p, pipeline *pl)
{
    pl->cmds = NULL;
    pl->ncmds = 0;
    pl->text = NULL;
    size_t first = p->pos;
    for (;;) {
        command cmd;
        if (!parse_command(p, &cmd)) {
            pipeline_free(pl);
            return false;
        }
        pipeline_append(pl, cmd);
        if (!at_type(p, TOK_PIPE)) {
            pl->text = source_text(p, first);
            return true;
        }
        p->pos++; /* consume '|': a command must follow */
    }
}

static void and_or_free(and_or *ao)
{
    for (size_t i = 0; i < ao->npipelines; i++)
        pipeline_free(&ao->pipelines[i]);
    free(ao->pipelines);
    free(ao->ops);
    free(ao->text);
    ao->pipelines = NULL;
    ao->ops = NULL;
    ao->text = NULL;
    ao->npipelines = 0;
}

static void and_or_append(and_or *ao, pipeline pl, logic_op op)
{
    ao->pipelines = xrealloc(ao->pipelines, (ao->npipelines + 1) * sizeof *ao->pipelines);
    ao->ops = xrealloc(ao->ops, (ao->npipelines + 1) * sizeof *ao->ops);
    ao->pipelines[ao->npipelines] = pl;
    ao->ops[ao->npipelines] = op;
    ao->npipelines++;
}

/*
 * and_or ::= pipeline { ( '&&' | '||' ) pipeline }
 *
 * A loop, not recursion: && and || have equal precedence and group to the
 * left, so `a || b && c` is `(a || b) && c`. Each pipeline just remembers
 * the operator in front of it.
 */
static bool parse_and_or(parser *p, and_or *ao)
{
    ao->pipelines = NULL;
    ao->ops = NULL;
    ao->npipelines = 0;
    ao->background = false;
    ao->text = NULL;
    size_t first = p->pos;
    logic_op op = OP_FIRST;
    for (;;) {
        pipeline pl;
        if (!parse_pipeline(p, &pl)) {
            and_or_free(ao);
            return false;
        }
        and_or_append(ao, pl, op);
        if (at_type(p, TOK_AND_IF))
            op = OP_AND;
        else if (at_type(p, TOK_OR_IF))
            op = OP_OR;
        else
            break;
        p->pos++; /* consume && or ||: a pipeline must follow */
    }
    ao->text = source_text(p, first);
    return true;
}

static void list_append(command_list *list, and_or ao)
{
    list->items = xrealloc(list->items, (list->count + 1) * sizeof *list->items);
    list->items[list->count++] = ao;
}

/* list ::= and_or { sep and_or } [ sep ];  sep ::= ';' | '&' */
static bool parse_list(parser *p, command_list *list)
{
    for (;;) {
        and_or ao;
        if (!parse_and_or(p, &ao))
            return false;
        if (at_type(p, TOK_AMP))
            ao.background = true;
        list_append(list, ao);

        if (peek(p) == NULL)
            return true;
        if (!at_type(p, TOK_SEMI) && !at_type(p, TOK_AMP)) {
            syntax_error(p); /* can't happen with today's tokens; be safe */
            return false;
        }
        p->pos++; /* consume ';' or '&' */
        if (peek(p) == NULL)
            return true; /* a trailing ';' or '&' is allowed */
    }
}

parse_result parse(const token_list *tokens, command_list *list, parse_error *err)
{
    list->items = NULL;
    list->count = 0;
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
    for (size_t i = 0; i < list->count; i++)
        and_or_free(&list->items[i]);
    free(list->items);
    list->items = NULL;
    list->count = 0;
}
