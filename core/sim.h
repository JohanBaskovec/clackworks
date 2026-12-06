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
 *   clack_sim_settle(sim, 1000000000);   // up to 1 ms of simulated time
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
    CLACK_INIT_ZERO,   /* physical: every node starts at 0 V as the supply ramps up */
    CLACK_INIT_RANDOM, /* arbitrary values (used with unit timing) */
    CLACK_INIT_X,      /* strict, for debugging: everything starts unknown */
} ClackInitMode;

/* Timing models (design.md §5.5). */
typedef enum {
    CLACK_TIMING_PHYSICAL, /* RC delays from resistance, capacitance and wire length */
    CLACK_TIMING_UNIT,     /* every change takes exactly one tick, relays too */
} ClackTiming;

/*
 * Electrical and mechanical constants. In the game these come from the era
 * data files; the defaults (clack_sim_params_default) are reasonable
 * all-round values.
 *
 * Units: resistance in milliohms, capacitance in attofarads (aF, 10^-18 F),
 * length in nanometres, time in ticks (picoseconds), ratios in thousandths.
 */
typedef struct {
    uint64_t seed;          /* everything random during a run (bounce, jitter, init) */
    uint64_t hardware_seed; /* this machine's manufacturing variation */
    ClackInitMode init;
    ClackTiming timing;

    /* On-resistances. MOS values are for width 1. */
    ClackOhms r_nmos, r_pmos, r_diode, r_triode, r_contact;
    ClackOhms r_coil, r_lamp; /* loads */

    /* Both paths below this: a short circuit (design.md §5.2). */
    ClackOhms r_short;
    /* A path wins a fight when it is at least this many times stronger. */
    uint32_t ratio_min;

    /* Load thresholds, in thousandths of the supply voltage (§5.4). A relay
     * pulls in at coil_pull and drops out below coil_hold. */
    uint32_t coil_pull, coil_hold, lamp_on;

    /* Capacitances (aF): per unit of MOS width on a gate and on a source or
     * drain, per triode grid, per node, and per micrometre of wire. */
    uint64_t c_gate, c_diff, c_grid, c_node, c_wire_per_um;
    /* Signal propagation along wires, in femtoseconds per micrometre. */
    uint64_t t_wire_fs_per_um;
    /* delay = k * R * C (Elmore-style); k in thousandths. */
    uint32_t k_milli;

    /* Manufacturing variation, in thousandths: fixed per machine (mismatch)
     * and redrawn at each power-on (jitter). Applies to resistances and
     * relay timings. */
    uint32_t mismatch_milli, jitter_milli;

    /* Relay mechanics (ticks): pull-in and drop-out times from the coil
     * changing to the armature arriving, the part of that spent in transit
     * (both contact sets open: break before make), and contact bounce. */
    uint64_t relay_pull_in, relay_drop_out, relay_transit, bounce_time;
    bool contact_bounce;

    /* Diode level drop (§5.2): at most max_drops diodes on a winning path;
     * more and the signal is too weak (X). */
    bool diode_drop;
    uint32_t max_drops;
} ClackSimParams;

void clack_sim_params_default(ClackSimParams *p);

typedef struct ClackSim ClackSim;

/* `params` may be NULL for the defaults. Returns NULL if out of memory or if
 * the netlist has a builder error. */
ClackSim *clack_sim_new(const ClackNetlist *nl, const ClackSimParams *params);
void clack_sim_free(ClackSim *sim);

/*
 * The board's power switch. There is no reset (§5.6): switching on starts every
 * node at 0 V (or random, or X: see ClackInitMode) and lets the circuit settle
 * from there; switching off makes every node unpowered and drops out every
 * relay.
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

/*
 * Operates a hand switch or button (design.md §8.1): on (pressed) closes its
 * NO contacts and opens its NC ones. Takes effect at the current time; the
 * _at variant at a later time (a button released after a press). A switch
 * keeps its position across power cycles, but a scheduled change is lost
 * when the power goes off. Hand switches don't bounce yet.
 */
bool clack_sim_set_switch(ClackSim *sim, uint32_t sw, bool on);
bool clack_sim_set_switch_at(ClackSim *sim, uint32_t sw, bool on, uint64_t t);
bool clack_sim_switch_on(const ClackSim *sim, uint32_t sw);

/* True if the relay's armature is pulled in (it is neither at rest nor in
 * transit). Its NO contacts are closed, unless bouncing. */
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
    CLACK_DIAG_LOAD_UNCERTAIN, /* index = load whose state depends on an X */
    CLACK_DIAG_WEAK            /* index = node reached only through too many diodes */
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
