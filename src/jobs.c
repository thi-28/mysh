#include "jobs.h"
#include "signals.h"
#include "status.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

typedef enum { PROC_RUNNING, PROC_STOPPED, PROC_DONE } proc_state;
typedef enum { JOB_RUNNING, JOB_STOPPED, JOB_DONE } job_state;

typedef struct {
    pid_t pid;
    proc_state state;
    int wstatus; /* from waitpid, once stopped or done */
} process;

struct job {
    int id; /* the n in [n]; 0 while not in the table */
    pid_t pgid;
    process *procs;
    size_t nprocs;
    char *text;
    unsigned long touched; /* when it last started/stopped: decides + and - */
    bool stop_unreported;  /* stopped in the background; not announced yet */
    bool has_tmodes;       /* terminal settings saved when it stopped */
    struct termios tmodes;
};

/*
 * The job table, plus the job-control state of the shell.
 *
 * This is the one other piece of global state in mysh (besides the last
 * exit status). It is global because it is shared by things that have no
 * common caller to pass it down: the executor adds jobs, the main loop
 * reaps and reports them before each prompt, and the jobs/fg/bg built-ins
 * read and change it.
 */
static struct {
    job **items;
    size_t count;
    unsigned long clock; /* increases on every touch */

    bool enabled;              /* job control on (interactive, terminal taken) */
    pid_t shell_pgid;          /* the shell's own process group */
    pid_t original_fg_pgid;    /* who had the terminal before us */
    struct termios shell_tmodes; /* terminal settings to restore after a job */
} table;

/* --------------------------------------------------------- job objects */

job *job_new(const char *text)
{
    job *j = xmalloc(sizeof *j);
    memset(j, 0, sizeof *j);
    j->text = xstrdup(text);
    return j;
}

void job_free(job *j)
{
    if (j == NULL)
        return;
    free(j->procs);
    free(j->text);
    free(j);
}

pid_t job_pgid(const job *j)
{
    return j->pgid;
}

static job_state state_of(const job *j)
{
    bool any_stopped = false;
    for (size_t i = 0; i < j->nprocs; i++) {
        if (j->procs[i].state == PROC_RUNNING)
            return JOB_RUNNING;
        if (j->procs[i].state == PROC_STOPPED)
            any_stopped = true;
    }
    return any_stopped ? JOB_STOPPED : JOB_DONE;
}

/* The wait status that stands for the whole job: the last command's. */
static int last_wstatus(const job *j)
{
    return j->procs[j->nprocs - 1].wstatus;
}

static void update_process(process *p, int wstatus)
{
    p->wstatus = wstatus;
    p->state = WIFSTOPPED(wstatus) ? PROC_STOPPED : PROC_DONE;
}

static void mark_running(job *j)
{
    for (size_t i = 0; i < j->nprocs; i++)
        if (j->procs[i].state == PROC_STOPPED)
            j->procs[i].state = PROC_RUNNING;
}

/* ---------------------------------------------------------- the table */

static void touch(job *j)
{
    j->touched = ++table.clock;
}

static void table_add(job *j)
{
    int max_id = 0;
    for (size_t i = 0; i < table.count; i++)
        if (table.items[i]->id > max_id)
            max_id = table.items[i]->id;
    j->id = max_id + 1; /* like bash: numbers restart at 1 when the table empties */
    table.items = xrealloc(table.items, (table.count + 1) * sizeof *table.items);
    table.items[table.count++] = j;
    touch(j);
}

/* Remove j from the table (if it's there) and free it. */
static void table_remove(job *j)
{
    for (size_t i = 0; i < table.count; i++) {
        if (table.items[i] == j) {
            memmove(&table.items[i], &table.items[i + 1],
                    (table.count - i - 1) * sizeof *table.items);
            table.count--;
            break;
        }
    }
    job_free(j);
}

/* The current job (+) is the most recently touched; the previous (-) is next. */
static job *nth_most_recent(int n)
{
    job *best[2] = {NULL, NULL};
    for (size_t i = 0; i < table.count; i++) {
        job *j = table.items[i];
        if (best[0] == NULL || j->touched > best[0]->touched) {
            best[1] = best[0];
            best[0] = j;
        } else if (best[1] == NULL || j->touched > best[1]->touched) {
            best[1] = j;
        }
    }
    return best[n];
}

static char mark_of(const job *j)
{
    if (j == nth_most_recent(0))
        return '+';
    if (j == nth_most_recent(1))
        return '-';
    return ' ';
}

