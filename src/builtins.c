#include "builtins.h"
#include "jobs.h"
#include "status.h"
#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* POSIX defines environ but no header declares it. */
extern char **environ;

static size_t count_args(char **argv)
{
    size_t n = 0;
    while (argv[n] != NULL)
        n++;
    return n;
}

/* ------------------------------------------------------------- paths */

/* getcwd with a buffer that grows until the path fits. NULL on error. */
static char *physical_cwd(void)
{
    size_t size = 256;
    for (;;) {
        char *buf = xmalloc(size);
        if (getcwd(buf, size) != NULL)
            return buf;
        int err = errno;
        free(buf);
        if (err != ERANGE) {
            errno = err;
            return NULL;
        }
        size *= 2;
    }
}

/* True if a and b name the same file (same device and inode). */
static bool same_file(const char *a, const char *b)
{
    struct stat sa, sb;
    return stat(a, &sa) == 0 && stat(b, &sb) == 0 &&
           sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
}

/*
 * The logical cwd: $PWD if it is an absolute path to the current
 * directory (it may go through symlinks, e.g. /tmp on macOS), else getcwd.
 */
static char *logical_cwd(void)
{
    const char *pwd = getenv("PWD");
    if (pwd != NULL && pwd[0] == '/' && same_file(pwd, "."))
        return xstrdup(pwd);
    return physical_cwd();
}

/*
 * Resolve path against base lexically: join, then drop "." and empty
 * components and let ".." remove the previous component. This is what
 * `cd -L` (bash's default) does: /tmp/../etc is /etc even if /tmp is a
 * symlink.
 */
static char *normalize_path(const char *base, const char *path)
{
    strbuf joined = STRBUF_INIT;
    if (path[0] != '/') {
        sb_puts(&joined, base);
        sb_putc(&joined, '/');
    }
    sb_puts(&joined, path);

    /* Rewrite in place: out never runs ahead of the read position. */
    char *s = joined.data;
    char *save = NULL;
    size_t out = 0;
    for (char *comp = strtok_r(s, "/", &save); comp != NULL;
         comp = strtok_r(NULL, "/", &save)) {
        if (strcmp(comp, ".") == 0)
            continue;
        if (strcmp(comp, "..") == 0) {
            while (out > 0 && s[out - 1] != '/')
                out--;
            if (out > 0)
                out--; /* drop the '/' too */
            continue;
        }
        size_t len = strlen(comp);
        s[out++] = '/';
        memmove(s + out, comp, len);
        out += len;
    }
    if (out == 0)
        s[out++] = '/';
    s[out] = '\0';
    return sb_take(&joined);
}

/* --------------------------------------------------------------- cd */

/* Work out where `cd` should go. NULL (after printing an error) if it can't. */
static const char *cd_target(char **argv, int *print_dir)
{
    *print_dir = 0;
    if (argv[1] == NULL) {
        const char *home = getenv("HOME");
        if (home == NULL)
            report_error("cd: HOME not set");
        return home;
    }
    if (strcmp(argv[1], "-") == 0) {
        const char *old = getenv("OLDPWD");
        if (old == NULL)
            report_error("cd: OLDPWD not set");
        *print_dir = 1; /* `cd -` prints where it went */
        return old;
    }
    return argv[1];
}

static int builtin_cd(char **argv)
{
    if (count_args(argv) > 2) {
        report_error("cd: too many arguments");
        return 1;
    }
    int print_dir;
    const char *target = cd_target(argv, &print_dir);
    if (target == NULL)
        return 1;
    if (target[0] == '\0')
        return 0; /* cd "" does nothing, as in bash */

    char *old = logical_cwd();
    if (old == NULL) {
        report_errno("cd: getcwd");
        return 1;
    }
    char *dest = normalize_path(old, target);
    if (chdir(dest) != 0) {
        report_error("cd: %s: %s", target, strerror(errno));
        free(dest);
        free(old);
        return 1;
    }
    if (setenv("OLDPWD", old, 1) != 0 || setenv("PWD", dest, 1) != 0)
        report_errno("cd: setenv");
    if (print_dir)
        printf("%s\n", dest);
    free(dest);
    free(old);
    return 0;
}

/* -------------------------------------------------------------- pwd */

static int builtin_pwd(char **argv)
{
    (void)argv;
    char *cwd = logical_cwd();
    if (cwd == NULL) {
        report_errno("pwd");
        return 1;
    }
    printf("%s\n", cwd);
    free(cwd);
    return 0;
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

/* ---------------------------------------------------- export, unset */

static bool is_valid_name(const char *s, size_t len)
{
    if (len == 0 || !(isalpha((unsigned char)s[0]) || s[0] == '_'))
        return false;
    for (size_t i = 1; i < len; i++)
        if (!(isalnum((unsigned char)s[i]) || s[i] == '_'))
            return false;
    return true;
}

static int compare_strings(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* `export` with no arguments: list the environment, sorted. */
static void print_environment(void)
{
    size_t n = count_args(environ);
    char **sorted = xmalloc((n + 1) * sizeof *sorted);
    memcpy(sorted, environ, n * sizeof *sorted);
    qsort(sorted, n, sizeof *sorted, compare_strings);
    for (size_t i = 0; i < n; i++)
        printf("export %s\n", sorted[i]);
    free(sorted);
}

/* export NAME=value: set it. export NAME: nothing to do (no unexported vars). */
static int export_one(const char *arg)
{
    const char *eq = strchr(arg, '=');
    size_t name_len = eq ? (size_t)(eq - arg) : strlen(arg);
    if (!is_valid_name(arg, name_len)) {
        report_error("export: `%s': not a valid identifier", arg);
        return 1;
    }
    if (eq == NULL)
        return 0;

    char *name = xmalloc(name_len + 1);
    memcpy(name, arg, name_len);
    name[name_len] = '\0';
    int status = 0;
    if (setenv(name, eq + 1, 1) != 0) {
        report_errno("export");
        status = 1;
    }
    free(name);
    return status;
}

static int builtin_export(char **argv)
{
    if (argv[1] == NULL) {
        print_environment();
        return 0;
    }
    int status = 0;
    for (size_t i = 1; argv[i] != NULL; i++)
        if (export_one(argv[i]) != 0)
            status = 1;
    return status;
}

static int builtin_unset(char **argv)
{
    int status = 0;
    for (size_t i = 1; argv[i] != NULL; i++) {
        if (!is_valid_name(argv[i], strlen(argv[i]))) {
            report_error("unset: `%s': not a valid identifier", argv[i]);
            status = 1;
        } else if (unsetenv(argv[i]) != 0) {
            report_errno("unset");
            status = 1;
        }
    }
    return status;
}

/* ------------------------------------------------------------ table */

static const struct {
    const char *name;
    builtin_fn fn;
} builtins[] = {
    {"cd", builtin_cd},
    {"pwd", builtin_pwd},
    {"exit", builtin_exit},
    {"export", builtin_export},
    {"unset", builtin_unset},
    {"jobs", builtin_jobs},
    {"fg", builtin_fg},
    {"bg", builtin_bg},
};

builtin_fn builtin_lookup(const char *name)
{
    for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++)
        if (strcmp(builtins[i].name, name) == 0)
            return builtins[i].fn;
    return NULL;
}
