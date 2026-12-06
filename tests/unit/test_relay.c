/* Tier-0 tests: relays and lamps, and the load model (design.md §5.4). */
#include "circuits.h"
#include "suites.h"
#include "testlib.h"

#define V(sim, n) clack_sim_value((sim), (n))

/* Relay logic with lamps as outputs: a lamp from the output to GND. */
static void check_relay_gate(int kind, const int expect[2][2])
{
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), b = tc_input(nl, "B"), y = clack_netlist_add_node(nl, "Y");
    uint32_t ka = tc_relay(nl, a), kb = tc_relay(nl, b);
    if (kind == 0) { /* AND: NO contacts in series */
        ClackNode mid = clack_netlist_add_node(nl, NULL);
        clack_netlist_add_relay_pole(nl, ka, CLACK_VDD, mid, CLACK_NONE);
        clack_netlist_add_relay_pole(nl, kb, mid, y, CLACK_NONE);
    } else if (kind == 1) { /* OR: NO contacts in parallel */
        clack_netlist_add_relay_pole(nl, ka, CLACK_VDD, y, CLACK_NONE);
        clack_netlist_add_relay_pole(nl, kb, CLACK_VDD, y, CLACK_NONE);
    } else { /* NOT A (B unused): an NC contact */
        clack_netlist_add_relay_pole(nl, ka, CLACK_VDD, CLACK_NONE, y);
    }
    uint32_t lamp = clack_netlist_add_lamp(nl, y, CLACK_GND);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) {
            tc_set(sim, a, i ? CLACK_IN_1 : CLACK_IN_0);
            tc_set(sim, b, j ? CLACK_IN_1 : CLACK_IN_0);
            CHECK_INT_EQ(clack_sim_relay_pulled_in(sim, ka), i);
            CHECK_INT_EQ(clack_sim_lamp_lit(sim, lamp), expect[i][j]);
            /* The lamp pulls the output down when nothing drives it. */
            CHECK_INT_EQ(V(sim, y), expect[i][j]);
        }
    CHECK_INT_EQ(clack_sim_diag_count(sim), 0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_relay_and_or_not(void)
{
    static const int and[2][2] = {{0, 0}, {0, 1}};
    static const int or[2][2] = {{0, 1}, {1, 1}};
    static const int not[2][2] = {{1, 1}, {0, 0}};
    check_relay_gate(0, and);
    check_relay_gate(1, or);
    check_relay_gate(2, not);
}

static void test_relay_timing_unit(void)
{
    /* Unit timing: the coil is energised at once, the armature moves one
     * tick later, and the output node changes one tick after that. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), y = clack_netlist_add_node(nl, "Y");
    uint32_t k = tc_relay(nl, a);
    clack_netlist_add_relay_pole(nl, k, CLACK_VDD, y, CLACK_NONE);
    clack_netlist_add_resistor(nl, y, CLACK_GND, CLACK_R_MEDIUM);
    ClackSim *sim = tc_start_unit(nl, 1);
    tc_set(sim, a, CLACK_IN_0);

    uint64_t t0 = clack_sim_time(sim);
    clack_sim_set_input(sim, a, CLACK_IN_1);
    clack_sim_run_until(sim, t0);
    CHECK(clack_sim_coil_energised(sim, k));
    CHECK(!clack_sim_relay_pulled_in(sim, k));
    clack_sim_run_until(sim, t0 + 1);
    CHECK(clack_sim_relay_pulled_in(sim, k));
    CHECK_INT_EQ(V(sim, y), CLACK_0);
    clack_sim_run_until(sim, t0 + 2);
    CHECK_INT_EQ(V(sim, y), CLACK_1);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_self_holding_relay(void)
{
    /* The classic relay memory: SET energises the coil; the relay's own NO
     * contact then keeps feeding it, through the RESET button's NC contact
     * (here a relay worked by the RESET input). */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode set = tc_input(nl, "SET"), reset = tc_input(nl, "RESET");
    ClackNode coil = clack_netlist_add_node(nl, "coil"), hold = clack_netlist_add_node(nl, "hold");
    uint32_t kr = tc_relay(nl, reset);
    uint32_t k = tc_relay(nl, coil);
    clack_netlist_add_relay_pole(nl, kr, CLACK_VDD, CLACK_NONE, hold);
    clack_netlist_add_relay_pole(nl, k, hold, coil, CLACK_NONE);
    clack_netlist_add_diode(nl, set, coil); /* SET only ever pushes current in */
    uint32_t lamp = clack_netlist_add_lamp(nl, coil, CLACK_GND);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    tc_set(sim, reset, CLACK_IN_0);
    tc_set(sim, set, CLACK_IN_0);
    CHECK(!clack_sim_relay_pulled_in(sim, k));

    tc_set(sim, set, CLACK_IN_1);
    tc_set(sim, set, CLACK_IN_0);
    CHECK(clack_sim_relay_pulled_in(sim, k)); /* remembered */
    CHECK(clack_sim_lamp_lit(sim, lamp));

    tc_set(sim, reset, CLACK_IN_1);
    tc_set(sim, reset, CLACK_IN_0);
    CHECK(!clack_sim_relay_pulled_in(sim, k)); /* forgotten */
    CHECK(!clack_sim_lamp_lit(sim, lamp));

    /* A power cycle forgets too: relays drop out when the power goes. */
    tc_set(sim, set, CLACK_IN_1);
    tc_set(sim, set, CLACK_IN_0);
    CHECK(clack_sim_relay_pulled_in(sim, k));
    clack_sim_power(sim, false);
    CHECK(!clack_sim_relay_pulled_in(sim, k));
    clack_sim_power(sim, true);
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK(!clack_sim_relay_pulled_in(sim, k));
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_series_coils_do_not_pull_in(void)
{
    /* Each coil gets half the supply: below the pull-in threshold. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), mid = clack_netlist_add_node(nl, "mid");
    uint32_t k1 = clack_netlist_add_relay(nl, a, mid);
    uint32_t k2 = clack_netlist_add_relay(nl, mid, CLACK_GND);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);
    tc_set(sim, a, CLACK_IN_1);
    CHECK(!clack_sim_coil_energised(sim, k1));
    CHECK(!clack_sim_coil_energised(sim, k2));
    /* The middle node sits halfway: a 1 and a 0 of equal strength. */
    CHECK_INT_EQ(V(sim, mid), CLACK_X);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_loads_need_real_current(void)
{
    /* Through a 1 kOhm resistor, a 200 Ohm lamp gets a sixth of the supply
     * and stays dark; a relay coil driven by a transistor with a pull-up
     * gets almost nothing (the coil drags the node down). */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), via = clack_netlist_add_node(nl, "via");
    ClackNode g = tc_input(nl, "G"), y = clack_netlist_add_node(nl, "Y");
    clack_netlist_add_resistor(nl, a, via, CLACK_R_LOW);
    uint32_t lamp = clack_netlist_add_lamp(nl, via, CLACK_GND);
    tc_nmos_inv(nl, g, y);
    uint32_t k = tc_relay(nl, y);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    tc_set(sim, a, CLACK_IN_1);
    tc_set(sim, g, CLACK_IN_0);
    CHECK(!clack_sim_lamp_lit(sim, lamp));
    CHECK(!clack_sim_coil_energised(sim, k));
    CHECK_INT_EQ(V(sim, y), CLACK_0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_shunted_coil_releases(void)
{
    /* A held relay is released by shorting its coil out with a contact
     * (a standard relay-logic trick): the coil then sees no voltage. The
     * supply reaches the coil through a resistor, so the shunt isn't a
     * short circuit of the supply. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), shunt = tc_input(nl, "SHUNT");
    ClackNode coil = clack_netlist_add_node(nl, "coil");
    clack_netlist_add_resistor(nl, a, coil, CLACK_OHM(50));
    uint32_t k = tc_relay(nl, coil);
    uint32_t ks = tc_relay(nl, shunt);
    clack_netlist_add_relay_pole(nl, ks, coil, CLACK_GND, CLACK_NONE);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    tc_set(sim, shunt, CLACK_IN_0);
    tc_set(sim, a, CLACK_IN_1);
    CHECK(clack_sim_relay_pulled_in(sim, k)); /* 400 / 450 of the supply */
    tc_set(sim, shunt, CLACK_IN_1);
    CHECK(!clack_sim_relay_pulled_in(sim, k));
    CHECK_INT_EQ(clack_sim_diag_count(sim), 0);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_hold_resistor_hysteresis(void)
{
    /* The relay's own NC contact bypasses a resistor as big as its coil.
     * At rest the coil gets the full supply and pulls in; that opens the NC
     * contact, putting the resistor in series: the coil now gets half the
     * supply, too little to pull in but enough to hold. Without the
     * hysteresis between pull-in and hold, this would buzz. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode a = tc_input(nl, "A"), coil = clack_netlist_add_node(nl, "coil");
    uint32_t k = tc_relay(nl, coil);
    clack_netlist_add_resistor(nl, a, coil, CLACK_OHM(400));
    clack_netlist_add_relay_pole(nl, k, a, CLACK_NONE, coil);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);

    tc_set(sim, a, CLACK_IN_0);
    tc_set(sim, a, CLACK_IN_1);
    CHECK(clack_sim_relay_pulled_in(sim, k));
    CHECK(clack_sim_coil_energised(sim, k));
    tc_set(sim, a, CLACK_IN_0);
    CHECK(!clack_sim_relay_pulled_in(sim, k));
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_buzzer_oscillates(void)
{
    /* A relay that cuts off its own coil through its NC contact: a buzzer.
     * Unit timing here; the physical period is tested in suite_timing. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode coil = clack_netlist_add_node(nl, "coil");
    uint32_t k = tc_relay(nl, coil);
    clack_netlist_add_relay_pole(nl, k, CLACK_VDD, CLACK_NONE, coil);
    ClackSim *sim = tc_start_unit(nl, 1);
    CHECK(!clack_sim_settle(sim, 1000));

    int moves = 0;
    bool last = clack_sim_relay_pulled_in(sim, k);
    for (uint64_t t = clack_sim_time(sim) + 1, end = t + 40; t <= end; t++) {
        clack_sim_run_until(sim, t);
        moves += clack_sim_relay_pulled_in(sim, k) != last;
        last = clack_sim_relay_pulled_in(sim, k);
    }
    CHECK(moves >= 10);
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_contact_shorting_the_supply(void)
{
    /* A contact straight from VDD to GND: reported as a short when it closes.
     * With contact bounce it closes several times, and each is a new short. */
    for (int bounce = 0; bounce <= 1; bounce++) {
        ClackNetlist *nl = clack_netlist_new();
        ClackNode a = tc_input(nl, "A");
        uint32_t k = tc_relay(nl, a);
        clack_netlist_add_relay_pole(nl, k, CLACK_VDD, CLACK_GND, CLACK_NONE);
        ClackSimParams p;
        clack_sim_params_default(&p);
        p.contact_bounce = bounce;
        ClackSim *sim = tc_start_params(nl, &p);
        tc_set(sim, a, CLACK_IN_0);
        CHECK_INT_EQ(clack_sim_diag_count(sim), 0);
        tc_set(sim, a, CLACK_IN_1);
        if (bounce)
            CHECK(clack_sim_diag_count(sim) >= 3);
        else
            CHECK_INT_EQ(clack_sim_diag_count(sim), 1);
        for (uint32_t i = 0; i < clack_sim_diag_count(sim); i++)
            CHECK_INT_EQ(clack_sim_diag(sim, i)->kind, CLACK_DIAG_SHORT_ELEMENT);
        clack_sim_free(sim);
        clack_netlist_free(nl);
    }
}

static void test_lamp_across_supply(void)
{
    ClackNetlist *nl = clack_netlist_new();
    uint32_t lamp = clack_netlist_add_lamp(nl, CLACK_VDD, CLACK_GND);
    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_RANDOM);
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK(clack_sim_lamp_lit(sim, lamp));
    clack_sim_power(sim, false);
    CHECK(!clack_sim_lamp_lit(sim, lamp));
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_self_holding_cells_are_independent(void)
{
    /* Two self-holding relays on the same supply: setting one must not
     * disturb the other (no sneak path through the shared rail). */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode s1 = tc_input(nl, "S1"), s2 = tc_input(nl, "S2");
    ClackNode c1 = clack_netlist_add_node(nl, "c1"), c2 = clack_netlist_add_node(nl, "c2");
    uint32_t k1 = tc_relay(nl, c1), k2 = tc_relay(nl, c2);
    clack_netlist_add_relay_pole(nl, k1, CLACK_VDD, c1, CLACK_NONE);
    clack_netlist_add_relay_pole(nl, k2, CLACK_VDD, c2, CLACK_NONE);
    clack_netlist_add_diode(nl, s1, c1);
    clack_netlist_add_diode(nl, s2, c2);
    ClackSim *sim = tc_start(nl, 4, CLACK_INIT_RANDOM);
    tc_set(sim, s1, CLACK_IN_0);
    tc_set(sim, s2, CLACK_IN_0);
    CHECK(!clack_sim_relay_pulled_in(sim, k1));
    CHECK(!clack_sim_relay_pulled_in(sim, k2));
    tc_set(sim, s1, CLACK_IN_1);
    tc_set(sim, s1, CLACK_IN_0);
    CHECK(clack_sim_relay_pulled_in(sim, k1));
    CHECK(!clack_sim_relay_pulled_in(sim, k2));
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

static void test_switches_and_buttons(void)
{
    /* A toggle switch lights a lamp through a relay; a push button sets a
     * self-holding relay and a second button (NC) breaks the hold. */
    ClackNetlist *nl = clack_netlist_new();
    ClackNode coil = clack_netlist_add_node(nl, "coil"), out = clack_netlist_add_node(nl, "out");
    uint32_t sw = clack_netlist_add_switch(nl);
    CHECK(clack_netlist_add_switch_pole(nl, sw, CLACK_VDD, coil, CLACK_NONE));
    uint32_t k = tc_relay(nl, coil);
    clack_netlist_add_relay_pole(nl, k, CLACK_VDD, out, CLACK_NONE);
    uint32_t lamp = clack_netlist_add_lamp(nl, out, CLACK_GND);

    ClackNode hcoil = clack_netlist_add_node(nl, "hcoil"), hold = clack_netlist_add_node(nl, "hold");
    uint32_t set = clack_netlist_add_switch(nl), reset = clack_netlist_add_switch(nl);
    clack_netlist_add_switch_pole(nl, set, CLACK_VDD, hcoil, CLACK_NONE);
    clack_netlist_add_switch_pole(nl, reset, CLACK_VDD, CLACK_NONE, hold);
    uint32_t h = tc_relay(nl, hcoil);
    clack_netlist_add_relay_pole(nl, h, hold, hcoil, CLACK_NONE);
    CHECK_INT_EQ(clack_netlist_switch_count(nl), 3);
    CHECK(clack_netlist_error(nl) == NULL);

    ClackSim *sim = tc_start(nl, 1, CLACK_INIT_ZERO);
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK(!clack_sim_lamp_lit(sim, lamp));
    CHECK(clack_sim_set_switch(sim, sw, true));
    CHECK(clack_sim_switch_on(sim, sw));
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK(clack_sim_lamp_lit(sim, lamp));
    CHECK(!clack_sim_set_switch(sim, 99, true));

    /* A 50 ms press, released by a scheduled event. */
    uint64_t t = clack_sim_time(sim);
    clack_sim_set_switch(sim, set, true);
    clack_sim_set_switch_at(sim, set, false, t + 50000000000u);
    clack_sim_run_until(sim, t + 20000000000u);
    CHECK(clack_sim_switch_on(sim, set));
    CHECK(clack_sim_relay_pulled_in(sim, h));
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK(!clack_sim_switch_on(sim, set));
    CHECK(clack_sim_relay_pulled_in(sim, h)); /* holding itself */
    t = clack_sim_time(sim);
    clack_sim_set_switch(sim, reset, true);
    clack_sim_set_switch_at(sim, reset, false, t + 50000000000u);
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK(!clack_sim_relay_pulled_in(sim, h));

    /* Switch positions survive a power cycle; relays don't. */
    clack_sim_power(sim, false);
    CHECK(clack_sim_switch_on(sim, sw));
    clack_sim_power(sim, true);
    CHECK(clack_sim_settle(sim, TC_LONG));
    CHECK(clack_sim_lamp_lit(sim, lamp));
    clack_sim_free(sim);
    clack_netlist_free(nl);
}

void suite_relay(void)
{
    RUN_TEST(test_relay_and_or_not);
    RUN_TEST(test_relay_timing_unit);
    RUN_TEST(test_self_holding_relay);
    RUN_TEST(test_series_coils_do_not_pull_in);
    RUN_TEST(test_loads_need_real_current);
    RUN_TEST(test_shunted_coil_releases);
    RUN_TEST(test_hold_resistor_hysteresis);
    RUN_TEST(test_buzzer_oscillates);
    RUN_TEST(test_contact_shorting_the_supply);
    RUN_TEST(test_lamp_across_supply);
    RUN_TEST(test_self_holding_cells_are_independent);
    RUN_TEST(test_switches_and_buttons);
}
