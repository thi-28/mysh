/*
 * redirect.h - apply <, >, >> and 2> to the current process.
 *
 * For an external command this runs in the child after fork, so the
 * shell's own fds never change. A built-in runs inside the shell, so its
 * redirections are wrapped in fd_backup_save / fd_backup_restore.
 */
#ifndef MYSH_REDIRECT_H
#define MYSH_REDIRECT_H

#include "parser.h"

#include <stdbool.h>
#include <stddef.h>

/*
 * Open each target and dup2 it onto fd 0, 1 or 2, left to right.
 * On the first failure, print "mysh: <file>: <reason>" and return false;
 * redirections before it stay applied.
 */
bool apply_redirects(const redirect *redirs, size_t n);

/* Copies of fds 0-2 taken before a built-in's redirections. */
typedef struct {
    int saved[3]; /* FD_NOT_SAVED, FD_WAS_CLOSED, or a copy of the fd */
} fd_backup;

/* Save copies of the fds that redirs will replace. False on error. */
bool fd_backup_save(fd_backup *b, const redirect *redirs, size_t n);

/* Flush stdio, put the saved fds back, and close the copies. */
void fd_backup_restore(fd_backup *b);

#endif
