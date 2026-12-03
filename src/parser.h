/*
 * parser.h - turn a token list into a command structure.
 *
 * Grammar so far (recursive descent, one function per rule):
 *
 *     list     ::= pipeline { sep pipeline } [ sep ]
 *     sep      ::= ';' | '&'          ('&' runs the pipeline before it in the background)
 *     pipeline ::= command { '|' command }
 *     command  ::= element { element }
 *     element  ::= WORD | redirect
 *     redirect ::= ( '<' | '>' | '>>' | '2>' ) WORD
 *
 * Words are stored unexpanded: $VAR and ~ are expanded when each command
 * runs, so `false; echo $?` sees the status of `false`.
 */
#ifndef MYSH_PARSER_H
#define MYSH_PARSER_H

#include "tokenizer.h"

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    REDIR_IN,     /* < file   : fd 0, read */
    REDIR_OUT,    /* > file   : fd 1, create/truncate */
    REDIR_APPEND, /* >> file  : fd 1, create/append */
    REDIR_ERR,    /* 2> file  : fd 2, create/truncate */
} redirect_kind;

typedef struct {
    redirect_kind kind;
    word target; /* unexpanded, like the command's words */
} redirect;

typedef struct {
    word *words;
    size_t nwords;
    redirect *redirs; /* in the order written: they are applied left to right */
    size_t nredirs;
} command;

/* One or more commands; stage N's stdout feeds stage N+1's stdin. */
typedef struct {
    command *cmds;
    size_t ncmds;
    bool background; /* followed by '&' */
    char *text;      /* as typed, without the '&': shown by `jobs` */
} pipeline;

typedef struct {
    pipeline *pipelines;
    size_t npipelines;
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
