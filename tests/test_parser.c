/*
 * Unit tests for the parser.
 */
#include "parser.h"
#include "test.h"
#include "tokenizer.h"

/* Tokenize and parse line; the caller must command_list_free on PARSE_OK. */
static parse_result parse_line(const char *line, command_list *list, parse_error *err)
{
    token_list tokens;
    if (tokenize(line, &tokens) != TOKENIZE_OK)
        return PARSE_ERROR;
    parse_result r = parse(&tokens, list, err);
    token_list_free(&tokens);
    return r;
}

/* The only command of the i-th and_or (no pipes, && or || in these tests). */
#define CMD(list, i) ((list).items[i].pipelines[0].cmds[0])

/* Parse a line that must fail and check the error message. */
#define CHECK_PARSE_ERROR(line, want)                          \
    do {                                                       \
        command_list l_;                                       \
        parse_error e_;                                        \
        CHECK(parse_line(line, &l_, &e_) == PARSE_ERROR);      \
        CHECK_STR(e_.message, want);                           \
        CHECK(l_.items == NULL && l_.count == 0);     \
    } while (0)

static void test_empty_line(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("   ", &list, &err) == PARSE_EMPTY);
    CHECK(list.items == NULL && list.count == 0);
}

static void test_simple_command(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("ls -l /tmp", &list, &err) == PARSE_OK);
    CHECK(list.count == 1);
    CHECK(CMD(list, 0).nwords == 3);
    CHECK_STR(CMD(list, 0).words[0].text, "ls");
    CHECK_STR(CMD(list, 0).words[2].text, "/tmp");
    command_list_free(&list);
    CHECK(list.items == NULL && list.count == 0);
}

static void test_words_keep_quote_marks(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("echo '$X' \"$Y\"", &list, &err) == PARSE_OK);
    CHECK_STR(CMD(list, 0).words[1].quote, "''");
    CHECK_STR(CMD(list, 0).words[2].quote, "\"\"");
    CHECK(CMD(list, 0).words[1].quoted);
    CHECK(!CMD(list, 0).words[0].quoted);
    command_list_free(&list);
}

static void test_semicolon_list(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("cd /tmp; pwd;ls -a", &list, &err) == PARSE_OK);
    CHECK(list.count == 3);
    CHECK_STR(CMD(list, 0).words[1].text, "/tmp");
    CHECK_STR(CMD(list, 1).words[0].text, "pwd");
    CHECK(CMD(list, 2).nwords == 2);
    command_list_free(&list);
}

static void test_trailing_semicolon(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("true ;", &list, &err) == PARSE_OK);
    CHECK(list.count == 1);
    command_list_free(&list);
}

static void test_leading_semicolon(void)
{
    CHECK_PARSE_ERROR("; ls", "syntax error near unexpected token `;'");
}

static void test_double_semicolon(void)
{
    CHECK_PARSE_ERROR("ls;; pwd", "syntax error near unexpected token `;'");
}

static void test_only_semicolon(void)
{
    CHECK_PARSE_ERROR(";", "syntax error near unexpected token `;'");
}

static void test_redirects(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("sort < in > out", &list, &err) == PARSE_OK);
    const command *c = &CMD(list, 0);
    CHECK(c->nwords == 1);
    CHECK(c->nredirs == 2);
    CHECK(c->redirs[0].kind == REDIR_IN);
    CHECK_STR(c->redirs[0].target.text, "in");
    CHECK(c->redirs[1].kind == REDIR_OUT);
    CHECK_STR(c->redirs[1].target.text, "out");
    command_list_free(&list);
}

static void test_redirect_kinds(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("cmd 2> e >> l", &list, &err) == PARSE_OK);
    CHECK(CMD(list, 0).redirs[0].kind == REDIR_ERR);
    CHECK(CMD(list, 0).redirs[1].kind == REDIR_APPEND);
    command_list_free(&list);
}

static void test_words_around_redirects(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("echo a > f b", &list, &err) == PARSE_OK);
    CHECK(CMD(list, 0).nwords == 3);
    CHECK_STR(CMD(list, 0).words[2].text, "b");
    CHECK(CMD(list, 0).nredirs == 1);
    command_list_free(&list);
}

static void test_redirect_only(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("> f", &list, &err) == PARSE_OK);
    CHECK(CMD(list, 0).nwords == 0 && CMD(list, 0).nredirs == 1);
    command_list_free(&list);
}

