#include "builtins.h"
#include "exec.h"
#include "expand.h"
#include "jobs.h"
#include "redirect.h"
#include "signals.h"
#include "status.h"
#include "util.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define NO_FD (-1) /* "no pipe on this side" */

/* Push out anything stdio is holding: a forked child would get a copy of
 * the unwritten buffer and print it a second time. */
static void flush_all(void)
{
    fflush(stdout);
    fflush(stderr);
}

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

/*
 * Run a built-in (or, with builtin == NULL, nothing: `> file` alone) inside
 * the shell with the command's redirections, then put the shell's own
 * fds 0-2 back exactly as they were.
 */
static int run_in_shell(builtin_fn builtin, char **argv, const command *cmd)
{
    fd_backup backup;
    /* Output printed before the redirection belongs to the old stdout. */
    flush_all();
    if (!fd_backup_save(&backup, cmd->redirs, cmd->nredirs))
        return 1;

    int status = 1;
    if (apply_redirects(cmd->redirs, cmd->nredirs))
        status = builtin ? builtin(argv) : 0;
    fd_backup_restore(&backup);
    return status;
}

/* ------------------------------------------------------------ pipelines */

static void close_if_open(int fd)
{
    if (fd != NO_FD)
        close(fd);
}

/* In a pipeline child: make `to` refer to `from`'s pipe, drop the original. */
static void move_fd(int from, int to)
{
    if (from == to)
        return;
    if (dup2(from, to) < 0) {
        report_errno("dup2");
        _exit(1);
    }
    close(from);
}

/*
 * In a pipeline child, before anything else: read from the previous
 * stage's pipe (in_fd) and write into the next one (out[1]). Afterwards
 * the child holds no pipe fds except 0 and 1; a stray write end left open
 * here would keep the next stage from ever seeing EOF.
 */
static void wire_child(int in_fd, const int out[2])
{
    if (in_fd != NO_FD)
        move_fd(in_fd, STDIN_FILENO);
    if (out[1] != NO_FD) {
        close(out[0]); /* the next stage reads it, not us */
        move_fd(out[1], STDOUT_FILENO);
    }
}

/*
 * One stage of a job, in its own child process. Never returns.
 * Built-ins run here too (like bash, which runs them in a subshell), so
 * `cd /tmp | cat` doesn't change the shell's directory and `exit | cat`
 * doesn't end the shell. Redirections are applied after the pipes, so
 * `echo hi > f | cat` writes to f, not to the pipe.
 */
static _Noreturn void run_stage(const command *cmd)
{
    size_t argc;
    char **argv = expand_words(cmd->words, cmd->nwords, &argc);
    builtin_fn builtin = argc > 0 ? builtin_lookup(argv[0]) : NULL;
    if (argc > 0 && builtin == NULL)
        exec_child(argv, cmd);

    int status = 1;
    if (apply_redirects(cmd->redirs, cmd->nredirs))
        status = builtin ? builtin(argv) : 0;
    flush_all(); /* _exit won't flush stdio for us */
    _exit(status);
}

/*
 * cmd1 | cmd2 | ... | cmdN, as one job: one process group, run in the
 * foreground or (with '&') in the background.
 *
 * Pipes are created one at a time, just before the stage that writes into
 * them is forked. After forking stage i the parent closes the write end it
 * just handed out and the read end the previous stage used, so it holds at
 * most one pipe fd between iterations and none at the end.
 */
