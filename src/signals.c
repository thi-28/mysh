#include "signals.h"
#include "util.h"

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <string.h>
#include <sys/select.h>

/*
 * Set by the SIGINT handler, read by the main loop.
 *
 * This has to be a global: a signal handler receives no pointer to our
 * data, and the only object C guarantees a handler can safely write is a
 * `volatile sig_atomic_t` with static storage. Everything else about
 * signals is handled outside the handler.
 */
static volatile sig_atomic_t interrupted = 0;

/*
 * What the shell inherited (dispositions and mask), restored in every
 * child, and the mask used while waiting for input. Written once at
 * startup; they describe the process as a whole, like the job table.
 */
static const int shell_signals[] = {SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU};
#define NSHELL_SIGNALS (sizeof shell_signals / sizeof shell_signals[0])
static struct sigaction saved_actions[NSHELL_SIGNALS]; /* same order */
static sigset_t saved_mask; /* the mask the shell started with */
static sigset_t wait_mask;  /* saved_mask without SIGINT: used inside pselect */
static bool installed = false;

static void on_sigint(int sig)
{
    (void)sig;
    interrupted = 1;
}

static bool set_action(int sig, void (*handler)(int), struct sigaction *old)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* pselect must return EINTR, not be restarted */
    if (sigaction(sig, &sa, old) < 0) {
        report_errno("sigaction");
        return false;
    }
    return true;
}

static bool block_sigint(void)
{
    sigset_t block;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    if (sigprocmask(SIG_BLOCK, &block, &saved_mask) < 0) {
        report_errno("sigprocmask");
        return false;
    }
    wait_mask = saved_mask;
    sigdelset(&wait_mask, SIGINT);
    return true;
}

bool signals_init_interactive(void)
{
    if (!block_sigint())
        return false;
    /*
     * SIGINT: caught. SIGQUIT: ignored. SIGTSTP (Ctrl-Z): ignored, or the
     * shell itself would stop. SIGTTIN/SIGTTOU: sent to a process that reads
     * from / changes the terminal while it isn't the foreground group; the
     * shell does that on purpose with tcsetpgrp, so it must ignore them.
     */
    for (size_t i = 0; i < NSHELL_SIGNALS; i++) {
        int sig = shell_signals[i];
        if (!set_action(sig, sig == SIGINT ? on_sigint : SIG_IGN, &saved_actions[i]))
            return false;
    }
    installed = true;
    return true;
}

void signals_restore_for_child(void)
{
    if (!installed)
        return;
    /*
     * A caught signal would be reset to the default by exec anyway, but an
     * ignored one (SIGQUIT, SIGTSTP, ...) stays ignored across exec, and
     * built-ins in a pipeline never exec at all. So restore them all
     * explicitly, and only then unblock SIGINT: a Ctrl-C that arrived since
     * fork is delivered now, with the original disposition, instead of
     * hitting our handler.
     */
    for (size_t i = 0; i < NSHELL_SIGNALS; i++)
        if (sigaction(shell_signals[i], &saved_actions[i], NULL) < 0)
            report_errno("sigaction");
    if (sigprocmask(SIG_SETMASK, &saved_mask, NULL) < 0)
        report_errno("sigprocmask");
}

bool signals_wait_for_input(int fd)
{
    if (!installed)
        return true;
    for (;;) {
        if (interrupted)
            return false;
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(fd, &readable);
        /*
         * pselect installs wait_mask (SIGINT unblocked) and starts waiting
         * as one atomic step, then puts the old mask back. A Ctrl-C that came
         * before this call is pending, so it is delivered the moment the
         * mask changes, and pselect returns EINTR. There's no window where
         * the signal can slip in unnoticed.
         */
        int n = pselect(fd + 1, &readable, NULL, NULL, NULL, &wait_mask);
        if (n > 0)
            return true;
        if (n < 0 && errno != EINTR) {
            report_errno("pselect");
            return true; /* let the read itself report what's wrong */
        }
    }
}

bool signals_interrupted(void)
{
    if (installed && !interrupted) {
        /* Briefly unblock SIGINT: POSIX guarantees a pending signal is
         * delivered (running on_sigint) before sigprocmask returns. */
        sigset_t blocked;
        if (sigprocmask(SIG_SETMASK, &wait_mask, &blocked) < 0)
            report_errno("sigprocmask");
        else if (sigprocmask(SIG_SETMASK, &blocked, NULL) < 0)
            report_errno("sigprocmask");
    }
    return interrupted != 0;
}

void signals_clear_interrupt(void)
{
    interrupted = 0;
}

void signals_set_interrupt(void)
{
    interrupted = 1;
}

void signals_ignore_interrupts(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_IGN;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) < 0 || sigaction(SIGQUIT, &sa, NULL) < 0)
        report_errno("sigaction");
}
