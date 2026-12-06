#include "netlist_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static void fail(ClackNetlist *nl, const char *fmt, ...)
{
    if (nl->failed)
        return; /* keep the first error: later ones are usually consequences */
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(nl->error, sizeof nl->error, fmt, ap);
    va_end(ap);
    nl->failed = true;
}

/* Grows an array to hold at least `need` items. */
static bool grow(void **data, uint32_t *cap, uint32_t need, size_t item_size)
{
    if (need <= *cap)
        return true;
    uint32_t n = *cap ? *cap : 16;
    while (n < need)
        n *= 2;
    void *p = realloc(*data, (size_t)n * item_size);
    if (!p)
        return false;
    *data = p;
    *cap = n;
    return true;
}

ClackNetlist *clack_netlist_new(void)
{
    ClackNetlist *nl = calloc(1, sizeof *nl);
    if (!nl)
        return NULL;
    if (clack_netlist_add_node(nl, "GND") != CLACK_GND ||
        clack_netlist_add_node(nl, "VDD") != CLACK_VDD) {
        clack_netlist_free(nl);
        return NULL;
    }
    return nl;
}

void clack_netlist_free(ClackNetlist *nl)
{
    if (!nl)
        return;
    for (uint32_t i = 0; i < nl->node_count; i++)
        free(nl->node_names[i]);
    free(nl->node_names);
    free(nl->is_input);
    free(nl->length_nm);
    free(nl->elems);
    free(nl->loads);
    free(nl->relays);
    free(nl->lamp_load);
    free(nl->switch_poles);
    free(nl);
}

const char *clack_netlist_error(const ClackNetlist *nl)
{
    return nl->failed ? nl->error : NULL;
}

ClackNode clack_netlist_add_node(ClackNetlist *nl, const char *name)
{
    uint32_t cap = nl->node_cap;
    if (!grow((void **)&nl->node_names, &cap, nl->node_count + 1, sizeof(char *))) {
        fail(nl, "out of memory");
        return CLACK_NONE;
    }
    cap = nl->node_cap;
    if (!grow((void **)&nl->is_input, &cap, nl->node_count + 1, 1)) {
        fail(nl, "out of memory");
        return CLACK_NONE;
    }
    cap = nl->node_cap;
    if (!grow((void **)&nl->length_nm, &cap, nl->node_count + 1, sizeof(uint64_t))) {
        fail(nl, "out of memory");
        return CLACK_NONE;
    }
    nl->node_cap = cap;

    char *copy = NULL;
    if (name) {
        size_t len = strlen(name);
        copy = malloc(len + 1);
        if (!copy) {
            fail(nl, "out of memory");
            return CLACK_NONE;
        }
        memcpy(copy, name, len + 1);
    }
    nl->node_names[nl->node_count] = copy;
    nl->is_input[nl->node_count] = 0;
    nl->length_nm[nl->node_count] = 0;
    return nl->node_count++;
}

uint32_t clack_netlist_node_count(const ClackNetlist *nl)
{
    return nl->node_count;
}

const char *clack_netlist_node_name(const ClackNetlist *nl, ClackNode node)
{
    return node < nl->node_count ? nl->node_names[node] : NULL;
}

static bool check_node(ClackNetlist *nl, ClackNode n, const char *what)
{
    if (n >= nl->node_count) {
        fail(nl, "%s: no node %u", what, (unsigned)n);
        return false;
    }
    return true;
}

bool clack_netlist_set_length(ClackNetlist *nl, ClackNode node, uint64_t nm)
{
    if (!check_node(nl, node, "length"))
        return false;
    nl->length_nm[node] = nm;
    return true;
}

uint64_t clack_netlist_node_length(const ClackNetlist *nl, ClackNode node)
{
    return node < nl->node_count ? nl->length_nm[node] : 0;
}

