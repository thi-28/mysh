#include "parser.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>

parse_result parse_command(const token_list *tokens, command *cmd, parse_error *err)
{
    cmd->argv = NULL;
    cmd->argc = 0;
    if (tokens->count == 0)
        return PARSE_EMPTY;

    for (size_t i = 0; i < tokens->count; i++) {
        if (tokens->items[i].type != TOK_WORD) {
            snprintf(err->message, sizeof err->message,
                     "`%s' is not supported yet", token_type_str(tokens->items[i].type));
            return PARSE_ERROR;
        }
    }

    cmd->argc = tokens->count;
    cmd->argv = xmalloc((cmd->argc + 1) * sizeof *cmd->argv);
    for (size_t i = 0; i < cmd->argc; i++)
        cmd->argv[i] = xstrdup(tokens->items[i].word.text);
    cmd->argv[cmd->argc] = NULL;
    return PARSE_OK;
}

void command_free(command *cmd)
{
    for (size_t i = 0; i < cmd->argc; i++)
        free(cmd->argv[i]);
    free(cmd->argv);
    cmd->argv = NULL;
    cmd->argc = 0;
}
