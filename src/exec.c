#include "exec.h"
#include "status.h"
#include "util.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * Runs in the child after fork. execvp only returns on failure; then we
 * print a bash-style message and leave with _exit, never exit (see
 * docs/notes/stage-3.md): exit() would run atexit handlers and flush stdio
 * buffers that are copies of the parent's, printing their contents twice.
 */
static _Noreturn void exec_child(char **argv)
{
    execvp(argv[0], argv);

    int err = errno;
    if (err == ENOENT && strchr(argv[0], '/') == NULL) {
        report_error("%s: command not found", argv[0]);
    } else {
        errno = err;
        report_errno(argv[0]);
    }
    /* 127: not found. 126: found but not executable (permissions, a directory, ...). */
    _exit(err == ENOENT ? 127 : 126);
}

/* Wait for one child, retrying if a signal interrupts the wait. */
static int wait_for_child(pid_t pid)
{
    int wstatus;
    while (waitpid(pid, &wstatus, 0) < 0) {
        if (errno != EINTR) {
            report_errno("waitpid");
            return 1;
        }
    }
    return status_from_wait(wstatus);
}

int exec_command(const command *cmd)
{
    /* Flush first: the child gets a copy of any unwritten stdio buffer. */
    fflush(stdout);
    fflush(stderr);

    pid_t pid = fork();
    if (pid < 0) {
        report_errno("fork");
        return 1;
    }
    if (pid == 0)
        exec_child(cmd->argv);
    return wait_for_child(pid);
}
