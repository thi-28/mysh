/*
 * sigdfl: run a command with SIGPIPE set back to its default action.
 *
 *     sigdfl CMD [ARG...]
 *
 * Some environments start processes with SIGPIPE ignored (GitHub's Ubuntu
 * runners do, and so does Python). An ignored signal is inherited through
 * fork and exec, and a shell may not un-ignore a signal that was ignored
 * when it started (POSIX), so mysh, bash and the test script all pass it on.
 * Then `yes | head -1` no longer ends quietly: yes gets EPIPE and prints
 * "Broken pipe". The tests expect a normal environment, so they run through
 * this.
 */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: sigdfl CMD [ARG...]\n");
        return 2;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGPIPE, &sa, NULL) < 0) {
        perror("sigdfl: sigaction");
        return 1;
    }
    execvp(argv[1], argv + 1);
    perror(argv[1]);
    return 127;
}
