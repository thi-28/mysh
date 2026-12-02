/*
 * util.h - error reporting helpers shared by every module.
 *
 * All diagnostics go to stderr in the form "mysh: <context>: <detail>".
 */
#ifndef MYSH_UTIL_H
#define MYSH_UTIL_H

#if defined(__GNUC__) || defined(__clang__)
#define MYSH_PRINTF(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define MYSH_PRINTF(fmt_idx, arg_idx)
#endif

/* Print "mysh: <context>: <strerror(errno)>". errno is preserved. */
void report_errno(const char *context);

/* Print "mysh: " followed by a printf-style message and a newline. */
void report_error(const char *fmt, ...) MYSH_PRINTF(1, 2);

#endif
