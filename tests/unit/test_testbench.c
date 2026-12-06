/* Test benches (design.md §10.2). */
#include <stdlib.h>
#include <string.h>

#include "chipfile.h"
#include "suites.h"
#include "testbench.h"
#include "testlib.h"

static const char lib[] = "chip INV\n"
                          "  pin in A\n  pin out Y\n"
                          "  part VDD v\n  part GND g\n  part PMOS p\n  part NMOS n\n"
                          "  net a = A, p.G, n.G\n  net y = Y, p.B, n.A\n"
                          "  net vdd = v.P, p.A\n  net gnd = g.P, n.B\n"
                          "end\n"
                          "chip NAND2\n"
                          "  pin in A\n  pin in B\n  pin out Y\n"
                          "  part VDD v\n  part GND g\n"
                          "  part PMOS p1\n  part PMOS p2\n  part NMOS n1\n  part NMOS n2\n"
                          "  net a = A, p1.G, n1.G\n  net b = B, p2.G, n2.G\n"
                          "  net y = Y, p1.B, p2.B, n1.A\n  net mid = n1.B, n2.A\n"
                          "  net vdd = v.P, p1.A, p2.A\n  net gnd = g.P, n2.B\n"
                          "end\n"
                          "chip DLATCH\n" /* transparent while EN = 1 */
                          "  pin in D\n  pin in EN\n  pin out Q\n"
                          "  part chip:INV di\n"
                          "  part chip:NAND2 s\n  part chip:NAND2 r\n"
                          "  part chip:NAND2 q1\n  part chip:NAND2 q2\n"
                          "  net d = D, di.A, s.A\n  net db = di.Y, r.A\n"
                          "  net en = EN, s.B, r.B\n"
                          "  net sn = s.Y, q1.A\n  net rn = r.Y, q2.A\n"
                          "  net q = Q, q1.Y, q2.B\n  net qb = q2.Y, q1.B\n"
                          "end\n"
                          "chip DFF\n" /* takes D on the rising edge of CLK */
                          "  pin in D\n  pin in CLK\n  pin out Q\n"
                          "  part chip:INV ci\n  part chip:DLATCH m\n  part chip:DLATCH s\n"
                          "  net clk = CLK, ci.A, s.EN\n  net clkb = ci.Y, m.EN\n"
                          "  net d = D, m.D\n  net mq = m.Q, s.D\n  net q = Q, s.Q\n"
                          "end\n"
                          "chip BOARD\n" /* no pins: switches A, B and a lamp Y */
                          "  form panel\n"
                          "  part VDD v\n  part GND g\n"
                          "  part SWITCH A\n  part SWITCH B\n  part BUTTON P\n"
                          "  part RELAY ka\n  part RELAY kb\n  part LAMP Y\n"
                          "  net vdd = v.P, ka.COM1\n"
                          "  net a = A.NO1, ka.C1\n  net b = B.NO1, kb.C1\n"
                          "  net sw = A.COM1, B.COM1, P.COM1, v.P\n"
                          "  net mid = ka.NO1, kb.COM1\n  net y = kb.NO1, Y.A\n"
                          "  net gnd = g.P, ka.C2, kb.C2, Y.B\n"
                          "end\n"
                          "chip BUS4\n" /* passes a 4-bit bus through */
                          "  pin in D width 4\n  pin out Q width 4\n"
                          "  net x = D, Q\n"
                          "end\n";

static ClackDesign *make_design(void)
{
    ClackDesign *d = clack_design_new();
    ClackChip **chips;
    uint32_t n;
    ClackParseError err;
    CHECK(clack_chipfile_parse(lib, &chips, &n, &err));
    for (uint32_t i = 0; i < n; i++)
        clack_design_put(d, chips[i]);
    free(chips);
    return d;
}

static bool run(const char *src, ClackTestResult *res)
{
    ClackTestBench *tb;
    ClackParseError err;
    if (!clack_testbench_parse(src, &tb, &err)) {
        CHECK_STR_EQ(err.message, "(no parse error)");
        memset(res, 0, sizeof *res);
        return false;
    }
    ClackDesign *d = make_design();
    bool ok = clack_testbench_run(tb, d, NULL, res);
    clack_design_free(d);
    clack_testbench_free(tb);
    return ok;
}

