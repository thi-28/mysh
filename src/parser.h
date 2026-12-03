/*
 * parser.h - turn a token list into a command structure.
 *
 * Grammar so far (recursive descent, one function per rule):
 *
 *     list    ::= command { ';' command } [ ';' ]
 *     command ::= WORD { WORD }
 *
 * Words are stored unexpanded: $VAR and ~ are expanded when each command
 * runs, so `false; echo $?` sees the status of `false`.
 */
#ifndef MYSH_PARSER_H
#define MYSH_PARSER_H

#include "tokenizer.h"

#include <stddef.h>

typedef struct {
    word *words;
    size_t nwords;
} command;

typedef struct {
    command *cmds;
    size_t ncmds;
} command_list;

typedef enum {
    PARSE_OK,
    PARSE_EMPTY, /* no tokens: nothing to run */
    PARSE_ERROR, /* syntax error; message in parse_error */
} parse_result;

typedef struct {
    char message[128];
} parse_error;

/*
 * Parse tokens into *list. On PARSE_OK the caller frees with
 * command_list_free. On PARSE_ERROR, err->message holds the text to show
 * after "mysh: ", and *list is empty.
 */
parse_result parse(const token_list *tokens, command_list *list, parse_error *err);

void command_list_free(command_list *list);

#endif