static void test_redirect_without_target(void)
{
    CHECK_PARSE_ERROR("echo >", "syntax error near unexpected token `newline'");
    CHECK_PARSE_ERROR("echo > ; ls", "syntax error near unexpected token `;'");
    CHECK_PARSE_ERROR("cat < > f", "syntax error near unexpected token `>'");
}

static void test_pipeline(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("cat f | grep x | wc -l", &list, &err) == PARSE_OK);
    CHECK(list.count == 1);
    const pipeline *pl = &list.items[0].pipelines[0];
    CHECK(pl->ncmds == 3);
    CHECK_STR(pl->cmds[0].words[0].text, "cat");
    CHECK_STR(pl->cmds[1].words[1].text, "x");
    CHECK(pl->cmds[2].nwords == 2);
    command_list_free(&list);
}

static void test_pipeline_without_spaces(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("echo a|tr a b", &list, &err) == PARSE_OK);
    CHECK(list.items[0].pipelines[0].ncmds == 2);
    CHECK(list.items[0].pipelines[0].cmds[0].nwords == 2);
    command_list_free(&list);
}

static void test_pipelines_in_a_list(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("a | b; c; d | e | f", &list, &err) == PARSE_OK);
    CHECK(list.count == 3);
    CHECK(list.items[0].pipelines[0].ncmds == 2);
    CHECK(list.items[1].pipelines[0].ncmds == 1);
    CHECK(list.items[2].pipelines[0].ncmds == 3);
    CHECK_STR(list.items[2].pipelines[0].cmds[2].words[0].text, "f");
    command_list_free(&list);
}

static void test_redirects_inside_pipeline(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("sort < in | uniq > out", &list, &err) == PARSE_OK);
    const pipeline *pl = &list.items[0].pipelines[0];
    CHECK(pl->ncmds == 2);
    CHECK(pl->cmds[0].nredirs == 1 && pl->cmds[0].redirs[0].kind == REDIR_IN);
    CHECK(pl->cmds[1].nredirs == 1 && pl->cmds[1].redirs[0].kind == REDIR_OUT);
    CHECK_STR(pl->cmds[1].redirs[0].target.text, "out");
    command_list_free(&list);
}

static void test_pipe_syntax_errors(void)
{
    CHECK_PARSE_ERROR("| ls", "syntax error near unexpected token `|'");
    CHECK_PARSE_ERROR("ls |", "syntax error near unexpected token `newline'");
    CHECK_PARSE_ERROR("ls | | wc", "syntax error near unexpected token `|'");
    CHECK_PARSE_ERROR("ls |; wc", "syntax error near unexpected token `;'");
    CHECK_PARSE_ERROR("ls; | wc", "syntax error near unexpected token `|'");
}

static void test_background(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("sleep 30 & echo hi", &list, &err) == PARSE_OK);
    CHECK(list.count == 2);
    CHECK(list.items[0].background);
    CHECK(!list.items[1].background);
    CHECK_STR(list.items[0].text, "sleep 30");
    CHECK_STR(list.items[1].text, "echo hi");
    command_list_free(&list);
}

static void test_trailing_ampersand(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("a | b &", &list, &err) == PARSE_OK);
    CHECK(list.count == 1);
    CHECK(list.items[0].background);
    CHECK(list.items[0].pipelines[0].ncmds == 2);
    CHECK_STR(list.items[0].text, "a | b");
    command_list_free(&list);
}

static void test_mixed_separators(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("a & b; c&d", &list, &err) == PARSE_OK);
    CHECK(list.count == 4);
    CHECK(list.items[0].background && !list.items[1].background);
    CHECK(list.items[2].background && !list.items[3].background);
    command_list_free(&list);
}

static void test_text_is_as_typed(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("  echo 'a  b' > \"o f\"|wc   ;", &list, &err) == PARSE_OK);
    CHECK_STR(list.items[0].text, "echo 'a  b' > \"o f\"|wc");
    command_list_free(&list);
}

static void test_ampersand_errors(void)
{
    CHECK_PARSE_ERROR("&", "syntax error near unexpected token `&'");
    CHECK_PARSE_ERROR("sleep 1 & ;", "syntax error near unexpected token `;'");
    CHECK_PARSE_ERROR("a & & b", "syntax error near unexpected token `&'");
}

static void test_and_or(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("false && echo no || echo yes", &list, &err) == PARSE_OK);
    CHECK(list.count == 1);
    const and_or *ao = &list.items[0];
    CHECK(ao->npipelines == 3);
    CHECK(ao->ops[0] == OP_FIRST);
    CHECK(ao->ops[1] == OP_AND);
    CHECK(ao->ops[2] == OP_OR);
    CHECK_STR(ao->pipelines[1].cmds[0].words[1].text, "no");
    CHECK_STR(ao->pipelines[2].cmds[0].words[1].text, "yes");
    command_list_free(&list);
}

