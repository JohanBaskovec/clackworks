/*
 * The flat netlist: nodes (wires) and the basic elements between them.
 *
 * This is what the simulator runs. Elaboration (elaborate.h) flattens the
 * player's chips into a netlist; tests also build netlists directly with
 * these functions.
 *
 * Conventions:
 * - Nodes are numbered from 0. Node 0 is GND and node 1 is VDD; they exist in
 *   every netlist and are the global supply rails.
 * - One-way elements are given anode first: a diode's anode is `a` and its
 *   cathode `b`; a triode's plate is `a` and its cathode `b`.
 * - Resistances are in milliohms (ClackOhms), always integers, so results are
 *   identical on every platform (design.md §1).
 *
 * Builder functions return the new item's index, or CLACK_NONE if an argument
 * is invalid; the first such error is kept (clack_netlist_error()) so a long
 * build sequence can check once at the end.
 */
#ifndef CLACK_NETLIST_H
#define CLACK_NETLIST_H

#include <stdbool.h>
#include <stdint.h>

typedef uint32_t ClackNode;
typedef uint64_t ClackOhms; /* milliohms */

#define CLACK_GND ((ClackNode)0)
#define CLACK_VDD ((ClackNode)1)
#define CLACK_NONE UINT32_MAX

#define CLACK_OHM(x) ((ClackOhms)(x) * 1000u)
#define CLACK_KOHM(x) ((ClackOhms)(x) * 1000000u)
#define CLACK_MOHM(x) ((ClackOhms)(x) * 1000000000u)

/* The named resistor values of design.md §4.1 ("low / medium / high"). */
#define CLACK_R_LOW CLACK_KOHM(1)
#define CLACK_R_MEDIUM CLACK_KOHM(100)
#define CLACK_R_HIGH CLACK_MOHM(1)

typedef struct ClackNetlist ClackNetlist;

ClackNetlist *clack_netlist_new(void);
void clack_netlist_free(ClackNetlist *nl);

/* NULL if every builder call so far succeeded, else the first error. */
const char *clack_netlist_error(const ClackNetlist *nl);

/* A new node. `name` (may be NULL) is for diagnostics and debugging. */
ClackNode clack_netlist_add_node(ClackNetlist *nl, const char *name);
uint32_t clack_netlist_node_count(const ClackNetlist *nl);
const char *clack_netlist_node_name(const ClackNetlist *nl, ClackNode node);

/* Physical length of a node's wiring in nanometres (default 0). Long wires
 * add capacitance and propagation time (design.md §5.5). Elaboration
 * computes it from the layout. */
bool clack_netlist_set_length(ClackNetlist *nl, ClackNode node, uint64_t nm);
uint64_t clack_netlist_node_length(const ClackNetlist *nl, ClackNode node);

/*
 * Marks a node as an input: something outside the circuit (a test bench, and
 * later a device or a higher-tier region) can drive it to 0 or 1 or release
 * it (see clack_sim_set_input).
 */
bool clack_netlist_mark_input(ClackNetlist *nl, ClackNode node);

/* Transistors: conduct a<->b when the gate is 1 (NMOS) or 0 (PMOS). Width
 * w >= 1 divides the on-resistance. */
uint32_t clack_netlist_add_nmos(ClackNetlist *nl, ClackNode gate, ClackNode a, ClackNode b,
                                uint32_t width);
uint32_t clack_netlist_add_pmos(ClackNetlist *nl, ClackNode gate, ClackNode a, ClackNode b,
                                uint32_t width);

uint32_t clack_netlist_add_resistor(ClackNetlist *nl, ClackNode a, ClackNode b, ClackOhms r);

/* Conducts from anode to cathode only. */
uint32_t clack_netlist_add_diode(ClackNetlist *nl, ClackNode anode, ClackNode cathode);

/* Conducts from plate to cathode only, while the grid is 1. */
uint32_t clack_netlist_add_triode(ClackNetlist *nl, ClackNode plate, ClackNode grid,
                                  ClackNode cathode);

/*
 * A relay: a coil (a load between coil1 and coil2) and up to 4 poles added
 * with clack_netlist_add_relay_pole. Returns the relay's index.
 */
uint32_t clack_netlist_add_relay(ClackNetlist *nl, ClackNode coil1, ClackNode coil2);

/*
 * Adds a pole to a relay: COM connects to NO while the armature is pulled in
 * and to NC while it is at rest. Pass CLACK_NONE for an unused NO or NC.
 */
bool clack_netlist_add_relay_pole(ClackNetlist *nl, uint32_t relay, ClackNode com, ClackNode no,
                                  ClackNode nc);

/* An incandescent lamp between a and b: a load. Returns the lamp's index. */
uint32_t clack_netlist_add_lamp(ClackNetlist *nl, ClackNode a, ClackNode b);

/*
 * A hand-operated switch (a toggle switch or a push button, design.md §8.1)
 * with up to 4 poles: COM connects to NO while it is on (pressed) and to NC
 * while it is off. The simulator's clack_sim_set_switch operates it.
 */
uint32_t clack_netlist_add_switch(ClackNetlist *nl);
bool clack_netlist_add_switch_pole(ClackNetlist *nl, uint32_t sw, ClackNode com, ClackNode no,
                                   ClackNode nc);

uint32_t clack_netlist_relay_count(const ClackNetlist *nl);
uint32_t clack_netlist_switch_count(const ClackNetlist *nl);
uint32_t clack_netlist_lamp_count(const ClackNetlist *nl);

#endif
