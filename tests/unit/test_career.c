/* Career mode (design.md §2.5): orders, money, staff, the shop, grants. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "career.h"
#include "chipfile.h"
#include "commands.h"
#include "elaborate.h"
#include "fsutil.h"
#include "session.h"
#include "strbuf.h"
#include "sheet.h"
#include "suites.h"
#include "testlib.h"

static ClackCareerData *load(void)
{
    ClackDataError err;
    ClackCareerData *d = clack_career_data_load(&err);
    if (!d)
        CHECK_STR_EQ(err.message, "(no data error)");
    return d;
}

static const ClackPage *top(const ClackCareer *c)
{
    return c->n_stack ? &c->stack[c->n_stack - 1] : NULL;
}

/* Answers the top page right (or wrong). */
static bool answer(ClackCareer *c, bool right_answer)
{
    char text[32];
    snprintf(text, sizeof text, "%lld", (long long)(top(c)->answer + (right_answer ? 0 : 1)));
    bool right = !right_answer;
    ClackCareerError err;
    CHECK(clack_career_answer(c, 0, text, &right, &err));
    return right;
}

static void test_data_loads(void)
{
    ClackCareerData *d = load();
    if (!d)
        return;
    CHECK(d->n_jobs >= 7);
    CHECK(clack_career_find_job(d, "sum1") >= 0);
    CHECK(clack_career_find_item(d, "typewriter") >= 0);
    CHECK(clack_career_find_role(d, "computer") >= 0);
    CHECK(clack_career_find_grant(d, "half_adder") >= 0);
    CHECK_INT_EQ(clack_career_find_job(d, "nope"), -1);
    /* Every grant's test bench is there. */
    for (uint32_t i = 0; i < d->n_grants; i++)
        CHECK(d->grants[i].test[0] != '\0');
    clack_career_data_free(d);
}

static void test_opening_and_determinism(void)
{
    ClackCareerData *d = load();
    ClackCareer *a = clack_career_new(d, 42), *b = clack_career_new(d, 42);
    CHECK_INT_EQ(a->n_stack, d->stack);
    CHECK_INT_EQ(a->money, 0);
    CHECK_INT_EQ(a->era, 0);
    /* Only the first kind of work is open at the start. */
    for (uint32_t i = 0; i < a->n_stack; i++) {
        CHECK_STR_EQ(d->jobs[a->stack[i].job].id, "sum1");
        CHECK_STR_EQ(a->stack[i].text, b->stack[i].text);
        CHECK_INT_EQ(a->stack[i].answer, a->stack[i].operands[0] + a->stack[i].operands[1]);
    }
    clack_career_advance(a, 120000);
    clack_career_advance(b, 60000);
    clack_career_advance(b, 60000);
    CHECK_INT_EQ(a->n_stack, b->n_stack);
    CHECK(a->n_stack > d->stack);
    CHECK_STR_EQ(top(a)->text, top(b)->text);
    CHECK_INT_EQ(a->clock, 120000);
    clack_career_free(a);
    clack_career_free(b);
    clack_career_data_free(d);
}

/* There is always work waiting, and the first fifteen or so pages pay for a
 * human computer. */
static void test_always_work(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 5);
    ClackCareerError err;
    int32_t computer = -1;
    for (uint32_t i = 0; i < d->n_roles; i++)
        if (strcmp(d->roles[i].id, "computer") == 0)
            computer = (int32_t)i;
    CHECK(computer >= 0);
    /* A quick player: a page every 5 s. The stack never runs dry. */
    for (int i = 0; i < 15; i++) {
        CHECK(c->n_stack >= 1);
        CHECK(answer(c, true));
        clack_career_advance(c, 5000);
        CHECK(c->n_stack >= d->min_stack);
    }
    CHECK(c->money >= d->roles[computer].hire);
    /* Even answered as fast as possible, the stack fills back up soon. */
    while (c->n_stack)
        answer(c, true);
    bool right = false;
    CHECK(!clack_career_answer(c, 0, "1", &right, &err));
    clack_career_advance(c, d->refill_ms * d->min_stack);
    CHECK_INT_EQ(c->n_stack, d->min_stack);
    /* A slow player: the stack grows only up to max_stack. */
    clack_career_advance(c, 3600000);
    CHECK_INT_EQ(c->n_stack, d->max_stack);
    clack_career_free(c);
    clack_career_data_free(d);
}

static void test_answering(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 1);
    uint32_t n = c->n_stack;
    CHECK(answer(c, true));
    CHECK_INT_EQ(c->money, 300);
    CHECK_INT_EQ(c->n_stack, n - 1);
    CHECK(!answer(c, false));
    CHECK_INT_EQ(c->money, 300);
    CHECK_INT_EQ(c->answered, 2);
    CHECK_INT_EQ(c->wrong, 1);

    /* A page by number, then bad input. */
    ClackCareerError err;
    bool right;
    char text[32];
    snprintf(text, sizeof text, "%lld", (long long)c->stack[0].answer);
    CHECK(clack_career_answer(c, c->stack[0].id, text, &right, &err));
    CHECK(right);
    CHECK(!clack_career_answer(c, 9999, "1", &right, &err));
    CHECK_STR_EQ(err.code, "not_found");
    CHECK(!clack_career_answer(c, 0, "twelve", &right, &err));
    CHECK_STR_EQ(err.code, "bad_answer");
    while (c->n_stack)
        answer(c, true);
    CHECK(!clack_career_answer(c, 0, "1", &right, &err));
    CHECK_STR_EQ(err.code, "empty_stack");

    /* Events: earned, mistake, earned... */
    ClackCareerEvent ev[16];
    uint32_t k = clack_career_events_since(c, 0, ev, 16);
    CHECK_INT_EQ(k, c->answered);
    CHECK_INT_EQ(ev[0].kind, CLACK_EV_EARNED);
    CHECK_INT_EQ(ev[0].amount, 300);
    CHECK_INT_EQ(ev[1].kind, CLACK_EV_MISTAKE);
    CHECK_INT_EQ(clack_career_events_since(c, 2, ev, 16), k - 2);
    CHECK_INT_EQ(ev[0].seq, 3);
    clack_career_free(c);
    clack_career_data_free(d);
}

