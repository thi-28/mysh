/*
 * Unit tests for the tokenizer.
 *
 * Each test renders the token list as a string so expectations stay
 * readable: words appear in [brackets], operators appear bare, and tokens
 * are separated by one space. "ls|wc" renders as "[ls] | [wc]".
 */
#include "test.h"
#include "tokenizer.h"
#include "util.h"

#include <stdlib.h>

/* Render the tokens of line, or "error: <message>" if tokenizing fails. */
static char *render(const char *line)
{
    token_list tokens;
    tokenize_result r = tokenize(line, &tokens);
    strbuf sb = STRBUF_INIT;

    if (r != TOKENIZE_OK) {
        sb_puts(&sb, "error: ");
        sb_puts(&sb, tokenize_strerror(r));
        token_list_free(&tokens); /* must be safe after an error */
        return sb_take(&sb);
    }
    for (size_t i = 0; i < tokens.count; i++) {
        if (i > 0)
            sb_putc(&sb, ' ');
        if (tokens.items[i].type == TOK_WORD) {
            sb_putc(&sb, '[');
            sb_puts(&sb, tokens.items[i].word.text);
            sb_putc(&sb, ']');
        } else {
            sb_puts(&sb, token_type_str(tokens.items[i].type));
        }
    }
    token_list_free(&tokens);
    return sb_take(&sb);
}

#define CHECK_TOKENS(line, want)   \
    do {                           \
        char *got = render(line);  \
        CHECK_STR(got, want);      \
        free(got);                 \
    } while (0)

/* ------------------------------------------------------------ whitespace */

static void test_empty_input(void) { CHECK_TOKENS("", ""); }
static void test_only_spaces(void) { CHECK_TOKENS("     ", ""); }
static void test_tabs_and_newline(void) { CHECK_TOKENS(" \t \n\t", ""); }
static void test_single_word(void) { CHECK_TOKENS("ls", "[ls]"); }
static void test_words_with_extra_spaces(void)
{
    CHECK_TOKENS("  ls   -l\t/tmp  ", "[ls] [-l] [/tmp]");
}

/* --------------------------------------------------------- single quotes */

static void test_single_quotes_keep_spaces(void) { CHECK_TOKENS("echo 'a  b'", "[echo] [a  b]"); }
static void test_single_quotes_keep_backslash(void) { CHECK_TOKENS("'a\\nb'", "[a\\nb]"); }
static void test_single_quotes_keep_double_quote(void) { CHECK_TOKENS("'say \"hi\"'", "[say \"hi\"]"); }
static void test_single_quotes_keep_operators(void) { CHECK_TOKENS("'a|b>c;d&'", "[a|b>c;d&]"); }
static void test_empty_single_quotes(void) { CHECK_TOKENS("''", "[]"); }

/* --------------------------------------------------------- double quotes */

static void test_double_quotes_keep_spaces(void) { CHECK_TOKENS("\"a  b\"", "[a  b]"); }
static void test_double_quote_escaped_quote(void) { CHECK_TOKENS("\"a\\\"b\"", "[a\"b]"); }
static void test_double_quote_escaped_backslash(void) { CHECK_TOKENS("\"a\\\\b\"", "[a\\b]"); }
static void test_double_quote_other_backslash_kept(void) { CHECK_TOKENS("\"a\\nb\"", "[a\\nb]"); }
static void test_double_quotes_keep_single_quote(void) { CHECK_TOKENS("\"it's\"", "[it's]"); }
static void test_empty_double_quotes(void) { CHECK_TOKENS("echo \"\" x", "[echo] [] [x]"); }

/* ------------------------------------------------- joining and escaping */

static void test_adjacent_quotes_join(void) { CHECK_TOKENS("\"a\"'b'c", "[abc]"); }
static void test_quote_inside_word(void) { CHECK_TOKENS("pre\"mid\"post", "[premidpost]"); }
static void test_backslash_space(void) { CHECK_TOKENS("a\\ b c", "[a b] [c]"); }
static void test_backslash_operator(void) { CHECK_TOKENS("a\\|b \\;", "[a|b] [;]"); }
static void test_backslash_quote(void) { CHECK_TOKENS("\\'x\\\"", "['x\"]"); }
static void test_trailing_backslash_kept(void) { CHECK_TOKENS("abc\\", "[abc\\]"); }
static void test_quoted_operator_is_word(void) { CHECK_TOKENS("echo \"|\" '&&'", "[echo] [|] [&&]"); }

