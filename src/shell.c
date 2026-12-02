#include "shell.h"
#include "exec.h"
#include "parser.h"
#include "status.h"
#include "tokenizer.h"
#include "util.h"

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

/*
 * Read one line from stdin into *buf (grown by getline as needed).
 * Strips the trailing newline. Returns false on EOF or a read error.
 */
static bool read_line(char **buf, size_t *cap)
{
    ssize_t n = getline(buf, cap, stdin);
    if (n < 0) {
        if (ferror(stdin))
            report_errno("read");
        return false;
    }
    if (n > 0 && (*buf)[n - 1] == '\n')
        (*buf)[n - 1] = '\0';
    return true;
}

/* Stage 3: `exit` is recognised by name; real built-ins arrive in stage 4. */
static bool is_exit(const command *cmd)
{
    return strcmp(cmd->argv[0], "exit") == 0;
}

/*
 * Tokenize, parse and run one line. Updates last_status.
 * Returns false when the shell should stop (the `exit` command).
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

    command cmd;
    parse_error err;
    parse_result pr = parse_command(&tokens, &cmd, &err);
    token_list_free(&tokens);
    if (pr == PARSE_ERROR) {
        report_error("%s", err.message);
        last_status = 2;
        return true;
    }
    if (pr == PARSE_EMPTY)
        return true;

    bool keep_going = !is_exit(&cmd);
    if (keep_going)
        last_status = exec_command(&cmd);
    command_free(&cmd);
    return keep_going;
}

int shell_run(void)
{
    /* No prompt when reading a script or a pipe: it would pollute output. */
    bool interactive = isatty(STDIN_FILENO);
    char *line = NULL;
    size_t cap = 0;

    /*
     * When reading a script, read it unbuffered (one byte per read), like
     * bash. Children share fd 0 and its file offset with the shell. With a
     * stdio buffer, the shell would have read ahead past lines it hasn't run
     * yet, so a child reading stdin (`cat` in a script) would miss them, and a
     * child that runs libc's exit cleanup would seek fd 0 back and make the
     * shell re-run lines. Unbuffered, the offset is always exactly at the next
     * line. A terminal already delivers one line per read, so it is left alone.
     */
    if (!interactive && setvbuf(stdin, NULL, _IONBF, 0) != 0)
        report_errno("setvbuf");

    for (;;) {
        if (interactive)
            print_prompt();
        if (!read_line(&line, &cap)) {
            if (interactive)
                fputc('\n', stderr); /* leave the terminal on a fresh line after ^D */
            break;
        }
        if (!process_line(line))
            break;
    }

    free(line);
    return last_status;
}