static void test_truth_table_passes(void)
{
    ClackTestResult res;
    CHECK(run("test NAND2\n"
              "inputs A B\n"
              "outputs Y\n"
              "settle 2ns   # plenty for one gate\n"
              "0 0 -> 1\n0 1 -> 1\n1 0 -> 1\n1 1 -> 0\n",
              &res));
    CHECK(res.ran);
    CHECK_INT_EQ(res.checks, 4);
    CHECK_INT_EQ(res.failed, 0);
    CHECK(res.end_time >= 8000);
    clack_test_result_free(&res);
}

static void test_failures_are_reported(void)
{
    ClackTestResult res;
    CHECK(!run("test NAND2\ninputs A B\noutputs Y\n"
               "0 0 -> 1\n"
               "1 1 -> 1\n" /* wrong */
               "1 1 -> x\n" /* don't care */
               "set A 0\nwait 1ns\nexpect Y 0\n", /* wrong */
               &res));
    CHECK(res.ran);
    CHECK_INT_EQ(res.checks, 3);
    CHECK_INT_EQ(res.failed, 2);
    CHECK_INT_EQ(res.n_failures, 2);
    CHECK_INT_EQ(res.failures[0].line, 5);
    CHECK_STR_EQ(res.failures[0].signal, "Y");
    CHECK_STR_EQ(res.failures[0].expected, "1");
    CHECK_STR_EQ(res.failures[0].actual, "0");
    CHECK_INT_EQ(res.failures[1].line, 9);
    clack_test_result_free(&res);
}

static void test_internal_paths_and_floating_inputs(void)
{
    ClackTestResult res;
    /* B is never driven: it keeps the 0 V it had at power-on, so the NAND
     * gives 1, and the middle node is charged to 1 through n1. Outputs and
     * expects may name any instance path. */
    CHECK(!run("test NAND2\ninputs A\noutputs Y n1.B\n"
               "1 -> 0 0\n",
               &res));
    CHECK(res.ran);
    CHECK_INT_EQ(res.failed, 2);
    CHECK_STR_EQ(res.failures[0].actual, "1");
    CHECK_STR_EQ(res.failures[1].signal, "n1.B");
    clack_test_result_free(&res);
    CHECK(run("test NAND2\ninputs A B\noutputs Y\n1 1 -> 0\nexpect top/mid 0\nexpect "
              "p1.G 1\n",
              &res));
    clack_test_result_free(&res);
}

static void test_flip_flop_with_clock(void)
{
    ClackTestResult res;
    CHECK(run("test DFF\n"
              "inputs D\noutputs Q\n"
              "clock CLK period 20ns\n"
              "set CLK 0\nset D 1\nwait 10ns   # setup time: the master must take D in\n"
              "clock 1\nexpect Q 1\n"
              "set D 0\nwait 5ns\nexpect Q 1   # holds until the next edge\n"
              "clock 1\nexpect Q 0\n"
              "set D 1\nclock 3\nexpect Q 1\n",
              &res));
    CHECK(res.ran);
    CHECK_INT_EQ(res.checks, 4);
    CHECK_INT_EQ(res.failed, 0);
    clack_test_result_free(&res);
}

static void test_bus_values(void)
{
    ClackTestResult res;
    CHECK(run("test BUS4\ninputs D\noutputs Q\n"
              "0 -> 0\n0xA -> 10\n0b0101 -> 0x5\n15 -> x\n",
              &res));
    CHECK_INT_EQ(res.checks, 3);
    clack_test_result_free(&res);
    CHECK(!run("test BUS4\ninputs D\noutputs Q\n12 -> 13\n", &res));
    CHECK_STR_EQ(res.failures[0].actual, "12 (0b1100)");
    clack_test_result_free(&res);
}

/* A board has no pins: its switches and buttons are worked and its lamps
 * read instead, as a person would. */
