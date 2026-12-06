/* The auto-router (design.md §4.3). */
#include <stdlib.h>
#include <string.h>

#include "chipfile.h"
#include "elaborate.h"
#include "router.h"
#include "suites.h"
#include "testlib.h"

#define PITCH 2540000 /* board grid */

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

static ClackPoint P(int64_t x, int64_t y)
{
    return (ClackPoint){x * PITCH, y * PITCH};
}

/* Routes between two endpoints and adds the wire to the chip. */
static bool route(ClackDesign *d, const char *chip, const char *from, const char *to,
                  uint32_t *corners)
{
    ClackChip *c = clack_design_find(d, chip);
    ClackPoint a, b;
    uint32_t wa, wb;
    CHECK(clack_endpoint_position(d, c, from, &a, &wa));
    CHECK(clack_endpoint_position(d, c, to, &b, &wb));
    ClackPoint *pts;
    uint32_t n;
    char why[128];
    if (!clack_route(d, c, a, b, &pts, &n, why, sizeof why))
        return false;
    /* Every segment is horizontal or vertical, and the ends are right. */
    CHECK(pts[0].x == a.x && pts[0].y == a.y);
    CHECK(pts[n - 1].x == b.x && pts[n - 1].y == b.y);
    for (uint32_t i = 0; i + 1 < n; i++)
        CHECK(pts[i].x == pts[i + 1].x || pts[i].y == pts[i + 1].y);
    ClackWire *w = clack_chip_add_wire(c);
    w->pts = pts;
    w->n_pts = n;
    w->width = wa;
    if (corners)
        *corners = n - 2;
    return true;
}

static bool connected(const ClackDesign *d, const char *chip, const char *x, const char *y)
{
    ClackElab *e = clack_elaborate(d, chip);
    ClackNode a = CLACK_NONE, b = CLACK_NONE;
    clack_elab_lookup(e, x, &a, 1);
    clack_elab_lookup(e, y, &b, 1);
    CHECK(a != CLACK_NONE && b != CLACK_NONE);
    clack_elab_free(e);
    return a == b;
}

static void test_straight_route(void)
{
    ClackDesign *d = design("chip T\n  pin in A at 0,0\n  pin out Y at 10,0\nend\n");
    uint32_t corners = 99;
    CHECK(route(d, "T", "A", "Y", &corners));
    CHECK_INT_EQ(corners, 0);
    CHECK(connected(d, "T", "A", "Y"));
    clack_design_free(d);
}

static void test_routes_around_parts(void)
{
    /* A relay sits on the straight line between the pins. */
    ClackDesign *d = design("chip T\n  pin in A at 0,4\n  pin out Y at 20,4\n"
                            "  part RELAY k at 8,2\nend\n");
    uint32_t corners;
    CHECK(route(d, "T", "A", "Y", &corners));
    CHECK(corners >= 2);
    /* The wire stays off the relay's body (x 8..14, y 2..4). */
    const ClackChip *c = clack_design_find(d, "T");
    const ClackWire *w = &c->wires[0];
    for (uint32_t i = 0; i + 1 < w->n_pts; i++) {
        ClackPoint a = w->pts[i], b = w->pts[i + 1];
        int64_t lx = (a.x < b.x ? a.x : b.x) / PITCH, hx = (a.x < b.x ? b.x : a.x) / PITCH;
        int64_t ly = (a.y < b.y ? a.y : b.y) / PITCH, hy = (a.y < b.y ? b.y : a.y) / PITCH;
        CHECK(hx < 8 || lx > 14 || hy < 2 || ly > 4);
    }
    CHECK(connected(d, "T", "A", "Y"));
    CHECK(!connected(d, "T", "A", "k.C1"));
    clack_design_free(d);
}

static void test_crosses_but_never_joins_wires(void)
{
    /* B-Z is wired vertically across the way from A to Y. */
    ClackDesign *d = design("chip T\n"
                            "  pin in A at 0,5\n  pin out Y at 10,5\n"
                            "  pin in B at 5,0\n  pin out Z at 5,10\n"
                            "  wire 5,0 5,10\n"
                            "end\n");
    CHECK(route(d, "T", "A", "Y", NULL));
    CHECK(connected(d, "T", "A", "Y"));
    CHECK(!connected(d, "T", "A", "B"));
    clack_design_free(d);
}

static void test_wires_to_part_pins(void)
{
    /* Wiring an inverter by auto-routing every connection. */
    ClackDesign *d = design("chip T\n"
                            "  pin in A at 0,6\n  pin out Y at 20,6\n"
                            "  part PMOS p at 8,2\n  part NMOS n at 8,8\n"
                            "  part VDD v at 14,0\n  part GND g at 14,14\n"
                            "end\n");
    CHECK(route(d, "T", "A", "p.G", NULL));
    CHECK(route(d, "T", "A", "n.G", NULL) || route(d, "T", "p.G", "n.G", NULL));
    CHECK(route(d, "T", "p.B", "n.A", NULL));
    CHECK(route(d, "T", "Y", "n.A", NULL) || route(d, "T", "Y", "p.B", NULL));
    CHECK(route(d, "T", "v.P", "p.A", NULL));
    CHECK(route(d, "T", "g.P", "n.B", NULL));
    ClackElab *e = clack_elaborate(d, "T");
    CHECK_INT_EQ(clack_elab_error_count(e), 0);
    for (uint32_t i = 0; i < clack_elab_diag_count(e); i++)
        CHECK_STR_EQ(clack_elab_diag(e, i)->message, "(no diagnostic)");
    clack_elab_free(e);
    CHECK(connected(d, "T", "A", "n.G"));
    CHECK(connected(d, "T", "Y", "p.B"));
    CHECK(!connected(d, "T", "A", "Y"));
    clack_design_free(d);
}

static void test_route_failures(void)
{
    ClackDesign *d = design("chip T\n  pin in A at 0,0\n  pin out Y at 3,3\nend\n");
    ClackChip *c = clack_design_find(d, "T");
    ClackPoint *pts;
    uint32_t n;
    char why[128];
    CHECK(!clack_route(d, c, P(0, 0), (ClackPoint){PITCH / 2, 0}, &pts, &n, why, sizeof why));
    CHECK(strstr(why, "grid") != NULL);
    CHECK(!clack_route(d, c, P(1, 1), P(1, 1), &pts, &n, why, sizeof why));
    /* Y walled in by wire ends on all four sides. */
    ClackDesign *d2 = design("chip T\n  pin in A at 0,0\n  pin out Y at 6,6\n"
                             "  wire 6,5 2,5\n  wire 6,7 2,7\n  wire 5,6 5,0\n  wire 7,6 7,0\n"
                             "end\n");
    c = clack_design_find(d2, "T");
    CHECK(!clack_route(d2, c, P(0, 0), P(6, 6), &pts, &n, why, sizeof why));
    CHECK(strstr(why, "no free path") != NULL);
    ClackPoint pos;
    uint32_t width;
    CHECK(!clack_endpoint_position(d2, c, "nope.X", &pos, &width));
    CHECK(!clack_endpoint_position(d2, c, "B", &pos, &width));
    clack_design_free(d);
    clack_design_free(d2);
}

void suite_router(void)
{
    RUN_TEST(test_straight_route);
    RUN_TEST(test_routes_around_parts);
    RUN_TEST(test_crosses_but_never_joins_wires);
    RUN_TEST(test_wires_to_part_pins);
    RUN_TEST(test_route_failures);
}
