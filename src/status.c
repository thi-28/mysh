#include "status.h"

#include <sys/wait.h>

int last_status = 0;
bool exit_requested = false;

int status_from_wait(int wstatus)
{
    if (WIFEXITED(wstatus))
        return WEXITSTATUS(wstatus);
    if (WIFSIGNALED(wstatus))
        return 128 + WTERMSIG(wstatus);
    return 1; /* stopped/continued are not final states; callers don't pass them */
}