/* ------------------------------------------------------------ operators */

static void test_pipe_without_spaces(void) { CHECK_TOKENS("ls|wc", "[ls] | [wc]"); }
static void test_all_operators_spaced(void)
{
    CHECK_TOKENS("| < > >> 2> & ; && ||", "| < > >> 2> & ; && ||");
}
static void test_and_vs_amp(void) { CHECK_TOKENS("a&&b&c", "[a] && [b] & [c]"); }
static void test_triple_amp(void) { CHECK_TOKENS("a&&&b", "[a] && & [b]"); }
static void test_or_vs_pipe(void) { CHECK_TOKENS("a||b|c", "[a] || [b] | [c]"); }
static void test_append_vs_great(void) { CHECK_TOKENS("a>>b>c", "[a] >> [b] > [c]"); }
static void test_redirect_without_space(void) { CHECK_TOKENS("sort<in>out", "[sort] < [in] > [out]"); }
static void test_double_semicolon(void) { CHECK_TOKENS("a;;b", "[a] ; ; [b]"); }

/* ------------------------------------------------------------------ 2> */

static void test_stderr_redirect(void) { CHECK_TOKENS("ls 2>err", "[ls] 2> [err]"); }
static void test_two_inside_word_is_not_operator(void) { CHECK_TOKENS("a2>f", "[a2] > [f]"); }
static void test_two_alone_is_word(void) { CHECK_TOKENS("echo 2 > f", "[echo] [2] > [f]"); }
static void test_quoted_two_is_not_fd(void) { CHECK_TOKENS("\"2\">f", "[2] > [f]"); }
static void test_number_starting_with_two(void) { CHECK_TOKENS("echo 22>f", "[echo] [22] > [f]"); }

/* --------------------------------------------------------------- errors */

static void test_unterminated_single(void)
{
    CHECK_TOKENS("echo 'abc", "error: syntax error: unterminated single quote");
}
static void test_unterminated_double(void)
{
    CHECK_TOKENS("echo \"abc", "error: syntax error: unterminated double quote");
}
static void test_unterminated_after_tokens(void)
{
    /* earlier tokens must be freed, not leaked, when a later one fails */
    CHECK_TOKENS("a b | c \"d", "error: syntax error: unterminated double quote");
}
static void test_escaped_quote_does_not_open(void) { CHECK_TOKENS("it\\'s", "[it's]"); }
static void test_escaped_quote_at_end_of_dquote(void)
{
    CHECK_TOKENS("\"abc\\\"", "error: syntax error: unterminated double quote");
}

/* ---------------------------------------------------------- quote marks */

/* The quote mark string of the first word of line. */
static char *marks(const char *line)
{
    token_list t;
    if (tokenize(line, &t) != TOKENIZE_OK || t.count == 0)
        return NULL;
    char *m = xstrdup(t.items[0].word.quote);
    token_list_free(&t);
    return m;
}

#define CHECK_MARKS(line, want)  \
    do {                         \
        char *got = marks(line); \
        CHECK_STR(got, want);    \
        free(got);               \
    } while (0)

static void test_marks_unquoted(void) { CHECK_MARKS("ab", "--"); }
static void test_marks_mixed(void) { CHECK_MARKS("a'b'\"c\"\\d", "-'\"'"); }
static void test_marks_escaped_dollar_in_dquotes(void) { CHECK_MARKS("\"\\$x\"", "'\""); }
static void test_marks_kept_backslash_in_dquotes(void) { CHECK_MARKS("\"\\n\"", "\"\""); }

static void test_quoted_flag(void)
{
    token_list t;
    CHECK(tokenize("plain 'q' \"\" a\\b", &t) == TOKENIZE_OK);
    CHECK(!t.items[0].word.quoted);
    CHECK(t.items[1].word.quoted);
    CHECK(t.items[2].word.quoted); /* "" is an empty but real word */
    CHECK(t.items[3].word.quoted);
    token_list_free(&t);
}