static void test_work_opens_up(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 7);
    int32_t sum2 = clack_career_find_job(d, "sum2"), mul2 = clack_career_find_job(d, "mul2");
    CHECK(!clack_career_job_open(c, (uint32_t)sum2));
    c->answered = d->jobs[sum2].after;
    CHECK(clack_career_job_open(c, (uint32_t)sum2));
    c->answered = d->jobs[mul2].after;
    CHECK(!clack_career_job_open(c, (uint32_t)mul2)); /* needs the typewriter */

    ClackCareerError err;
    CHECK(!clack_career_buy(c, "typewriter", &err));
    CHECK_STR_EQ(err.code, "not_enough_money");
    c->money = 4500;
    CHECK(clack_career_buy(c, "typewriter", &err));
    CHECK(c->typewriter);
    CHECK_INT_EQ(c->money, 500);
    CHECK(clack_career_job_open(c, (uint32_t)mul2));
    CHECK(!clack_career_buy(c, "typewriter", &err));
    CHECK_STR_EQ(err.code, "already_owned");
    CHECK(!clack_career_buy(c, "pony", &err));
    CHECK_STR_EQ(err.code, "not_found");

    /* Machine work stays closed until machines can take it. */
    int32_t msum4 = clack_career_find_job(d, "msum4");
    c->money = 20000;
    CHECK(clack_career_buy(c, "relay_kit", &err));
    CHECK_INT_EQ(c->era, 1);
    CHECK(!clack_career_job_open(c, (uint32_t)msum4));
    clack_career_free(c);
    clack_career_data_free(d);
}

static void test_staff(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 3);
    ClackCareerError err;
    uint32_t id = 0;
    CHECK(!clack_career_hire(c, "computer", &id, &err));
    CHECK_STR_EQ(err.code, "not_enough_money");
    CHECK(!clack_career_hire(c, "operator", &id, &err));
    CHECK_STR_EQ(err.code, "not_available"); /* era 1 */
    c->money = 10000;
    CHECK(clack_career_hire(c, "computer", &id, &err));
    CHECK_INT_EQ(id, 1);
    CHECK_INT_EQ(c->money, 5500);
    CHECK_INT_EQ(c->staff[0].state, CLACK_STAFF_TO_STACK);

    /* Walks to the stack, takes pages, walks back, works them. */
    clack_career_advance(c, d->walk_ms);
    CHECK_INT_EQ(c->staff[0].state, CLACK_STAFF_TO_DESK);
    CHECK_INT_EQ(c->staff[0].n_pages, d->take);
    clack_career_advance(c, 10 * 60000);
    CHECK(c->staff[0].done >= 10);
    CHECK_INT_EQ(c->answered, c->staff[0].done);
    /* Paid for right pages, wages every minute. */
    int64_t earned = 0, wages = 0;
    ClackCareerEvent ev[CLACK_CAREER_EVENTS];
    uint32_t n = clack_career_events_since(c, 0, ev, CLACK_CAREER_EVENTS);
    uint32_t wage_events = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (ev[i].kind == CLACK_EV_EARNED) {
            CHECK_INT_EQ(ev[i].staff, 1);
            earned += ev[i].amount;
        } else if (ev[i].kind == CLACK_EV_WAGES) {
            wages += ev[i].amount;
            wage_events++;
        }
    }
    CHECK_INT_EQ(wage_events, 10);
    CHECK_INT_EQ(wages, -10 * 200);
    CHECK_INT_EQ(c->money, 5500 + earned + wages);

    /* Firing someone holding pages puts the pages back. */
    while (c->staff[0].n_pages == 0)
        clack_career_advance(c, 1000);
    uint32_t held = c->staff[0].n_pages, stack = c->n_stack;
    CHECK(clack_career_fire(c, 1, &err));
    CHECK_INT_EQ(c->n_staff, 0);
    CHECK_INT_EQ(c->n_stack, stack + held);
    CHECK(!clack_career_fire(c, 1, &err));
    CHECK_STR_EQ(err.code, "not_found");
    clack_career_free(c);
    clack_career_data_free(d);
}

static void test_save_and_load(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 11);
    ClackCareerError err;
    c->money = 30000;
    CHECK(clack_career_buy(c, "typewriter", &err));
    CHECK(clack_career_hire(c, "computer", NULL, &err));
    clack_career_advance(c, 95000);
    answer(c, true);
    char *text = clack_career_write(c);
    ClackDataError derr;
    ClackCareer *r = clack_career_read(d, text, &derr);
    CHECK(r != NULL);
    if (r) {
        CHECK_INT_EQ(r->money, c->money);
        CHECK_INT_EQ(r->clock, c->clock);
        CHECK_INT_EQ(r->answered, c->answered);
        CHECK(r->typewriter);
        CHECK_INT_EQ(r->n_staff, 1);
        CHECK_INT_EQ(r->staff[0].done, c->staff[0].done);
        /* The pages in the computer's hands are back on the stack. */
        CHECK_INT_EQ(r->n_stack, c->n_stack + c->staff[0].n_pages);
        CHECK_STR_EQ(r->stack[0].text, c->stack[0].text);
        CHECK_INT_EQ(r->stack[0].answer, c->stack[0].answer);
        char *again = clack_career_write(r);
        ClackCareer *r2 = clack_career_read(d, again, &derr);
        CHECK(r2 != NULL);
        char *third = r2 ? clack_career_write(r2) : NULL;
        CHECK_STR_EQ(third, again);
        free(third);
        free(again);
        clack_career_free(r2);
    }
    clack_career_free(r);
    free(text);

    CHECK(clack_career_read(d, "not a career\n", &derr) == NULL);
    CHECK_INT_EQ(derr.line, 1);
    CHECK(clack_career_read(d, "# clackworks career v1\nmoney 5\npage 1 nope 3 4\n", &derr) ==
          NULL);
    CHECK_INT_EQ(derr.line, 3);
    CHECK(clack_career_read(d, "# clackworks career v1\npage 1 sum1 3\n", &derr) == NULL);
    clack_career_free(c);
    clack_career_data_free(d);
}

