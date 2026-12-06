#include "testlib.h"

#include <stdarg.h>
#include <stdio.h>

int tl_failed_checks = 0;
int tl_failed_tests = 0;
int tl_tests_run = 0;

static int failures_in_current_test = 0;

void tl_fail(const char *file, int line, const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "    %s:%d: ", file, line);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    tl_failed_checks++;
    failures_in_current_test++;
}

void tl_run(const char *name, void (*fn)(void))
{
    failures_in_current_test = 0;
    fn();
    tl_tests_run++;
    if (failures_in_current_test) {
        tl_failed_tests++;
        fprintf(stderr, "  FAIL %s\n", name);
    } else {
        printf("  ok   %s\n", name);
    }
}
