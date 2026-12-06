/* Tier-0 tests: transistor, diode and tube logic, charge, X, fights, shorts,
 * latches and flip-flops (design.md §5, milestone M1). */
#include "circuits.h"
#include "suites.h"
#include "testlib.h"

#define V(sim, n) clack_sim_value((sim), (n))

static bool has_diag(const ClackSim *sim, ClackDiagKind kind, uint32_t index)
{
    for (uint32_t i = 0; i < clack_sim_diag_count(sim); i++) {
        const ClackDiag *d = clack_sim_diag(sim, i);
        if (d->kind == kind && d->index == index)
            return true;
    }
    return false;
}

/* ------------------------------------------------------------------------ */
/* Gates                                                                     */

static void test_nmos_inverter_with_pullup(void)
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
    tc_nmos_inv(nl, a, y);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    tc_set(sim, a, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, y), CLACK_1);
    tc_set(sim, a, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, y), CLACK_0); /* the transistor overpowers the pull-up */
    CHECK_INT_EQ(clack_sim_diag_count(sim), 0);

    clack_sim_free(sim);
    clack_netlist_free(nl);
}

/* Checks a 2-input gate against its truth table: expect[a][b]. */
static void check_gate2(void (*build)(ClackNetlist *, ClackNode, ClackNode, ClackNode),
                        const ClackValue expect[2][2])
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), b = tc_input(nl, "B"), y = clack_netlist_add_node(nl, "Y");
    build(nl, a, b, y);
    ClackSim *sim = tc_start(nl, 7, CLACK_INIT_RANDOM);
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) {
            tc_set(sim, a, i ? CLACK_IN_1 : CLACK_IN_0);
            tc_set(sim, b, j ? CLACK_IN_1 : CLACK_IN_0);
            CHECK_INT_EQ(V(sim, y), expect[i][j]);
        }
    CHECK_INT_EQ(clack_sim_diag_count(sim), 0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void inv_as_gate2(ClackNetlist *nl, ClackNode a, ClackNode b, ClackNode y)
{
    (void)b;
    tc_cmos_inv(nl, a, y);
}

static void diode_and(ClackNetlist *nl, ClackNode a, ClackNode b, ClackNode y)
{
    /* Diode logic: the output is pulled up, and any input at 0 pulls it down
     * through its diode (cathode on the input). */
    clack_netlist_add_resistor(nl, CLACK_VDD, y, CLACK_R_MEDIUM);
    clack_netlist_add_diode(nl, y, a);
    clack_netlist_add_diode(nl, y, b);
}

static void diode_or(ClackNetlist *nl, ClackNode a, ClackNode b, ClackNode y)
{
    clack_netlist_add_resistor(nl, y, CLACK_GND, CLACK_R_MEDIUM);
    clack_netlist_add_diode(nl, a, y);
    clack_netlist_add_diode(nl, b, y);
}

static void triode_nand(ClackNetlist *nl, ClackNode a, ClackNode b, ClackNode y)
{
    /* Two triodes in series below a plate load resistor. */
    ClackNode mid = clack_netlist_add_node(nl, NULL);
    clack_netlist_add_resistor(nl, CLACK_VDD, y, CLACK_R_MEDIUM);
    clack_netlist_add_triode(nl, y, a, mid);
    clack_netlist_add_triode(nl, mid, b, CLACK_GND);
}

static void test_gate_truth_tables(void)
{
    static const ClackValue inv[2][2] = {{CLACK_1, CLACK_1}, {CLACK_0, CLACK_0}};
    static const ClackValue nand[2][2] = {{CLACK_1, CLACK_1}, {CLACK_1, CLACK_0}};
    static const ClackValue nor[2][2] = {{CLACK_1, CLACK_0}, {CLACK_0, CLACK_0}};
    static const ClackValue and[2][2] = {{CLACK_0, CLACK_0}, {CLACK_0, CLACK_1}};
    static const ClackValue or[2][2] = {{CLACK_0, CLACK_1}, {CLACK_1, CLACK_1}};
    check_gate2(inv_as_gate2, inv);
    check_gate2(tc_cmos_nand2, nand);
    check_gate2(tc_cmos_nor2, nor);
    check_gate2(diode_and, and);
    check_gate2(diode_or, or);
    check_gate2(triode_nand, nand);
}

static void test_triode_inverter(void)
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode g = tc_input(nl, "G"), p = clack_netlist_add_node(nl, "P");
    clack_netlist_add_resistor(nl, CLACK_VDD, p, CLACK_R_MEDIUM);
    clack_netlist_add_triode(nl, p, g, CLACK_GND);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);
    tc_set(sim, g, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, p), CLACK_1);
    tc_set(sim, g, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, p), CLACK_0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_diode_blocks_reverse(void)
{
    /* A diode pointing away from the output can't pull it up: the output
     * keeps whatever its pull-down gives it. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
    clack_netlist_add_diode(nl, y, a); /* cathode on the input */
    clack_netlist_add_resistor(nl, y, CLACK_GND, CLACK_R_MEDIUM);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);
    tc_set(sim, a, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, y), CLACK_0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_two_level_diode_logic(void)
{
    /* (A AND B) OR C in diode logic. The AND's pull-up is ten times stronger
     * than the OR's pull-down, so the OR doesn't drag it down. When the AND
     * output is held at 0 by an input, no 1 passes its diode into the OR,
     * even though the AND's pull-up offers a path to one. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), b = tc_input(nl, "B"), c = tc_input(nl, "C");
    ClackNode and = clack_netlist_add_node(nl, "AND"), y = clack_netlist_add_node(nl, "Y");
    clack_netlist_add_resistor(nl, CLACK_VDD, and, CLACK_KOHM(10));
    clack_netlist_add_diode(nl, and, a);
    clack_netlist_add_diode(nl, and, b);
    clack_netlist_add_diode(nl, and, y);
    clack_netlist_add_diode(nl, c, y);
    clack_netlist_add_resistor(nl, y, CLACK_GND, CLACK_R_MEDIUM);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_ZERO);
    for (int i = 0; i < 8; i++) {
        int va = i & 1, vb = (i >> 1) & 1, vc = (i >> 2) & 1;
        tc_set(sim, a, va ? CLACK_IN_1 : CLACK_IN_0);
        tc_set(sim, b, vb ? CLACK_IN_1 : CLACK_IN_0);
        tc_set(sim, c, vc ? CLACK_IN_1 : CLACK_IN_0);
        CHECK_INT_EQ(V(sim, and), va & vb);
        CHECK_INT_EQ(V(sim, y), (va & vb) | vc);
    }
    CHECK_INT_EQ(clack_sim_diag_count(sim), 0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

/* ------------------------------------------------------------------------ */
/* Timing                                                                    */

static void test_unit_delay_chain(void)
{
    /* Four inverters: the output follows the input exactly 4 ticks later. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A");
    ClackNode n[5];
    n[0] = a;
    for (int i = 1; i <= 4; i++) {
        n[i] = clack_netlist_add_node(nl, NULL);
        tc_cmos_inv(nl, n[i - 1], n[i]);
    }
    ClackSim *sim = tc_start_unit(nl, 3);
    tc_set(sim, a, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, n[4]), CLACK_0);

    uint64_t t0 = clack_sim_time(sim);
    CHECK(clack_sim_set_input(sim, a, CLACK_IN_1));
    clack_sim_run_until(sim, t0 + 3);
    CHECK_INT_EQ(V(sim, n[3]), CLACK_0);
    CHECK_INT_EQ(V(sim, n[4]), CLACK_0);
    clack_sim_run_until(sim, t0 + 4);
    CHECK_INT_EQ(V(sim, n[4]), CLACK_1);
    CHECK(clack_sim_settle(sim, TC_LONG));

    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_inertial_delay_swallows_short_pulse(void)
{
    /* A pulse that reverts before the first gate's delay is over never gets
     * through: the pending change is cancelled. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
    ClackNode z = clack_netlist_add_node(nl, "Z");
    tc_cmos_inv(nl, a, y);
    tc_cmos_inv(nl, y, z);
    ClackSim *sim = tc_start_unit(nl, 3);
    tc_set(sim, a, CLACK_IN_0);

    uint64_t t0 = clack_sim_time(sim);
    CHECK(clack_sim_set_input(sim, a, CLACK_IN_1));
    clack_sim_run_until(sim, t0); /* Y's change is now pending for t0 + 1 */
    CHECK(clack_sim_set_input(sim, a, CLACK_IN_0));
    clack_sim_run_until(sim, t0); /* ...and cancelled */
    for (uint64_t t = t0 + 1; t < t0 + 5; t++) {
        clack_sim_run_until(sim, t);
        CHECK_INT_EQ(V(sim, y), CLACK_1);
        CHECK_INT_EQ(V(sim, z), CLACK_0);
    }
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_ring_oscillator_never_settles(void)
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode n[3];
    for (int i = 0; i < 3; i++)
        n[i] = clack_netlist_add_node(nl, NULL);
    for (int i = 0; i < 3; i++)
        tc_cmos_inv(nl, n[i], n[(i + 1) % 3]);
    ClackSim *sim = tc_start_unit(nl, 5);
    CHECK(!clack_sim_settle(sim, 1000));

    /* It really toggles: with unit delays, period = 2 x 3 ticks. */
    int changes = 0;
    ClackValue last = V(sim, n[0]);
    for (uint64_t t = clack_sim_time(sim) + 1, end = t + 60; t <= end; t++) {
        clack_sim_run_until(sim, t);
        if (V(sim, n[0]) != last)
            changes++;
        last = V(sim, n[0]);
        CHECK(last != CLACK_X);
    }
    CHECK_INT_EQ(changes, 20);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

/* ------------------------------------------------------------------------ */
/* Charge, X, fights and shorts                                              */

static void test_dynamic_node_holds_charge(void)
{
    /* D -> pass transistor (gate G) -> S. With the transistor off, S is
     * driven by nothing and keeps its last value. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode d = tc_input(nl, "D"), g = tc_input(nl, "G"), s = clack_netlist_add_node(nl, "S");
    ClackNode q = clack_netlist_add_node(nl, "Q");
    clack_netlist_add_nmos(nl, g, d, s, 1);
    tc_cmos_inv(nl, s, q);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    tc_set(sim, g, CLACK_IN_1);
    tc_set(sim, d, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, s), CLACK_1);
    tc_set(sim, g, CLACK_IN_0);
    tc_set(sim, d, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, s), CLACK_1);
    CHECK_INT_EQ(V(sim, q), CLACK_0);
    tc_set(sim, g, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, s), CLACK_0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_charge_sharing_bigger_capacitance_wins(void)
{
    /* Big (drives 3 gates) and Small (drives 1) hold opposite values, then a
     * transistor joins them: Big's charge wins. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode d1 = tc_input(nl, "D1"), d2 = tc_input(nl, "D2");
    ClackNode g1 = tc_input(nl, "G1"), g2 = tc_input(nl, "G2"), j = tc_input(nl, "J");
    ClackNode big = clack_netlist_add_node(nl, "Big"), small = clack_netlist_add_node(nl, "Small");
    clack_netlist_add_nmos(nl, g1, d1, big, 1);
    clack_netlist_add_nmos(nl, g2, d2, small, 1);
    clack_netlist_add_nmos(nl, j, big, small, 1);
    for (int i = 0; i < 3; i++)
        tc_cmos_inv(nl, big, clack_netlist_add_node(nl, NULL));
    tc_cmos_inv(nl, small, clack_netlist_add_node(nl, NULL));
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    tc_set(sim, j, CLACK_IN_0);
    tc_set(sim, g1, CLACK_IN_1);
    tc_set(sim, g2, CLACK_IN_1);
    tc_set(sim, d1, CLACK_IN_1);
    tc_set(sim, d2, CLACK_IN_0);
    tc_set(sim, g1, CLACK_IN_0);
    tc_set(sim, g2, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, big), CLACK_1);
    CHECK_INT_EQ(V(sim, small), CLACK_0);
    tc_set(sim, j, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, big), CLACK_1);
    CHECK_INT_EQ(V(sim, small), CLACK_1);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_x_input_gives_x_output(void)
{
    /* In strict mode a floating input starts X, and so does the inverter
     * after it; driving the input resolves both. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
    tc_cmos_inv(nl, a, y);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_X);
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK_INT_EQ(V(sim, a), CLACK_X);
    CHECK_INT_EQ(V(sim, y), CLACK_X);
    tc_set(sim, a, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, y), CLACK_1);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_x_that_does_not_matter(void)
{
    /* A NAND with one input at 0 outputs 1 whatever the other input is,
     * even X. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), b = tc_input(nl, "B"), y = clack_netlist_add_node(nl, "Y");
    tc_cmos_nand2(nl, a, b, y);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_X);
    tc_set(sim, a, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, b), CLACK_X);
    CHECK_INT_EQ(V(sim, y), CLACK_1);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_fight_and_ratio(void)
{
    /* Y is pulled to 1 through R1 and to 0 through R0. */
    struct {
        ClackOhms r1, r0;
        ClackValue expect;
    } cases[] = {
        {CLACK_KOHM(10), CLACK_KOHM(10), CLACK_X},  /* equal: a fight */
        {CLACK_KOHM(10), CLACK_KOHM(30), CLACK_X},  /* 3x: still a fight */
        {CLACK_KOHM(10), CLACK_KOHM(40), CLACK_1},  /* 4x: the 1 wins */
        {CLACK_KOHM(100), CLACK_KOHM(10), CLACK_0}, /* 10x: the 0 wins */
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        ClackNetlist *nl = clack_netlist_new();
        ClackNode y = clack_netlist_add_node(nl, "Y");
        clack_netlist_add_resistor(nl, CLACK_VDD, y, cases[i].r1);
        clack_netlist_add_resistor(nl, y, CLACK_GND, cases[i].r0);
        ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);
        CHECK(clack_sim_settle(sim, TC_LONG));
        CHECK_INT_EQ(V(sim, y), cases[i].expect);
        CHECK(has_diag(sim, CLACK_DIAG_FIGHT, y) == (cases[i].expect == CLACK_X));
        clack_sim_free(sim);
        clack_netlist_free(nl);
    }
}

static void test_short_circuit(void)
{
    /* Two strong drivers in opposite directions: X, and a short is reported
     * once, with its node. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), b = tc_input(nl, "B"), y = clack_netlist_add_node(nl, "Y");
    clack_netlist_add_resistor(nl, a, y, CLACK_OHM(1));
    clack_netlist_add_resistor(nl, b, y, CLACK_OHM(1));
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);
    tc_set(sim, a, CLACK_IN_1);
    tc_set(sim, b, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, y), CLACK_1);
    CHECK(!has_diag(sim, CLACK_DIAG_SHORT, y));
    tc_set(sim, b, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, y), CLACK_X);
    CHECK(has_diag(sim, CLACK_DIAG_SHORT, y));
    CHECK_INT_EQ(clack_sim_diag_count(sim), 1);
    tc_set(sim, a, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, y), CLACK_0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

/* ------------------------------------------------------------------------ */
/* Memory: latches and flip-flops                                            */

typedef struct {
    ClackNetlist *nl;
    ClackNode s, r, q, qb;
} SrLatch;

static SrLatch sr_latch(void)
{
    SrLatch l;
    l.nl = clack_netlist_new();
    l.s = tc_input(l.nl, "S");
    l.r = tc_input(l.nl, "R");
    l.q = clack_netlist_add_node(l.nl, "Q");
    l.qb = clack_netlist_add_node(l.nl, "Qb");
    tc_cmos_nor2(l.nl, l.r, l.qb, l.q);
    tc_cmos_nor2(l.nl, l.s, l.q, l.qb);
    return l;
}

static void test_sr_latch(void)
{
    SrLatch l = sr_latch();
    ClackSim *sim = tc_start(l.nl, 1, CLACK_INIT_RANDOM);
    tc_set(sim, l.s, CLACK_IN_0);
    tc_set(sim, l.r, CLACK_IN_0);

    tc_set(sim, l.s, CLACK_IN_1);
    tc_set(sim, l.s, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, l.q), CLACK_1);
    CHECK_INT_EQ(V(sim, l.qb), CLACK_0);
    tc_set(sim, l.r, CLACK_IN_1);
    tc_set(sim, l.r, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, l.q), CLACK_0);
    CHECK_INT_EQ(V(sim, l.qb), CLACK_1);
    clack_sim_free(sim);
    clack_netlist_free(l.nl);
}

