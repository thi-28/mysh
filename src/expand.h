/*
 * expand.h - variable and tilde expansion.
 *
 *   $NAME, ${NAME}   value of the environment variable (empty if unset)
 *   $?               exit status of the last command
 *   ~, ~/path        $HOME, only when the ~ is unquoted and starts the word
 *
 * Nothing expands inside single quotes or after a backslash; $ expands but
 * ~ does not inside double quotes. A $ not followed by a name is literal.
 */
#ifndef MYSH_EXPAND_H
#define MYSH_EXPAND_H

#include "tokenizer.h"

#include <stddef.h>

/* Expand one word into a newly allocated string. */
char *expand_word(const word *w);

/*
 * Expand words into a NULL-terminated argv (count stored in *argc).
 * A word with no quotes that expands to "" is dropped, like bash:
 * `echo $UNSET x` runs echo with one argument, but `echo "$UNSET" x` with two.
 */
char **expand_words(const word *words, size_t nwords, size_t *argc);

void argv_free(char **argv);

#endif
