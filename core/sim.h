/*
 * Tier 0: the switch-level simulator (design.md §5).
 *
 * Every basic part is a switch, a one-way switch, a resistor or a load. When
 * something changes, the simulator recomputes the "connected group" around
 * it (the nodes joined by conducting elements) and decides each node's value
 * from the strongest paths to the supply: the lowest-resistance path to a 1
 * and to a 0. Changes then take effect after a delay, as events.
 *
 * Usage:
 *   ClackSim *sim = clack_sim_new(netlist, NULL);   // default parameters
 *   clack_sim_power(sim, true);
 *   clack_sim_set_input(sim, a, CLACK_IN_1);
 *   clack_sim_settle(sim, 1000);
 *   clack_sim_value(sim, y);
 *
 * The netlist must stay alive, unchanged, for as long as the simulator.
 * There is no global state: any number of simulators can run side by side.
 */
#ifndef CLACK_SIM_H
#define CLACK_SIM_H

#include <stdbool.h>
#include <stdint.h>

#include "netlist.h"

/* A node's value. */
typedef enum { CLACK_0 = 0, CLACK_1 = 1, CLACK_X = 2 } ClackValue;

/* What an input is being driven to; Z means released (not driven). */
typedef enum { CLACK_IN_Z = 0, CLACK_IN_0, CLACK_IN_1 } ClackInput;

/* Node values at power-on (design.md §5.6). */
typedef enum {
    CLACK_INIT_RANDOM, /* like real hardware: latches wake up in an arbitrary state */
    CLACK_INIT_X,      /* strict, for debugging: everything starts unknown */
} ClackInitMode;

/*
 * Electrical constants. In the game these come from the era data files; the
 * defaults (clack_sim_params_default) are reasonable all-round values.
 */
typedef struct {
    uint64_t seed;      /* for power-on values and every other random choice */
    ClackInitMode init;

    /* On-resistances (milliohms). MOS values are for width 1. */
    ClackOhms r_nmos, r_pmos, r_diode, r_triode, r_contact;
    ClackOhms r_coil, r_lamp; /* loads */

    /* Both paths below this: a short circuit (design.md §5.2). */
    ClackOhms r_short;
    /* A path wins a fight when it is at least this many times stronger. */
    uint32_t ratio_min;

    /* Load thresholds, in thousandths of the supply voltage (§5.4). A relay
     * pulls in at coil_pull and drops out below coil_hold. */
    uint32_t coil_pull, coil_hold, lamp_on;
} ClackSimParams;

void clack_sim_params_default(ClackSimParams *p);

typedef struct ClackSim ClackSim;

/* `params` may be NULL for the defaults. Returns NULL if out of memory or if
 * the netlist has a builder error. */
ClackSim *clack_sim_new(const ClackNetlist *nl, const ClackSimParams *params);
void clack_sim_free(ClackSim *sim);

/*
 * The board's power switch. There is no reset (§5.6): switching on gives every
 * node a random value (or X) and lets the circuit settle from there; switching
 * off makes every node unpowered and drops out every relay.
 */
void clack_sim_power(ClackSim *sim, bool on);
bool clack_sim_powered(const ClackSim *sim);

/* Drives or releases an input node (one marked with clack_netlist_mark_input).
 * Takes effect at the current time. Returns false for a node that isn't an
 * input. Inputs keep their setting across power cycles. */
bool clack_sim_set_input(ClackSim *sim, ClackNode node, ClackInput level);

/* Simulated time, in ticks (1 tick = 1 ps). */
uint64_t clack_sim_time(const ClackSim *sim);

/* Processes every event up to and including tick `t`; time is then `t`. */
void clack_sim_run_until(ClackSim *sim, uint64_t t);

/*
 * Runs until nothing is left to happen, or until `max_ticks` have passed.
 * Returns true if the circuit settled (oscillators never do). Time is left at
 * the last event processed.
 */
bool clack_sim_settle(ClackSim *sim, uint64_t max_ticks);

/* A node's current value; X while the power is off. */
ClackValue clack_sim_value(const ClackSim *sim, ClackNode node);

/* True if the relay's armature is pulled in (NO contacts closed). */
bool clack_sim_relay_pulled_in(const ClackSim *sim, uint32_t relay);
/* True if the relay's coil is currently energised (the armature follows). */
bool clack_sim_coil_energised(const ClackSim *sim, uint32_t relay);
bool clack_sim_lamp_lit(const ClackSim *sim, uint32_t lamp);

/* True if the simulator ran out of memory; its results are then unreliable. */
bool clack_sim_failed(const ClackSim *sim);

/*
 * Diagnostics: problems a real circuit would have. Each is logged when it
 * starts (not again while it lasts), with the time it was found.
 */
typedef enum {
    CLACK_DIAG_SHORT,         /* index = node with strong paths to both 1 and 0 */
    CLACK_DIAG_SHORT_ELEMENT, /* index = element joining a 1 and a 0 directly */
    CLACK_DIAG_FIGHT,         /* index = node driven to 1 and 0 with similar strength */
    CLACK_DIAG_LOAD_UNCERTAIN /* index = load whose state depends on an X */
} ClackDiagKind;

typedef struct {
    ClackDiagKind kind;
    uint32_t index;
    uint64_t time;
} ClackDiag;

uint32_t clack_sim_diag_count(const ClackSim *sim);
const ClackDiag *clack_sim_diag(const ClackSim *sim, uint32_t i);
void clack_sim_diag_clear(ClackSim *sim);

#endif