/* -------------------------------------------------------------- helpers */

static void test_token_type_str(void)
{
    CHECK_STR(token_type_str(TOK_WORD), "word");
    CHECK_STR(token_type_str(TOK_ERRGREAT), "2>");
    CHECK_STR(token_type_str(TOK_OR_IF), "||");
}

static void test_operator_text_is_null(void)
{
    token_list t;
    CHECK(tokenize("a | b", &t) == TOKENIZE_OK);
    CHECK(t.count == 3);
    CHECK(t.items[1].type == TOK_PIPE);
    CHECK(t.items[1].word.text == NULL);
    token_list_free(&t);
    CHECK(t.count == 0 && t.items == NULL);
}

static void test_source_offsets(void)
{
    token_list t;
    const char *line = "  echo 'a b'|wc  &";
    CHECK(tokenize(line, &t) == TOKENIZE_OK);
    CHECK(t.count == 5);
    CHECK_STR(t.source, line);
    CHECK(t.items[0].start == 2 && t.items[0].end == 6);  /* echo */
    CHECK(t.items[1].start == 7 && t.items[1].end == 12); /* 'a b' with quotes */
    CHECK(t.items[2].start == 12 && t.items[2].end == 13); /* | */
    CHECK(t.items[3].start == 13 && t.items[3].end == 15); /* wc */
    CHECK(t.items[4].start == 17 && t.items[4].end == 18); /* & */
    token_list_free(&t);
    CHECK(t.source == NULL);
}

int main(void)
{
    RUN_TEST(test_empty_input);
    RUN_TEST(test_only_spaces);
    RUN_TEST(test_tabs_and_newline);
    RUN_TEST(test_single_word);
    RUN_TEST(test_words_with_extra_spaces);
    RUN_TEST(test_single_quotes_keep_spaces);
    RUN_TEST(test_single_quotes_keep_backslash);
    RUN_TEST(test_single_quotes_keep_double_quote);
    RUN_TEST(test_single_quotes_keep_operators);
    RUN_TEST(test_empty_single_quotes);
    RUN_TEST(test_double_quotes_keep_spaces);
    RUN_TEST(test_double_quote_escaped_quote);
    RUN_TEST(test_double_quote_escaped_backslash);
    RUN_TEST(test_double_quote_other_backslash_kept);
    RUN_TEST(test_double_quotes_keep_single_quote);
    RUN_TEST(test_empty_double_quotes);
    RUN_TEST(test_adjacent_quotes_join);
    RUN_TEST(test_quote_inside_word);
    RUN_TEST(test_backslash_space);
    RUN_TEST(test_backslash_operator);
    RUN_TEST(test_backslash_quote);
    RUN_TEST(test_trailing_backslash_kept);
    RUN_TEST(test_quoted_operator_is_word);
    RUN_TEST(test_pipe_without_spaces);
    RUN_TEST(test_all_operators_spaced);
    RUN_TEST(test_and_vs_amp);
    RUN_TEST(test_triple_amp);
    RUN_TEST(test_or_vs_pipe);
    RUN_TEST(test_append_vs_great);
    RUN_TEST(test_redirect_without_space);
    RUN_TEST(test_double_semicolon);
    RUN_TEST(test_stderr_redirect);
    RUN_TEST(test_two_inside_word_is_not_operator);
    RUN_TEST(test_two_alone_is_word);
    RUN_TEST(test_quoted_two_is_not_fd);
    RUN_TEST(test_number_starting_with_two);
    RUN_TEST(test_unterminated_single);
    RUN_TEST(test_unterminated_double);
    RUN_TEST(test_unterminated_after_tokens);
    RUN_TEST(test_escaped_quote_does_not_open);
    RUN_TEST(test_escaped_quote_at_end_of_dquote);
    RUN_TEST(test_marks_unquoted);
    RUN_TEST(test_marks_mixed);
    RUN_TEST(test_marks_escaped_dollar_in_dquotes);
    RUN_TEST(test_marks_kept_backslash_in_dquotes);
    RUN_TEST(test_quoted_flag);
    RUN_TEST(test_token_type_str);
    RUN_TEST(test_operator_text_is_null);
    RUN_TEST(test_source_offsets);
    return test_summary("tokenizer");
}
