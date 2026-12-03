#include "redirect.h"
#include "expand.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FD_NOT_SAVED (-2)  /* this fd isn't redirected */
#define FD_WAS_CLOSED (-1) /* it was closed before, so restoring means closing it */

/* Copies of saved fds start at 10, out of the way of 0-9, which scripts
 * traditionally use for their own redirections. */
#define SAVED_FD_MIN 10

/* Mode for files created by > and >>. The process umask still applies
 * (usually 022), which is how bash ends up with -rw-r--r--. */
#define CREATE_MODE 0644

static int target_fd(redirect_kind kind)
{
    switch (kind) {
    case REDIR_IN:
        return STDIN_FILENO;
    case REDIR_OUT:
    case REDIR_APPEND:
        return STDOUT_FILENO;
    case REDIR_ERR:
        return STDERR_FILENO;
    }
    return -1;
}

static int open_flags(redirect_kind kind)
{
    switch (kind) {
    case REDIR_IN:
        return O_RDONLY;
    case REDIR_OUT:
    case REDIR_ERR:
        return O_WRONLY | O_CREAT | O_TRUNC;
    case REDIR_APPEND:
        return O_WRONLY | O_CREAT | O_APPEND;
    }
    return O_RDONLY;
}

/*
 * Expand the target word. Unquoted text that expands to nothing (`> $UNSET`)
 * can't name a file, so it's an error, as in bash.
 */
static char *expand_target(const word *w)
{
    char *path = expand_word(w);
    if (path[0] == '\0' && !w->quoted) {
        report_error("%s: ambiguous redirect", w->text);
        free(path);
        return NULL;
    }
    return path;
}

/* open + dup2 + close for one redirection. */
static bool apply_one(const redirect *r)
{
    char *path = expand_target(&r->target);
    if (path == NULL)
        return false;

    int fd = open(path, open_flags(r->kind), CREATE_MODE);
    if (fd < 0) {
        report_errno(path);
        free(path);
        return false;
    }
    free(path);

    int dest = target_fd(r->kind);
    if (fd != dest) {
        if (dup2(fd, dest) < 0) {
            report_errno("dup2");
            close(fd);
            return false;
        }
        close(fd); /* dest is now a second fd for the same open file */
    }
    return true;
}

bool apply_redirects(const redirect *redirs, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!apply_one(&redirs[i]))
            return false;
    return true;
}

bool fd_backup_save(fd_backup *b, const redirect *redirs, size_t n)
{
    for (int fd = 0; fd < 3; fd++)
        b->saved[fd] = FD_NOT_SAVED;

    for (size_t i = 0; i < n; i++) {
        int fd = target_fd(redirs[i].kind);
        if (b->saved[fd] != FD_NOT_SAVED)
            continue; /* already saved: keep the original, not an earlier redirect */
        /* F_DUPFD_CLOEXEC: the copy must not leak into programs we run later. */
        int copy = fcntl(fd, F_DUPFD_CLOEXEC, SAVED_FD_MIN);
        if (copy >= 0) {
            b->saved[fd] = copy;
        } else if (errno == EBADF) {
            b->saved[fd] = FD_WAS_CLOSED;
        } else {
            report_errno("fcntl");
            fd_backup_restore(b);
            return false;
        }
    }
    return true;
}

void fd_backup_restore(fd_backup *b)
{
    /* Anything the built-in printed is still in stdio's buffer: write it
     * to the redirected fd before switching back. */
    fflush(stdout);
    fflush(stderr);

    for (int fd = 0; fd < 3; fd++) {
        if (b->saved[fd] == FD_NOT_SAVED)
            continue;
        if (b->saved[fd] == FD_WAS_CLOSED) {
            close(fd);
        } else {
            if (dup2(b->saved[fd], fd) < 0)
                report_errno("dup2");
            close(b->saved[fd]);
        }
        b->saved[fd] = FD_NOT_SAVED;
    }
}
