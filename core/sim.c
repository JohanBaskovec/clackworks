/*
 * Simulator state, events, power and inputs.
 *
 * The resolution of node values (the heart of tier 0) is in sim_switch.c;
 * this file owns everything around it: memory, the event loop, delays and
 * scheduling with inertial delay, manufacturing variation, relay mechanics,
 * power on and off, and diagnostics.
 */
#include "sim_internal.h"

#include <stdlib.h>
#include <string.h>

#include "fixmath.h"

void clack_sim_params_default(ClackSimParams *p)
{
    memset(p, 0, sizeof *p);
    p->seed = 1;
    p->hardware_seed = 1;
    p->init = CLACK_INIT_ZERO;
    p->timing = CLACK_TIMING_PHYSICAL;

    p->r_nmos = CLACK_KOHM(10);
    p->r_pmos = CLACK_KOHM(20); /* PMOS is weaker (design.md §5.5) */
    p->r_diode = CLACK_OHM(10); /* conducts well once forward-biased */
    p->r_triode = CLACK_KOHM(10);
    p->r_contact = 50; /* 50 milliohms: practically a wire */
    p->r_coil = CLACK_OHM(400);
    p->r_lamp = CLACK_OHM(200);
    p->r_short = CLACK_OHM(10);
    p->ratio_min = 4;
    p->coil_pull = 700;
    p->coil_hold = 300;
    p->lamp_on = 500;

    p->c_gate = 20000;       /* 20 fF per unit of width */
    p->c_diff = 10000;       /* 10 fF */
    p->c_grid = 10000000;    /* 10 pF: tube grids and their wiring */
    p->c_node = 5000;        /* 5 fF of stray capacitance on every node */
    p->c_wire_per_um = 100;  /* 0.1 fF/um, about 1 pF per 10 cm of board wire */
    p->t_wire_fs_per_um = 7; /* about 7 ps per millimetre */
    p->k_milli = 690;        /* ln 2: time to cross half the supply */

    p->mismatch_milli = 30; /* +-3% */
    p->jitter_milli = 5;    /* +-0.5% */

    p->relay_pull_in = 5000000000u;  /* 5 ms */
    p->relay_drop_out = 3000000000u; /* 3 ms */
    p->relay_transit = 1000000000u;  /* 1 ms */
    p->bounce_time = 1000000000u;    /* 1 ms */
    p->contact_bounce = true;

    p->diode_drop = true;
    p->max_drops = 2;
}

/* ------------------------------------------------------------------------ */
/* Creation                                                                  */

/* Builds a compressed adjacency list: for each key, the items mapped to it. */
static bool build_csr(uint32_t n_keys, uint32_t n_pairs, const uint32_t *keys,
                      const uint32_t *items, uint32_t **start_out, uint32_t **list_out)
{
    uint32_t *start = calloc((size_t)n_keys + 1, sizeof *start);
    uint32_t *list = malloc(((size_t)n_pairs + 1) * sizeof *list);
    uint32_t *fill = calloc((size_t)n_keys + 1, sizeof *fill);
    if (!start || !list || !fill) {
        free(start);
        free(list);
        free(fill);
        return false;
    }
    for (uint32_t i = 0; i < n_pairs; i++)
        start[keys[i] + 1]++;
    for (uint32_t k = 0; k < n_keys; k++)
        start[k + 1] += start[k];
    for (uint32_t i = 0; i < n_pairs; i++)
        list[start[keys[i]] + fill[keys[i]]++] = items[i];
    free(fill);
    *start_out = start;
    *list_out = list;
    return true;
}

static ClackOhms nominal_resistance(const ClackSimParams *p, const ClackNetlist *nl, uint32_t e)
{
    const Element *el = &nl->elems[e];
    switch (el->kind) {
    case EL_NMOS:
        return p->r_nmos / el->param;
    case EL_PMOS:
        return p->r_pmos / el->param;
    case EL_RESISTOR:
        return el->param;
    case EL_DIODE:
        return p->r_diode;
    case EL_TRIODE:
        return p->r_triode;
    case EL_CONTACT_NO:
    case EL_CONTACT_NC:
    case EL_SWITCH_NO:
    case EL_SWITCH_NC:
        return p->r_contact;
    case EL_LOAD:
        return nl->loads[el->ctrl].kind == LOAD_COIL ? p->r_coil : p->r_lamp;
    default:
        return 0;
    }
}