static job *find_by_pid(pid_t pid, process **proc)
{
    for (size_t i = 0; i < table.count; i++) {
        job *j = table.items[i];
        for (size_t k = 0; k < j->nprocs; k++) {
            if (j->procs[k].pid == pid) {
                *proc = &j->procs[k];
                return j;
            }
        }
    }
    return NULL;
}

/* ---------------------------------------------------------- printing */

/* bash's words for how a finished job ended. */
static void describe_done(const job *j, char *buf, size_t size)
{
    int ws = last_wstatus(j);
    if (WIFEXITED(ws)) {
        if (WEXITSTATUS(ws) == 0)
            snprintf(buf, size, "Done");
        else
            snprintf(buf, size, "Exit %d", WEXITSTATUS(ws));
        return;
    }
    switch (WTERMSIG(ws)) {
    case SIGHUP: snprintf(buf, size, "Hangup"); break;
    case SIGINT: snprintf(buf, size, "Interrupt"); break;
    case SIGQUIT: snprintf(buf, size, "Quit"); break;
    case SIGKILL: snprintf(buf, size, "Killed"); break;
    case SIGPIPE: snprintf(buf, size, "Broken pipe"); break;
    case SIGTERM: snprintf(buf, size, "Terminated"); break;
    default: snprintf(buf, size, "Signal %d", WTERMSIG(ws)); break;
    }
}

/* "[1]+  Running                 sleep 30 &" (bash's layout). */
static void print_job(FILE *out, const job *j)
{
    char state[32];
    job_state st = state_of(j);
    if (st == JOB_RUNNING)
        snprintf(state, sizeof state, "Running");
    else if (st == JOB_STOPPED)
        snprintf(state, sizeof state, "Stopped");
    else
        describe_done(j, state, sizeof state);
    fprintf(out, "[%d]%c  %-24s%s%s\n", j->id, mark_of(j), state, j->text,
            st == JOB_RUNNING ? " &" : "");
}

/* ------------------------------------------------- terminal ownership */

/* tcsetpgrp, reporting errors. A no-op without job control. */
static void give_terminal_to(pid_t pgid)
{
    if (table.enabled && tcsetpgrp(STDIN_FILENO, pgid) < 0)
        report_errno("tcsetpgrp");
}

/* Wait until the shell is in the foreground: if it was started in the
 * background, reading the terminal would stop it anyway, so stop now
 * (SIGTTIN) and let whoever started us continue us in the foreground. */
static void wait_until_foreground(void)
{
    pid_t pgrp;
    while ((pgrp = getpgrp()) != tcgetpgrp(STDIN_FILENO))
        kill(-pgrp, SIGTTIN);
}

static bool take_terminal(void)
{
    table.original_fg_pgid = getpgrp();
    pid_t me = getpid();
    /* A session leader (e.g. started directly on a new terminal) already
     * leads its own group, and setpgid would fail with EPERM. */
    if (getpgrp() != me && setpgid(me, me) < 0) {
        report_errno("setpgid");
        return false;
    }
    table.shell_pgid = me;
    if (tcsetpgrp(STDIN_FILENO, me) < 0) {
        report_errno("tcsetpgrp");
        return false;
    }
    if (tcgetattr(STDIN_FILENO, &table.shell_tmodes) < 0) {
        report_errno("tcgetattr");
        return false;
    }
    return true;
}

bool jobs_init(bool interactive)
{
    if (!interactive)
        return true;
    wait_until_foreground();
    if (!signals_init_interactive())
        return false;
    table.enabled = take_terminal();
    return true;
}

void jobs_shutdown(void)
{
    if (table.enabled && table.original_fg_pgid != table.shell_pgid)
        give_terminal_to(table.original_fg_pgid);
    for (size_t i = 0; i < table.count; i++)
        job_free(table.items[i]);
    free(table.items);
    table.items = NULL;
    table.count = 0;
}

/* --------------------------------------------------- starting a job */

static void stdin_from_dev_null(void)
{
    int fd = open("/dev/null", O_RDONLY);
    if (fd < 0) {
        report_errno("/dev/null");
        return;
    }
    if (fd != STDIN_FILENO) {
        if (dup2(fd, STDIN_FILENO) < 0)
            report_errno("dup2");
        close(fd);
    }
}

void job_enter_child(pid_t pgid, bool background, bool first_stage)
{
    if (table.enabled) {
        /*
         * Both the child and the parent call setpgid. Whichever runs first
         * wins, and either way the group exists before anyone relies on it:
         * the parent before tcsetpgrp/kill(-pgid), the child before exec.
         */
        if (setpgid(0, pgid) < 0)
            report_errno("setpgid");
        if (!background)
            give_terminal_to(pgid ? pgid : getpid());
    }
    signals_restore_for_child();
    if (!table.enabled && background) {
        signals_ignore_interrupts();
        if (first_stage)
            stdin_from_dev_null();
    }
}

