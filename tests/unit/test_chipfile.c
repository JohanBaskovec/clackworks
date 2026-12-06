/* Units, the design model and .chip files (design.md §4, §10.1). */
#include <stdlib.h>
#include <string.h>

#include "chipfile.h"
#include "suites.h"
#include "testlib.h"
#include "units.h"

static char *fmt_length(int64_t nm, int64_t pitch)
{
    ClackStrBuf sb;
    clack_sb_init(&sb);
    clack_format_length(&sb, nm, pitch);
    return clack_sb_take(&sb);
}

static void test_units(void)
{
    int64_t nm;
    CHECK(clack_parse_length("12.7mm", 0, &nm) && nm == 12700000);
    CHECK(clack_parse_length("3.5um", 0, &nm) && nm == 3500);
    CHECK(clack_parse_length("-2", 2540000, &nm) && nm == -5080000);
    CHECK(clack_parse_length("0.5", 2540000, &nm) && nm == 1270000);
    CHECK(!clack_parse_length("0.5nm", 0, &nm)); /* not a whole nanometre */
    CHECK(!clack_parse_length("3", 0, &nm));     /* steps need a pitch */
    CHECK(!clack_parse_length("1.mm", 0, &nm));
    CHECK(!clack_parse_length("1furlong", 0, &nm));
    CHECK(!clack_parse_length("", 1, &nm));

    char *s = fmt_length(5080000, 2540000);
    CHECK_STR_EQ(s, "2");
    free(s);
    s = fmt_length(1270000, 2540000);
    CHECK_STR_EQ(s, "1.27mm");
    free(s);
    s = fmt_length(-3500, 2540000);
    CHECK_STR_EQ(s, "-3.5um");
    free(s);

    ClackOhms r;
    CHECK(clack_parse_resistance("medium", &r) && r == CLACK_R_MEDIUM);
    CHECK(clack_parse_resistance("4.7k", &r) && r == CLACK_OHM(4700));
    CHECK(clack_parse_resistance("470", &r) && r == CLACK_OHM(470));
    CHECK(clack_parse_resistance("2.2M", &r) && r == CLACK_KOHM(2200));
    CHECK(!clack_parse_resistance("0", &r));
    CHECK(!clack_parse_resistance("4.7kk", &r));

    uint64_t t;
    CHECK(clack_parse_time("200", &t) && t == 200);
    CHECK(clack_parse_time("10ms", &t) && t == 10000000000u);
    CHECK(clack_parse_time("1.5us", &t) && t == 1500000);
    CHECK(!clack_parse_time("-1ms", &t));
}

static const char nand2_src[] = "# clackworks chip v1\n"
                                "chip NAND2\n"
                                "  pin in  A  width 1 side left  at 0,2\n"
                                "  pin in  B  width 1 side left  at 0,6\n"
                                "  pin out Y  width 1 side right at 12,4\n"
                                "\n"
                                "  part VDD  vdd1 at 6,0\n"
                                "  part GND  gnd1 at 6,10\n"
                                "  part PMOS p1   at 4,2  rot 1 w 1\n"
                                "  part PMOS p2   at 8,2  rot 1 w 1\n"
                                "  part NMOS n1   at 6,6  rot 1 w 1\n"
                                "  part NMOS n2   at 6,8  rot 1 w 1\n"
                                "\n"
                                "  wire 0,2 2,2 2,6 5,6              # geometric wire\n"
                                "  wire width 1 : 12,4 6,4 6,5\n"
                                "  net  nY = p1.B, p2.B, n1.A, Y     # abstract net\n"
                                "  net  nAB = n1.B, n2.A length 2    # explicit length\n"
                                "end\n";