/* A value varied by up to +-milli thousandths (uniformly), never below 1. */
static uint64_t vary(uint64_t x, uint32_t milli, ClackRng *rng)
{
    if (milli == 0 || x == 0)
        return x;
    if (milli > 999)
        milli = 999;
    uint32_t f = 1000 - milli + clack_rng_below(rng, 2 * milli + 1);
    uint64_t v = clack_scale_milli(x, f);
    return v ? v : 1;
}

static bool build_adjacency(ClackSim *s)
{
    const ClackNetlist *nl = s->nl;
    uint32_t n = s->n_elems;
    bool ok = false;
    uint32_t *keys = malloc(((size_t)2 * n + 1) * sizeof *keys);
    uint32_t *items = malloc(((size_t)2 * n + 1) * sizeof *items);
    if (!keys || !items)
        goto done;

    /* Incident elements: one entry per distinct terminal node. */
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        const Element *e = &nl->elems[i];
        keys[k] = e->a;
        items[k++] = i;
        if (e->b != e->a) {
            keys[k] = e->b;
            items[k++] = i;
        }
    }
    if (!build_csr(s->n_nodes, k, keys, items, &s->inc_start, &s->inc))
        goto done;

    /* Controlled elements: transistor gates and triode grids. */
    k = 0;
    for (uint32_t i = 0; i < n; i++) {
        const Element *e = &nl->elems[i];
        if (e->kind == EL_NMOS || e->kind == EL_PMOS || e->kind == EL_TRIODE) {
            keys[k] = e->ctrl;
            items[k++] = i;
        }
    }
    if (!build_csr(s->n_nodes, k, keys, items, &s->ctl_start, &s->ctl))
        goto done;

    /* Relay contacts. */
    k = 0;
    for (uint32_t i = 0; i < n; i++) {
        const Element *e = &nl->elems[i];
        if (e->kind == EL_CONTACT_NO || e->kind == EL_CONTACT_NC) {
            keys[k] = e->ctrl;
            items[k++] = i;
        }
    }
    if (!build_csr(s->n_relays, k, keys, items, &s->con_start, &s->con))
        goto done;

    /* Switch contacts. */
    k = 0;
    for (uint32_t i = 0; i < n; i++) {
        const Element *e = &nl->elems[i];
        if (e->kind == EL_SWITCH_NO || e->kind == EL_SWITCH_NC) {
            keys[k] = e->ctrl;
            items[k++] = i;
        }
    }
    if (!build_csr(s->n_switches, k, keys, items, &s->sw_start, &s->sw_con))
        goto done;

    ok = true;
done:
    free(keys);
    free(items);
    return ok;
}

/*
 * Node capacitance (design.md §5.5): stray capacitance, the gates and grids
 * the node drives, the transistor terminals on it, and its wiring.
 */
static void compute_capacitance(ClackSim *s)
{
    const ClackNetlist *nl = s->nl;
    const ClackSimParams *p = &s->p;
    for (uint32_t n = 0; n < s->n_nodes; n++)
        s->cap[n] = clack_add_sat(p->c_node, clack_mul_div(nl->length_nm[n], p->c_wire_per_um, 1000));
    for (uint32_t i = 0; i < s->n_elems; i++) {
        const Element *e = &nl->elems[i];
        if (e->kind == EL_NMOS || e->kind == EL_PMOS) {
            uint64_t w = e->param;
            s->cap[e->ctrl] = clack_add_sat(s->cap[e->ctrl], p->c_gate * w);
            s->cap[e->a] = clack_add_sat(s->cap[e->a], p->c_diff * w);
            if (e->b != e->a)
                s->cap[e->b] = clack_add_sat(s->cap[e->b], p->c_diff * w);
        } else if (e->kind == EL_TRIODE) {
            s->cap[e->ctrl] = clack_add_sat(s->cap[e->ctrl], p->c_grid);
        }
    }
}