void jobs_enter_subshell(void)
{
    /* The parent's jobs aren't ours: forget them (without signalling). */
    for (size_t i = 0; i < table.count; i++)
        job_free(table.items[i]);
    free(table.items);
    table.items = NULL;
    table.count = 0;
    table.enabled = false;
}

void job_add_process(job *j, pid_t pid)
{
    if (j->pgid == 0)
        j->pgid = pid; /* the first process leads the group */
    /* EACCES: the child already exec'd (it set its group itself first).
     * ESRCH: it already exited. Neither is a problem. */
    if (table.enabled && setpgid(pid, j->pgid) < 0 && errno != EACCES && errno != ESRCH)
        report_errno("setpgid");

    j->procs = xrealloc(j->procs, (j->nprocs + 1) * sizeof *j->procs);
    j->procs[j->nprocs].pid = pid;
    j->procs[j->nprocs].state = PROC_RUNNING;
    j->procs[j->nprocs].wstatus = 0;
    j->nprocs++;
}

void job_start_background(job *j)
{
    table_add(j);
    if (table.enabled) {
        printf("[%d] %ld\n", j->id, (long)j->pgid);
        fflush(stdout);
    }
}

/* ------------------------------------------------------------ waiting */

/*
 * Block until every process of j has finished or stopped. Processes are
 * waited for by pid, so this works with or without job control and never
 * reaps another job's children. WUNTRACED makes waitpid also report a
 * child that was stopped (Ctrl-Z).
 */
static void wait_for_job(job *j)
{
    int flags = table.enabled ? WUNTRACED : 0;
    for (size_t i = 0; i < j->nprocs; i++) {
        process *p = &j->procs[i];
        while (p->state == PROC_RUNNING) {
            int wstatus;
            if (waitpid(p->pid, &wstatus, flags) < 0) {
                if (errno == EINTR)
                    continue;
                report_errno("waitpid");
                p->state = PROC_DONE;
                p->wstatus = 1 << 8; /* as if it exited with status 1 */
                break;
            }
            update_process(p, wstatus);
        }
    }
}

static int stop_signal(const job *j)
{
    for (size_t i = 0; i < j->nprocs; i++)
        if (j->procs[i].state == PROC_STOPPED)
            return WSTOPSIG(j->procs[i].wstatus);
    return SIGTSTP;
}

static bool killed_by_sigint(const job *j)
{
    for (size_t i = 0; i < j->nprocs; i++) {
        int ws = j->procs[i].wstatus;
        if (j->procs[i].state == PROC_DONE && WIFSIGNALED(ws) && WTERMSIG(ws) == SIGINT)
            return true;
    }
    return false;
}

static bool in_table(const job *j)
{
    for (size_t i = 0; i < table.count; i++)
        if (table.items[i] == j)
            return true;
    return false;
}

/*
 * The foreground part shared by new jobs and `fg`: the job has the
 * terminal and is running. Wait, take the terminal back, and deal with the
 * outcome.
 */
static int finish_foreground(job *j)
{
    wait_for_job(j);
    give_terminal_to(table.shell_pgid);

    if (state_of(j) == JOB_STOPPED) {
        /* Remember the job's terminal settings (an editor may have changed
         * them) and put back the shell's. */
        if (table.enabled) {
            j->has_tmodes = tcgetattr(STDIN_FILENO, &j->tmodes) == 0;
            if (tcsetattr(STDIN_FILENO, TCSADRAIN, &table.shell_tmodes) < 0)
                report_errno("tcsetattr");
        }
        if (in_table(j))
            touch(j);
        else
            table_add(j);
        fputc('\n', stdout); /* the terminal shows ^Z; start a new line */
        print_job(stdout, j);
        fflush(stdout);
        return 128 + stop_signal(j);
    }

    if (table.enabled && tcsetattr(STDIN_FILENO, TCSADRAIN, &table.shell_tmodes) < 0)
        report_errno("tcsetattr");
    /* With job control, Ctrl-C reached only the job, not the shell. Like
     * bash, treat a job killed by SIGINT as an interrupt of the shell too,
     * so the rest of the line is skipped. */
    if (table.enabled && killed_by_sigint(j))
        signals_set_interrupt();
    int status = status_from_wait(last_wstatus(j));
    if (in_table(j))
        table_remove(j);
    else
        job_free(j);
    return status;
}

