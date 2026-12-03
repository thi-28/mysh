#include "builtins.h"
#include "exec.h"
#include "expand.h"
#include "redirect.h"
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
 * Runs in the child after fork: apply the redirections, then exec.
 * execvp only returns on failure; then we print a bash-style message and
 * leave with _exit, never exit: exit() would run atexit handlers and flush
 * stdio buffers that are copies of the parent's, printing them twice.
 */
static _Noreturn void exec_child(char **argv, const command *cmd)
{
    if (!apply_redirects(cmd->redirs, cmd->nredirs))
        _exit(1);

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

/* fork + (redirect, execvp in the child) + waitpid. */
static int run_external(char **argv, const command *cmd)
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
        exec_child(argv, cmd);
    return wait_for_child(pid);
}

/*
 * Run a built-in (or, with builtin == NULL, nothing: `> file` alone) inside
 * the shell with the command's redirections, then put the shell's own
 * fds 0-2 back exactly as they were.
 */
static int run_in_shell(builtin_fn builtin, char **argv, const command *cmd)
{
    fd_backup backup;
    /* Output printed before the redirection belongs to the old stdout. */
    fflush(stdout);
    fflush(stderr);
    if (!fd_backup_save(&backup, cmd->redirs, cmd->nredirs))
        return 1;

    int status = 1;
    if (apply_redirects(cmd->redirs, cmd->nredirs))
        status = builtin ? builtin(argv) : 0;
    fd_backup_restore(&backup);
    return status;
}

/* Expand the command's words, then run it as a built-in or a program. */
static int run_command(const command *cmd)
{
    size_t argc;
    char **argv = expand_words(cmd->words, cmd->nwords, &argc);
    int status;
    if (argc == 0) {
        /* No command name: only perform the redirections (creates files). */
        status = run_in_shell(NULL, argv, cmd);
    } else {
        builtin_fn builtin = builtin_lookup(argv[0]);
        status = builtin ? run_in_shell(builtin, argv, cmd) : run_external(argv, cmd);
    }
    argv_free(argv);
    return status;
}

void exec_list(const command_list *list)
{
    for (size_t i = 0; i < list->npipelines && !exit_requested; i++)
        last_status = run_command(&list->pipelines[i].cmds[0]);
}