ClackSim *clack_sim_new(const ClackNetlist *nl, const ClackSimParams *params)
{
    if (!nl || clack_netlist_error(nl))
        return NULL;

    ClackSim *s = calloc(1, sizeof *s);
    if (!s)
        return NULL;
    s->nl = nl;
    if (params)
        s->p = *params;
    else
        clack_sim_params_default(&s->p);
    if (s->p.ratio_min < 1)
        s->p.ratio_min = 1;
    if (s->p.timing == CLACK_TIMING_UNIT) {
        /* Unit timing is the idealised model: no variation at all. */
        s->p.mismatch_milli = 0;
        s->p.jitter_milli = 0;
    }
    s->settle_at_power_on = s->p.mismatch_milli == 0 && s->p.jitter_milli == 0;

    uint32_t nn = s->n_nodes = nl->node_count;
    uint32_t ne = s->n_elems = nl->elem_count;
    uint32_t nld = s->n_loads = nl->load_count;
    uint32_t nr = s->n_relays = nl->relay_count;
    s->n_switches = nl->switch_count;
    s->sw_on = calloc((size_t)s->n_switches + 1, 1);
    size_t nn1 = (size_t)nn + 1, ne1 = (size_t)ne + 1, nr1 = (size_t)nr + 1;

    clack_rng_seed(&s->rng, s->p.seed);
    clack_eventq_init(&s->q);

    s->value = calloc(nn1, 1);
    s->pending = calloc(nn1, 1);
    s->pending_value = calloc(nn1, 1);
    s->gen = calloc(nn1, sizeof *s->gen);
    s->input = calloc(nn1, 1);
    s->flags = calloc(nn1, 1);
    s->cap = calloc(nn1, sizeof *s->cap);
    s->node_stamp = calloc(nn1, sizeof *s->node_stamp);
    s->local = calloc(nn1, sizeof *s->local);

    s->res_base = calloc(ne1, sizeof *s->res_base);
    s->res = calloc(ne1, sizeof *s->res);
    s->dirty = calloc(ne1, 1);
    s->in_work = calloc(ne1, 1);
    s->elem_short = calloc(ne1, 1);
    s->elem_stamp = calloc(ne1, sizeof *s->elem_stamp);

    s->load_on = calloc((size_t)nld + 1, 1);
    s->load_uncertain = calloc((size_t)nld + 1, 1);
    s->armature = calloc(nr1, 1);
    s->arm_dest = calloc(nr1, 1);
    s->arm_pending = calloc(nr1, 1);
    s->arm_pending_value = calloc(nr1, 1);
    s->bounce_open = calloc(nr1, 1);
    s->arm_gen = calloc(nr1, sizeof *s->arm_gen);
    s->bounce_gen = calloc(nr1, sizeof *s->bounce_gen);
    s->pull_base = calloc(nr1, sizeof *s->pull_base);
    s->drop_base = calloc(nr1, sizeof *s->drop_base);
    s->pull_in = calloc(nr1, sizeof *s->pull_in);
    s->drop_out = calloc(nr1, sizeof *s->drop_out);

    s->work = calloc(ne1, sizeof *s->work);

    s->g_nodes = calloc(nn1, sizeof *s->g_nodes);
    s->g_elems = calloc(ne1, sizeof *s->g_elems);
    s->g_cond = calloc(ne1, 1);
    s->edges = calloc(ne1, sizeof *s->edges);
    s->adj_start = calloc(nn1 + 1, sizeof *s->adj_start);
    s->adj = calloc(2 * ne1, sizeof *s->adj);
    s->d1d = calloc(nn1, sizeof(ClackOhms));
    s->d0d = calloc(nn1, sizeof(ClackOhms));
    s->d1p = calloc(nn1, sizeof(ClackOhms));
    s->d0p = calloc(nn1, sizeof(ClackOhms));
    s->k1d = calloc(nn1, sizeof(uint16_t));
    s->k0d = calloc(nn1, sizeof(uint16_t));
    s->k1p = calloc(nn1, sizeof(uint16_t));
    s->k0p = calloc(nn1, sizeof(uint16_t));
    s->heap_cap = 4 * (uint32_t)ne1 + 16;
    s->heap = calloc(s->heap_cap, sizeof *s->heap);
    s->uf = calloc(nn1, sizeof *s->uf);
    s->cs0 = calloc(nn1, sizeof *s->cs0);
    s->cs1 = calloc(nn1, sizeof *s->cs1);
    s->csx = calloc(nn1, sizeof *s->csx);
    s->val_d = calloc(nn1, 1);
    s->val_p = calloc(nn1, 1);
    s->val_prev = calloc(nn1, 1);

    if (!s->value || !s->pending || !s->pending_value || !s->gen || !s->input || !s->flags ||
        !s->cap || !s->node_stamp || !s->local || !s->res_base || !s->res || !s->dirty ||
        !s->in_work || !s->elem_short || !s->elem_stamp || !s->load_on || !s->load_uncertain ||
        !s->armature || !s->arm_dest || !s->arm_pending || !s->arm_pending_value ||
        !s->bounce_open || !s->arm_gen || !s->bounce_gen || !s->pull_base || !s->drop_base ||
        !s->pull_in || !s->drop_out || !s->work || !s->g_nodes || !s->g_elems || !s->g_cond ||
        !s->edges || !s->adj_start || !s->adj || !s->d1d || !s->d0d || !s->d1p || !s->d0p ||
        !s->k1d || !s->k0d || !s->k1p || !s->k0p || !s->heap || !s->uf || !s->cs0 || !s->cs1 ||
        !s->csx || !s->val_d || !s->val_p || !s->val_prev || !s->sw_on || !build_adjacency(s)) {
        clack_sim_free(s);
        return NULL;
    }

    /* This machine's manufacturing variation, fixed for its lifetime. */
    ClackRng hw;
    clack_rng_seed(&hw, s->p.hardware_seed);
    for (uint32_t i = 0; i < ne; i++) {
        ClackOhms r = vary(nominal_resistance(&s->p, nl, i), s->p.mismatch_milli, &hw);
        s->res_base[i] = s->res[i] = r > R_MAX ? R_MAX : r;
    }
    for (uint32_t r = 0; r < nr; r++) {
        s->pull_base[r] = s->pull_in[r] = vary(s->p.relay_pull_in, s->p.mismatch_milli, &hw);
        s->drop_base[r] = s->drop_out[r] = vary(s->p.relay_drop_out, s->p.mismatch_milli, &hw);
    }

    compute_capacitance(s);
    for (uint32_t n = 0; n < nn; n++)
        s->value[n] = CLACK_X;

    return s;
}