bool clack_netlist_mark_input(ClackNetlist *nl, ClackNode node)
{
    if (!check_node(nl, node, "input"))
        return false;
    if (node == CLACK_GND || node == CLACK_VDD) {
        fail(nl, "input: the supply rails can't be inputs");
        return false;
    }
    nl->is_input[node] = 1;
    return true;
}

static uint32_t add_elem(ClackNetlist *nl, uint8_t kind, ClackNode a, ClackNode b, uint32_t ctrl,
                         uint64_t param)
{
    if (!grow((void **)&nl->elems, &nl->elem_cap, nl->elem_count + 1, sizeof(Element))) {
        fail(nl, "out of memory");
        return CLACK_NONE;
    }
    nl->elems[nl->elem_count] = (Element){kind, a, b, ctrl, param};
    return nl->elem_count++;
}

static uint32_t add_mos(ClackNetlist *nl, uint8_t kind, ClackNode gate, ClackNode a, ClackNode b,
                        uint32_t width)
{
    const char *what = kind == EL_NMOS ? "nmos" : "pmos";
    if (!check_node(nl, gate, what) || !check_node(nl, a, what) || !check_node(nl, b, what))
        return CLACK_NONE;
    if (width < 1) {
        fail(nl, "%s: width must be at least 1", what);
        return CLACK_NONE;
    }
    return add_elem(nl, kind, a, b, gate, width);
}

uint32_t clack_netlist_add_nmos(ClackNetlist *nl, ClackNode gate, ClackNode a, ClackNode b,
                                uint32_t width)
{
    return add_mos(nl, EL_NMOS, gate, a, b, width);
}

uint32_t clack_netlist_add_pmos(ClackNetlist *nl, ClackNode gate, ClackNode a, ClackNode b,
                                uint32_t width)
{
    return add_mos(nl, EL_PMOS, gate, a, b, width);
}

uint32_t clack_netlist_add_resistor(ClackNetlist *nl, ClackNode a, ClackNode b, ClackOhms r)
{
    if (!check_node(nl, a, "resistor") || !check_node(nl, b, "resistor"))
        return CLACK_NONE;
    if (r == 0) {
        fail(nl, "resistor: resistance must be above zero");
        return CLACK_NONE;
    }
    return add_elem(nl, EL_RESISTOR, a, b, 0, r);
}

uint32_t clack_netlist_add_diode(ClackNetlist *nl, ClackNode anode, ClackNode cathode)
{
    if (!check_node(nl, anode, "diode") || !check_node(nl, cathode, "diode"))
        return CLACK_NONE;
    return add_elem(nl, EL_DIODE, anode, cathode, 0, 0);
}

uint32_t clack_netlist_add_triode(ClackNetlist *nl, ClackNode plate, ClackNode grid,
                                  ClackNode cathode)
{
    if (!check_node(nl, plate, "triode") || !check_node(nl, grid, "triode") ||
        !check_node(nl, cathode, "triode"))
        return CLACK_NONE;
    return add_elem(nl, EL_TRIODE, plate, cathode, grid, 0);
}

static uint32_t add_load(ClackNetlist *nl, uint8_t kind, ClackNode a, ClackNode b, uint32_t owner)
{
    if (!grow((void **)&nl->loads, &nl->load_cap, nl->load_count + 1, sizeof(Load))) {
        fail(nl, "out of memory");
        return CLACK_NONE;
    }
    uint32_t e = add_elem(nl, EL_LOAD, a, b, nl->load_count, 0);
    if (e == CLACK_NONE)
        return CLACK_NONE;
    nl->loads[nl->load_count] = (Load){kind, e, owner};
    return nl->load_count++;
}

uint32_t clack_netlist_add_relay(ClackNetlist *nl, ClackNode coil1, ClackNode coil2)
{
    if (!check_node(nl, coil1, "relay coil") || !check_node(nl, coil2, "relay coil"))
        return CLACK_NONE;
    if (!grow((void **)&nl->relays, &nl->relay_cap, nl->relay_count + 1, sizeof(Relay))) {
        fail(nl, "out of memory");
        return CLACK_NONE;
    }
    uint32_t load = add_load(nl, LOAD_COIL, coil1, coil2, nl->relay_count);
    if (load == CLACK_NONE)
        return CLACK_NONE;
    nl->relays[nl->relay_count] = (Relay){load, 0};
    return nl->relay_count++;
}

