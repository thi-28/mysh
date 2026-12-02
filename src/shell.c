#include "shell.h"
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

static bool is_blank(const char *s)
{
    return s[strspn(s, " \t")] == '\0';
}

/* Stage 1 only: recognise a line that is exactly "exit" (spaces allowed). */
static bool is_exit_command(const char *s)
{
    s += strspn(s, " \t");
    if (strncmp(s, "exit", 4) != 0)
        return false;
    return is_blank(s + 4);
}

/*
 * Stage 2 placeholder: print the tokens, one per line. Words are shown in
 * [brackets] so empty words and spaces are visible. Replaced in stage 3.
 * Returns the line's status: 0, or 2 for a syntax error (like bash).
 */
static int process_line(const char *line)
{
    token_list tokens;
    tokenize_result r = tokenize(line, &tokens);
    if (r != TOKENIZE_OK) {
        report_error("%s", tokenize_strerror(r));
        return 2;
    }
    for (size_t i = 0; i < tokens.count; i++) {
        if (tokens.items[i].type == TOK_WORD)
            printf("[%s]\n", tokens.items[i].text);
        else
            printf("%s\n", token_type_str(tokens.items[i].type));
    }
    token_list_free(&tokens);
    return 0;
}

int shell_run(void)
{
    /* No prompt when reading a script or a pipe: it would pollute output. */
    bool interactive = isatty(STDIN_FILENO);
    char *line = NULL;
    size_t cap = 0;
    int status = 0;

    for (;;) {
        if (interactive)
            print_prompt();
        if (!read_line(&line, &cap)) {
            if (interactive)
                fputc('\n', stderr); /* leave the terminal on a fresh line after ^D */
            break;
        }
        if (is_blank(line))
            continue;
        if (is_exit_command(line))
            break;
        status = process_line(line);
    }

    free(line);
    return status;
}
