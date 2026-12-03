/*
 * exec.h - run parsed commands.
 */
#ifndef MYSH_EXEC_H
#define MYSH_EXEC_H

#include "parser.h"

/*
 * Run each and_or of the list in order (in the background if it ends with
 * '&'), updating last_status after every pipeline. Stops early if `exit`
 * ran or Ctrl-C interrupted the line.
 */
void exec_list(const command_list *list);

#endif
