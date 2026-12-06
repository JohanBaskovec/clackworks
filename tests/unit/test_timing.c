/* Tier-0 tests: physical timing, manufacturing variation, relay mechanics
 * and the diode level drop (design.md §5.2, §5.5 and §5.6, milestone M2). */
#include "circuits.h"
#include "fixmath.h"
#include "suites.h"
#include "testlib.h"

#define V(sim, n) clack_sim_value((sim), (n))

#define NS UINT64_C(1000)
#define US UINT64_C(1000000)
#define MS UINT64_C(1000000000)

static bool has_diag(const ClackSim *sim, ClackDiagKind kind, uint32_t index)
{
    for (uint32_t i = 0; i < clack_sim_diag_count(sim); i++) {
        const ClackDiag *d = clack_sim_diag(sim, i);
        if (d->kind == kind && d->index == index)
            return true;
    }
    return false;
}

/* Parameters with no manufacturing variation and no bounce: exact timings. */
static void exact_params(ClackSimParams *p)
{
    clack_sim_params_default(p);
    p->mismatch_milli = 0;
    p->jitter_milli = 0;
    p->contact_bounce = false;
}

/* Steps time forward until node n reads v; returns how long that took, or
 * UINT64_MAX if it didn't happen within max. */
static uint64_t time_to(ClackSim *sim, ClackNode n, ClackValue v, uint64_t step, uint64_t max)
{
    uint64_t t0 = clack_sim_time(sim);
    for (uint64_t t = t0; t <= t0 + max; t += step) {
        clack_sim_run_until(sim, t);
        if (V(sim, n) == v)
            return t - t0;
    }
    return UINT64_MAX;
}

/* Samples node n every `step` until `end` and returns the average period of
 * its rising edges (0 if fewer than three edges were seen). */
static uint64_t period(ClackSim *sim, ClackNode n, uint64_t end, uint64_t step)
{
    uint64_t first = 0, last = 0;
    uint32_t rises = 0;
    ClackValue prev = V(sim, n);
    for (uint64_t t = clack_sim_time(sim) + step; t <= end; t += step) {
        clack_sim_run_until(sim, t);
        ClackValue v = V(sim, n);
        if (prev == CLACK_0 && v == CLACK_1) {
            if (rises == 0)
                first = t;
            last = t;
            rises++;
        }
        prev = v;
    }
    return rises < 3 ? 0 : (last - first) / (rises - 1);
}

/* Counts every change of node n between now and `end`. */
static int changes(ClackSim *sim, ClackNode n, uint64_t end, uint64_t step)
{
    int count = 0;
    ClackValue prev = V(sim, n);
    for (uint64_t t = clack_sim_time(sim) + step; t <= end; t += step) {
        clack_sim_run_until(sim, t);
        count += V(sim, n) != prev;
        prev = V(sim, n);
    }
    return count;
}

static bool within(uint64_t x, uint64_t target, uint32_t percent)
{
    uint64_t tol = target * percent / 100;
    return x + tol >= target && x <= target + tol;
}

/* ------------------------------------------------------------------------ */
/* Arithmetic                                                                */

static void test_mul_div(void)
{
    CHECK(clack_mul_div(6, 7, 3) == 14);
    CHECK(clack_mul_div(0, UINT64_MAX, 5) == 0);
    CHECK(clack_mul_div(UINT64_MAX, 1, 1) == UINT64_MAX);
    /* The product doesn't fit in 64 bits, the result does. */
    CHECK(clack_mul_div(UINT64_C(1) << 40, UINT64_C(1) << 40, 1u << 31) == UINT64_C(1) << 49);
    CHECK(clack_mul_div(UINT64_MAX, 1000, 1000) == UINT64_MAX);
    CHECK(clack_mul_div(UINT64_MAX, 999, 1000) == UINT64_C(18428297329635842063));
    /* Saturates when the result doesn't fit. */
    CHECK(clack_mul_div(UINT64_MAX, 2, 1) == UINT64_MAX);
    CHECK(clack_mul_div(UINT64_MAX, UINT64_MAX, 3) == UINT64_MAX);
    CHECK(clack_scale_milli(2000, 690) == 1380);
    CHECK(clack_add_sat(UINT64_MAX - 1, 5) == UINT64_MAX);
}

/* ------------------------------------------------------------------------ */
/* Gate delays                                                               */

/* How long a CMOS inverter takes to fall, driving `fanout` inverters, with a
 * given width and output wire length. */