static const char nand2_canonical[] = "# clackworks chip v1\n"
                                      "chip NAND2\n"
                                      "  form board\n"
                                      "  pin in A width 1 side left at 0,2\n"
                                      "  pin in B width 1 side left at 0,6\n"
                                      "  pin out Y width 1 side right at 12,4\n"
                                      "  part GND gnd1 at 6,10\n"
                                      "  part NMOS n1 at 6,6 rot 1 w 1\n"
                                      "  part NMOS n2 at 6,8 rot 1 w 1\n"
                                      "  part PMOS p1 at 4,2 rot 1 w 1\n"
                                      "  part PMOS p2 at 8,2 rot 1 w 1\n"
                                      "  part VDD vdd1 at 6,0\n"
                                      "  wire 0,2 2,2 2,6 5,6\n"
                                      "  wire 12,4 6,4 6,5\n"
                                      "  net nAB = n1.B, n2.A length 2\n"
                                      "  net nY = Y, n1.A, p1.B, p2.B\n"
                                      "end\n";

static ClackChip *parse_one(const char *src, ClackParseError *err)
{
    ClackChip **chips;
    uint32_t n;
    if (!clack_chipfile_parse(src, &chips, &n, err))
        return NULL;
    CHECK_INT_EQ(n, 1);
    ClackChip *c = chips[0];
    for (uint32_t i = 1; i < n; i++)
        clack_chip_free(chips[i]);
    free(chips);
    return c;
}

static void test_parse_design_doc_example(void)
{
    ClackParseError err;
    ClackChip *c = parse_one(nand2_src, &err);
    CHECK(c != NULL);
    if (!c)
        return;
    CHECK_STR_EQ(c->name, "NAND2");
    CHECK_INT_EQ(c->n_pins, 3);
    CHECK_INT_EQ(c->n_parts, 6);
    CHECK_INT_EQ(c->n_wires, 2);
    CHECK_INT_EQ(c->n_nets, 2);
    CHECK_INT_EQ(c->pins[2].dir, CLACK_DIR_OUT);
    CHECK(c->pins[2].at.x == 12 * 2540000);
    const ClackPart *p1 = clack_chip_find_part(c, "p1");
    CHECK(p1 && p1->kind == CLACK_PART_PMOS && p1->rot == 1 && p1->w == 1);
    CHECK(c->nets[1].has_length && c->nets[1].length == 2 * 2540000);

    char *text = clack_chipfile_write(c);
    CHECK_STR_EQ(text, nand2_canonical);
    clack_chip_free(c);

    /* Canonical text reads back to the same text. */
    c = parse_one(text, &err);
    CHECK(c != NULL);
    char *again = c ? clack_chipfile_write(c) : NULL;
    CHECK_STR_EQ(again, text);
    free(text);
    free(again);
    clack_chip_free(c);
}

static void test_parse_relay_example(void)
{
    static const char src[] = "chip RELAY_AND\n"
                              "  form panel\n"
                              "  pin in  A  width 1 side left  at 0,2\n"
                              "  pin in  B  width 1 side left  at 0,10\n"
                              "  pin out Y  width 1 side right at 30,6\n"
                              "  part VDD   vdd1 at 10,0\n"
                              "  part GND   gnd1 at 4,14\n"
                              "  part RELAY ka   at 4,2   poles 1\n"
                              "  part RELAY kb   at 16,2  poles 1\n"
                              "  net a_coil = A, ka.C1\n"
                              "  net b_coil = B, kb.C1\n"
                              "  net coil_gnd = ka.C2, kb.C2, gnd1.P\n"
                              "  net chain0 = vdd1.P, ka.COM1\n"
                              "  net chain1 = ka.NO1, kb.COM1\n"
                              "  net out    = kb.NO1, Y\n"
                              "end\n";
    ClackParseError err;
    ClackChip *c = parse_one(src, &err);
    CHECK(c != NULL);
    if (!c)
        return;
    CHECK_INT_EQ(c->form, CLACK_FORM_PANEL);
    CHECK(c->parts[2].at.x == 4 * 5000000); /* panel pitch: 5 mm */
    CHECK_INT_EQ(c->n_nets, 6);
    clack_chip_free(c);
}