static void test_switches_and_lamps(void)
{
    ClackTestResult res;
    CHECK(run("test BOARD\ninputs A B\noutputs Y\n"
              "0 0 -> 0\n0 1 -> 0\n1 0 -> 0\n1 1 -> 1\n0 0 -> 0\n",
              &res));
    CHECK_INT_EQ(res.checks, 5);
    CHECK_INT_EQ(res.failed, 0);
    clack_test_result_free(&res);
    /* As an OR it fails, and says so in lamp terms. */
    CHECK(!run("test BOARD\ninputs A B\noutputs Y\n0 1 -> 1\n", &res));
    CHECK(res.ran);
    CHECK_INT_EQ(res.failed, 1);
    CHECK_STR_EQ(res.failures[0].expected, "1 (lit)");
    CHECK_STR_EQ(res.failures[0].actual, "0 (dark)");
    clack_test_result_free(&res);
    /* Pins and paths still come first; buttons work too. */
    CHECK(run("test BOARD\ninputs P\noutputs Y\n1 -> 0\nexpect y 0\n", &res));
    clack_test_result_free(&res);
}

static void check_run_error(const char *src, const char *fragment)
{
    ClackTestResult res;
    CHECK(!run(src, &res));
    CHECK(!res.ran);
    if (!strstr(res.error, fragment))
        CHECK_STR_EQ(res.error, fragment);
    clack_test_result_free(&res);
}

static void test_run_errors(void)
{
    check_run_error("test NOPE\ninputs A\noutputs Y\n0 -> 0\n", "there is no chip named NOPE");
    check_run_error("test NAND2\ninputs Q\noutputs Y\n0 -> 0\n", "no pin, switch or button Q");
    check_run_error("test BOARD\ninputs A\noutputs Z\n0 -> 0\n", "no pin, lamp or path Z");
    check_run_error("test BOARD\ninputs A\noutputs Y\nz -> 0\n", "only be 0 (off) or 1");
    check_run_error("test NAND2\ninputs Y\noutputs A\n0 -> 0\n", "not an input");
    check_run_error("test BUS4\ninputs D\noutputs Q\n16 -> 0\n", "doesn't fit");
}

static void check_parse_error(const char *src, uint32_t line, const char *fragment)
{
    ClackTestBench *tb = NULL;
    ClackParseError err;
    CHECK(!clack_testbench_parse(src, &tb, &err));
    clack_testbench_free(tb);
    CHECK_INT_EQ(err.line, line);
    if (!strstr(err.message, fragment))
        CHECK_STR_EQ(err.message, fragment);
}

static void test_parse_errors(void)
{
    check_parse_error("", 0, "starts with 'test");
    check_parse_error("inputs A\n", 1, "starts with 'test");
    check_parse_error("test A\n0 -> 1\n", 2, "declared first");
    check_parse_error("test A\ninputs A B\noutputs Y\n0 -> 1\n", 4, "1 input and 1 output");
    check_parse_error("test A\ninputs A\noutputs Y\nx -> 1\n", 4, "can't be x");
    check_parse_error("test A\ninputs A\noutputs Y\n1 -> z\n", 4, "can't be expected to be z");
    check_parse_error("test A\ninputs A\noutputs Y\n0x -> 1\n", 4, "bad value");
    check_parse_error("test A\nclock 3\n", 2, "declare the clock first");
    check_parse_error("test A\nwait 3 furlongs\n", 2, "expected: wait");
    check_parse_error("test A\nsettle 0\n", 2, "above zero");
    check_parse_error("test A\ninputs A\ninputs B\n", 3, "given twice");
}

void suite_testbench(void)
{
    RUN_TEST(test_truth_table_passes);
    RUN_TEST(test_failures_are_reported);
    RUN_TEST(test_internal_paths_and_floating_inputs);
    RUN_TEST(test_flip_flop_with_clock);
    RUN_TEST(test_bus_values);
    RUN_TEST(test_switches_and_lamps);
    RUN_TEST(test_run_errors);
    RUN_TEST(test_parse_errors);
}
