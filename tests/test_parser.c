/*
 * Unit tests for the parser.
 */
#include "parser.h"
#include "test.h"
#include "tokenizer.h"

/* Tokenize and parse line; the caller must command_free on PARSE_OK. */
static parse_result parse_line(const char *line, command *cmd, parse_error *err)
{
    token_list tokens;
    if (tokenize(line, &tokens) != TOKENIZE_OK)
        return PARSE_ERROR;
    parse_result r = parse_command(&tokens, cmd, err);
    token_list_free(&tokens);
    return r;
}

static void test_empty_line(void)
{
    command cmd;
    parse_error err;
    CHECK(parse_line("   ", &cmd, &err) == PARSE_EMPTY);
    CHECK(cmd.argv == NULL && cmd.argc == 0);
}

static void test_simple_command(void)
{
    command cmd;
    parse_error err;
    CHECK(parse_line("ls -l /tmp", &cmd, &err) == PARSE_OK);
    CHECK(cmd.argc == 3);
    CHECK_STR(cmd.argv[0], "ls");
    CHECK_STR(cmd.argv[1], "-l");
    CHECK_STR(cmd.argv[2], "/tmp");
    CHECK(cmd.argv[3] == NULL); /* execvp needs the NULL terminator */
    command_free(&cmd);
}

static void test_quoted_and_empty_arguments(void)
{
    command cmd;
    parse_error err;
    CHECK(parse_line("printf '%s' \"\" 'a b'", &cmd, &err) == PARSE_OK);
    CHECK(cmd.argc == 4);
    CHECK_STR(cmd.argv[2], "");
    CHECK_STR(cmd.argv[3], "a b");
    command_free(&cmd);
}

static void test_operator_not_supported_yet(void)
{
    command cmd;
    parse_error err;
    CHECK(parse_line("ls | wc", &cmd, &err) == PARSE_ERROR);
    CHECK_STR(err.message, "`|' is not supported yet");
    CHECK(cmd.argv == NULL); /* nothing to free after an error */
}

static void test_command_free_resets(void)
{
    command cmd;
    parse_error err;
    CHECK(parse_line("echo hi", &cmd, &err) == PARSE_OK);
    command_free(&cmd);
    CHECK(cmd.argv == NULL && cmd.argc == 0);
}

int main(void)
{
    RUN_TEST(test_empty_line);
    RUN_TEST(test_simple_command);
    RUN_TEST(test_quoted_and_empty_arguments);
    RUN_TEST(test_operator_not_supported_yet);
    RUN_TEST(test_command_free_resets);
    return test_summary("parser");
}