static void test_parse_options_and_units(void)
{
    static const char src[] = "chip X\n"
                              "  pin in D width 8\n"   /* no position: abstract only */
                              "  part SPLIT s at 1.27mm,3 width 8 split 4,4\n"
                              "  part RESISTOR r1 r 4.7k\n"
                              "  part PULLUP pu\n"
                              "  part chip:NAND2 u1 at 10,0 rot 2 mirror tier 1\n"
                              "  wire width 8 : 0,0 1.27mm,0\n"
                              "  net d = D, s.BUS\n"
                              "end\n";
    ClackParseError err;
    ClackChip *c = parse_one(src, &err);
    CHECK(c != NULL);
    if (!c)
        return;
    CHECK(!c->pins[0].placed);
    CHECK_INT_EQ(c->pins[0].width, 8);
    const ClackPart *s = clack_chip_find_part(c, "s");
    CHECK(s && s->n_split == 2 && s->split[0] == 4 && s->at.x == 1270000);
    CHECK(clack_chip_find_part(c, "pu")->r == CLACK_R_MEDIUM);
    const ClackPart *u = clack_chip_find_part(c, "u1");
    CHECK(u && u->kind == CLACK_PART_CHIP && strcmp(u->chip, "NAND2") == 0 && u->mirror &&
          u->rot == 2 && u->tier == 1);
    char *text = clack_chipfile_write(c);
    CHECK(text && strstr(text, "  part SPLIT s at 1.27mm,3 width 8 split 4,4\n"));
    CHECK(text && strstr(text, "  part RESISTOR r1 r 4.7k\n"));
    CHECK(text && strstr(text, "  part PULLUP pu r medium\n"));
    CHECK(text && strstr(text, "  part chip:NAND2 u1 at 10,0 rot 2 mirror tier 1\n"));
    CHECK(text && strstr(text, "  wire width 8 : 0,0 1.27mm,0\n"));
    free(text);
    clack_chip_free(c);
}

static void check_error(const char *src, uint32_t line, const char *fragment)
{
    ClackChip **chips = NULL;
    uint32_t n = 0;
    ClackParseError err;
    bool ok = clack_chipfile_parse(src, &chips, &n, &err);
    CHECK(!ok);
    if (ok) {
        for (uint32_t i = 0; i < n; i++)
            clack_chip_free(chips[i]);
        free(chips);
        return;
    }
    CHECK_INT_EQ(err.line, line);
    if (!strstr(err.message, fragment)) {
        CHECK_STR_EQ(err.message, fragment);
    }
}

static void test_parse_errors(void)
{
    check_error("", 0, "no chip");
    check_error("chip A\n", 2, "missing its 'end'");
    check_error("chip A\n  part FOO f\nend\n", 2, "unknown part kind 'FOO'");
    check_error("chip A\n  part NMOS n poles 2\nend\n", 2, "no option 'poles'");
    check_error("chip A\n  part NMOS n\n  part PMOS n\nend\n", 3, "already used");
    check_error("chip A\n  pin in X\n  net X = a.b\nend\n", 3, "already used");
    check_error("chip A\n  part RELAY k poles 5\nend\n", 2, "poles must be");
    check_error("chip A\n  part NMOS n at 1\nend\n", 2, "expected a position");
    check_error("chip A\n  part NMOS n at 1,2\n  form panel\nend\n", 3, "must come before");
    check_error("chip A\n  wire 1,1\nend\n", 2, "at least two points");
    check_error("chip A\n  wire 0,0 2,0 3,1\nend\n", 2, "never diagonally: '3,1' after '2,0'");
    check_error("chip A\n  net n = a.b, a.b\nend\n", 2, "twice");
    check_error("chip A\n  net n = a.b c\nend\n", 2, "expected part.pin");
    check_error("chip A\n  part SPLIT s width 8 split 4,3\nend\n", 2, "add up to 7");
    check_error("chip A\n  part SPLIT s\nend\n", 2, "needs its bus width");
    check_error("chip A\n  part RESISTOR r r 0\nend\n", 2, "bad resistance");
    check_error("chip 9A\nend\n", 1, "not a valid name");
    check_error("chip A\nend\nchip A\nend\n", 4, "defined twice");
    check_error("# clackworks chip v2\nchip A\nend\n", 1, "version 2");
    check_error("part NMOS n\n", 1, "expected 'chip NAME'");
    check_error("chip A\n  pin sideways X\nend\n", 2, "pin direction");
    check_error("chip A\n  frobnicate\nend\n", 2, "unknown keyword");
}

