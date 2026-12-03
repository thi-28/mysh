/*
 * status.h - the exit status of the most recent command ($?).
 *
 * This is one of the two pieces of global state in mysh (the other is the
 * job table). It is global because it is written by the executor, read by
 * variable expansion ($?), read by the `exit` built-in, and returned by the
 * shell at EOF; threading it through every call would add a parameter to
 * almost every function without making anything clearer.
 */
#ifndef MYSH_STATUS_H
#define MYSH_STATUS_H

#include <stdbool.h>

extern int last_status;

/*
 * Set by the `exit` built-in: the shell should stop after the current
 * command, exiting with last_status. Part of the same "how the shell
 * finishes" state, and global for the same reason.
 */
extern bool exit_requested;

/*
 * Convert a wait status from waitpid() into a shell exit status:
 * normal exit -> its exit code, killed by signal N -> 128 + N.
 */
int status_from_wait(int wstatus);

#endif
