/*
 * Elaboration (design.md §4.5): flattening a design into a netlist.
 *
 * Starting from a top chip, every chip instance is expanded recursively into
 * its parts, and every connection (geometric wires, abstract nets, SPLIT
 * parts, pins passing through instance boundaries) is merged into nodes.
 * The result is a ClackNetlist the simulator runs, plus a side table that
 * maps instance paths ("top/alu/add3/Y") to nodes, relays and lamps, for
 * probing and for error messages.
 *
 * Elaboration also checks the design and reports diagnostics: errors (an
 * unknown chip or pin, a chip containing itself) prevent simulation;
 * warnings (a floating input, a dangling wire, mismatched bus widths) don't.
 *
 * Connectivity rules for geometric wires (design.md §4.3): a wire's endpoint
 * connects to any pin at the same point, to any corner of another wire there,
 * and to another wire whose segment it lies on (a T-junction). Crossing
 * wires don't connect, and neither does a pin under the middle of a wire.
 */
#ifndef CLACK_ELABORATE_H
#define CLACK_ELABORATE_H

#include <stdbool.h>
#include <stdint.h>

#include "model.h"
#include "netlist.h"

typedef enum { CLACK_SEV_ERROR, CLACK_SEV_WARNING } ClackSeverity;

typedef struct {
    ClackSeverity severity;
    char code[32];     /* stable identifier, e.g. "unknown_chip", "floating_input" */
    char chip[CLACK_NAME_MAX]; /* the chip definition it is about ("" if none) */
    uint32_t line;     /* line in that chip's file, 0 if unknown */
    char where[256];   /* instance path, e.g. "top/u1/n2.G" */
    char message[256];
} ClackDiagnostic;

typedef struct ClackElab ClackElab;

/*
 * Elaborates `top_chip` of the design. Its input and inout pins become
 * netlist inputs (driven by test benches, clack_sim_set_input). Always
 * returns a result when memory allows (NULL only when out of memory);
 * check clack_elab_netlist() for NULL to see whether errors prevented
 * building the netlist.
 */
ClackElab *clack_elaborate(const ClackDesign *design, const char *top_chip);
void clack_elab_free(ClackElab *e);

/* The netlist, or NULL if there were errors. Owned by the ClackElab. */
const ClackNetlist *clack_elab_netlist(const ClackElab *e);

uint32_t clack_elab_diag_count(const ClackElab *e);
const ClackDiagnostic *clack_elab_diag(const ClackElab *e, uint32_t i);
uint32_t clack_elab_error_count(const ClackElab *e);

/*
 * Looks up an instance path: a pin, a net, a part pin ("top/u1/n2.G" or
 * "top/u1/n2/G"), or a probe. "top/" may be left out. Fills up to `max`
 * nodes (one per bit, low bit first) and returns the width, or 0 if the
 * path names nothing.
 */
uint32_t clack_elab_lookup(const ClackElab *e, const char *path, ClackNode *nodes, uint32_t max);

/* Relays and lamps by instance path; CLACK_NONE if not found. */
uint32_t clack_elab_find_relay(const ClackElab *e, const char *path);
uint32_t clack_elab_find_lamp(const ClackElab *e, const char *path);
/* Switches and buttons (the simulator's switch index); *button tells which. */
uint32_t clack_elab_find_switch(const ClackElab *e, const char *path, bool *button);
bool clack_elab_switch_is_button(const ClackElab *e, uint32_t sw);

/* The top chip's pins, in declaration order. */
uint32_t clack_elab_pin_count(const ClackElab *e);
const ClackPinDef *clack_elab_pin(const ClackElab *e, uint32_t i);
/* The nodes of top pin i (one per bit). */
const ClackNode *clack_elab_pin_nodes(const ClackElab *e, uint32_t i);

/* Every named thing, for listings: entry i's path and width (nodes via
 * clack_elab_lookup). Kinds: 0 node, 1 relay, 2 lamp, 3 switch or button
 * (entry.width is then unused; see clack_elab_find_switch). */
uint32_t clack_elab_entry_count(const ClackElab *e);
const char *clack_elab_entry(const ClackElab *e, uint32_t i, uint32_t *width, int *kind);

#endif