static void test_latch_wakes_up_in_an_arbitrary_state(void)
{
    /* Unit timing: with S = R = 0 at power-on, a latch must settle into one
     * of its two states (never oscillate), and which one depends on the
     * seed. */
    int seen_q0 = 0, seen_q1 = 0;
    for (uint64_t seed = 1; seed <= 32; seed++) {
        SrLatch l = sr_latch();
        ClackSimParams p;
        clack_sim_params_default(&p);
        p.seed = seed;
        p.timing = CLACK_TIMING_UNIT;
        p.init = CLACK_INIT_RANDOM;
        ClackSim *sim = clack_sim_new(l.nl, &p);
        clack_sim_set_input(sim, l.s, CLACK_IN_0);
        clack_sim_set_input(sim, l.r, CLACK_IN_0);
        clack_sim_power(sim, true);
        CHECK(clack_sim_settle(sim, TC_LONG));
        ClackValue q = V(sim, l.q), qb = V(sim, l.qb);
        CHECK((q == CLACK_0 && qb == CLACK_1) || (q == CLACK_1 && qb == CLACK_0));
        seen_q0 += q == CLACK_0;
        seen_q1 += q == CLACK_1;
        clack_sim_free(sim);
        clack_netlist_free(l.nl);
    }
    CHECK(seen_q0 > 0);
    CHECK(seen_q1 > 0);
}