static ClackDesign *design(const char *src)
{
    ClackDesign *d = clack_design_new();
    ClackChip **chips;
    uint32_t n;
    ClackParseError err;
    if (!clack_chipfile_parse(src, &chips, &n, &err)) {
        CHECK_STR_EQ(err.message, "(no parse error)");
        return d;
    }
    for (uint32_t i = 0; i < n; i++)
        clack_design_put(d, chips[i]);
    free(chips);
    return d;
}

/* Two relays in series: AND. With `or`, side by side. */
static const char *relay_gates = "chip AND\n"
                                 "  pin in A\n  pin in B\n  pin out Y\n"
                                 "  part VDD v\n  part GND g\n  part PULLDOWN pd\n"
                                 "  part RELAY ka\n  part RELAY kb\n"
                                 "  net a = A, ka.C1\n  net b = B, kb.C1\n"
                                 "  net gnd = g.P, ka.C2, kb.C2\n"
                                 "  net vdd = v.P, ka.COM1\n  net mid = ka.NO1, kb.COM1\n"
                                 "  net y = Y, kb.NO1, pd.P\n"
                                 "end\n"
                                 "chip OR\n"
                                 "  pin in A\n  pin in B\n  pin out Y\n"
                                 "  part VDD v\n  part GND g\n  part PULLDOWN pd\n"
                                 "  part RELAY ka\n  part RELAY kb\n"
                                 "  net a = A, ka.C1\n  net b = B, kb.C1\n"
                                 "  net gnd = g.P, ka.C2, kb.C2\n"
                                 "  net vdd = v.P, ka.COM1, kb.COM1\n"
                                 "  net y = Y, ka.NO1, kb.NO1, pd.P\n"
                                 "end\n"
                                 "chip CMOS\n  pin in A\n  pin out Y\n  part NMOS n\nend\n"
                                 "chip WRAP\n  pin in A\n  pin out Y\n  part chip:CMOS c\nend\n";