bool clack_netlist_add_relay_pole(ClackNetlist *nl, uint32_t relay, ClackNode com, ClackNode no,
                                  ClackNode nc)
{
    if (relay >= nl->relay_count) {
        fail(nl, "relay pole: no relay %u", (unsigned)relay);
        return false;
    }
    if (nl->relays[relay].poles >= 4) {
        fail(nl, "relay pole: a relay has at most 4 poles");
        return false;
    }
    if (!check_node(nl, com, "relay pole COM"))
        return false;
    if (no != CLACK_NONE && !check_node(nl, no, "relay pole NO"))
        return false;
    if (nc != CLACK_NONE && !check_node(nl, nc, "relay pole NC"))
        return false;
    if (no != CLACK_NONE && add_elem(nl, EL_CONTACT_NO, com, no, relay, 0) == CLACK_NONE)
        return false;
    if (nc != CLACK_NONE && add_elem(nl, EL_CONTACT_NC, com, nc, relay, 0) == CLACK_NONE)
        return false;
    nl->relays[relay].poles++;
    return true;
}

uint32_t clack_netlist_add_lamp(ClackNetlist *nl, ClackNode a, ClackNode b)
{
    if (!check_node(nl, a, "lamp") || !check_node(nl, b, "lamp"))
        return CLACK_NONE;
    if (!grow((void **)&nl->lamp_load, &nl->lamp_cap, nl->lamp_count + 1, sizeof(uint32_t))) {
        fail(nl, "out of memory");
        return CLACK_NONE;
    }
    uint32_t load = add_load(nl, LOAD_LAMP, a, b, nl->lamp_count);
    if (load == CLACK_NONE)
        return CLACK_NONE;
    nl->lamp_load[nl->lamp_count] = load;
    return nl->lamp_count++;
}

uint32_t clack_netlist_add_switch(ClackNetlist *nl)
{
    if (!grow((void **)&nl->switch_poles, &nl->switch_cap, nl->switch_count + 1,
              sizeof(uint32_t))) {
        fail(nl, "out of memory");
        return CLACK_NONE;
    }
    nl->switch_poles[nl->switch_count] = 0;
    return nl->switch_count++;
}

bool clack_netlist_add_switch_pole(ClackNetlist *nl, uint32_t sw, ClackNode com, ClackNode no,
                                   ClackNode nc)
{
    if (sw >= nl->switch_count) {
        fail(nl, "switch pole: no switch %u", (unsigned)sw);
        return false;
    }
    if (nl->switch_poles[sw] >= 4) {
        fail(nl, "switch pole: a switch has at most 4 poles");
        return false;
    }
    if (!check_node(nl, com, "switch pole COM"))
        return false;
    if (no != CLACK_NONE && !check_node(nl, no, "switch pole NO"))
        return false;
    if (nc != CLACK_NONE && !check_node(nl, nc, "switch pole NC"))
        return false;
    if (no != CLACK_NONE && add_elem(nl, EL_SWITCH_NO, com, no, sw, 0) == CLACK_NONE)
        return false;
    if (nc != CLACK_NONE && add_elem(nl, EL_SWITCH_NC, com, nc, sw, 0) == CLACK_NONE)
        return false;
    nl->switch_poles[sw]++;
    return true;
}

uint32_t clack_netlist_switch_count(const ClackNetlist *nl)
{
    return nl->switch_count;
}

uint32_t clack_netlist_relay_count(const ClackNetlist *nl)
{
    return nl->relay_count;
}

uint32_t clack_netlist_lamp_count(const ClackNetlist *nl)
{
    return nl->lamp_count;
}
