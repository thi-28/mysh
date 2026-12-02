/*
 * parser.h - turn a token list into a command structure.
 *
 * Stage 3 grammar (grows in later stages):
 *
 *     command ::= WORD { WORD }
 */
#ifndef MYSH_PARSER_H
#define MYSH_PARSER_H

#include "tokenizer.h"

#include <stddef.h>

typedef struct {
    char **argv; /* NULL-terminated, ready for execvp */
    size_t argc;
} command;

typedef enum {
    PARSE_OK,
    PARSE_EMPTY, /* no tokens: nothing to run */
    PARSE_ERROR, /* syntax error; message in parse_error */
} parse_result;

typedef struct {
    char message[128];
} parse_error;

/*
 * Parse tokens into *cmd. On PARSE_OK the caller frees with command_free.
 * On PARSE_ERROR, err->message holds the text to show after "mysh: ".
 */
parse_result parse_command(const token_list *tokens, command *cmd, parse_error *err);

void command_free(command *cmd);

#endif
