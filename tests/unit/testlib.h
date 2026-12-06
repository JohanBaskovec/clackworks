/*
 * A deliberately tiny unit-test library.
 *
 * A test is a `void f(void)` that uses the CHECK macros. A suite is a
 * function that runs its tests with RUN_TEST. Failed checks are printed with
 * file and line and the test keeps going, so one run shows every failure.
 *
 * The runner (test_main.c) runs every suite, or only the suites named on its
 * command line; CTest registers one test per suite.
 */
#ifndef CLACK_TESTLIB_H
#define CLACK_TESTLIB_H

#include <stdbool.h>
#include <string.h>

void tl_fail(const char *file, int line, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

void tl_run(const char *name, void (*fn)(void));

#define RUN_TEST(fn) tl_run(#fn, fn)

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond))                                                                               \
            tl_fail(__FILE__, __LINE__, "CHECK(%s)", #cond);                                       \
    } while (0)

#define CHECK_INT_EQ(actual, expected)                                                             \
    do {                                                                                           \
        long long a_ = (long long)(actual), e_ = (long long)(expected);                            \
        if (a_ != e_)                                                                              \
            tl_fail(__FILE__, __LINE__, "%s == %lld, expected %lld", #actual, a_, e_);             \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                             \
    do {                                                                                           \
        const char *a_ = (actual), *e_ = (expected);                                               \
        if (!a_ || !e_ || strcmp(a_, e_) != 0)                                                     \
            tl_fail(__FILE__, __LINE__, "%s == \"%s\", expected \"%s\"", #actual,                  \
                    a_ ? a_ : "(null)", e_ ? e_ : "(null)");                                       \
    } while (0)

#endif