static int run_job(const pipeline *pl, bool background)
{
    job *j = job_new(pl->text);
    int prev_read = NO_FD; /* read end of the pipe from the previous stage */
    bool failed = false;

    flush_all();
    for (size_t i = 0; i < pl->ncmds; i++) {
        int out[2] = {NO_FD, NO_FD};
        bool last = i + 1 == pl->ncmds;
        if (!last && pipe(out) < 0) {
            report_errno("pipe");
            failed = true;
            break;
        }
        pid_t pid = fork();
        if (pid < 0) {
            report_errno("fork");
            close_if_open(out[0]);
            close_if_open(out[1]);
            failed = true;
            break;
        }
        if (pid == 0) {
            job_enter_child(job_pgid(j), background, i == 0);
            wire_child(prev_read, out);
            run_stage(&pl->cmds[i]);
        }
        job_add_process(j, pid);
        close_if_open(prev_read);
        close_if_open(out[1]);
        prev_read = out[0];
    }
    close_if_open(prev_read);

    if (job_pgid(j) == 0) { /* not a single process started */
        job_free(j);
        return 1;
    }
    /* On failure, stages already started still run to completion (they
     * see EOF or SIGPIPE on the half-built pipeline); wait for them anyway. */
    int status = 0;
    if (background)
        job_start_background(j);
    else
        status = job_wait_foreground(j);
    return failed ? 1 : status;
}

/*
 * A lone foreground command. Built-ins (and lines with only redirections)
 * run inside the shell, which `cd`, `exit` and `fg` need; anything else is
 * a job. The words are expanded here only to decide which; the child
 * expands them again (expansion has no side effects).
 */
static int run_simple(const pipeline *pl)
{
    const command *cmd = &pl->cmds[0];
    size_t argc;
    char **argv = expand_words(cmd->words, cmd->nwords, &argc);
    builtin_fn builtin = argc > 0 ? builtin_lookup(argv[0]) : NULL;
    int status;
    if (argc == 0 || builtin != NULL)
        status = run_in_shell(builtin, argv, cmd);
    else
        status = run_job(pl, false);
    argv_free(argv);
    return status;
}

static int run_pipeline(const pipeline *pl)
{
    return pl->ncmds == 1 ? run_simple(pl) : run_job(pl, false);
}

/* Stop running commands: `exit` ran, or Ctrl-C interrupted the line. */
static bool must_stop(void)
{
    return exit_requested || signals_interrupted();
}

/*
 * p1 && p2 || p3 ...: run p1; then each later pipeline runs only if the
 * status so far allows it (&&: it was 0, ||: it was not). A skipped
 * pipeline leaves the status unchanged, so in `false && a || b`, b runs.
 * $? is updated after every pipeline, so `false || echo $?` prints 1.
 */
static int run_and_or(const and_or *ao)
{
    int status = 0;
    for (size_t i = 0; i < ao->npipelines && !must_stop(); i++) {
        logic_op op = ao->ops[i];
        if ((op == OP_AND && status != 0) || (op == OP_OR && status == 0))
            continue;
        status = run_pipeline(&ao->pipelines[i]);
        last_status = status;
    }
    return status;
}

/*
 * `a && b &`: the whole and_or runs in the background. One pipeline is
 * simply a background job. Several need a sub-shell: a forked copy of
 * mysh that runs the list (deciding as it goes) and exits with its status.
 * The sub-shell is the job, as in bash.
 */
static int run_in_background(const and_or *ao)
{
    if (ao->npipelines == 1)
        return run_job(&ao->pipelines[0], true);

    job *j = job_new(ao->text);
    flush_all();
    pid_t pid = fork();
    if (pid < 0) {
        report_errno("fork");
        job_free(j);
        return 1;
    }
    if (pid == 0) {
        job_enter_child(0, true, true);
        jobs_enter_subshell();
        int status = run_and_or(ao);
        flush_all();
        _exit(status);
    }
    job_add_process(j, pid);
    job_start_background(j);
    return 0;
}

void exec_list(const command_list *list)
{
    /* Ctrl-C abandons the rest of the line, like bash: in
     * `sleep 10; echo done`, interrupting sleep skips the echo. */
    for (size_t i = 0; i < list->count && !must_stop(); i++) {
        const and_or *ao = &list->items[i];
        last_status = ao->background ? run_in_background(ao) : run_and_or(ao);
    }
}
