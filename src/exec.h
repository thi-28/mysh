/*
 * exec.h - run parsed commands.
 */
#ifndef MYSH_EXEC_H
#define MYSH_EXEC_H

#include "parser.h"

/*
 * Run an external command: fork, execvp in the child, waitpid in the parent.
 * Returns the shell exit status: the exit code, 128 + signal if the child was
 * killed, 127 if the command was not found, 126 if it could not be executed.
 */
int exec_command(const command *cmd);

#endif
