/*
 * Test benches (design.md §10.2): scripted checks of a chip, run on its own.
 *
 *   test NAND2
 *   inputs A B
 *   outputs Y
 *   settle 200         # ticks after each vector (default: until quiet)
 *   0 0 -> 1
 *   1 1 -> 0
 *
 * Vector lines give a value for every input, "->", and a value for every
 * output (x = don't care). Values: 0, 1, x, z (release an input), or for
 * buses a number (12, 0xC, 0b1100) or x. Sequential steps:
 *
 *   set PIN VALUE        drive an input now
 *   wait TIME            run for a while (ticks, or 10ms, 5us...)
 *   expect PATH VALUE    check a pin or any instance path now
 *   clock CLK period T   declare a clock input
 *   clock N              run N clock cycles (high for half a period, then low)
 *
 * Times use the units of design.md §5.3 (1 tick = 1 ps). The tested chip's
 * inputs start released; power comes on before the first step.
 */
#ifndef CLACK_TESTBENCH_H
#define CLACK_TESTBENCH_H

#include <stdbool.h>
#include <stdint.h>

#include "chipfile.h"
#include "model.h"
#include "sim.h"

typedef struct ClackTestBench ClackTestBench;

bool clack_testbench_parse(const char *text, ClackTestBench **out, ClackParseError *err);
void clack_testbench_free(ClackTestBench *tb);
const char *clack_testbench_chip(const ClackTestBench *tb);
/* Points the bench at another chip (grants test whichever chip is submitted). */
bool clack_testbench_set_chip(ClackTestBench *tb, const char *chip);

typedef struct {
    uint32_t line;     /* line of the step in the bench */
    uint64_t time;     /* sim time of the check */
    char signal[128];  /* what was checked */
    char expected[80];
    char actual[80];
} ClackTestFailure;

typedef struct {
    bool ran;           /* false: the bench couldn't run (see error) */
    char error[300];
    uint32_t checks;    /* values compared */
    uint32_t failed;    /* ...that didn't match */
    ClackTestFailure *failures; /* the first few failures */
    uint32_t n_failures;
    uint64_t end_time;  /* sim time when the bench finished */
} ClackTestResult;

/* Runs a bench against the chip it names in `design`. `params` may be NULL
 * for the defaults. Fills res (free it with clack_test_result_free); returns
 * res->ran && res->failed == 0. */
bool clack_testbench_run(const ClackTestBench *tb, const ClackDesign *design,
                         const ClackSimParams *params, ClackTestResult *res);
void clack_test_result_free(ClackTestResult *res);

#endif