static uint64_t inverter_fall(uint32_t width, int fanout, uint64_t length_nm)
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
    clack_netlist_add_pmos(nl, a, CLACK_VDD, y, width);
    clack_netlist_add_nmos(nl, a, y, CLACK_GND, width);
    for (int i = 0; i < fanout; i++)
        tc_cmos_inv(nl, y, clack_netlist_add_node(nl, NULL));
    clack_netlist_set_length(nl, y, length_nm);
    ClackSimParams p;
    exact_params(&p);
    ClackSim *sim = tc_start_params(nl, &p);
    tc_set(sim, a, CLACK_IN_0);
    CHECK_INT_EQ(V(sim, y), CLACK_1);
    clack_sim_set_input(sim, a, CLACK_IN_1);
    uint64_t t = time_to(sim, y, CLACK_0, 1, 100 * NS);
    clack_sim_free(sim);
    clack_netlist_free(nl);
    return t;
}

static void test_inverter_delay(void)
{
    /* Falling through a 10 kOhm NMOS into 5 + 10 + 10 + 20 + 20 fF:
     * 0.69 x 10 kOhm x 65 fF = 448.5 ps. */
    CHECK_INT_EQ(inverter_fall(1, 1, 0), 448);
}

static void test_fanout_slows_a_gate(void)
{
    uint64_t one = inverter_fall(1, 1, 0), four = inverter_fall(1, 4, 0);
    CHECK(four > 2 * one);
    /* Each extra input adds 40 fF: 0.69 x 10 kOhm x 185 fF. */
    CHECK_INT_EQ(four, 1276);
}

static void test_wider_transistor_is_faster(void)
{
    /* Width 4 has a quarter of the resistance but four times the drain
     * capacitance of its own; against a big load it is much faster. */
    uint64_t w1 = inverter_fall(1, 8, 0), w4 = inverter_fall(4, 8, 0);
    CHECK(w4 * 2 < w1);
}

static void test_wire_length_slows_a_node(void)
{
    /* 1 mm of wire: 100 fF more and 7 ps of propagation. */
    uint64_t bare = inverter_fall(1, 1, 0), wired = inverter_fall(1, 1, 1000000);
    CHECK(wired > 2 * bare);
    CHECK_INT_EQ(wired, 448 + 690 + 7);
}

static void test_series_pull_down_is_slower(void)
{
    /* A NAND's output falls through two NMOS in series. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), b = tc_input(nl, "B"), y = clack_netlist_add_node(nl, "Y");
    tc_cmos_nand2(nl, a, b, y);
    tc_cmos_inv(nl, y, clack_netlist_add_node(nl, NULL));
    ClackSimParams p;
    exact_params(&p);
    ClackSim *sim = tc_start_params(nl, &p);
    tc_set(sim, a, CLACK_IN_1);
    tc_set(sim, b, CLACK_IN_0);
    clack_sim_set_input(sim, b, CLACK_IN_1);
    uint64_t nand = time_to(sim, y, CLACK_0, 1, 100 * NS);
    CHECK(nand > 2 * inverter_fall(1, 1, 0));
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_physical_inertial_delay(void)
{
    /* A pulse shorter than the first gate's delay never gets through; a
     * longer one does. */
    for (int longer = 0; longer <= 1; longer++) {
        ClackNetlist *nl = clack_netlist_new();
        ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
        ClackNode z = clack_netlist_add_node(nl, "Z");
        tc_cmos_inv(nl, a, y);
        tc_cmos_inv(nl, y, z);
        ClackSimParams p;
        exact_params(&p);
        ClackSim *sim = tc_start_params(nl, &p);
        tc_set(sim, a, CLACK_IN_0);
        uint64_t t0 = clack_sim_time(sim);
        clack_sim_set_input(sim, a, CLACK_IN_1);
        clack_sim_run_until(sim, t0 + (longer ? 2 * NS : 100));
        CHECK_INT_EQ(V(sim, z), longer ? CLACK_1 : CLACK_0);
        clack_sim_set_input(sim, a, CLACK_IN_0);
        CHECK_INT_EQ(changes(sim, z, t0 + 20 * NS, 10), longer ? 1 : 0);
        CHECK_INT_EQ(V(sim, z), CLACK_0);
        clack_sim_free(sim);
        clack_netlist_free(nl);
    }
}

/* ------------------------------------------------------------------------ */
/* Oscillators                                                               */

/* A ring of `stages` CMOS inverters, each also driving `extra` dummy
 * inverters; returns its period. */
