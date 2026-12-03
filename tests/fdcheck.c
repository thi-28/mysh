/*
 * fdcheck - print the file descriptors open in this process, e.g. "0 1 2".
 *
 * The end-to-end tests run it through mysh: a shell that leaks a pipe end
 * or a saved copy of stdout into the programs it starts shows up as an
 * extra number. Works the same on Linux and macOS (no /proc needed).
 */
#include <fcntl.h>
#include <stdio.h>

#define MAX_FD_TO_CHECK 256

int main(void)
{
    const char *sep = "";
    for (int fd = 0; fd < MAX_FD_TO_CHECK; fd++) {
        if (fcntl(fd, F_GETFD) != -1) { /* -1 with EBADF: not open */
            printf("%s%d", sep, fd);
            sep = " ";
        }
    }
    printf("\n");
    return 0;
}
