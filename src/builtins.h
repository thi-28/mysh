/*
 * builtins.h - commands the shell runs itself instead of forking.
 *
 * A command must be a built-in when its whole point is to change the
 * shell's own process: its cwd (cd), its environment (export, unset) or
 * whether it keeps running (exit). A child process can only change itself.
 */
#ifndef MYSH_BUILTINS_H
#define MYSH_BUILTINS_H

#include <stdbool.h>

/* A built-in gets a NULL-terminated argv and returns its exit status. */
typedef int (*builtin_fn)(char **argv);

/* Return the built-in called name, or NULL if there isn't one. */
builtin_fn builtin_lookup(const char *name);

#endif
