/*
 * util.h - error reporting, allocation and string helpers shared by every
 * module.
 *
 * All diagnostics go to stderr in the form "mysh: <context>: <detail>".
 */
#ifndef MYSH_UTIL_H
#define MYSH_UTIL_H

#include <stddef.h>

#if defined(__GNUC__) || defined(__clang__)
#define MYSH_PRINTF(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define MYSH_PRINTF(fmt_idx, arg_idx)
#endif

/* Print "mysh: <context>: <strerror(errno)>". errno is preserved. */
void report_errno(const char *context);

/* Print "mysh: " followed by a printf-style message and a newline. */
void report_error(const char *fmt, ...) MYSH_PRINTF(1, 2);

/*
 * Allocation wrappers. A shell can't do anything useful once malloc fails,
 * so these print "mysh: malloc: ..." and exit(2) instead of returning NULL.
 * That keeps every caller free of NULL checks for out-of-memory.
 */
void *xmalloc(size_t size);
void *xrealloc(void *ptr, size_t size);
char *xstrdup(const char *s);

/* A growable string. Initialise with STRBUF_INIT; data is always NUL-terminated. */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} strbuf;

#define STRBUF_INIT {NULL, 0, 0}

void sb_putc(strbuf *sb, char c);
void sb_puts(strbuf *sb, const char *s);
/* Hand the string to the caller (never NULL) and reset sb to empty. */
char *sb_take(strbuf *sb);
void sb_free(strbuf *sb);

#endif
