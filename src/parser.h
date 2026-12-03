/*
 * parser.h - turn a token list into a syntax tree (recursive descent).
 *
 * Grammar (EBNF; one function per rule in parser.c):
 *
 *     list     ::= and_or { sep and_or } [ sep ]
 *     sep      ::= ';' | '&'              ('&': run the and_or before it in the background)
 *     and_or   ::= pipeline { ( '&&' | '||' ) pipeline }
 *     pipeline ::= command { '|' command }
 *     command  ::= element { element }
 *     element  ::= WORD | redirect
 *     redirect ::= ( '<' | '>' | '>>' | '2>' ) WORD
 *
 * Precedence, loosest first: ';' and '&', then '&&' and '||' (equal, left to
 * right), then '|'. So `a | b && c || d & e` is
 * `( ((a | b) && c) || d ) &` followed by `e`.
 *
 * Words are stored unexpanded: $VAR and ~ are expanded when each command
 * runs, so `false || echo $?` sees the status of `false`.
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
    char *text; /* as typed: shown by `jobs` if it is stopped */
} pipeline;

/* The operator in front of a pipeline in an and_or list. */
typedef enum {
    OP_FIRST, /* the first pipeline: always runs */
    OP_AND,   /* &&: runs if the status so far is 0 */
    OP_OR,    /* ||: runs if the status so far is not 0 */
} logic_op;

/* p1 && p2 || p3 ... */
typedef struct {
    pipeline *pipelines;
    logic_op *ops;   /* ops[i] is the operator before pipelines[i] */
    size_t npipelines;
    bool background; /* followed by '&' */
    char *text;      /* as typed, without the '&' */
} and_or;

typedef struct {
    and_or *items;
    size_t count;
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
