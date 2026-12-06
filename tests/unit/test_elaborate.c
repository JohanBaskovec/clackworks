/* Elaboration: hierarchy, wires, nets, buses and diagnostics (design.md §4). */
#include <stdlib.h>
#include <string.h>

#include "chipfile.h"
#include "circuits.h"
#include "elaborate.h"
#include "suites.h"
#include "testlib.h"

/* A design from .chip text (failing the test if it doesn't parse). */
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

static bool has_diag(const ClackElab *e, const char *code)
{
    for (uint32_t i = 0; i < clack_elab_diag_count(e); i++)
        if (strcmp(clack_elab_diag(e, i)->code, code) == 0)
            return true;
    return false;
}

static ClackNode node(const ClackElab *e, const char *path)
{
    ClackNode n = CLACK_NONE;
    uint32_t w = clack_elab_lookup(e, path, &n, 1);
    if (w == 0)
        CHECK_STR_EQ(path, "(a path that exists)");
    return n;
}

static ClackSim *start(const ClackElab *e)
{
    const ClackNetlist *nl = clack_elab_netlist(e);
    CHECK(nl != NULL);
    if (!nl)
        return NULL;
    ClackSimParams p;
    clack_sim_params_default(&p);
    ClackSim *sim = clack_sim_new(nl, &p);
    clack_sim_power(sim, true);
    return sim;
}

static void set(ClackSim *sim, const ClackElab *e, const char *path, int v)
{
    CHECK(clack_sim_set_input(sim, node(e, path), v ? CLACK_IN_1 : CLACK_IN_0));
    CHECK(clack_sim_settle(sim, TC_LONG));
}

static const char cmos_lib[] = "chip INV\n"
                               "  pin in A\n"
                               "  pin out Y\n"
                               "  part VDD v\n"
                               "  part GND g\n"
                               "  part PMOS p w 1\n"
                               "  part NMOS n w 1\n"
                               "  net a = A, p.G, n.G\n"
                               "  net y = Y, p.B, n.A\n"
                               "  net vdd = v.P, p.A\n"
                               "  net gnd = g.P, n.B\n"
                               "end\n"
                               "chip NAND2\n"
                               "  pin in A\n"
                               "  pin in B\n"
                               "  pin out Y\n"
                               "  part VDD v\n"
                               "  part GND g\n"
                               "  part PMOS p1\n"
                               "  part PMOS p2\n"
                               "  part NMOS n1\n"
                               "  part NMOS n2\n"
                               "  net a = A, p1.G, n1.G\n"
                               "  net b = B, p2.G, n2.G\n"
                               "  net y = Y, p1.B, p2.B, n1.A\n"
                               "  net mid = n1.B, n2.A\n"
                               "  net vdd = v.P, p1.A, p2.A\n"
                               "  net gnd = g.P, n2.B\n"
                               "end\n";

static void test_flat_chip_simulates(void)
{
    ClackDesign *d = design(cmos_lib);
    ClackElab *e = clack_elaborate(d, "NAND2");
    CHECK(e != NULL);
    CHECK_INT_EQ(clack_elab_error_count(e), 0);
    CHECK_INT_EQ(clack_elab_diag_count(e), 0);
    ClackSim *sim = start(e);
    static const int expect[4] = {1, 1, 1, 0};
    for (int i = 0; i < 4; i++) {
        set(sim, e, "A", i & 2);
        set(sim, e, "B", i & 1);
        CHECK_INT_EQ(clack_sim_value(sim, node(e, "Y")), expect[i]);
    }
    /* Nodes are named by the best path: the top chip's pin. */
    CHECK_STR_EQ(clack_netlist_node_name(clack_elab_netlist(e), node(e, "top/n1.A")), "top/Y");
    CHECK_STR_EQ(clack_netlist_node_name(clack_elab_netlist(e), node(e, "mid")), "top/mid");
    clack_sim_free(sim);
    clack_elab_free(e);
    clack_design_free(d);
}

