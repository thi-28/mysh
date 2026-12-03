#include "expand.h"
#include "status.h"
#include "util.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_name_start(char c)
{
    return c == '_' || isalpha((unsigned char)c);
}

static bool is_name_char(char c)
{
    return c == '_' || isalnum((unsigned char)c);
}

/* Append the value of the variable whose name is text[start, end). */
static void append_variable(strbuf *out, const char *text, size_t start, size_t end)
{
    char *name = xmalloc(end - start + 1);
    memcpy(name, text + start, end - start);
    name[end - start] = '\0';
    const char *value = getenv(name);
    if (value)
        sb_puts(out, value);
    free(name);
}

static void append_status(strbuf *out)
{
    char buf[16];
    snprintf(buf, sizeof buf, "%d", last_status);
    sb_puts(out, buf);
}

/*
 * w->text[i] is an expandable '$'. Append its expansion to out and return
 * how many characters it used. The name must be quoted the same way as the
 * '$' itself, so "$X"Y reads the variable X, not XY.
 */
static size_t expand_dollar(const word *w, size_t i, strbuf *out)
{
    const char *t = w->text;
    const char *q = w->quote;
    char how = q[i];
#define SAME(k) (t[k] != '\0' && q[k] == how)

    if (SAME(i + 1) && t[i + 1] == '?') {
        append_status(out);
        return 2;
    }
    if (SAME(i + 1) && t[i + 1] == '{') {
        size_t j = i + 2;
        if (SAME(j) && t[j] == '?' && SAME(j + 1) && t[j + 1] == '}') {
            append_status(out);
            return 4; /* ${?} */
        }
        if (SAME(j) && is_name_start(t[j])) {
            while (SAME(j) && is_name_char(t[j]))
                j++;
            if (SAME(j) && t[j] == '}') {
                append_variable(out, t, i + 2, j);
                return j + 1 - i;
            }
        }
        sb_putc(out, '$'); /* not a valid ${NAME}: keep it literally */
        return 1;
    }
    if (SAME(i + 1) && is_name_start(t[i + 1])) {
        size_t j = i + 1;
        while (SAME(j) && is_name_char(t[j]))
            j++;
        append_variable(out, t, i + 1, j);
        return j - i;
    }
#undef SAME
    sb_putc(out, '$'); /* "$", "$1", "a$" ... stay as written */
    return 1;
}

/* ~ or ~/... at the start of a word, unquoted. Returns chars consumed (0 or 1). */
static size_t expand_tilde(const word *w, strbuf *out)
{
    const char *t = w->text;
    const char *q = w->quote;
    if (t[0] != '~' || q[0] != Q_NONE || (t[1] != '\0' && t[1] != '/'))
        return 0;
    const char *home = getenv("HOME");
    if (home == NULL)
        return 0; /* bash leaves ~ alone when HOME is unset */
    sb_puts(out, home);
    return 1;
}

char *expand_word(const word *w)
{
    strbuf out = STRBUF_INIT;
    size_t i = expand_tilde(w, &out);
    while (w->text[i] != '\0') {
        if (w->text[i] == '$' && w->quote[i] != Q_LITERAL)
            i += expand_dollar(w, i, &out);
        else
            sb_putc(&out, w->text[i++]);
    }
    return sb_take(&out);
}

char **expand_words(const word *words, size_t nwords, size_t *argc)
{
    char **argv = xmalloc((nwords + 1) * sizeof *argv);
    size_t n = 0;
    for (size_t i = 0; i < nwords; i++) {
        char *s = expand_word(&words[i]);
        if (s[0] == '\0' && !words[i].quoted) {
            free(s); /* unquoted word that expanded to nothing */
            continue;
        }
        argv[n++] = s;
    }
    argv[n] = NULL;
    if (argc)
        *argc = n;
    return argv;
}

void argv_free(char **argv)
{
    if (argv == NULL)
        return;
    for (size_t i = 0; argv[i] != NULL; i++)
        free(argv[i]);
    free(argv);
}
