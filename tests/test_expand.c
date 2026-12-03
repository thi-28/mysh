/*
 * Unit tests for $VAR / ${VAR} / $? / ~ expansion.
 *
 * Each test tokenizes a single word (so quoting is real, not hand-built),
 * expands it, and compares the result.
 */
#include "expand.h"
#include "status.h"
#include "test.h"
#include "tokenizer.h"
#include "util.h"

#include <stdlib.h>

/* Expand the first word of line. */
static char *expand(const char *line)
{
    token_list tokens;
    if (tokenize(line, &tokens) != TOKENIZE_OK || tokens.count == 0)
        return NULL;
    char *s = expand_word(&tokens.items[0].word);
    token_list_free(&tokens);
    return s;
}

#define CHECK_EXPANDS(line, want)  \
    do {                           \
        char *got = expand(line);  \
        CHECK_STR(got, want);      \
        free(got);                 \
    } while (0)

/* How many arguments a line expands to. */
static size_t count_args(const char *line)
{
    token_list tokens;
    if (tokenize(line, &tokens) != TOKENIZE_OK)
        return (size_t)-1;
    word *words = xmalloc((tokens.count + 1) * sizeof *words);
    for (size_t i = 0; i < tokens.count; i++)
        words[i] = tokens.items[i].word;
    size_t argc;
    char **argv = expand_words(words, tokens.count, &argc);
    argv_free(argv);
    free(words); /* the words themselves are owned by tokens */
    token_list_free(&tokens);
    return argc;
}

static void setup_env(void)
{
    setenv("NAME", "world", 1);
    setenv("HOME", "/home/me", 1);
    setenv("EMPTY", "", 1);
    unsetenv("UNSET_VAR");
    last_status = 3;
}

static void test_plain_word_unchanged(void) { CHECK_EXPANDS("hello", "hello"); }
static void test_simple_variable(void) { CHECK_EXPANDS("$NAME", "world"); }
static void test_braced_variable(void) { CHECK_EXPANDS("${NAME}s", "worlds"); }
static void test_variable_inside_word(void) { CHECK_EXPANDS("a$NAME.txt", "aworld.txt"); }
static void test_name_stops_at_non_name_char(void) { CHECK_EXPANDS("$NAME-x", "world-x"); }
static void test_unbraced_name_is_greedy(void) { CHECK_EXPANDS("$NAMEs", ""); }
static void test_unset_is_empty(void) { CHECK_EXPANDS("[$UNSET_VAR]", "[]"); }
static void test_status(void) { CHECK_EXPANDS("$?", "3"); }
static void test_braced_status(void) { CHECK_EXPANDS("x${?}y", "x3y"); }
static void test_status_inside_double_quotes(void) { CHECK_EXPANDS("\"s=$?\"", "s=3"); }
static void test_double_quotes_expand(void) { CHECK_EXPANDS("\"hi $NAME\"", "hi world"); }
static void test_single_quotes_do_not_expand(void) { CHECK_EXPANDS("'$NAME'", "$NAME"); }
static void test_backslash_dollar(void) { CHECK_EXPANDS("\\$NAME", "$NAME"); }
static void test_backslash_dollar_in_double_quotes(void) { CHECK_EXPANDS("\"\\$NAME\"", "$NAME"); }
static void test_lone_dollar(void) { CHECK_EXPANDS("$", "$"); }
static void test_dollar_digit_literal(void) { CHECK_EXPANDS("$1", "$1"); }
static void test_trailing_dollar(void) { CHECK_EXPANDS("cost$", "cost$"); }
static void test_bad_brace_literal(void) { CHECK_EXPANDS("${NAME", "${NAME"); }
static void test_quote_ends_name(void) { CHECK_EXPANDS("\"$NAME\"s", "worlds"); }
static void test_two_variables(void) { CHECK_EXPANDS("$NAME$NAME", "worldworld"); }

static void test_tilde_alone(void) { CHECK_EXPANDS("~", "/home/me"); }
static void test_tilde_slash(void) { CHECK_EXPANDS("~/src", "/home/me/src"); }
static void test_tilde_not_at_start(void) { CHECK_EXPANDS("a~", "a~"); }
static void test_tilde_user_not_supported(void) { CHECK_EXPANDS("~root", "~root"); }
static void test_quoted_tilde(void) { CHECK_EXPANDS("\"~\"", "~"); }
static void test_escaped_tilde(void) { CHECK_EXPANDS("\\~", "~"); }

static void test_unquoted_empty_is_dropped(void) { CHECK(count_args("echo $UNSET_VAR x") == 2); }
static void test_quoted_empty_is_kept(void) { CHECK(count_args("echo \"$UNSET_VAR\" x") == 3); }
static void test_empty_value_dropped(void) { CHECK(count_args("$EMPTY") == 0); }
static void test_literal_empty_kept(void) { CHECK(count_args("echo '' \"\"") == 3); }
static void test_no_word_splitting(void)
{
    setenv("SPACED", "a b", 1);
    CHECK(count_args("echo $SPACED") == 2); /* known gap: bash would give 3 */
}

int main(void)
{
    setup_env();
    RUN_TEST(test_plain_word_unchanged);
    RUN_TEST(test_simple_variable);
    RUN_TEST(test_braced_variable);
    RUN_TEST(test_variable_inside_word);
    RUN_TEST(test_name_stops_at_non_name_char);
    RUN_TEST(test_unbraced_name_is_greedy);
    RUN_TEST(test_unset_is_empty);
    RUN_TEST(test_status);
    RUN_TEST(test_braced_status);
    RUN_TEST(test_status_inside_double_quotes);
    RUN_TEST(test_double_quotes_expand);
    RUN_TEST(test_single_quotes_do_not_expand);
    RUN_TEST(test_backslash_dollar);
    RUN_TEST(test_backslash_dollar_in_double_quotes);
    RUN_TEST(test_lone_dollar);
    RUN_TEST(test_dollar_digit_literal);
    RUN_TEST(test_trailing_dollar);
    RUN_TEST(test_bad_brace_literal);
    RUN_TEST(test_quote_ends_name);
    RUN_TEST(test_two_variables);
    RUN_TEST(test_tilde_alone);
    RUN_TEST(test_tilde_slash);
    RUN_TEST(test_tilde_not_at_start);
    RUN_TEST(test_tilde_user_not_supported);
    RUN_TEST(test_quoted_tilde);
    RUN_TEST(test_escaped_tilde);
    RUN_TEST(test_unquoted_empty_is_dropped);
    RUN_TEST(test_quoted_empty_is_kept);
    RUN_TEST(test_empty_value_dropped);
    RUN_TEST(test_literal_empty_kept);
    RUN_TEST(test_no_word_splitting);
    return test_summary("expand");
}