static void test_hierarchy(void)
{
    /* AND = NAND then INV; AND4 from three ANDs. */
    char *src = malloc(sizeof cmos_lib + 1024);
    strcpy(src, cmos_lib);
    strcat(src, "chip AND2\n"
                "  pin in A\n  pin in B\n  pin out Y\n"
                "  part chip:NAND2 nand\n  part chip:INV inv\n"
                "  net a = A, nand.A\n  net b = B, nand.B\n"
                "  net n = nand.Y, inv.A\n  net y = inv.Y, Y\n"
                "end\n"
                "chip AND4\n"
                "  pin in A\n  pin in B\n  pin in C\n  pin in D\n  pin out Y\n"
                "  part chip:AND2 u1\n  part chip:AND2 u2\n  part chip:AND2 u3\n"
                "  net a = A, u1.A\n  net b = B, u1.B\n  net c = C, u2.A\n  net d = D, u2.B\n"
                "  net ab = u1.Y, u3.A\n  net cd = u2.Y, u3.B\n  net y = u3.Y, Y\n"
                "end\n");
    ClackDesign *d = design(src);
    free(src);
    ClackElab *e = clack_elaborate(d, "AND4");
    CHECK_INT_EQ(clack_elab_error_count(e), 0);
    ClackSim *sim = start(e);
    for (int i = 0; i < 16; i++) {
        set(sim, e, "A", i & 1);
        set(sim, e, "B", i & 2);
        set(sim, e, "C", i & 4);
        set(sim, e, "D", i & 8);
        CHECK_INT_EQ(clack_sim_value(sim, node(e, "Y")), i == 15);
    }
    /* Instance paths reach inside, in several spellings. */
    ClackNode ab = node(e, "top/ab");
    CHECK(node(e, "top/u1/Y") == ab);
    CHECK(node(e, "u1/Y") == ab);
    CHECK(node(e, "u1.Y") == ab);
    CHECK(node(e, "top/u3/A") == ab);
    CHECK(node(e, "top/u1/inv/y") == ab);
    CHECK(node(e, "top/u1/inv/p.B") == ab);
    CHECK(node(e, "top/u1/inv/p/B") == ab);
    CHECK(node(e, "top/u1/n") != ab);
    CHECK(clack_elab_lookup(e, "top/u9/Y", NULL, 0) == 0);
    /* The shallowest name wins. */
    CHECK_STR_EQ(clack_netlist_node_name(clack_elab_netlist(e), ab), "top/ab");
    CHECK_STR_EQ(clack_netlist_node_name(clack_elab_netlist(e), node(e, "top/u1/nand/Y")),
                 "top/u1/n");
    clack_sim_free(sim);
    clack_elab_free(e);
    clack_design_free(d);
}

static void test_relay_chip_from_design_doc(void)
{
    ClackDesign *d = design("chip RELAY_AND\n"
                            "  form panel\n"
                            "  pin in  A  width 1 side left  at 0,2\n"
                            "  pin in  B  width 1 side left  at 0,10\n"
                            "  pin out Y  width 1 side right at 30,6\n"
                            "  part VDD   vdd1 at 10,0\n"
                            "  part GND   gnd1 at 4,14\n"
                            "  part RELAY ka   at 4,2   poles 1\n"
                            "  part RELAY kb   at 16,2  poles 1\n"
                            "  part LAMP  lamp at 26,10\n"
                            "  net a_coil = A, ka.C1\n"
                            "  net b_coil = B, kb.C1\n"
                            "  net coil_gnd = ka.C2, kb.C2, gnd1.P, lamp.B\n"
                            "  net chain0 = vdd1.P, ka.COM1\n"
                            "  net chain1 = ka.NO1, kb.COM1\n"
                            "  net out    = kb.NO1, Y, lamp.A\n"
                            "end\n");
    ClackElab *e = clack_elaborate(d, "RELAY_AND");
    CHECK_INT_EQ(clack_elab_error_count(e), 0);
    uint32_t lamp = clack_elab_find_lamp(e, "top/lamp");
    CHECK(lamp != CLACK_NONE);
    CHECK(clack_elab_find_relay(e, "kb") == 1);
    ClackSim *sim = start(e);
    for (int i = 0; i < 4; i++) {
        set(sim, e, "A", i & 1);
        set(sim, e, "B", i & 2);
        CHECK_INT_EQ(clack_sim_lamp_lit(sim, lamp), i == 3);
        CHECK_INT_EQ(clack_sim_value(sim, node(e, "Y")), i == 3);
    }
    /* Abstract nets get the half-perimeter of their pins as length: the
     * out net spans kb.NO1 (22,3), Y (30,6) and lamp.A (26,10) on a 5 mm
     * grid: (8 + 7) x 5 mm. */
    CHECK(clack_netlist_node_length(clack_elab_netlist(e), node(e, "out")) == 75000000);
    clack_sim_free(sim);
    clack_elab_free(e);
    clack_design_free(d);
}