static uint64_t mos_ring_period(int stages, int extra)
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode n[9];
    for (int i = 0; i < stages; i++)
        n[i] = clack_netlist_add_node(nl, NULL);
    for (int i = 0; i < stages; i++) {
        tc_cmos_inv(nl, n[i], n[(i + 1) % stages]);
        for (int j = 0; j < extra; j++)
            tc_cmos_inv(nl, n[i], clack_netlist_add_node(nl, NULL));
    }
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_ZERO);
    clack_sim_run_until(sim, 50 * NS); /* let it find its rhythm */
    uint64_t t = period(sim, n[0], 500 * NS, 5);
    CHECK(!clack_sim_failed(sim));
    clack_sim_free(sim);
    clack_netlist_free(nl);
    return t;
}

static void test_mos_ring_oscillator_period(void)
{
    /* Each stage rises through 20 kOhm and falls through 10 kOhm into
     * 65 fF: about 0.9 + 0.45 ns per stage and per period. */
    uint64_t p3 = mos_ring_period(3, 0), p5 = mos_ring_period(5, 0);
    CHECK(within(p3, 3 * 1345, 10));
    CHECK(within(p5, 5 * 1345, 10));
    /* Heavier loading slows it down. */
    uint64_t p3_loaded = mos_ring_period(3, 2);
    CHECK(within(p3_loaded, 3 * 1345 * 145 / 65, 10));
}