static void test_grants(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 5);
    ClackDesign *des = design(relay_gates);
    ClackGrantReport rep;
    ClackCareerError err;
    CHECK(!clack_career_submit_grant(c, "relay_and", des, "AND", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "not_available"); /* still era 0 */
    c->era = 1;
    CHECK(!clack_career_submit_grant(c, "nope", des, "AND", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "not_found");
    CHECK(!clack_career_submit_grant(c, "relay_and", des, "NOPE", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "not_found");

    /* The OR chip fails the AND bench. */
    CHECK(!clack_career_submit_grant(c, "relay_and", des, "OR", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "test_failed");
    CHECK(rep.failed > 0);
    CHECK(strstr(rep.first_failure, "Y should be 0 but is 1") != NULL);
    CHECK_INT_EQ(c->money, 0);

    CHECK(clack_career_submit_grant(c, "relay_and", des, "AND", NULL, &rep, &err));
    CHECK_INT_EQ(rep.failed, 0);
    CHECK(rep.checks >= 4);
    CHECK_INT_EQ(c->money, 1000);
    CHECK(!clack_career_submit_grant(c, "relay_and", des, "AND", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "already_paid");
    CHECK(clack_career_submit_grant(c, "relay_or", des, "OR", NULL, &rep, &err));
    CHECK_INT_EQ(c->money, 2000);

    /* Transistors are era 3, even inside another chip. */
    CHECK_INT_EQ(clack_career_illegal_part(des, "WRAP", 1), CLACK_PART_NMOS);
    CHECK_INT_EQ(clack_career_illegal_part(des, "AND", 1), CLACK_PART_KIND_COUNT);
    CHECK(!clack_career_submit_grant(c, "relay_not", des, "WRAP", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "not_era_legal");

    ClackCareerEvent ev[8];
    uint32_t n = clack_career_events_since(c, 0, ev, 8);
    CHECK_INT_EQ(n, 2);
    CHECK_INT_EQ(ev[0].kind, CLACK_EV_GRANT);
    CHECK_INT_EQ(ev[0].amount, 1000);
    clack_design_free(des);
    clack_career_free(c);
    clack_career_data_free(d);
}

/* ------------------------------------------------------------------------ */
/* Coding sheets and machines                                                */

static const char *add4_sheet = "# runs the 4-bit adder\n"
                                "sheet ADD4\n"
                                "  input  a   : switches S0..S3, binary, lsb first\n"
                                "  input  b   : switches S4..S7, binary, lsb first\n"
                                "  output sum : lamps L0..L4, binary, lsb first\n"
                                "end\n";

static void check_sheet_error(const char *text, uint32_t line, const char *fragment)
{
    ClackSheet sh;
    ClackParseError err;
    CHECK(!clack_sheet_parse(text, &sh, &err));
    CHECK_INT_EQ(err.line, line);
    if (!strstr(err.message, fragment))
        CHECK_STR_EQ(err.message, fragment);
}

static void test_sheets(void)
{
    ClackSheet sh;
    ClackParseError err;
    CHECK(clack_sheet_parse(add4_sheet, &sh, &err));
    CHECK_STR_EQ(sh.name, "ADD4");
    CHECK_INT_EQ(sh.n_inputs, 2);
    CHECK_STR_EQ(sh.inputs[1].devices[0], "S4");
    CHECK_STR_EQ(sh.inputs[1].devices[3], "S7");
    CHECK_INT_EQ(sh.output.n_devices, 5);
    CHECK_INT_EQ(sh.n_steps, 0);

    CHECK(clack_sheet_parse("sheet X\n input n : switches D3..D0, msb first\n"
                            " start : press GO for 50ms, wait 1s, press GO\n"
                            " output y : lamps Y1 Y0 Q, msb first\nend\n",
                            &sh, &err));
    CHECK_STR_EQ(sh.inputs[0].devices[0], "D3");
    CHECK(sh.inputs[0].msb_first);
    CHECK_INT_EQ(sh.n_steps, 3);
    CHECK_INT_EQ(sh.steps[0].kind, CLACK_STEP_PRESS);
    CHECK_INT_EQ(sh.steps[0].ps, UINT64_C(50) * 1000000000);
    CHECK_INT_EQ(sh.steps[1].ps, UINT64_C(1000) * 1000000000);
    CHECK_INT_EQ(sh.steps[2].ps, UINT64_C(200) * 1000000000);
    CHECK_STR_EQ(sh.output.devices[2], "Q");

    check_sheet_error("", 0, "no sheet");
    check_sheet_error("chip X\n", 1, "starts with 'sheet NAME'");
    check_sheet_error("sheet X\n input a : switches S0\n", 0, "no 'end'");
    check_sheet_error("sheet X\n output a : lamps L0\nend\n", 0, "no input");
    check_sheet_error("sheet X\n input a : switches S0\nend\n", 0, "no output");
    check_sheet_error("sheet X\n input a : lamps L0\nend\n", 2, "read from switches");
    check_sheet_error("sheet X\n input a : switches S0..T3\nend\n", 2, "a range");
    check_sheet_error("sheet X\n input a : switches S0, decimal\nend\n", 2, "only binary");
    check_sheet_error("sheet X\n input a : switches S0, gray\nend\n", 2, "unknown 'gray'");
    check_sheet_error("sheet X\n start : jump\nend\n", 2, "a step is");
    check_sheet_error("sheet X\n start : wait forever\nend\n", 2, "not a time");
    check_sheet_error("sheet X\n input a switches S0\nend\n", 2, "expected ':'");
    check_sheet_error("sheet X\n frob : x\nend\n", 2, "unknown line 'frob'");
    check_sheet_error("sheet X\n input a : switches S0..S40\nend\n", 2, "at most 32");
    check_sheet_error("sheet X\n input a : switches S0\n output y : lamps L0\n"
                      " output z : lamps L1\nend\n",
                      4, "one output");
    check_sheet_error("sheet X\n input a : switches S0\n output y : lamps L0\nend\nmore\n", 5,
                      "nothing may follow");
}

/*
 * A 4-bit relay adder: switches S0..S3 (a) and S4..S7 (b), lamps L0..L4
 * (the sum). Each bit has a relay for its a switch and two for its b
 * switch; the carry travels on two rails (one powered when the carry is 1,
 * the other when it is 0) through their contacts.
 */
#define NETS 64
typedef struct {
    char name[16];
    char pins[600];
} Net;

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 4, 5)))
#endif
static void pin(Net *nets, uint32_t *n, const char *net, const char *fmt, ...)
{
    char p[32];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p, sizeof p, fmt, ap);
    va_end(ap);
    uint32_t k = 0;
    while (k < *n && strcmp(nets[k].name, net) != 0)
        k++;
    if (k == *n) {
        snprintf(nets[k].name, sizeof nets[k].name, "%s", net);
        nets[k].pins[0] = '\0';
        (*n)++;
    }
    if (nets[k].pins[0])
        strcat(nets[k].pins, ", ");
    strcat(nets[k].pins, p);
}

static char *adder4(bool broken)
{
    static Net nets[NETS];
    uint32_t n = 0;
    ClackStrBuf sb;
    clack_sb_init(&sb);
    clack_sb_append(&sb, "chip ADDER\n  form panel\n  part VDD v\n  part GND g\n");
    pin(nets, &n, "vdd", "v.P");
    pin(nets, &n, "gnd", "g.P");
    for (int i = 0; i < 8; i++) {
        clack_sb_printf(&sb, "  part SWITCH S%d\n", i);
        pin(nets, &n, "vdd", "S%d.COM1", i);
    }
    for (int i = 0; i < 5; i++) {
        clack_sb_printf(&sb, "  part LAMP L%d\n", i);
        pin(nets, &n, "gnd", "L%d.B", i);
    }
    clack_sb_append(&sb, "  part PULLDOWN pdh0\n");
    pin(nets, &n, "h0", "pdh0.P");
    for (int i = 0; i < 4; i++) {
        char a[16], b[16], h[16], l[16], h1[16], l1[16], t[16];
        snprintf(a, sizeof a, "a%d", i);
        snprintf(b, sizeof b, "b%d", i);
        snprintf(h, sizeof h, "h%d", i);
        snprintf(l, sizeof l, i ? "l%d" : "vdd", i); /* no carry into bit 0 */
        snprintf(h1, sizeof h1, "h%d", i + 1);
        snprintf(l1, sizeof l1, "l%d", i + 1);
        clack_sb_printf(&sb, "  part RELAY KA%d poles 3\n  part RELAY KB%d poles 3\n"
                             "  part RELAY KC%d poles 3\n  part PULLDOWN pdh%d\n"
                             "  part PULLDOWN pdl%d\n",
                        i, i, i, i + 1, i + 1);
        pin(nets, &n, a, "S%d.NO1", i);
        pin(nets, &n, a, "KA%d.C1", i);
        pin(nets, &n, b, "S%d.NO1", i + 4);
        pin(nets, &n, b, "KB%d.C1", i);
        pin(nets, &n, b, "KC%d.C1", i);
        pin(nets, &n, "gnd", "KA%d.C2", i);
        pin(nets, &n, "gnd", "KB%d.C2", i);
        pin(nets, &n, "gnd", "KC%d.C2", i);
        pin(nets, &n, h1, "pdh%d.P", i + 1);
        pin(nets, &n, l1, "pdl%d.P", i + 1);
        /* Carry 1 out: a and b, or one of them and carry 1 in. */
        pin(nets, &n, h1, "KA%d.COM1", i);
        snprintf(t, sizeof t, "u%d", i);
        pin(nets, &n, t, "KA%d.NO1", i);
        pin(nets, &n, t, "KB%d.COM1", i);
        pin(nets, &n, "vdd", "KB%d.NO1", i);
        pin(nets, &n, h, "KB%d.NC1", i);
        snprintf(t, sizeof t, "v%d", i);
        pin(nets, &n, t, "KA%d.NC1", i);
        pin(nets, &n, t, "KB%d.COM2", i);
        pin(nets, &n, h, "KB%d.NO2", i);
        /* Carry 0 out: neither, or one of them and carry 0 in. */
        pin(nets, &n, l1, "KA%d.COM2", i);
        snprintf(t, sizeof t, "y%d", i);
        pin(nets, &n, t, "KA%d.NO2", i);
        pin(nets, &n, t, "KB%d.COM3", i);
        pin(nets, &n, l, "KB%d.NC3", i);
        snprintf(t, sizeof t, "z%d", i);
        pin(nets, &n, t, "KA%d.NC2", i);
        pin(nets, &n, t, "KC%d.COM1", i);
        pin(nets, &n, l, "KC%d.NO1", i);
        pin(nets, &n, "vdd", "KC%d.NC1", i);
        /* The sum: a xor b selects the carry 0 rail, else the carry 1 rail. */
        snprintf(t, sizeof t, "s%d", i);
        pin(nets, &n, t, "KA%d.COM3", i);
        pin(nets, &n, t, "L%d.A", broken && i == 2 ? 3 : i);
        snprintf(t, sizeof t, "w%d", i);
        pin(nets, &n, t, "KA%d.NO3", i);
        pin(nets, &n, t, "KC%d.COM2", i);
        pin(nets, &n, h, "KC%d.NO2", i);
        pin(nets, &n, l, "KC%d.NC2", i);
        snprintf(t, sizeof t, "x%d", i);
        pin(nets, &n, t, "KA%d.NC3", i);
        pin(nets, &n, t, "KC%d.COM3", i);
        pin(nets, &n, l, "KC%d.NO3", i);
        pin(nets, &n, h, "KC%d.NC3", i);
    }
    pin(nets, &n, "h4", "L4.A");
    if (broken)
        pin(nets, &n, "s3", "L2.A"); /* bits 2 and 3 swapped */
    for (uint32_t k = 0; k < n; k++)
        clack_sb_printf(&sb, "  net %s = %s\n", nets[k].name, nets[k].pins);
    clack_sb_append(&sb, "end\n");
    return clack_sb_take(&sb);
}

static ClackCareer *era1_career(const ClackCareerData *d, int64_t money)
{
    ClackCareer *c = clack_career_new(d, 9);
    c->era = 1;
    c->money = money;
    return c;
}

static void test_build_and_commission(void)
{
    ClackCareerData *d = load();
    char *text = adder4(false);
    ClackDesign *des = design(text);
    free(text);
    ClackElab *e = clack_elaborate(des, "ADDER");
    CHECK_INT_EQ(clack_elab_error_count(e), 0);
    clack_elab_free(e);

    ClackCareer *c = clack_career_new(d, 9);
    ClackCareerError err;
    char *snap = NULL;
    CHECK(!clack_career_build(c, des, "ADDER", "ADD", &snap, NULL, &err));
    CHECK_STR_EQ(err.code, "not_available"); /* era 0 */
    c->era = 1;
    /* 12 relays, 8 switches, 5 lamps, 9 pulldowns. */
    int64_t cost = 12 * 300 + 8 * 100 + 5 * 50 + 9 * 20;
    CHECK_INT_EQ(clack_career_parts_cost(d, des, "ADDER"), cost);
    CHECK(!clack_career_build(c, des, "ADDER", "ADD", &snap, NULL, &err));
    CHECK_STR_EQ(err.code, "not_enough_money");
    c->money = 10000;
    uint32_t id = 0;
    CHECK(clack_career_build(c, des, "ADDER", "ADD", &snap, &id, &err));
    CHECK_INT_EQ(id, 1);
    CHECK_INT_EQ(c->money, 10000 - cost);
    CHECK(snap && strstr(snap, "chip ADDER") != NULL);
    char *snap2 = NULL;
    CHECK(!clack_career_build(c, des, "ADDER", "ADD", &snap2, NULL, &err));
    CHECK_STR_EQ(err.code, "already_exists");
    CHECK(snap2 == NULL);

    int32_t msum4 = clack_career_find_job(d, "msum4");
    CHECK(!clack_career_job_open(c, (uint32_t)msum4));
    ClackCommissionReport rep;
    CHECK(!clack_career_commission(c, "ADD", snap, "sum1", "ADD4", add4_sheet, NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "not_available"); /* work for people */
    CHECK(!clack_career_commission(c, "ADD", snap, "msum4", "BAD",
                                   "sheet B\n input a : switches S0..S3\n"
                                   " input b : switches S4..S7\n output s : lamps L0..L3\nend\n",
                                   NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "bad_sheet");
    CHECK(strstr(err.message, "too few for answers up to 30") != NULL);
    CHECK_INT_EQ(rep.line, 4);
    CHECK(!clack_career_commission(c, "ADD", snap, "msum4", "BAD",
                                   "sheet B\n input a : switches S0..S3\n"
                                   " input b : switches S4..S7\n output s : lamps L0..L3 L9\nend\n",
                                   NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "bad_sheet");
    CHECK(strstr(err.message, "lamp L9") != NULL);

    CHECK(clack_career_commission(c, "ADD", snap, "msum4", "ADD4", add4_sheet, NULL, &rep, &err));
    if (err.code)
        CHECK_STR_EQ(err.message, "(no error)");
    CHECK_INT_EQ(rep.right, rep.samples);
    CHECK_INT_EQ(rep.samples, d->samples);
    /* Switches flipped at 1 s each, 5 lamps at 0.5 s, 3 s for the page. */
    CHECK(rep.ms_per_job > 5500 && rep.ms_per_job < 14000);
    CHECK(c->machines[0].commissioned);
    CHECK(clack_career_job_open(c, (uint32_t)msum4));

    /* An operator runs it and earns. */
    CHECK(clack_career_hire(c, "operator", &id, &err));
    CHECK_INT_EQ(c->staff[0].machine, 1);
    CHECK_INT_EQ(c->staff[0].state, CLACK_STAFF_TO_STACK);
    clack_career_advance(c, 10 * 60000);
    CHECK(c->machines[0].done > 10);
    CHECK_INT_EQ(c->staff[0].done, c->machines[0].done);
    /* Nobody answers the desk's pages, so the stack is full of work the
     * operator can't do, yet machine work keeps coming: they are kept busy
     * (trips of `take` pages, walking both ways). */
    CHECK_INT_EQ(c->n_stack, d->max_stack);
    uint64_t trip = 2 * d->walk_ms + d->take * c->machines[0].ms_per_job;
    uint64_t busy = 10 * 60000 / trip * d->take;
    CHECK(c->machines[0].done * 10 >= busy * 8);
    /* Operators only take machine work; nobody else does. */
    for (uint32_t i = 0; i < c->staff[0].n_pages; i++)
        CHECK_INT_EQ(c->staff[0].pages[i].job, msum4);

    /* Saved and loaded with its machine. */
    char *saved = clack_career_write(c);
    CHECK(strstr(saved, "machine 1 ADD ADDER") != NULL);
    ClackDataError derr;
    ClackCareer *r = clack_career_read(d, saved, &derr);
    CHECK(r != NULL);
    if (r) {
        CHECK_INT_EQ(r->n_machines, 1);
        CHECK(r->machines[0].commissioned);
        CHECK_INT_EQ(r->machines[0].ms_per_job, c->machines[0].ms_per_job);
        CHECK_INT_EQ(r->machines[0].job, msum4);
        CHECK_INT_EQ(r->staff[0].machine, 1);
        char *again = clack_career_write(r);
        CHECK_STR_EQ(again, saved);
        free(again);
    }
    clack_career_free(r);
    free(saved);
    CHECK(clack_career_read(d, "# clackworks career v1\nstaff 1 operator 0 7\n", &derr) == NULL);

    /* Firing the operator leaves the machine idle until someone is hired. */
    CHECK(clack_career_fire(c, c->staff[0].id, &err));
    c->money = 10000;
    CHECK(clack_career_hire(c, "operator", NULL, &err));
    CHECK_INT_EQ(c->staff[0].machine, 1);
    CHECK(clack_career_hire(c, "operator", NULL, &err));
    CHECK_INT_EQ(c->staff[1].machine, 0); /* one operator per machine */
    CHECK_INT_EQ(c->staff[1].state, CLACK_STAFF_IDLE);
    free(snap);
    clack_career_free(c);
    clack_design_free(des);
    clack_career_data_free(d);
}

static void test_commission_failures(void)
{
    ClackCareerData *d = load();
    char *text = adder4(true);
    ClackDesign *des = design(text);
    free(text);
    ClackCareer *c = era1_career(d, 10000);
    ClackCareerError err;
    char *snap = NULL;
    CHECK(clack_career_build(c, des, "ADDER", "BROKEN", &snap, NULL, &err));
    ClackCommissionReport rep;
    CHECK(!clack_career_commission(c, "BROKEN", snap, "msum4", "ADD4", add4_sheet, NULL, &rep,
                                   &err));
    CHECK_STR_EQ(err.code, "commission_failed");
    CHECK(rep.right < rep.samples);
    CHECK(strstr(rep.first_failure, "the lamps showed") != NULL);
    CHECK(!c->machines[0].commissioned);
    CHECK(!clack_career_commission(c, "NOPE", snap, "msum4", "ADD4", add4_sheet, NULL, &rep,
                                   &err));
    CHECK_STR_EQ(err.code, "not_found");
    CHECK(!clack_career_commission(c, "BROKEN", "garbage", "msum4", "ADD4", add4_sheet, NULL,
                                   &rep, &err));
    CHECK_STR_EQ(err.code, "design_errors");
    /* The sheet names a button that is a switch. */
    CHECK(!clack_career_commission(c, "BROKEN", snap, "msum4", "X",
                                   "sheet X\n input a : switches S0..S3\n"
                                   " input b : switches S4..S7\n start : press S0\n"
                                   " output s : lamps L0..L4\nend\n",
                                   NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "bad_sheet");
    CHECK(strstr(err.message, "push button S0") != NULL);
    CHECK_INT_EQ(rep.line, 4);
    free(snap);
    clack_career_free(c);
    clack_design_free(des);
    clack_career_data_free(d);
}

/* ------------------------------------------------------------------------ */
/* The career.* commands                                                     */

#define DIR_C "clack_unit_career"

static void clean_dir(void)
{
    const char *files[] = {"project.clack", "career.clack", "chips/AND.chip", "chips/OR.chip",
                           "chips/CMOS.chip", "chips/WRAP.chip"};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        char path[256];
        snprintf(path, sizeof path, "%s/%s", DIR_C, files[i]);
        clack_fs_remove(path);
    }
}

static cJSON *run(ClackSession *s, const char *cmd, const char *args_json, ClackError *err)
{
    cJSON *args = args_json ? cJSON_Parse(args_json) : NULL;
    cJSON *result = cJSON_CreateObject();
    clack_error_clear(err);
    bool ok = clack_command_run(s, cmd, args, result, err);
    cJSON_Delete(args);
    if (!ok) {
        cJSON_Delete(result);
        return NULL;
    }
    return result;
}

static bool run_ok(ClackSession *s, const char *cmd, const char *args_json)
{
    ClackError err;
    cJSON *r = run(s, cmd, args_json, &err);
    if (!r)
        CHECK_STR_EQ(err.message, "(no error)");
    cJSON_Delete(r);
    return r != NULL;
}

static const char *run_err(ClackSession *s, const char *cmd, const char *args_json)
{
    static ClackError err;
    cJSON *r = run(s, cmd, args_json, &err);
    CHECK(r == NULL);
    cJSON_Delete(r);
    return err.code ? err.code : "(none)";
}

static double num(const cJSON *o, const char *key)
{
    return cJSON_GetNumberValue(cJSON_GetObjectItem(o, key));
}

static void test_career_commands(void)
{
    clean_dir();
    ClackSession *s = clack_session_new();
    CHECK_STR_EQ(run_err(s, "career.status", NULL), "no_career");
    CHECK(run_ok(s, "project.new", "{\"path\": \"" DIR_C "\"}"));
    CHECK(run_ok(s, "career.start", NULL));
    CHECK_STR_EQ(run_err(s, "career.start", NULL), CLACK_ERR_EXISTS);

    /* Write the gates and reach era 1 (by hand: earning $200 takes a while). */
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "text", relay_gates);
    char *json = cJSON_PrintUnformatted(args);
    CHECK(run_ok(s, "chip.write", json));
    free(json);
    cJSON_Delete(args);
    CHECK_STR_EQ(run_err(s, "career.grant.submit", "{\"grant\": \"relay_and\", \"chip\": \"AND\"}"),
                 "not_available");
    s->project->career->money = 25000;
    CHECK(run_ok(s, "career.shop.buy", "{\"item\": \"relay_kit\"}"));
    CHECK_STR_EQ(run_err(s, "career.shop.buy", "{\"item\": \"relay_kit\"}"), "already_owned");

    ClackError err;
    cJSON *r = run(s, "career.grant.submit", "{\"grant\": \"relay_and\", \"chip\": \"AND\"}", &err);
    CHECK(r != NULL);
    CHECK_INT_EQ(num(r, "paid"), 10);
    CHECK_INT_EQ(num(r, "money"), 60);
    cJSON_Delete(r);
    r = run(s, "career.grant.submit", "{\"grant\": \"relay_or\", \"chip\": \"AND\"}", &err);
    CHECK(r == NULL);
    CHECK_STR_EQ(err.code, "test_failed");
    CHECK(strstr(err.message, "checks failed") != NULL);
    CHECK_STR_EQ(run_err(s, "career.grant.submit", "{\"grant\": \"relay_not\", \"chip\": \"WRAP\"}"),
                 "not_era_legal");
    CHECK(run_ok(s, "career.staff.hire", "{\"role\": \"operator\"}"));
    CHECK(run_ok(s, "career.advance", "{\"time\": \"61s\"}"));
    r = run(s, "career.status", NULL, &err);
    int64_t money = (int64_t)(num(r, "money") * 100 + 0.5);
    CHECK_INT_EQ(num(r, "era"), 1);
    CHECK_INT_EQ(num(r, "staff"), 1);
    cJSON_Delete(r);
    CHECK(run_ok(s, "project.save", NULL));
    clack_session_free(s);

    /* The career comes back with the project. */
    s = clack_session_new();
    CHECK(run_ok(s, "project.open", "{\"path\": \"" DIR_C "\"}"));
    r = run(s, "project.info", NULL, &err);
    CHECK_STR_EQ(cJSON_GetStringValue(cJSON_GetObjectItem(r, "mode")), "career");
    cJSON_Delete(r);
    r = run(s, "career.status", NULL, &err);
    CHECK_INT_EQ((int64_t)(num(r, "money") * 100 + 0.5), money);
    CHECK_INT_EQ(num(r, "era"), 1);
    cJSON_Delete(r);
    r = run(s, "career.grants.list", NULL, &err);
    const cJSON *g = cJSON_GetArrayItem(cJSON_GetObjectItem(r, "grants"), 0);
    CHECK_STR_EQ(cJSON_GetStringValue(cJSON_GetObjectItem(g, "grant")), "relay_and");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(g, "paid")));
    cJSON_Delete(r);
    clack_session_free(s);
    clean_dir();
}

#define DIR_M "clack_unit_machines"

static void clean_machines_dir(void)
{
    const char *files[] = {"project.clack", "career.clack", "chips/ADDER.chip",
                           "sheets/ADD4.sheet", "machines/ADD.machine"};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        char path[256];
        snprintf(path, sizeof path, "%s/%s", DIR_M, files[i]);
        clack_fs_remove(path);
    }
}

