/*
 * shell.h - the read-eval-print loop.
 */
#ifndef MYSH_SHELL_H
#define MYSH_SHELL_H

#define MYSH_PROMPT "mysh$ "

/* Run the REPL on stdin until EOF or `exit`. Returns the shell's exit status. */
int shell_run(void);

#endif