static void test_tube_ring_oscillator(void)
{
    /* Triode inverters with 100 kOhm plate resistors, each driving the next
     * grid (10 pF): about 690 ns up and 69 ns down per stage. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode n[3];
    for (int i = 0; i < 3; i++)
        n[i] = clack_netlist_add_node(nl, NULL);
    for (int i = 0; i < 3; i++) {
        clack_netlist_add_resistor(nl, CLACK_VDD, n[(i + 1) % 3], CLACK_R_MEDIUM);
        clack_netlist_add_triode(nl, n[(i + 1) % 3], n[i], CLACK_GND);
    }
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_ZERO);
    clack_sim_run_until(sim, 20 * US);
    uint64_t t = period(sim, n[0], 200 * US, 1 * NS);
    CHECK(within(t, 3 * (690 + 69) * NS, 10));
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

/* ------------------------------------------------------------------------ */
/* Relays                                                                    */

static void test_relay_pull_in_and_drop_out_times(void)
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
    uint32_t k = tc_relay(nl, a);
    clack_netlist_add_relay_pole(nl, k, CLACK_VDD, y, CLACK_NONE);
    clack_netlist_add_resistor(nl, y, CLACK_GND, CLACK_R_MEDIUM);
    ClackSimParams p;
    exact_params(&p);
    ClackSim *sim = tc_start_params(nl, &p);
    tc_set(sim, a, CLACK_IN_0);

    clack_sim_set_input(sim, a, CLACK_IN_1);
    uint64_t pull = time_to(sim, y, CLACK_1, 1 * US, 10 * MS);
    CHECK(within(pull, 5 * MS, 1));
    clack_sim_settle(sim, TC_LONG);
    clack_sim_set_input(sim, a, CLACK_IN_0);
    uint64_t drop = time_to(sim, y, CLACK_0, 1 * US, 10 * MS);
    /* The NO contact opens when the armature leaves, 1 ms before it lands. */
    CHECK(within(drop, 2 * MS, 1));
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_short_coil_pulse_does_not_move_relay(void)
{
    /* The coil is switched off again before the armature starts moving. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A");
    uint32_t k = tc_relay(nl, a);
    ClackSimParams p;
    exact_params(&p);
    ClackSim *sim = tc_start_params(nl, &p);
    tc_set(sim, a, CLACK_IN_0);
    uint64_t t0 = clack_sim_time(sim);
    clack_sim_set_input(sim, a, CLACK_IN_1);
    clack_sim_run_until(sim, t0 + 2 * MS);
    clack_sim_set_input(sim, a, CLACK_IN_0);
    for (uint64_t t = t0 + 2 * MS; t < t0 + 20 * MS; t += 100 * US) {
        clack_sim_run_until(sim, t);
        CHECK(!clack_sim_relay_pulled_in(sim, k));
    }
    CHECK(clack_sim_settle(sim, TC_LONG));
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_break_before_make(void)
{
    /* While the armature is in transit, both NO and NC contacts are open. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A");
    ClackNode no = clack_netlist_add_node(nl, "NO"), nc = clack_netlist_add_node(nl, "NC");
    uint32_t k = tc_relay(nl, a);
    clack_netlist_add_relay_pole(nl, k, CLACK_VDD, no, nc);
    clack_netlist_add_resistor(nl, no, CLACK_GND, CLACK_R_MEDIUM);
    clack_netlist_add_resistor(nl, nc, CLACK_GND, CLACK_R_MEDIUM);
    ClackSimParams p;
    exact_params(&p);
    ClackSim *sim = tc_start_params(nl, &p);
    tc_set(sim, a, CLACK_IN_0);
    uint64_t t0 = clack_sim_time(sim);
    clack_sim_set_input(sim, a, CLACK_IN_1);

    clack_sim_run_until(sim, t0 + 3900 * US);
    CHECK_INT_EQ(V(sim, no), CLACK_0);
    CHECK_INT_EQ(V(sim, nc), CLACK_1);
    clack_sim_run_until(sim, t0 + 4500 * US); /* in transit */
    CHECK(!clack_sim_relay_pulled_in(sim, k));
    CHECK_INT_EQ(V(sim, no), CLACK_0);
    CHECK_INT_EQ(V(sim, nc), CLACK_0);
    clack_sim_run_until(sim, t0 + 5100 * US);
    CHECK(clack_sim_relay_pulled_in(sim, k));
    CHECK_INT_EQ(V(sim, no), CLACK_1);
    CHECK_INT_EQ(V(sim, nc), CLACK_0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_contact_bounce(void)
{
    /* A closing contact bounces open 2 to 4 times within 1 ms; without
     * bounce it closes once. */
    for (int bounce = 0; bounce <= 1; bounce++) {
        for (uint64_t seed = 1; seed <= 4; seed++) {
            ClackNetlist *nl = clack_netlist_new();
            ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
            uint32_t k = tc_relay(nl, a);
            clack_netlist_add_relay_pole(nl, k, CLACK_VDD, y, CLACK_NONE);
            clack_netlist_add_resistor(nl, y, CLACK_GND, CLACK_R_MEDIUM);
            ClackSimParams p;
            exact_params(&p);
            p.contact_bounce = bounce;
            p.seed = seed;
            ClackSim *sim = tc_start_params(nl, &p);
            tc_set(sim, a, CLACK_IN_0);
            uint64_t t0 = clack_sim_time(sim);
            clack_sim_set_input(sim, a, CLACK_IN_1);
            clack_sim_run_until(sim, t0 + 4900 * US);
            int n = changes(sim, y, t0 + 7 * MS, 100 * NS);
            if (bounce)
                CHECK(n >= 5 && n <= 9 && n % 2 == 1);
            else
                CHECK_INT_EQ(n, 1);
            CHECK_INT_EQ(V(sim, y), CLACK_1);
            clack_sim_free(sim);
            clack_netlist_free(nl);
        }
    }
}

/* A relay that cuts off its own coil through its NC contact; returns the
 * period of its armature. */
static uint64_t buzzer_period(const ClackSimParams *p)
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode coil = clack_netlist_add_node(nl, "coil");
    uint32_t k = tc_relay(nl, coil);
    clack_netlist_add_relay_pole(nl, k, CLACK_VDD, CLACK_NONE, coil);
    ClackSim *sim = tc_start_params(nl, p);

    uint64_t first = 0, last = 0;
    uint32_t pulls = 0;
    bool prev = false;
    for (uint64_t t = 10 * US; t <= 100 * MS; t += 10 * US) {
        clack_sim_run_until(sim, t);
        bool now = clack_sim_relay_pulled_in(sim, k);
        if (now && !prev) {
            if (pulls == 0)
                first = t;
            last = t;
            pulls++;
        }
        prev = now;
    }
    clack_sim_free(sim);
    clack_netlist_free(nl);
    return pulls < 3 ? 0 : (last - first) / (pulls - 1);
}

static void test_buzzer_period(void)
{
    /* The coil is cut as the armature leaves rest, so each cycle is one
     * pull-in time plus one drop-out time. */
    ClackSimParams p;
    exact_params(&p);
    CHECK(within(buzzer_period(&p), 8 * MS, 1));
    /* With the defaults, mismatch moves it by a few percent, and the NC
     * contact bouncing as it recloses delays the next pull by up to 1 ms. */
    clack_sim_params_default(&p);
    uint64_t t = buzzer_period(&p);
    CHECK(t > 8 * MS * 9 / 10 && t < 9 * MS * 11 / 10);
}

/* ------------------------------------------------------------------------ */
/* Manufacturing variation and power-on                                      */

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

/* Powers up a NOR latch with S = R = 0; returns Q, or X if it never
 * settled. */
static ClackValue latch_power_up(const ClackSimParams *p)
{
    SrLatch l = sr_latch();
    ClackSim *sim = clack_sim_new(l.nl, p);
    clack_sim_set_input(sim, l.s, CLACK_IN_0);
    clack_sim_set_input(sim, l.r, CLACK_IN_0);
    clack_sim_power(sim, true);
    ClackValue q = CLACK_X;
    if (clack_sim_settle(sim, 1 * US)) {
        q = V(sim, l.q);
        CHECK_INT_EQ(V(sim, l.qb), q == CLACK_1 ? CLACK_0 : CLACK_1);
    }
    clack_sim_free(sim);
    clack_netlist_free(l.nl);
    return q;
}

/* Holds a NOR latch at S = R = 1 (both outputs 0), then releases both at
 * once; returns Q, or X if it never settled. */
static ClackValue latch_release(const ClackSimParams *p)
{
    SrLatch l = sr_latch();
    ClackSim *sim = clack_sim_new(l.nl, p);
    clack_sim_set_input(sim, l.s, CLACK_IN_1);
    clack_sim_set_input(sim, l.r, CLACK_IN_1);
    clack_sim_power(sim, true);
    CHECK(clack_sim_settle(sim, 1 * US));
    CHECK_INT_EQ(V(sim, l.q), CLACK_0);
    CHECK_INT_EQ(V(sim, l.qb), CLACK_0);
    clack_sim_set_input(sim, l.s, CLACK_IN_0);
    clack_sim_set_input(sim, l.r, CLACK_IN_0);
    ClackValue q = clack_sim_settle(sim, 1 * US) ? V(sim, l.q) : CLACK_X;
    clack_sim_free(sim);
    clack_netlist_free(l.nl);
    return q;
}

static void test_metastable_latch(void)
{
    /* Released from S = R = 1, two perfectly identical gates race: both
     * outputs rise together, then fall together, forever. Real gates are
     * never quite identical, and the mismatch decides. */
    ClackSimParams p;
    exact_params(&p);
    CHECK_INT_EQ(latch_release(&p), CLACK_X);
    int seen[2] = {0, 0};
    for (uint64_t hw = 1; hw <= 16; hw++) {
        clack_sim_params_default(&p);
        p.hardware_seed = hw;
        ClackValue q = latch_release(&p);
        CHECK(q != CLACK_X);
        if (q != CLACK_X)
            seen[q]++;
    }
    CHECK(seen[0] > 0 && seen[1] > 0);
}

static void test_mismatch_decides_latch_power_up(void)
{
    /* Each machine has its own mismatch: some latches wake up as 0, some as
     * 1, and every one settles. */
    int seen[2] = {0, 0};
    for (uint64_t hw = 1; hw <= 32; hw++) {
        ClackSimParams p;
        clack_sim_params_default(&p);
        p.hardware_seed = hw;
        ClackValue q = latch_power_up(&p);
        CHECK(q != CLACK_X);
        if (q != CLACK_X)
            seen[q]++;
    }
    CHECK(seen[0] > 0);
    CHECK(seen[1] > 0);
}

static void test_same_machine_usually_wakes_the_same(void)
{
    /* Without jitter, a machine always wakes up the same way. */
    for (uint64_t hw = 1; hw <= 4; hw++) {
        ClackSimParams p;
        clack_sim_params_default(&p);
        p.hardware_seed = hw;
        p.jitter_milli = 0;
        ClackValue first = latch_power_up(&p);
        for (uint64_t seed = 2; seed <= 8; seed++) {
            p.seed = seed;
            CHECK_INT_EQ(latch_power_up(&p), first);
        }
    }
    /* With jitter, mostly the same way: mismatch is bigger than jitter. */
    int same = 0, total = 0;
    for (uint64_t hw = 1; hw <= 8; hw++) {
        ClackSimParams p;
        clack_sim_params_default(&p);
        p.hardware_seed = hw;
        ClackValue first = latch_power_up(&p);
        for (uint64_t seed = 2; seed <= 9; seed++) {
            p.seed = seed;
            same += latch_power_up(&p) == first;
            total++;
        }
    }
    CHECK(same * 4 >= total * 3);
}

static void test_unit_timing_has_no_variation(void)
{
    /* Unit timing ignores mismatch: every gate takes exactly one tick. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
    tc_cmos_inv(nl, a, y);
    ClackSimParams p;
    clack_sim_params_default(&p);
    p.timing = CLACK_TIMING_UNIT;
    p.mismatch_milli = 200;
    p.jitter_milli = 200;
    ClackSim *sim = tc_start_params(nl, &p);
    tc_set(sim, a, CLACK_IN_0);
    clack_sim_set_input(sim, a, CLACK_IN_1);
    CHECK_INT_EQ(time_to(sim, y, CLACK_0, 1, 10), 1);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

/* ------------------------------------------------------------------------ */
/* Diode level drop                                                          */

static void test_diode_level_drop(void)
{
    /* A chain of diode OR stages, each with its own pull-down. The signal
     * survives two diodes; the third stage is too weak. A triode inverter
     * restores the level. */
    for (int rule = 0; rule <= 1; rule++) {
        ClackNetlist *nl = clack_netlist_new();
        ClackNode a = tc_input(nl, "A");
        ClackNode y[4];
        y[0] = a;
        for (int i = 1; i <= 3; i++) {
            y[i] = clack_netlist_add_node(nl, NULL);
            clack_netlist_add_diode(nl, y[i - 1], y[i]);
            clack_netlist_add_resistor(nl, y[i], CLACK_GND, CLACK_R_MEDIUM);
        }
        /* After two diodes: an inverter, then two more diodes. Their
         * pull-downs are much weaker than the plate resistor, so they don't
         * drag the plate down. */
        ClackNode inv = clack_netlist_add_node(nl, "inv");
        clack_netlist_add_resistor(nl, CLACK_VDD, inv, CLACK_R_MEDIUM);
        clack_netlist_add_triode(nl, inv, y[2], CLACK_GND);
        ClackNode z1 = clack_netlist_add_node(nl, NULL), z2 = clack_netlist_add_node(nl, NULL);
        clack_netlist_add_diode(nl, inv, z1);
        clack_netlist_add_resistor(nl, z1, CLACK_GND, CLACK_R_HIGH);
        clack_netlist_add_diode(nl, z1, z2);
        clack_netlist_add_resistor(nl, z2, CLACK_GND, CLACK_R_HIGH);

        ClackSimParams p;
        clack_sim_params_default(&p);
        p.diode_drop = rule;
        ClackSim *sim = tc_start_params(nl, &p);

        tc_set(sim, a, CLACK_IN_1);
        CHECK_INT_EQ(V(sim, y[2]), CLACK_1);
        CHECK_INT_EQ(V(sim, y[3]), rule ? CLACK_X : CLACK_1);
        CHECK(has_diag(sim, CLACK_DIAG_WEAK, y[3]) == rule);
        CHECK_INT_EQ(V(sim, inv), CLACK_0);
        CHECK_INT_EQ(V(sim, z1), CLACK_0); /* no 1 gets past a plate held at 0 */
        CHECK_INT_EQ(V(sim, z2), CLACK_0);

        tc_set(sim, a, CLACK_IN_0);
        CHECK_INT_EQ(V(sim, y[3]), CLACK_0); /* pull-downs need no diodes */
        CHECK_INT_EQ(V(sim, inv), CLACK_1);
        CHECK_INT_EQ(V(sim, z2), CLACK_1); /* two diodes after the tube: fine */
        clack_sim_free(sim);
        clack_netlist_free(nl);
    }
}

void suite_timing(void)
{
    RUN_TEST(test_mul_div);
    RUN_TEST(test_inverter_delay);
    RUN_TEST(test_fanout_slows_a_gate);
    RUN_TEST(test_wider_transistor_is_faster);
    RUN_TEST(test_wire_length_slows_a_node);
    RUN_TEST(test_series_pull_down_is_slower);
    RUN_TEST(test_physical_inertial_delay);
    RUN_TEST(test_mos_ring_oscillator_period);
    RUN_TEST(test_tube_ring_oscillator);
    RUN_TEST(test_relay_pull_in_and_drop_out_times);
    RUN_TEST(test_short_coil_pulse_does_not_move_relay);
    RUN_TEST(test_break_before_make);
    RUN_TEST(test_contact_bounce);
    RUN_TEST(test_buzzer_period);
    RUN_TEST(test_metastable_latch);
    RUN_TEST(test_mismatch_decides_latch_power_up);
    RUN_TEST(test_same_machine_usually_wakes_the_same);
    RUN_TEST(test_unit_timing_has_no_variation);
    RUN_TEST(test_diode_level_drop);
}
