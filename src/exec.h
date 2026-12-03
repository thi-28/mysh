/*
 * exec.h - run parsed commands.
 */
#ifndef MYSH_EXEC_H
#define MYSH_EXEC_H

#include "parser.h"

/*
 * Run each command of the list in order, updating last_status after each.
 * Stops early if `exit` was run (exit_requested).
 */
void exec_list(const command_list *list);

#endif
