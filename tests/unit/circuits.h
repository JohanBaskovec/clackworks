/*
 * Small circuits built from basic parts, shared by the simulator tests.
 * These are test fixtures, not game content: the game never builds gates
 * for the player.
 */
#ifndef CLACK_TEST_CIRCUITS_H
#define CLACK_TEST_CIRCUITS_H

#include "netlist.h"
#include "sim.h"

/* An input node, already marked as an input. */
ClackNode tc_input(ClackNetlist *nl, const char *name);

void tc_cmos_inv(ClackNetlist *nl, ClackNode in, ClackNode out);
void tc_cmos_nand2(ClackNetlist *nl, ClackNode a, ClackNode b, ClackNode y);
void tc_cmos_nor2(ClackNetlist *nl, ClackNode a, ClackNode b, ClackNode y);
void tc_nmos_inv(ClackNetlist *nl, ClackNode in, ClackNode out); /* with a pull-up */

/* A relay whose coil runs from `coil` to GND. */
uint32_t tc_relay(ClackNetlist *nl, ClackNode coil);

/* Creates a simulator, switches it on and lets it settle. */
ClackSim *tc_start(const ClackNetlist *nl, uint64_t seed, ClackInitMode init);

/* Sets an input and settles (failing the test if it doesn't settle). */
void tc_set(ClackSim *sim, ClackNode n, ClackInput level);

#endif