int job_wait_foreground(job *j)
{
    give_terminal_to(j->pgid);
    return finish_foreground(j);
}

void jobs_reap(void)
{
    int flags = WNOHANG | (table.enabled ? WUNTRACED : 0);
    for (;;) {
        int wstatus;
        pid_t pid = waitpid(-1, &wstatus, flags);
        if (pid == 0)
            return; /* children exist, but none has changed state */
        if (pid < 0) {
            if (errno == EINTR)
                continue;
            if (errno != ECHILD)
                report_errno("waitpid");
            return;
        }
        process *p;
        job *j = find_by_pid(pid, &p);
        if (j == NULL)
            continue; /* not ours to track */
        bool was_running = state_of(j) == JOB_RUNNING;
        update_process(p, wstatus);
        if (was_running && state_of(j) == JOB_STOPPED) {
            /* e.g. a background job that tried to read the terminal and
             * got SIGTTIN: it becomes the current job, and is announced. */
            touch(j);
            j->stop_unreported = true;
        }
    }
}

void jobs_notify(void)
{
    for (size_t i = 0; i < table.count;) {
        job *j = table.items[i];
        if (j->stop_unreported && state_of(j) == JOB_STOPPED)
            print_job(stdout, j);
        j->stop_unreported = false;
        if (state_of(j) == JOB_DONE) {
            print_job(stdout, j);
            table_remove(j); /* shifts the rest down: don't advance i */
        } else {
            i++;
        }
    }
    fflush(stdout);
}

/* ---------------------------------------------------------- built-ins */

/*
 * Find the job named by spec: NULL, %%, %+ (current), %- (previous),
 * %n or n. Prints bash's error and returns NULL if there's no such job.
 */
static job *find_job(const char *spec, const char *who)
{
    job *j = NULL;
    if (spec == NULL || strcmp(spec, "%%") == 0 || strcmp(spec, "%+") == 0) {
        j = nth_most_recent(0);
        if (j == NULL)
            report_error("%s: current: no such job", who);
        return j;
    }
    if (strcmp(spec, "%-") == 0) {
        j = nth_most_recent(1);
    } else {
        const char *digits = spec[0] == '%' ? spec + 1 : spec;
        char *end;
        long id = strtol(digits, &end, 10);
        if (*digits != '\0' && *end == '\0') {
            for (size_t i = 0; i < table.count; i++)
                if (table.items[i]->id == id)
                    j = table.items[i];
        }
    }
    if (j == NULL)
        report_error("%s: %s: no such job", who, spec);
    return j;
}

/* Send SIGCONT to the whole process group, waking every stage. */
static bool continue_job(job *j, const char *who)
{
    if (state_of(j) == JOB_DONE) {
        report_error("%s: job has terminated", who);
        return false;
    }
    if (kill(-j->pgid, SIGCONT) < 0) {
        report_errno("kill");
        return false;
    }
    mark_running(j);
    return true;
}

int builtin_jobs(char **argv)
{
    (void)argv;
    jobs_reap();
    for (size_t i = 0; i < table.count; i++)
        print_job(stdout, table.items[i]);
    /* Finished jobs are reported once, here or before the next prompt. */
    for (size_t i = 0; i < table.count;) {
        if (state_of(table.items[i]) == JOB_DONE)
            table_remove(table.items[i]);
        else
            i++;
    }
    return 0;
}

int builtin_fg(char **argv)
{
    if (!table.enabled) {
        report_error("fg: no job control");
        return 1;
    }
    jobs_reap();
    job *j = find_job(argv[1], "fg");
    if (j == NULL)
        return 1;
    if (state_of(j) != JOB_DONE) {
        printf("%s\n", j->text);
        fflush(stdout);
    }

    give_terminal_to(j->pgid);
    if (j->has_tmodes && tcsetattr(STDIN_FILENO, TCSADRAIN, &j->tmodes) < 0)
        report_errno("tcsetattr");
    if (!continue_job(j, "fg")) {
        give_terminal_to(table.shell_pgid);
        return 1;
    }
    return finish_foreground(j);
}

int builtin_bg(char **argv)
{
    if (!table.enabled) {
        report_error("bg: no job control");
        return 1;
    }
    jobs_reap();
    job *j = find_job(argv[1], "bg");
    if (j == NULL)
        return 1;
    if (state_of(j) == JOB_RUNNING) {
        report_error("bg: job %d already in background", j->id);
        return 0;
    }
    if (!continue_job(j, "bg"))
        return 1;
    touch(j);
    printf("[%d]%c %s &\n", j->id, mark_of(j), j->text);
    return 0;
}