static char *json_args(const char *k1, const char *v1, const char *k2, const char *v2)
{
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, k1, v1);
    if (k2)
        cJSON_AddStringToObject(a, k2, v2);
    char *json = cJSON_PrintUnformatted(a);
    cJSON_Delete(a);
    return json;
}

static void test_machine_commands(void)
{
    clean_machines_dir();
    ClackSession *s = clack_session_new();
    CHECK(run_ok(s, "project.new", "{\"path\": \"" DIR_M "\"}"));
    CHECK_STR_EQ(run_err(s, "career.sheet.list", NULL), "no_career");
    CHECK(run_ok(s, "career.start", NULL));
    char *text = adder4(false);
    char *json = json_args("text", text, NULL, NULL);
    CHECK(run_ok(s, "chip.write", json));
    free(json);
    free(text);
    CHECK(run_ok(s, "project.settings.set", "{\"top\": \"ADDER\"}"));

    /* A sheet with a mistake, then the right one (waiting a moment to read). */
    json = json_args("name", "ADD4", "text", "sheet ADD4\n  input a : lamps L0\nend\n");
    ClackError err;
    CHECK(run(s, "career.sheet.write", json, &err) == NULL);
    CHECK_STR_EQ(err.code, CLACK_ERR_SYNTAX);
    CHECK_STR_EQ(err.where, "text:2");
    free(json);
    char sheet[512];
    snprintf(sheet, sizeof sheet, "%s", add4_sheet);
    char *end = strstr(sheet, "end\n");
    snprintf(end, sizeof sheet - (size_t)(end - sheet), "  start : wait 100ms\nend\n");
    json = json_args("name", "ADD4", "text", sheet);
    CHECK(run_ok(s, "career.sheet.write", json));
    free(json);
    CHECK_STR_EQ(run_err(s, "career.sheet.read", "{\"name\": \"NOPE\"}"), CLACK_ERR_NOT_FOUND);

    CHECK_STR_EQ(run_err(s, "career.machine.build", "{\"name\": \"ADD\"}"), "not_available");
    s->project->career->era = 1;
    s->project->career->money = 10000;
    cJSON *r = run(s, "career.machine.build", "{\"name\": \"ADD\"}", &err);
    CHECK(r != NULL);
    CHECK_STR_EQ(cJSON_GetStringValue(cJSON_GetObjectItem(r, "chip")), "ADDER");
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(r, "commissioned")));
    cJSON_Delete(r);
    CHECK_STR_EQ(run_err(s, "career.machine.commission",
                         "{\"machine\": \"ADD\", \"sheet\": \"NOPE\", \"job\": \"msum4\"}"),
                 CLACK_ERR_NOT_FOUND);
    r = run(s, "career.machine.commission",
            "{\"machine\": \"ADD\", \"sheet\": \"ADD4\", \"job\": \"msum4\"}", &err);
    CHECK(r != NULL);
    if (!r)
        CHECK_STR_EQ(err.message, "(no error)");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(r, "commissioned")));
    CHECK_INT_EQ(num(r, "right"), num(r, "samples"));
    CHECK(cJSON_IsNull(cJSON_GetObjectItem(r, "operator")));
    cJSON_Delete(r);
    CHECK(run_ok(s, "career.staff.hire", "{\"role\": \"operator\"}"));
    CHECK(run_ok(s, "career.advance", "{\"time\": \"300s\"}"));
    r = run(s, "career.machine.list", NULL, &err);
    const cJSON *m = cJSON_GetArrayItem(cJSON_GetObjectItem(r, "machines"), 0);
    CHECK_INT_EQ(num(m, "operator"), 1);
    CHECK(num(m, "jobs_done") > 0);
    CHECK_STR_EQ(cJSON_GetStringValue(cJSON_GetObjectItem(m, "sheet")), "ADD4");
    cJSON_Delete(r);
    CHECK(run_ok(s, "project.save", NULL));
    clack_session_free(s);

    /* Back again: the machine, its design and the sheet. */
    s = clack_session_new();
    CHECK(run_ok(s, "project.open", "{\"path\": \"" DIR_M "\"}"));
    r = run(s, "career.machine.list", NULL, &err);
    m = cJSON_GetArrayItem(cJSON_GetObjectItem(r, "machines"), 0);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(m, "commissioned")));
    cJSON_Delete(r);
    r = run(s, "career.sheet.list", NULL, &err);
    CHECK_STR_EQ(cJSON_GetStringValue(cJSON_GetArrayItem(cJSON_GetObjectItem(r, "sheets"), 0)),
                 "ADD4");
    cJSON_Delete(r);
    /* Commissioning again uses the frozen copy, even with the design gone. */
    CHECK(run_ok(s, "chip.delete", "{\"name\": \"ADDER\"}"));
    CHECK(run_ok(s, "career.machine.commission",
                 "{\"machine\": \"ADD\", \"sheet\": \"ADD4\", \"job\": \"msum4\"}"));
    clack_session_free(s);

    /* A machine without its design file can't be opened. */
    clack_fs_remove(DIR_M "/machines/ADD.machine");
    s = clack_session_new();
    CHECK_STR_EQ(run_err(s, "project.open", "{\"path\": \"" DIR_M "\"}"), CLACK_ERR_IO);
    clack_session_free(s);
    clean_machines_dir();
}

static void test_money_format(void)
{
    char s[32];
    clack_format_money(s, sizeof s, 1250);
    CHECK_STR_EQ(s, "12.50");
    clack_format_money(s, sizeof s, -5);
    CHECK_STR_EQ(s, "-0.05");
    clack_format_money(s, sizeof s, 0);
    CHECK_STR_EQ(s, "0.00");
}

void suite_career(void)
{
    RUN_TEST(test_data_loads);
    RUN_TEST(test_opening_and_determinism);
    RUN_TEST(test_always_work);
    RUN_TEST(test_answering);
    RUN_TEST(test_work_opens_up);
    RUN_TEST(test_staff);
    RUN_TEST(test_save_and_load);
    RUN_TEST(test_grants);
    RUN_TEST(test_sheets);
    RUN_TEST(test_build_and_commission);
    RUN_TEST(test_commission_failures);
    RUN_TEST(test_career_commands);
    RUN_TEST(test_machine_commands);
    RUN_TEST(test_money_format);
}