static void test_and_or_without_spaces(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("true&&echo a||echo b", &list, &err) == PARSE_OK);
    CHECK(list.items[0].npipelines == 3);
    CHECK(list.items[0].ops[1] == OP_AND && list.items[0].ops[2] == OP_OR);
    command_list_free(&list);
}

/* | binds tighter than && and ||, which bind tighter than ; and &. */
static void test_precedence(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("a | b && c || d & e", &list, &err) == PARSE_OK);
    CHECK(list.count == 2);
    const and_or *ao = &list.items[0];
    CHECK(ao->background);
    CHECK(ao->npipelines == 3);
    CHECK(ao->pipelines[0].ncmds == 2); /* a | b stays one pipeline */
    CHECK_STR(ao->pipelines[0].text, "a | b");
    CHECK_STR(ao->text, "a | b && c || d");
    CHECK(!list.items[1].background);
    CHECK(list.items[1].npipelines == 1);
    command_list_free(&list);
}

static void test_and_or_in_a_list(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("a && b; c || d; e", &list, &err) == PARSE_OK);
    CHECK(list.count == 3);
    CHECK(list.items[0].npipelines == 2 && list.items[0].ops[1] == OP_AND);
    CHECK(list.items[1].npipelines == 2 && list.items[1].ops[1] == OP_OR);
    CHECK(list.items[2].npipelines == 1);
    command_list_free(&list);
}

static void test_redirects_in_and_or(void)
{
    command_list list;
    parse_error err;
    CHECK(parse_line("cmd > out && cat < out", &list, &err) == PARSE_OK);
    const and_or *ao = &list.items[0];
    CHECK(ao->pipelines[0].cmds[0].nredirs == 1);
    CHECK(ao->pipelines[1].cmds[0].redirs[0].kind == REDIR_IN);
    command_list_free(&list);
}

static void test_and_or_errors(void)
{
    CHECK_PARSE_ERROR("&& ls", "syntax error near unexpected token `&&'");
    CHECK_PARSE_ERROR("|| ls", "syntax error near unexpected token `||'");
    CHECK_PARSE_ERROR("ls &&", "syntax error near unexpected token `newline'");
    CHECK_PARSE_ERROR("ls ||", "syntax error near unexpected token `newline'");
    CHECK_PARSE_ERROR("ls && || wc", "syntax error near unexpected token `||'");
    CHECK_PARSE_ERROR("ls && ; wc", "syntax error near unexpected token `;'");
    CHECK_PARSE_ERROR("ls || & wc", "syntax error near unexpected token `&'");
    CHECK_PARSE_ERROR("ls | && wc", "syntax error near unexpected token `&&'");
    CHECK_PARSE_ERROR("a && b && > ", "syntax error near unexpected token `newline'");
}

int main(void)
{
    RUN_TEST(test_empty_line);
    RUN_TEST(test_simple_command);
    RUN_TEST(test_words_keep_quote_marks);
    RUN_TEST(test_semicolon_list);
    RUN_TEST(test_trailing_semicolon);
    RUN_TEST(test_leading_semicolon);
    RUN_TEST(test_double_semicolon);
    RUN_TEST(test_only_semicolon);
    RUN_TEST(test_redirects);
    RUN_TEST(test_redirect_kinds);
    RUN_TEST(test_words_around_redirects);
    RUN_TEST(test_redirect_only);
    RUN_TEST(test_redirect_without_target);
    RUN_TEST(test_pipeline);
    RUN_TEST(test_pipeline_without_spaces);
    RUN_TEST(test_pipelines_in_a_list);
    RUN_TEST(test_redirects_inside_pipeline);
    RUN_TEST(test_pipe_syntax_errors);
    RUN_TEST(test_background);
    RUN_TEST(test_trailing_ampersand);
    RUN_TEST(test_mixed_separators);
    RUN_TEST(test_text_is_as_typed);
    RUN_TEST(test_ampersand_errors);
    RUN_TEST(test_and_or);
    RUN_TEST(test_and_or_without_spaces);
    RUN_TEST(test_precedence);
    RUN_TEST(test_and_or_in_a_list);
    RUN_TEST(test_redirects_in_and_or);
    RUN_TEST(test_and_or_errors);
    return test_summary("parser");
}
