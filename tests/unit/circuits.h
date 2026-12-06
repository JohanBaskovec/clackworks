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

/* Long enough for anything to settle: 10 s of simulated time (relays take
 * milliseconds; 1 tick = 1 ps). */
#define TC_LONG UINT64_C(10000000000000)

/* Creates a simulator with the default (physical) timing and switches it on. */
ClackSim *tc_start(const ClackNetlist *nl, uint64_t seed, ClackInitMode init);
/* The same with unit timing and arbitrary initial values. */
ClackSim *tc_start_unit(const ClackNetlist *nl, uint64_t seed);
/* The same with any parameters. */
ClackSim *tc_start_params(const ClackNetlist *nl, const ClackSimParams *p);

/* Sets an input and settles (failing the test if it doesn't settle). */
void tc_set(ClackSim *sim, ClackNode n, ClackInput level);

#endif
