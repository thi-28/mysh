#include "builtins.h"
#include "status.h"
#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t count_args(char **argv)
{
    size_t n = 0;
    while (argv[n] != NULL)
        n++;
    return n;
}

/* ------------------------------------------------------------- exit */

/* Parse a whole string as a decimal integer (optional sign). */
static bool parse_int(const char *s, long *out)
{
    if (*s == '\0')
        return false;
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || *end != '\0' || isspace((unsigned char)*s))
        return false;
    *out = v;
    return true;
}

static int builtin_exit(char **argv)
{
    size_t argc = count_args(argv);
    if (argc > 2) {
        report_error("exit: too many arguments");
        return 1; /* bash does not exit in this case */
    }
    int status = last_status;
    if (argc == 2) {
        long n;
        if (parse_int(argv[1], &n)) {
            status = (int)(n & 0xff); /* exit statuses are 8 bits */
        } else {
            report_error("exit: %s: numeric argument required", argv[1]);
            status = 2;
        }
    }
    exit_requested = true;
    return status;
}

/* ------------------------------------------------------------ table */

static const struct {
    const char *name;
    builtin_fn fn;
} builtins[] = {
    {"exit", builtin_exit},
};

builtin_fn builtin_lookup(const char *name)
{
    for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++)
        if (strcmp(builtins[i].name, name) == 0)
            return builtins[i].fn;
    return NULL;
}