void clack_sim_free(ClackSim *s)
{
    if (!s)
        return;
    clack_eventq_free(&s->q);
    void *arrays[] = {
        s->value,       s->pending,     s->pending_value, s->gen,       s->input,
        s->flags,       s->cap,         s->node_stamp,    s->local,     s->res_base,
        s->res,         s->dirty,       s->in_work,       s->elem_short, s->elem_stamp,
        s->inc_start,   s->inc,         s->ctl_start,     s->ctl,       s->con_start,
        s->con,         s->load_on,     s->load_uncertain, s->armature, s->arm_dest,
        s->arm_pending, s->arm_pending_value, s->bounce_open, s->arm_gen, s->bounce_gen,
        s->pull_base,   s->drop_base,   s->pull_in,       s->drop_out,  s->work,
        s->g_nodes,     s->g_elems,     s->g_cond,        s->edges,     s->adj_start,
        s->adj,         s->d1d,         s->d0d,           s->d1p,       s->d0p,
        s->k1d,         s->k0d,         s->k1p,           s->k0p,       s->heap,
        s->uf,          s->cs0,         s->cs1,           s->csx,       s->val_d,
        s->val_p,       s->val_prev,    s->diags,         s->sw_start,  s->sw_con,
        s->sw_on,
    };
    for (size_t i = 0; i < sizeof arrays / sizeof arrays[0]; i++)
        free(arrays[i]);
    free(s);
}

/* ------------------------------------------------------------------------ */
/* Delays and scheduling                                                     */

/*
 * How long a node takes to change (design.md §5.5):
 *   delay = k * R_path * C(node) + T_wire * length(node)
 * R_path is the resistance of the path that drives the change. Unit timing:
 * always one tick.
 */