static void test_geometric_wires(void)
{
    /* Inverter wired by geometry: NMOS at 10,10 has G at 10,11, A at 12,10,
     * B at 12,12; PMOS at 10,6 has G 10,7, A 12,6, B 12,8. */
    ClackDesign *d = design("chip W\n"
                            "  pin in IN at 0,9\n"
                            "  pin out OUT at 20,9\n"
                            "  part NMOS n at 10,10\n"
                            "  part PMOS p at 10,6\n"
                            "  part VDD v at 12,4\n"
                            "  part GND g at 12,14\n"
                            "  wire 0,9 8,9\n"            /* IN to the gate bar */
                            "  wire 8,7 8,11\n"           /* gate bar: IN's end lies on it */
                            "  wire 8,7 10,7\n"           /* to the PMOS gate */
                            "  wire 8,11 10,11\n"         /* to the NMOS gate */
                            "  wire 12,8 12,10\n"         /* drains */
                            "  wire 12,9 20,9\n"          /* T-junction onto the drain wire */
                            "  wire 12,4 12,6\n"          /* VDD to the PMOS source */
                            "  wire 12,12 12,14\n"        /* NMOS source to GND */
                            "  wire 4,0 4,20\n"           /* crosses IN's wire: no connection */
                            "end\n");
    ClackElab *e = clack_elaborate(d, "W");
    CHECK_INT_EQ(clack_elab_error_count(e), 0);
    CHECK(has_diag(e, "dangling_wire")); /* the crossing wire */
    ClackSim *sim = start(e);
    set(sim, e, "IN", 0);
    CHECK_INT_EQ(clack_sim_value(sim, node(e, "OUT")), CLACK_1);
    set(sim, e, "IN", 1);
    CHECK_INT_EQ(clack_sim_value(sim, node(e, "OUT")), CLACK_0);
    /* Wire lengths add up: OUT's node has the drain wire (2), the output
     * wire (8) at 2.54 mm. */
    CHECK(clack_netlist_node_length(clack_elab_netlist(e), node(e, "OUT")) == 10 * 2540000);
    clack_sim_free(sim);
    clack_elab_free(e);
    clack_design_free(d);
}

static void test_buses_and_split(void)
{
    /* A 4-bit inverter: the bus is split into bits, inverted and joined. */
    char *src = malloc(sizeof cmos_lib + 1024);
    strcpy(src, cmos_lib);
    strcat(src, "chip INV4\n"
                "  pin in D width 4\n"
                "  pin out Q width 4\n"
                "  part SPLIT sd width 4\n"
                "  part SPLIT sq width 4 split 2,2\n"
                "  part SPLIT sq0 width 2\n"
                "  part SPLIT sq1 width 2\n"
                "  part chip:INV i0\n  part chip:INV i1\n  part chip:INV i2\n  part chip:INV i3\n"
                "  net d = D, sd.BUS\n"
                "  net q = Q, sq.BUS\n"
                "  net q01 = sq.B0, sq0.BUS\n"
                "  net q23 = sq.B1, sq1.BUS\n"
                "  net d0 = sd.B0, i0.A\n  net d1 = sd.B1, i1.A\n"
                "  net d2 = sd.B2, i2.A\n  net d3 = sd.B3, i3.A\n"
                "  net y0 = i0.Y, sq0.B0\n  net y1 = i1.Y, sq0.B1\n"
                "  net y2 = i2.Y, sq1.B0\n  net y3 = i3.Y, sq1.B1\n"
                "end\n");
    ClackDesign *d = design(src);
    free(src);
    ClackElab *e = clack_elaborate(d, "INV4");
    CHECK_INT_EQ(clack_elab_error_count(e), 0);
    CHECK_INT_EQ(clack_elab_diag_count(e), 0);
    ClackNode dn[4], qn[4];
    CHECK_INT_EQ(clack_elab_lookup(e, "D", dn, 4), 4);
    CHECK_INT_EQ(clack_elab_lookup(e, "Q", qn, 4), 4);
    CHECK(node(e, "d2") == dn[2]);
    CHECK_STR_EQ(clack_netlist_node_name(clack_elab_netlist(e), dn[2]), "top/D[2]");
    ClackSim *sim = start(e);
    const ClackValue v[4] = {CLACK_1, CLACK_0, CLACK_0, CLACK_1}; /* 0b1001 */
    for (int i = 0; i < 4; i++)
        clack_sim_set_input(sim, dn[i], v[i] == CLACK_1 ? CLACK_IN_1 : CLACK_IN_0);
    CHECK(clack_sim_settle(sim, TC_LONG));
    for (int i = 0; i < 4; i++)
        CHECK_INT_EQ(clack_sim_value(sim, qn[i]), v[i] == CLACK_1 ? CLACK_0 : CLACK_1);
    clack_sim_free(sim);
    clack_elab_free(e);
    clack_design_free(d);
}

