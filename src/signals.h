/*
 * signals.h - how the shell reacts to Ctrl-C (SIGINT) and Ctrl-\ (SIGQUIT).
 *
 * An interactive shell must survive both keys: they are sent to every
 * process in the terminal's foreground process group, which (until job
 * control in stage 8) includes the shell itself, not just the command it
 * is running. A script (non-interactive) leaves both signals alone, so
 * Ctrl-C stops the script, as with bash.
 *
 * In an interactive shell SIGINT is kept *blocked* except while waiting
 * for input (see signals_wait_for_input). A blocked SIGINT is not lost: it
 * stays pending until the shell next looks for it. This closes two races
 * that a plain "handler sets a flag" design has.
 */
#ifndef MYSH_SIGNALS_H
#define MYSH_SIGNALS_H

#include <stdbool.h>

/*
 * For an interactive shell: catch SIGINT (the handler only records it),
 * ignore SIGQUIT, SIGTSTP, SIGTTIN and SIGTTOU, and block SIGINT. The dispositions and signal mask the
 * shell started with are remembered for signals_restore_for_child.
 * False if a system call fails.
 */
bool signals_init_interactive(void);

/*
 * In a child, right after fork: put back the dispositions and the signal
 * mask the shell itself started with, so the command reacts to Ctrl-C and
 * Ctrl-\ as it would without the shell in between. A Ctrl-C that arrived
 * between fork and this call was held pending, and kills the child now.
 * Does nothing in a non-interactive shell.
 */
void signals_restore_for_child(void);

/*
 * Wait until fd has input or Ctrl-C is pressed. Returns false on Ctrl-C.
 * SIGINT is unblocked only for the duration of the wait, atomically, by
 * pselect. Always true in a non-interactive shell.
 */
bool signals_wait_for_input(int fd);

/*
 * Has Ctrl-C been pressed since the last signals_clear_interrupt? Takes
 * delivery of a pending SIGINT first.
 */
bool signals_interrupted(void);

void signals_clear_interrupt(void);

/*
 * Act as if Ctrl-C reached the shell. With job control, Ctrl-C goes only
 * to the foreground job, so the shell calls this when that job was killed
 * by SIGINT (bash does the same) to abandon the rest of the line.
 */
void signals_set_interrupt(void);

/*
 * In a background child when job control is off (scripts): ignore SIGINT
 * and SIGQUIT, as POSIX requires for `cmd &`, so Ctrl-C meant for the
 * foreground doesn't kill background jobs.
 */
void signals_ignore_interrupts(void);

#endif