uint64_t clack_sim_node_delay(const ClackSim *s, ClackNode n, ClackOhms r_path)
{
    if (s->p.timing == CLACK_TIMING_UNIT)
        return 1;
    if (r_path == R_INF)
        r_path = 0;
    /* milliohms x attofarads = 10^-21 s = 10^-9 ticks */
    uint64_t rc = clack_mul_div(r_path, s->cap[n], 1000000000u);
    uint64_t d = clack_scale_milli(rc, s->p.k_milli);
    d = clack_add_sat(d, clack_mul_div(s->nl->length_nm[n], s->p.t_wire_fs_per_um, 1000000u));
    return d ? d : 1;
}

void clack_sim_mark_dirty(ClackSim *s, uint32_t e)
{
    s->dirty[e] = 1;
    if (!s->in_work[e]) {
        s->in_work[e] = 1;
        s->work[s->work_len++] = e;
    }
}

static void mark_incident_dirty(ClackSim *s, ClackNode n)
{
    for (uint32_t i = s->inc_start[n]; i < s->inc_start[n + 1]; i++)
        clack_sim_mark_dirty(s, s->inc[i]);
}

static void mark_controlled_dirty(ClackSim *s, ClackNode n)
{
    for (uint32_t i = s->ctl_start[n]; i < s->ctl_start[n + 1]; i++)
        clack_sim_mark_dirty(s, s->ctl[i]);
}

static void mark_contacts_dirty(ClackSim *s, uint32_t r)
{
    for (uint32_t i = s->con_start[r]; i < s->con_start[r + 1]; i++)
        clack_sim_mark_dirty(s, s->con[i]);
}

static void push_event(ClackSim *s, uint64_t t, uint8_t kind, uint32_t index, uint8_t value,
                       uint32_t gen)
{
    if (!clack_eventq_push(&s->q, t, kind, index, value, gen))
        s->failed = true;
}

/*
 * Schedules a node to take a new value after `delay`, with inertial delay
 * (design.md §5.3): a newer decision replaces the pending one, and if the
 * node is told to keep its current value, the pending change is cancelled —
 * so pulses shorter than the delay are swallowed, as on real gates.
 */
void clack_sim_schedule_node(ClackSim *s, ClackNode n, uint8_t value, uint64_t delay)
{
    if (s->pending[n]) {
        if (value == s->pending_value[n])
            return;
        s->gen[n]++; /* the queued event is now stale */
        if (value == s->value[n]) {
            s->pending[n] = 0;
            return;
        }
    } else if (value == s->value[n]) {
        return;
    } else {
        s->gen[n]++;
    }
    s->pending[n] = 1;
    s->pending_value[n] = value;
    push_event(s, clack_add_sat(s->now, delay), EV_NODE, n, value, s->gen[n]);
}

/* Changes a node at once (used while settling at power-on). */
void clack_sim_set_node_now(ClackSim *s, ClackNode n, uint8_t value)
{
    if (s->pending[n]) {
        s->pending[n] = 0;
        s->gen[n]++;
    }
    if (s->value[n] != value) {
        s->value[n] = value;
        mark_controlled_dirty(s, n);
    }
}

/* ------------------------------------------------------------------------ */
/* Relay mechanics (design.md §5.4)                                          */
/*
 * The armature moves in two steps. After the coil changes, it waits (the
 * magnetic field building up or collapsing), then leaves its position:
 * the contacts it was holding open. It is then in transit, with both sets of
 * contacts open (break before make). It arrives, and the contacts it now
 * presses close — bouncing open and shut a few times over about a
 * millisecond, as real contacts do.
 *
 * If the coil changes back before the armature leaves, the move is
 * cancelled. If it changes while the armature is in transit, the armature
 * completes its move and then starts back.
 */

static uint64_t armature_delay(const ClackSim *s, uint32_t r, uint8_t dest)
{
    if (s->p.timing == CLACK_TIMING_UNIT)
        return 1;
    return dest == ARM_PULLED ? s->pull_in[r] : s->drop_out[r];
}

static uint64_t armature_transit(const ClackSim *s, uint64_t delay)
{
    if (s->p.timing == CLACK_TIMING_UNIT)
        return 0;
    return s->p.relay_transit < delay ? s->p.relay_transit : delay - 1;
}