static void check_diag(const char *src, const char *top, const char *code, bool error)
{
    ClackDesign *d = design(src);
    ClackElab *e = clack_elaborate(d, top);
    CHECK(e != NULL);
    if (!has_diag(e, code)) {
        CHECK_STR_EQ(code, clack_elab_diag_count(e) ? clack_elab_diag(e, 0)->code : "(none)");
    }
    CHECK((clack_elab_netlist(e) == NULL) == error);
    clack_elab_free(e);
    clack_design_free(d);
}

static void test_diagnostics(void)
{
    check_diag("chip T\n  part chip:NOPE u\nend\n", "T", "unknown_chip", true);
    check_diag("chip T\nend\n", "MISSING", "unknown_chip", true);
    check_diag("chip T\n  part NMOS n\n  net x = n.Q, n.A\nend\n", "T", "unknown_pin", true);
    check_diag("chip T\n  part NMOS n\n  net x = m.G, n.A\nend\n", "T", "unknown_part", true);
    check_diag("chip A\n  part chip:B b\nend\nchip B\n  part chip:A a\nend\n", "A",
               "recursive_chip", true);
    check_diag("chip T\n  part VDD v\n  part GND g\n  net x = v.P, g.P\nend\n", "T",
               "supply_short", true);
    check_diag("chip T\n  pin in A\n  part NMOS n\n  part GND g\n  net x = A, n.A\n"
               "  net y = n.B, g.P\nend\n",
               "T", "floating_input", false);
    check_diag("chip T\n  pin in A\nend\n", "T", "unconnected_pin", false);
    check_diag("chip T\n  pin in A width 4\n  pin out Y width 2\n  net x = A, Y\nend\n", "T",
               "width_mismatch", false);
    check_diag("chip T\n  pin in A at 0,0\n  wire 0,0 5,0\nend\n", "T", "dangling_wire",
               false);
    check_diag("chip D\n  form die\n  part RELAY k\nend\n", "D", "not_on_die", true);
    check_diag("chip I\n  integrated yes\nend\n", "I", "integrated_not_die", true);
    check_diag("chip C\n  form die\nend\nchip T\n  part chip:C c\nend\n", "T",
               "die_outside_chip", true);
    check_diag("chip T\n  pin in A\n  part VDD v\n  net x = A, v.P\nend\n", "T",
               "input_on_supply", false);
}

static void test_definition_errors_reported_once(void)
{
    /* Two instances of a broken chip: one diagnostic, about the chip. */
    ClackDesign *d = design("chip B\n  part NMOS n\n  net x = n.Q\nend\n"
                            "chip T\n  part chip:B b1\n  part chip:B b2\nend\n");
    ClackElab *e = clack_elaborate(d, "T");
    uint32_t count = 0;
    for (uint32_t i = 0; i < clack_elab_diag_count(e); i++) {
        const ClackDiagnostic *g = clack_elab_diag(e, i);
        if (strcmp(g->code, "unknown_pin") == 0) {
            count++;
            CHECK_STR_EQ(g->chip, "B");
            CHECK_INT_EQ(g->line, 3);
        }
    }
    CHECK_INT_EQ(count, 1);
    clack_elab_free(e);
    clack_design_free(d);
}

void suite_elaborate(void)
{
    RUN_TEST(test_flat_chip_simulates);
    RUN_TEST(test_hierarchy);
    RUN_TEST(test_relay_chip_from_design_doc);
    RUN_TEST(test_geometric_wires);
    RUN_TEST(test_buses_and_split);
    RUN_TEST(test_diagnostics);
    RUN_TEST(test_definition_errors_reported_once);
}
