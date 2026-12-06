/*
 * Simulator internals, shared by sim.c (state, events, power) and
 * sim_switch.c (tier-0 resolution). Not part of the public API.
 */
#ifndef CLACK_SIM_INTERNAL_H
#define CLACK_SIM_INTERNAL_H

#include "eventq.h"
#include "netlist_internal.h"
#include "rng.h"
#include "sim.h"

/* Event kinds. */
enum { EV_NODE = 1, EV_ARMATURE = 2 };

/* How an element conducts at the moment. MAYBE: its control input is X. */
enum { COND_OFF = 0, COND_ON = 1, COND_MAYBE = 2 };

/* Per-node flags, so each diagnostic is logged once when it starts. */
enum { NODE_SHORT = 1, NODE_FIGHT = 2 };

/* Resistances are clamped here so sums and products can't overflow. */
#define R_INF UINT64_MAX
#define R_MAX ((ClackOhms)1000000000000000u) /* 10^15 mOhm = 10^12 Ohm */

/* Terminal codes in group edges: >= 0 is a local node index. */
#define T_SRC0 (-1)
#define T_SRC1 (-2)

typedef struct {
    int32_t ta, tb; /* local node, T_SRC0 or T_SRC1 */
    ClackOhms r;
    uint8_t oneway;   /* conducts only from ta (anode) to tb (cathode) */
    uint8_t definite; /* conducts for sure (not just maybe) */
    uint32_t elem;
} GroupEdge;

typedef struct {
    ClackOhms dist;
    uint32_t node;
} HeapItem;

struct ClackSim {
    const ClackNetlist *nl;
    ClackSimParams p;
    uint32_t n_nodes, n_elems, n_loads, n_relays;

    bool powered;
    bool failed;
    uint64_t now;
    ClackRng rng;
    ClackEventQueue q;

    /* Per node. */
    uint8_t *value;         /* ClackValue */
    uint8_t *pending;       /* a change is scheduled */
    uint8_t *pending_value;
    uint32_t *gen;          /* bumped whenever the scheduled change is replaced */
    uint8_t *input;         /* ClackInput, for input nodes */
    uint8_t *flags;         /* NODE_* */
    uint32_t *cap;          /* capacitance, for charge sharing */
    uint32_t *node_stamp;   /* == round when already in a group this round */
    uint32_t *local;        /* index within the current group */

    /* Per element. */
    ClackOhms *res;
    uint8_t *dirty;    /* needs its groups recomputed */
    uint8_t *in_work;  /* is in the worklist */
    uint8_t *elem_short;
    uint32_t *elem_stamp;

    /* Adjacency, compressed: the items of node n are list[start[n] .. start[n+1]). */
    uint32_t *inc_start, *inc; /* node -> elements with a terminal on it */
    uint32_t *ctl_start, *ctl; /* node -> elements it controls (gates, grids) */
    uint32_t *con_start, *con; /* relay -> its contact elements */

    /* Per load and per relay. */
    uint8_t *load_on;
    uint8_t *load_uncertain;
    uint8_t *armature; /* 1 = pulled in */
    uint8_t *arm_pending;
    uint8_t *arm_pending_value;
    uint32_t *arm_gen;

    /* Elements waiting to have their groups recomputed. */
    uint32_t *work;
    uint32_t work_len;
    uint32_t round;

    /* Scratch for the group being resolved (allocated once, reused). */
    uint32_t *g_nodes, g_n;
    uint32_t *g_elems, g_e;
    uint8_t *g_cond;
    GroupEdge *edges;
    uint32_t n_edges;
    uint32_t *adj_start, *adj;
    ClackOhms *d1d, *d0d, *d1p, *d0p; /* distances to 1 and 0, definite / possible */
    HeapItem *heap;
    uint32_t heap_len, heap_cap;
    uint32_t *uf;
    uint64_t *cs0, *cs1, *csx; /* charge sharing: capacitance holding 0, 1, X */
    uint8_t *val_d, *val_p;

    ClackDiag *diags;
    uint32_t diag_len, diag_cap;
};

/* sim.c */
void clack_sim_mark_dirty(ClackSim *s, uint32_t elem);
void clack_sim_schedule_node(ClackSim *s, ClackNode n, uint8_t value);
void clack_sim_set_node_now(ClackSim *s, ClackNode n, uint8_t value);
void clack_sim_set_load(ClackSim *s, uint32_t load, bool on);
void clack_sim_diag_add(ClackSim *s, ClackDiagKind kind, uint32_t index);

static inline bool clack_sim_is_source(const ClackSim *s, ClackNode n)
{
    return n == CLACK_GND || n == CLACK_VDD || s->input[n] != CLACK_IN_Z;
}

/* sim_switch.c */
void clack_switch_process_dirty(ClackSim *s);
void clack_switch_settle_power_on(ClackSim *s);

#endif
