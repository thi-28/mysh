#include "builtins.h"
#include "exec.h"
#include "expand.h"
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

/* fork + execvp + waitpid. */
static int run_external(char **argv)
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
        exec_child(argv);
    return wait_for_child(pid);
}

/* Expand the command's words, then run it as a built-in or a program. */
static int run_command(const command *cmd)
{
    size_t argc;
    char **argv = expand_words(cmd->words, cmd->nwords, &argc);
    int status = 0; /* a command that expands to nothing succeeds */
    if (argc > 0) {
        builtin_fn builtin = builtin_lookup(argv[0]);
        status = builtin ? builtin(argv) : run_external(argv);
    }
    argv_free(argv);
    return status;
}

void exec_list(const command_list *list)
{
    for (size_t i = 0; i < list->ncmds && !exit_requested; i++)
        last_status = run_command(&list->cmds[i]);
}