static void relay_coil_changed(ClackSim *s, uint32_t r)
{
    bool on = s->load_on[s->nl->relays[r].coil_load];
    uint8_t target = on ? ARM_PULLED : ARM_REST;
    if (s->armature[r] == ARM_MOVING)
        return; /* decided when it arrives */
    if (s->armature[r] == target) {
        if (s->arm_pending[r]) { /* changed back in time: cancel the move */
            s->arm_pending[r] = 0;
            s->arm_gen[r]++;
        }
        return;
    }
    if (s->arm_pending[r] && s->arm_pending_value[r] == target)
        return;
    s->arm_gen[r]++;
    s->arm_pending[r] = 1;
    s->arm_pending_value[r] = target;
    uint64_t delay = armature_delay(s, r, target);
    push_event(s, s->now + delay - armature_transit(s, delay), EV_ARM_DEPART, r, target,
               s->arm_gen[r]);
}

static void schedule_bounce(ClackSim *s, uint32_t r)
{
    if (s->p.timing == CLACK_TIMING_UNIT || !s->p.contact_bounce || s->p.bounce_time < 8)
        return;
    /* 2 to 4 openings, each inside its own slice of the bounce time. */
    uint32_t n = 2 + clack_rng_below(&s->rng, 3);
    uint64_t slice = s->p.bounce_time / n;
    uint32_t half = slice / 2 > UINT32_MAX ? UINT32_MAX : (uint32_t)(slice / 2);
    for (uint32_t i = 0; i < n; i++) {
        uint64_t open = s->now + i * slice + 1 + clack_rng_below(&s->rng, half);
        uint64_t close = open + 1 + clack_rng_below(&s->rng, half);
        push_event(s, open, EV_BOUNCE, r, 1, s->bounce_gen[r]);
        push_event(s, close, EV_BOUNCE, r, 0, s->bounce_gen[r]);
    }
}

static void armature_arrive(ClackSim *s, uint32_t r, uint8_t dest)
{
    s->armature[r] = dest;
    s->bounce_open[r] = 0;
    s->bounce_gen[r]++;
    mark_contacts_dirty(s, r);
    schedule_bounce(s, r);
    relay_coil_changed(s, r); /* the coil may have changed during the move */
}

static void armature_depart(ClackSim *s, uint32_t r, uint8_t dest)
{
    s->arm_pending[r] = 0;
    uint64_t transit = armature_transit(s, armature_delay(s, r, dest));
    if (transit == 0) {
        armature_arrive(s, r, dest);
        return;
    }
    s->armature[r] = ARM_MOVING;
    s->arm_dest[r] = dest;
    s->bounce_open[r] = 0;
    s->bounce_gen[r]++; /* any bounce still going on is over */
    mark_contacts_dirty(s, r);
    push_event(s, s->now + transit, EV_ARM_ARRIVE, r, dest, s->arm_gen[r]);
}

/* A load switched on or off. A relay's armature follows its coil. */
void clack_sim_set_load(ClackSim *s, uint32_t load, bool on)
{
    s->load_on[load] = on;
    const Load *ld = &s->nl->loads[load];
    if (ld->kind == LOAD_COIL)
        relay_coil_changed(s, ld->owner);
}