static void test_same_seed_same_state(void)
{
    ClackValue first = CLACK_X;
    for (int run = 0; run < 3; run++) {
        SrLatch l = sr_latch();
        ClackSimParams p;
        clack_sim_params_default(&p);
        p.seed = 12345;
        p.timing = CLACK_TIMING_UNIT;
        p.init = CLACK_INIT_RANDOM;
        ClackSim *sim = clack_sim_new(l.nl, &p);
        clack_sim_power(sim, true);
        CHECK(clack_sim_settle(sim, TC_LONG));
        if (run == 0)
            first = V(sim, l.q);
        else
            CHECK_INT_EQ(V(sim, l.q), first);
        clack_sim_free(sim);
        clack_netlist_free(l.nl);
    }
}

static void test_strict_mode_latch_stays_x_until_set(void)
{
    SrLatch l = sr_latch();
    ClackSimParams p;
    clack_sim_params_default(&p);
    p.init = CLACK_INIT_X;
    ClackSim *sim = clack_sim_new(l.nl, &p);
    clack_sim_set_input(sim, l.s, CLACK_IN_0);
    clack_sim_set_input(sim, l.r, CLACK_IN_0);
    clack_sim_power(sim, true);
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK_INT_EQ(V(sim, l.q), CLACK_X);
    tc_set(sim, l.s, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, l.q), CLACK_1);
    tc_set(sim, l.s, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, l.q), CLACK_1);
    clack_sim_free(sim);
    clack_netlist_free(l.nl);
}