static void test_multiple_chips_and_crlf(void)
{
    ClackChip **chips;
    uint32_t n;
    ClackParseError err;
    CHECK(clack_chipfile_parse("chip A\r\n  pin in X\r\nend\r\nchip B\r\nend\r\n", &chips, &n,
                               &err));
    CHECK_INT_EQ(n, 2);
    CHECK_STR_EQ(chips[0]->pins[0].name, "X");
    for (uint32_t i = 0; i < n; i++)
        clack_chip_free(chips[i]);
    free(chips);
}

static void test_design_rename_and_replace(void)
{
    ClackDesign *d = clack_design_new();
    ClackChip **chips;
    uint32_t n;
    ClackParseError err;
    CHECK(clack_chipfile_parse("chip INV\nend\nchip TOP\n  part chip:INV u1\n"
                               "  part chip:INV u2\nend\n",
                               &chips, &n, &err));
    for (uint32_t i = 0; i < n; i++)
        CHECK(clack_design_put(d, chips[i]));
    free(chips);
    CHECK(clack_design_rename(d, "INV", "NOT"));
    CHECK(clack_design_find(d, "INV") == NULL);
    const ClackChip *top = clack_design_find(d, "TOP");
    CHECK(top && strcmp(top->parts[0].chip, "NOT") == 0 && strcmp(top->parts[1].chip, "NOT") == 0);
    CHECK(!clack_design_rename(d, "NOT", "TOP")); /* taken */
    CHECK(clack_design_put(d, clack_chip_new("TOP")));
    CHECK_INT_EQ(d->n_chips, 2);
    CHECK_INT_EQ(clack_design_find(d, "TOP")->n_parts, 0);
    CHECK(clack_design_remove(d, "NOT"));
    CHECK(!clack_design_remove(d, "NOT"));
    clack_design_free(d);
}

static void test_part_pins(void)
{
    ClackPart relay = {0};
    relay.kind = CLACK_PART_RELAY;
    relay.poles = 2;
    ClackPartPin pins[16];
    uint32_t n = clack_part_pins(&relay, NULL, pins, 16);
    CHECK_INT_EQ(n, 8);
    CHECK_STR_EQ(pins[2].name, "COM1");
    CHECK_STR_EQ(pins[7].name, "NC2");

    /* Rotation turns clockwise (y points down); mirror flips x first. */
    ClackPart p = {0};
    p.kind = CLACK_PART_NMOS;
    p.at = (ClackPoint){100, 100};
    ClackPoint a = clack_part_pin_position(&p, (ClackPoint){2, 0}, 10);
    CHECK(a.x == 120 && a.y == 100);
    p.rot = 1;
    a = clack_part_pin_position(&p, (ClackPoint){2, 0}, 10);
    CHECK(a.x == 100 && a.y == 120);
    p.rot = 0;
    p.mirror = true;
    a = clack_part_pin_position(&p, (ClackPoint){2, 0}, 10);
    CHECK(a.x == 80 && a.y == 100);
}

void suite_chipfile(void)
{
    RUN_TEST(test_units);
    RUN_TEST(test_parse_design_doc_example);
    RUN_TEST(test_parse_relay_example);
    RUN_TEST(test_parse_options_and_units);
    RUN_TEST(test_parse_errors);
    RUN_TEST(test_multiple_chips_and_crlf);
    RUN_TEST(test_design_rename_and_replace);
    RUN_TEST(test_part_pins);
}
