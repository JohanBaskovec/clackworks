/*
 * Unit-test runner.
 *
 *   unit_tests            run every suite
 *   unit_tests jsonl ...  run only the named suites
 */
#include <stdio.h>
#include <string.h>

#include "suites.h"

extern int tl_failed_checks;
extern int tl_failed_tests;
extern int tl_tests_run;

typedef struct {
    const char *name;
    void (*run)(void);
} Suite;

static const Suite suites[] = {
    {"career", suite_career},
    {"chipfile", suite_chipfile},
    {"commands", suite_commands},
    {"elaborate", suite_elaborate},
    {"eventq", suite_eventq},
    {"jsonl", suite_jsonl},
    {"project", suite_project},
    {"relay", suite_relay},
    {"router", suite_router},
    {"switch", suite_switch},
    {"testbench", suite_testbench},
    {"timing", suite_timing},
};
enum { SUITE_COUNT = sizeof suites / sizeof suites[0] };

static const Suite *find_suite(const char *name)
{
    for (int i = 0; i < SUITE_COUNT; i++)
        if (strcmp(suites[i].name, name) == 0)
            return &suites[i];
    return NULL;
}

static void run_suite(const Suite *s)
{
    printf("%s\n", s->name);
    s->run();
}

int main(int argc, char **argv)
{
    if (argc <= 1) {
        for (int i = 0; i < SUITE_COUNT; i++)
            run_suite(&suites[i]);
    } else {
        for (int i = 1; i < argc; i++) {
            const Suite *s = find_suite(argv[i]);
            if (!s) {
                fprintf(stderr, "unknown suite '%s'\n", argv[i]);
                return 2;
            }
            run_suite(s);
        }
    }

    printf("%d tests, %d failed (%d failed checks)\n", tl_tests_run, tl_failed_tests,
           tl_failed_checks);
    return tl_failed_tests ? 1 : 0;
}
