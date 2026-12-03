/*
 * jobs.h - the job table and job control.
 *
 * A job is one pipeline: one process group holding one process per stage.
 * Background jobs (`cmd &`) and stopped jobs (Ctrl-Z) live in the job
 * table until they finish and the user has been told.
 *
 * Job control proper (process groups, handing the terminal to the
 * foreground job, Ctrl-Z) is only enabled in an interactive shell. A script
 * can still run `cmd &` and use `jobs`, but every process stays in the
 * shell's own process group, as with bash.
 */
#ifndef MYSH_JOBS_H
#define MYSH_JOBS_H

#include <stdbool.h>
#include <sys/types.h>

typedef struct job job;

/*
 * Set up job control for an interactive shell: wait until the shell is in
 * the foreground, install the shell's signal dispositions, put the shell in
 * its own process group and take the terminal. Returns false only if
 * signal setup fails; if the terminal can't be taken, job control is
 * simply left off.
 */
bool jobs_init(bool interactive);

/* Give the terminal back to the process group that owned it at startup,
 * and free the table. Called once when the shell exits. */
void jobs_shutdown(void);

/* A new, empty job for one pipeline. text is copied. */
job *job_new(const char *text);

/* Discard a job that has no processes (every fork failed). */
void job_free(job *j);

/* The job's process group so far (0 before the first process exists). */
pid_t job_pgid(const job *j);

/*
 * In the child, right after fork, before anything else: join the job's
 * process group (pgid 0 = start a new one), take the terminal if it's a
 * foreground job, and restore the signal dispositions the shell started
 * with. Without job control, a background job instead ignores SIGINT and
 * SIGQUIT, and its first stage reads from /dev/null.
 */
void job_enter_child(pid_t pgid, bool background, bool first_stage);

/*
 * In a forked child that will run several commands itself (the sub-shell
 * for `a && b &`): turn job control off, so its commands stay in its own
 * process group and never touch the terminal, and forget the parent's
 * jobs, which belong to the parent.
 */
void jobs_enter_subshell(void);

/* In the parent, after fork: record the child (and set its group too). */
void job_add_process(job *j, pid_t pid);

/*
 * Run a freshly started job in the foreground: give it the terminal, wait
 * until it finishes or stops, then take the terminal back. A stopped job
 * goes into the table ("[1]+  Stopped ..."); a finished one is freed.
 * Returns the status for $?: the last command's, or 128+signal if stopped.
 */
int job_wait_foreground(job *j);

/* Put a freshly started job in the table, running in the background.
 * An interactive shell prints "[n] pgid". */
void job_start_background(job *j);

/* Collect status changes of background jobs without blocking. */
void jobs_reap(void);

/* Print "[n]+  Done  cmd" for finished jobs and drop them from the table.
 * An interactive shell calls this before each prompt. */
void jobs_notify(void);

/* The `jobs`, `fg` and `bg` built-ins. */
int builtin_jobs(char **argv);
int builtin_fg(char **argv);
int builtin_bg(char **argv);

#endif