/* A gated D latch from NAND gates: transparent while EN = 1. */
static void d_latch(ClackNetlist *nl, ClackNode d, ClackNode en, ClackNode q, ClackNode qb)
{
    ClackNode db = clack_netlist_add_node(nl, NULL);
    ClackNode s = clack_netlist_add_node(nl, NULL), r = clack_netlist_add_node(nl, NULL);
    tc_cmos_inv(nl, d, db);
    tc_cmos_nand2(nl, d, en, s);
    tc_cmos_nand2(nl, db, en, r);
    tc_cmos_nand2(nl, s, qb, q);
    tc_cmos_nand2(nl, r, q, qb);
}

static void test_d_latch(void)
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode d = tc_input(nl, "D"), en = tc_input(nl, "EN");
    ClackNode q = clack_netlist_add_node(nl, "Q"), qb = clack_netlist_add_node(nl, "Qb");
    d_latch(nl, d, en, q, qb);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    tc_set(sim, en, CLACK_IN_1);
    tc_set(sim, d, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, q), CLACK_1);
    tc_set(sim, d, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, q), CLACK_0); /* transparent */
    tc_set(sim, en, CLACK_IN_0);
    tc_set(sim, d, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, q), CLACK_0); /* holding */
    CHECK_INT_EQ(V(sim, qb), CLACK_1);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_master_slave_flip_flop(void)
{
    /* Master transparent while CLK = 0, slave while CLK = 1: Q takes D on
     * the rising edge of CLK and only then. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode d = tc_input(nl, "D"), clk = tc_input(nl, "CLK");
    ClackNode clkb = clack_netlist_add_node(nl, "CLKb");
    ClackNode m = clack_netlist_add_node(nl, "M"), mb = clack_netlist_add_node(nl, "Mb");
    ClackNode q = clack_netlist_add_node(nl, "Q"), qb = clack_netlist_add_node(nl, "Qb");
    tc_cmos_inv(nl, clk, clkb);
    d_latch(nl, d, clkb, m, mb);
    d_latch(nl, m, clk, q, qb);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    /* Clock a 0 in to start from a known state. */
    tc_set(sim, clk, CLACK_IN_0);
    tc_set(sim, d, CLACK_IN_0);
    tc_set(sim, clk, CLACK_IN_1);
    CHECK_INT_EQ(V(sim, q), CLACK_0);

    static const int data[] = {1, 1, 0, 1, 0, 0, 1};
    for (size_t i = 0; i < sizeof data / sizeof data[0]; i++) {
        ClackValue before = V(sim, q);
        tc_set(sim, clk, CLACK_IN_0);
        tc_set(sim, d, data[i] ? CLACK_IN_1 : CLACK_IN_0);
        CHECK_INT_EQ(V(sim, q), before); /* no change while the clock is low */
        tc_set(sim, clk, CLACK_IN_1);
        CHECK_INT_EQ(V(sim, q), data[i] ? CLACK_1 : CLACK_0);
        tc_set(sim, d, data[i] ? CLACK_IN_0 : CLACK_IN_1);
        CHECK_INT_EQ(V(sim, q), data[i] ? CLACK_1 : CLACK_0); /* nor while high */
    }
    CHECK_INT_EQ(clack_sim_diag_count(sim), 0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

/* ------------------------------------------------------------------------ */
/* Power                                                                     */

static void test_power_cycle(void)
{
    SrLatch l = sr_latch();
    ClackSim *sim = tc_start(l.nl, 9, CLACK_INIT_RANDOM);
    tc_set(sim, l.s, CLACK_IN_0);
    tc_set(sim, l.r, CLACK_IN_0);

    clack_sim_power(sim, false);
    CHECK(!clack_sim_powered(sim));
    CHECK_INT_EQ(V(sim, l.q), CLACK_X);
    CHECK_INT_EQ(V(sim, CLACK_VDD), CLACK_X);
    /* Inputs can be set while off and take effect at power-on. */
    CHECK(clack_sim_set_input(sim, l.s, CLACK_IN_1));
    clack_sim_power(sim, true);
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK_INT_EQ(V(sim, l.q), CLACK_1);
    CHECK_INT_EQ(V(sim, CLACK_VDD), CLACK_1);
    clack_sim_free(sim);
    clack_netlist_free(l.nl);
}

static void test_builder_errors(void)
{
    ClackNetlist *nl = clack_netlist_new();
    CHECK(clack_netlist_error(nl) == NULL);
    CHECK(clack_netlist_add_nmos(nl, 99, CLACK_VDD, CLACK_GND, 1) == CLACK_NONE);
    CHECK(clack_netlist_error(nl) != NULL);
    CHECK(clack_sim_new(nl, NULL) == NULL); /* a broken netlist can't be simulated */
    clack_netlist_free(nl);

    nl = clack_netlist_new();
    CHECK(!clack_netlist_mark_input(nl, CLACK_VDD));
    clack_netlist_free(nl);

    nl = clack_netlist_new();
    ClackNode n = clack_netlist_add_node(nl, "N");
    ClackSim *sim = clack_sim_new(nl, NULL);
    CHECK(!clack_sim_set_input(sim, n, CLACK_IN_1)); /* not an input */
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

void suite_switch(void)
{
    RUN_TEST(test_nmos_inverter_with_pullup);
    RUN_TEST(test_gate_truth_tables);
    RUN_TEST(test_triode_inverter);
    RUN_TEST(test_diode_blocks_reverse);
    RUN_TEST(test_two_level_diode_logic);
    RUN_TEST(test_unit_delay_chain);
    RUN_TEST(test_inertial_delay_swallows_short_pulse);
    RUN_TEST(test_ring_oscillator_never_settles);
    RUN_TEST(test_dynamic_node_holds_charge);
    RUN_TEST(test_charge_sharing_bigger_capacitance_wins);
    RUN_TEST(test_x_input_gives_x_output);
    RUN_TEST(test_x_that_does_not_matter);
    RUN_TEST(test_fight_and_ratio);
    RUN_TEST(test_short_circuit);
    RUN_TEST(test_sr_latch);
    RUN_TEST(test_latch_wakes_up_in_an_arbitrary_state);
    RUN_TEST(test_same_seed_same_state);
    RUN_TEST(test_strict_mode_latch_stays_x_until_set);
    RUN_TEST(test_d_latch);
    RUN_TEST(test_master_slave_flip_flop);
    RUN_TEST(test_power_cycle);
    RUN_TEST(test_builder_errors);
}
