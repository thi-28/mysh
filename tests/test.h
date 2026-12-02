/*
 * test.h - a tiny assert-style unit test harness (no frameworks).
 *
 *   static void test_something(void) { CHECK(1 + 1 == 2); }
 *   int main(void) { RUN_TEST(test_something); return test_summary("suite"); }
 *
 * A failed CHECK prints file:line and keeps going, so one run shows every
 * failure. test_summary returns the process exit status (0 = all passed).
 */
#ifndef MYSH_TEST_H
#define MYSH_TEST_H

#include <stdio.h>
#include <string.h>

static int test_count;
static int check_count;
static int failure_count;

#define CHECK(cond)                                                          \
    do {                                                                     \
        check_count++;                                                       \
        if (!(cond)) {                                                       \
            failure_count++;                                                 \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                    #cond);                                                  \
        }                                                                    \
    } while (0)

#define CHECK_STR(got, want)                                                  \
    do {                                                                      \
        const char *got_ = (got);                                             \
        const char *want_ = (want);                                           \
        check_count++;                                                        \
        if (got_ == NULL || strcmp(got_, want_) != 0) {                       \
            failure_count++;                                                  \
            fprintf(stderr, "%s:%d: expected \"%s\", got \"%s\"\n", __FILE__, \
                    __LINE__, want_, got_ ? got_ : "(null)");                 \
        }                                                                     \
    } while (0)

#define RUN_TEST(fn)  \
    do {              \
        test_count++; \
        fn();         \
    } while (0)

static int test_summary(const char *suite)
{
    printf("%s: %d tests, %d checks, %d failed\n", suite, test_count,
           check_count, failure_count);
    return failure_count == 0 ? 0 : 1;
}

#endif
