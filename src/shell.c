#include "shell.h"
#include "exec.h"
#include "jobs.h"
#include "parser.h"
#include "signals.h"
#include "status.h"
#include "tokenizer.h"
#include "util.h"

#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

/*
 * The prompt goes to stderr, like bash: stdout stays reserved for command
 * output, so `mysh > file` doesn't put prompts in the file.
 */
static void print_prompt(void)
{
    fputs(MYSH_PROMPT, stderr);
    fflush(stderr);
}

typedef enum {
    READ_LINE,        /* a line is in the buffer */
    READ_EOF,         /* end of input (Ctrl-D) or a read error */
    READ_INTERRUPTED, /* Ctrl-C while waiting for input */
} read_result;

/*
 * Read one line from stdin into *buf (grown by getline as needed).
 * Strips the trailing newline. In an interactive shell, first wait for
 * input in a way Ctrl-C can interrupt (the terminal then throws away the
 * half-typed line by itself).
 */
static read_result read_line(char **buf, size_t *cap)
{
    if (!signals_wait_for_input(STDIN_FILENO))
        return READ_INTERRUPTED;
    ssize_t n = getline(buf, cap, stdin);
    if (n < 0) {
        if (ferror(stdin))
            report_errno("read");
        return READ_EOF;
    }
    if (n > 0 && (*buf)[n - 1] == '\n')
        (*buf)[n - 1] = '\0';
    return READ_LINE;
}

/*
 * Tokenize, parse and run one line. Updates last_status.
 * Returns false when the shell should stop (the `exit` built-in ran).
 */
static bool process_line(const char *line)
{
    token_list tokens;
    tokenize_result tr = tokenize(line, &tokens);
    if (tr != TOKENIZE_OK) {
        report_error("%s", tokenize_strerror(tr));
        last_status = 2; /* bash uses 2 for syntax errors */
        return true;
    }

    command_list list;
    parse_error err;
    parse_result pr = parse(&tokens, &list, &err);
    token_list_free(&tokens);
    if (pr == PARSE_ERROR) {
        report_error("%s", err.message);
        last_status = 2;
        return true;
    }
    if (pr == PARSE_OK)
        exec_list(&list);
    command_list_free(&list);
    return !exit_requested;
}

int shell_run(void)
{
    /* No prompt when reading a script or a pipe: it would pollute output. */
    bool interactive = isatty(STDIN_FILENO);
    char *line = NULL;
    size_t cap = 0;

    /*
     * Read stdin unbuffered (one byte per read), like bash.
     *
     * Scripts: children share fd 0 and its file offset with the shell. With
     * a stdio buffer, the shell would have read ahead past lines it hasn't
     * run yet, so a child reading stdin (`cat` in a script) would miss them,
     * and a child that runs libc's exit cleanup would seek fd 0 back and make
     * the shell re-run lines. Unbuffered, the offset is always exactly at the
     * next line.
     *
     * Terminals: the shell waits for input with pselect on fd 0, which can't
     * see text already sitting in a stdio buffer.
     */
    if (setvbuf(stdin, NULL, _IONBF, 0) != 0)
        report_errno("setvbuf");
    if (!jobs_init(interactive))
        return 1;

    for (;;) {
        signals_clear_interrupt();
        /* Collect background jobs that changed state; tell the user about
         * finished ones just before the prompt, as bash does. */
        jobs_reap();
        if (interactive) {
            jobs_notify();
            print_prompt();
        }
        read_result r = read_line(&line, &cap);
        if (r == READ_EOF) {
            if (interactive)
                fputc('\n', stderr); /* leave the terminal on a fresh line after ^D */
            break;
        }
        if (r == READ_INTERRUPTED) {
            last_status = 128 + SIGINT; /* bash: ^C at the prompt sets $? to 130 */
            fputc('\n', stderr);       /* the prompt goes on the line after ^C */
            continue;
        }
        bool keep_going = process_line(line);
        if (signals_interrupted())
            fputc('\n', stderr); /* a command was killed by ^C: move past the ^C */
        if (!keep_going)
            break;
    }

    free(line);
    jobs_shutdown();
    return last_status;
}
