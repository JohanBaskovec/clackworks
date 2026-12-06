#include "circuits.h"

#include "testlib.h"

ClackNode tc_input(ClackNetlist *nl, const char *name)
{
    ClackNode n = clack_netlist_add_node(nl, name);
    clack_netlist_mark_input(nl, n);
    return n;
}

void tc_cmos_inv(ClackNetlist *nl, ClackNode in, ClackNode out)
{
    clack_netlist_add_pmos(nl, in, CLACK_VDD, out, 1);
    clack_netlist_add_nmos(nl, in, out, CLACK_GND, 1);
}

void tc_cmos_nand2(ClackNetlist *nl, ClackNode a, ClackNode b, ClackNode y)
{
    ClackNode mid = clack_netlist_add_node(nl, NULL);
    clack_netlist_add_pmos(nl, a, CLACK_VDD, y, 1);
    clack_netlist_add_pmos(nl, b, CLACK_VDD, y, 1);
    clack_netlist_add_nmos(nl, a, y, mid, 1);
    clack_netlist_add_nmos(nl, b, mid, CLACK_GND, 1);
}

void tc_cmos_nor2(ClackNetlist *nl, ClackNode a, ClackNode b, ClackNode y)
{
    ClackNode mid = clack_netlist_add_node(nl, NULL);
    clack_netlist_add_pmos(nl, a, CLACK_VDD, mid, 1);
    clack_netlist_add_pmos(nl, b, mid, y, 1);
    clack_netlist_add_nmos(nl, a, y, CLACK_GND, 1);
    clack_netlist_add_nmos(nl, b, y, CLACK_GND, 1);
}

void tc_nmos_inv(ClackNetlist *nl, ClackNode in, ClackNode out)
{
    clack_netlist_add_resistor(nl, CLACK_VDD, out, CLACK_R_MEDIUM);
    clack_netlist_add_nmos(nl, in, out, CLACK_GND, 1);
}

uint32_t tc_relay(ClackNetlist *nl, ClackNode coil)
{
    return clack_netlist_add_relay(nl, coil, CLACK_GND);
}

ClackSim *tc_start_params(const ClackNetlist *nl, const ClackSimParams *p)
{
    CHECK(clack_netlist_error(nl) == NULL);
    ClackSim *sim = clack_sim_new(nl, p);
    CHECK(sim != NULL);
    if (!sim)
        return NULL;
    clack_sim_power(sim, true);
    return sim;
}

ClackSim *tc_start(const ClackNetlist *nl, uint64_t seed, ClackInitMode init)
{
    ClackSimParams p;
    clack_sim_params_default(&p);
    p.seed = seed;
    p.init = init;
    return tc_start_params(nl, &p);
}

ClackSim *tc_start_unit(const ClackNetlist *nl, uint64_t seed)
{
    ClackSimParams p;
    clack_sim_params_default(&p);
    p.seed = seed;
    p.init = CLACK_INIT_RANDOM;
    p.timing = CLACK_TIMING_UNIT;
    return tc_start_params(nl, &p);
}

void tc_set(ClackSim *sim, ClackNode n, ClackInput level)
{
    CHECK(clack_sim_set_input(sim, n, level));
    CHECK(clack_sim_settle(sim, TC_LONG));
}
