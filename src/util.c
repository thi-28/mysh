#include "util.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void report_errno(const char *context)
{
    int saved = errno;
    fprintf(stderr, "mysh: %s: %s\n", context, strerror(saved));
    errno = saved;
}

void report_error(const char *fmt, ...)
{
    va_list ap;
    fputs("mysh: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