static void apply_event(ClackSim *s, const ClackEvent *ev)
{
    uint32_t i = ev->index;
    switch (ev->kind) {
    case EV_NODE:
        if (ev->gen != s->gen[i])
            return; /* superseded */
        s->pending[i] = 0;
        if (s->value[i] != ev->value) {
            s->value[i] = ev->value;
            mark_controlled_dirty(s, i);
        }
        break;
    case EV_ARM_DEPART:
        if (ev->gen == s->arm_gen[i])
            armature_depart(s, i, ev->value);
        break;
    case EV_ARM_ARRIVE:
        if (ev->gen == s->arm_gen[i])
            armature_arrive(s, i, ev->value);
        break;
    case EV_SWITCH:
        if (i < s->n_switches && s->sw_on[i] != ev->value) {
            s->sw_on[i] = ev->value;
            for (uint32_t k = s->sw_start[i]; k < s->sw_start[i + 1]; k++)
                clack_sim_mark_dirty(s, s->sw_con[k]);
        }
        break;
    case EV_BOUNCE:
        if (ev->gen == s->bounce_gen[i] && s->armature[i] != ARM_MOVING &&
            s->bounce_open[i] != ev->value) {
            s->bounce_open[i] = ev->value;
            mark_contacts_dirty(s, i);
        }
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */

uint64_t clack_sim_time(const ClackSim *s)
{
    return s->now;
}

/* Runs events up to tick `limit`; returns true if the queue emptied. */
static bool run_events(ClackSim *s, uint64_t limit)
{
    clack_switch_process_dirty(s);
    while (!clack_eventq_empty(&s->q)) {
        uint64_t t = clack_eventq_peek(&s->q)->time;
        if (t > limit)
            return false;
        s->now = t;
        /* Apply everything due at this tick, then resolve once: changes that
         * happen at the same instant are seen together. */
        while (!clack_eventq_empty(&s->q) && clack_eventq_peek(&s->q)->time == t) {
            ClackEvent ev;
            clack_eventq_pop(&s->q, &ev);
            apply_event(s, &ev);
        }
        clack_switch_process_dirty(s);
    }
    return true;
}

void clack_sim_run_until(ClackSim *s, uint64_t t)
{
    if (t < s->now)
        return;
    if (s->powered)
        run_events(s, t);
    s->now = t;
}

bool clack_sim_settle(ClackSim *s, uint64_t max_ticks)
{
    if (!s->powered)
        return true;
    return run_events(s, clack_add_sat(s->now, max_ticks));
}

/* ------------------------------------------------------------------------ */
/* Power and inputs                                                          */

static void clear_activity(ClackSim *s)
{
    clack_eventq_clear(&s->q);
    for (uint32_t n = 0; n < s->n_nodes; n++) {
        if (s->pending[n]) {
            s->pending[n] = 0;
            s->gen[n]++;
        }
        s->flags[n] = 0;
    }
    for (uint32_t r = 0; r < s->n_relays; r++) {
        s->armature[r] = ARM_REST; /* relays drop out */
        s->arm_dest[r] = ARM_REST;
        s->arm_pending[r] = 0;
        s->bounce_open[r] = 0;
        s->arm_gen[r]++;
        s->bounce_gen[r]++;
    }
    for (uint32_t l = 0; l < s->n_loads; l++) {
        s->load_on[l] = 0;
        s->load_uncertain[l] = 0;
    }
    for (uint32_t e = 0; e < s->n_elems; e++) {
        s->dirty[e] = 0;
        s->in_work[e] = 0;
        s->elem_short[e] = 0;
    }
    s->work_len = 0;
}

static uint8_t input_value(uint8_t level)
{
    return level == CLACK_IN_1 ? CLACK_1 : CLACK_0;
}

void clack_sim_power(ClackSim *s, bool on)
{
    if (on == s->powered)
        return;
    clear_activity(s);
    s->powered = on;

    if (!on) {
        for (uint32_t n = 0; n < s->n_nodes; n++)
            s->value[n] = CLACK_X;
        return;
    }

    /* This power-on's jitter, on top of the machine's fixed mismatch. */
    for (uint32_t i = 0; i < s->n_elems; i++) {
        ClackOhms r = vary(s->res_base[i], s->p.jitter_milli, &s->rng);
        s->res[i] = r > R_MAX ? R_MAX : r;
    }
    for (uint32_t r = 0; r < s->n_relays; r++) {
        s->pull_in[r] = vary(s->pull_base[r], s->p.jitter_milli, &s->rng);
        s->drop_out[r] = vary(s->drop_base[r], s->p.jitter_milli, &s->rng);
    }

    /* Initial node values (design.md §5.6), then the rails and inputs. */
    for (uint32_t n = 0; n < s->n_nodes; n++) {
        switch (s->p.init) {
        case CLACK_INIT_RANDOM:
            s->value[n] = (uint8_t)(clack_rng_next(&s->rng) & 1);
            break;
        case CLACK_INIT_X:
            s->value[n] = CLACK_X;
            break;
        default:
            s->value[n] = CLACK_0;
            break;
        }
    }
    s->value[CLACK_GND] = CLACK_0;
    s->value[CLACK_VDD] = CLACK_1;
    for (uint32_t n = 0; n < s->n_nodes; n++)
        if (s->input[n] != CLACK_IN_Z)
            s->value[n] = input_value(s->input[n]);

    for (uint32_t e = 0; e < s->n_elems; e++)
        clack_sim_mark_dirty(s, e);
    if (s->settle_at_power_on)
        clack_switch_settle_power_on(s);
    else
        clack_switch_process_dirty(s);
}

bool clack_sim_powered(const ClackSim *s)
{
    return s->powered;
}

bool clack_sim_set_input(ClackSim *s, ClackNode n, ClackInput level)
{
    if (n >= s->n_nodes || !s->nl->is_input[n])
        return false;
    if (s->input[n] == level)
        return true;
    s->input[n] = (uint8_t)level;
    if (!s->powered)
        return true;

    if (level != CLACK_IN_Z) {
        /* A driven input is a source: its value changes at once. */
        if (s->pending[n]) {
            s->pending[n] = 0;
            s->gen[n]++;
        }
        uint8_t v = input_value(level);
        if (s->value[n] != v) {
            s->value[n] = v;
            mark_controlled_dirty(s, n);
        }
    }
    /* Released or driven, the groups around it must be recomputed. */
    mark_incident_dirty(s, n);
    return true;
}

/* ------------------------------------------------------------------------ */
/* Queries and diagnostics                                                   */

ClackValue clack_sim_value(const ClackSim *s, ClackNode n)
{
    if (n >= s->n_nodes || !s->powered)
        return CLACK_X;
    return (ClackValue)s->value[n];
}

bool clack_sim_set_switch(ClackSim *s, uint32_t sw, bool on)
{
    if (sw >= s->n_switches)
        return false;
    ClackEvent ev = {.time = s->now, .index = sw, .kind = EV_SWITCH, .value = (uint8_t)on};
    apply_event(s, &ev);
    return true;
}

bool clack_sim_set_switch_at(ClackSim *s, uint32_t sw, bool on, uint64_t t)
{
    if (sw >= s->n_switches)
        return false;
    if (!s->powered || t <= s->now)
        return clack_sim_set_switch(s, sw, on);
    push_event(s, t, EV_SWITCH, sw, (uint8_t)on, 0);
    return true;
}

bool clack_sim_switch_on(const ClackSim *s, uint32_t sw)
{
    return sw < s->n_switches && s->sw_on[sw];
}

bool clack_sim_relay_pulled_in(const ClackSim *s, uint32_t relay)
{
    return relay < s->n_relays && s->armature[relay] == ARM_PULLED;
}

bool clack_sim_coil_energised(const ClackSim *s, uint32_t relay)
{
    return relay < s->n_relays && s->load_on[s->nl->relays[relay].coil_load];
}

bool clack_sim_lamp_lit(const ClackSim *s, uint32_t lamp)
{
    return lamp < s->nl->lamp_count && s->load_on[s->nl->lamp_load[lamp]];
}

bool clack_sim_failed(const ClackSim *s)
{
    return s->failed;
}

#define DIAG_LOG_MAX 4096u

void clack_sim_diag_add(ClackSim *s, ClackDiagKind kind, uint32_t index)
{
    if (s->diag_len >= DIAG_LOG_MAX)
        return; /* a broken circuit can produce floods; the first ones matter */
    if (s->diag_len == s->diag_cap) {
        uint32_t cap = s->diag_cap ? s->diag_cap * 2 : 32;
        ClackDiag *p = realloc(s->diags, cap * sizeof *p);
        if (!p) {
            s->failed = true;
            return;
        }
        s->diags = p;
        s->diag_cap = cap;
    }
    s->diags[s->diag_len++] = (ClackDiag){kind, index, s->now};
}

uint32_t clack_sim_diag_count(const ClackSim *s)
{
    return s->diag_len;
}

const ClackDiag *clack_sim_diag(const ClackSim *s, uint32_t i)
{
    return i < s->diag_len ? &s->diags[i] : NULL;
}

void clack_sim_diag_clear(ClackSim *s)
{
    s->diag_len = 0;
}
