/*
 * Simulator state, events, power and inputs.
 *
 * The resolution of node values (the heart of tier 0) is in sim_switch.c;
 * this file owns everything around it: memory, the event loop, scheduling
 * with inertial delay, power on and off, and diagnostics.
 */
#include "sim_internal.h"

#include <stdlib.h>
#include <string.h>

void clack_sim_params_default(ClackSimParams *p)
{
    memset(p, 0, sizeof *p);
    p->seed = 1;
    p->init = CLACK_INIT_RANDOM;
    p->r_nmos = CLACK_KOHM(10);
    p->r_pmos = CLACK_KOHM(20); /* PMOS is weaker (design.md §5.5) */
    p->r_diode = CLACK_OHM(10); /* conducts well once forward-biased */
    p->r_triode = CLACK_KOHM(10);
    p->r_contact = 50;          /* 50 milliohms: practically a wire */
    p->r_coil = CLACK_OHM(400);
    p->r_lamp = CLACK_OHM(200);
    p->r_short = CLACK_OHM(10);
    p->ratio_min = 4;
    p->coil_pull = 700;
    p->coil_hold = 300;
    p->lamp_on = 500;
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

static ClackOhms elem_resistance(const ClackSimParams *p, const Element *e)
{
    switch (e->kind) {
    case EL_NMOS:
        return p->r_nmos / e->param;
    case EL_PMOS:
        return p->r_pmos / e->param;
    case EL_RESISTOR:
        return e->param;
    case EL_DIODE:
        return p->r_diode;
    case EL_TRIODE:
        return p->r_triode;
    case EL_CONTACT_NO:
    case EL_CONTACT_NC:
        return p->r_contact;
    default:
        return 0; /* loads: set by the caller, which knows the load kind */
    }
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

    ok = true;
done:
    free(keys);
    free(items);
    return ok;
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

    uint32_t nn = s->n_nodes = nl->node_count;
    uint32_t ne = s->n_elems = nl->elem_count;
    uint32_t nld = s->n_loads = nl->load_count;
    uint32_t nr = s->n_relays = nl->relay_count;
    size_t nn1 = (size_t)nn + 1, ne1 = (size_t)ne + 1;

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

    s->res = calloc(ne1, sizeof *s->res);
    s->dirty = calloc(ne1, 1);
    s->in_work = calloc(ne1, 1);
    s->elem_short = calloc(ne1, 1);
    s->elem_stamp = calloc(ne1, sizeof *s->elem_stamp);

    s->load_on = calloc((size_t)nld + 1, 1);
    s->load_uncertain = calloc((size_t)nld + 1, 1);
    s->armature = calloc((size_t)nr + 1, 1);
    s->arm_pending = calloc((size_t)nr + 1, 1);
    s->arm_pending_value = calloc((size_t)nr + 1, 1);
    s->arm_gen = calloc((size_t)nr + 1, sizeof *s->arm_gen);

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
    s->heap_cap = 4 * (uint32_t)ne1 + 16;
    s->heap = calloc(s->heap_cap, sizeof *s->heap);
    s->uf = calloc(nn1, sizeof *s->uf);
    s->cs0 = calloc(nn1, sizeof *s->cs0);
    s->cs1 = calloc(nn1, sizeof *s->cs1);
    s->csx = calloc(nn1, sizeof *s->csx);
    s->val_d = calloc(nn1, 1);
    s->val_p = calloc(nn1, 1);

    if (!s->value || !s->pending || !s->pending_value || !s->gen || !s->input || !s->flags ||
        !s->cap || !s->node_stamp || !s->local || !s->res || !s->dirty || !s->in_work ||
        !s->elem_short || !s->elem_stamp || !s->load_on || !s->load_uncertain || !s->armature ||
        !s->arm_pending || !s->arm_pending_value || !s->arm_gen || !s->work || !s->g_nodes ||
        !s->g_elems || !s->g_cond || !s->edges || !s->adj_start || !s->adj || !s->d1d ||
        !s->d0d || !s->d1p || !s->d0p || !s->heap || !s->uf || !s->cs0 || !s->cs1 || !s->csx || !s->val_d || !s->val_p ||
        !build_adjacency(s)) {
        clack_sim_free(s);
        return NULL;
    }

    for (uint32_t i = 0; i < ne; i++)
        s->res[i] = elem_resistance(&s->p, &nl->elems[i]);
    for (uint32_t i = 0; i < nld; i++) {
        const Load *ld = &nl->loads[i];
        s->res[ld->element] = ld->kind == LOAD_COIL ? s->p.r_coil : s->p.r_lamp;
    }
    for (uint32_t i = 0; i < ne; i++)
        if (s->res[i] > R_MAX)
            s->res[i] = R_MAX;

    /* Capacitance, for charge sharing: every node has some, and each gate or
     * grid it drives adds more. M2 replaces this with the physical model. */
    for (uint32_t n = 0; n < nn; n++)
        s->cap[n] = 1 + (s->ctl_start[n + 1] - s->ctl_start[n]);

    for (uint32_t n = 0; n < nn; n++)
        s->value[n] = CLACK_X;

    return s;
}

void clack_sim_free(ClackSim *s)
{
    if (!s)
        return;
    clack_eventq_free(&s->q);
    free(s->value);
    free(s->pending);
    free(s->pending_value);
    free(s->gen);
    free(s->input);
    free(s->flags);
    free(s->cap);
    free(s->node_stamp);
    free(s->local);
    free(s->res);
    free(s->dirty);
    free(s->in_work);
    free(s->elem_short);
    free(s->elem_stamp);
    free(s->inc_start);
    free(s->inc);
    free(s->ctl_start);
    free(s->ctl);
    free(s->con_start);
    free(s->con);
    free(s->load_on);
    free(s->load_uncertain);
    free(s->armature);
    free(s->arm_pending);
    free(s->arm_pending_value);
    free(s->arm_gen);
    free(s->work);
    free(s->g_nodes);
    free(s->g_elems);
    free(s->g_cond);
    free(s->edges);
    free(s->adj_start);
    free(s->adj);
    free(s->d1d);
    free(s->d0d);
    free(s->d1p);
    free(s->d0p);
    free(s->heap);
    free(s->uf);
    free(s->cs0);
    free(s->cs1);
    free(s->csx);
    free(s->val_d);
    free(s->val_p);
    free(s->diags);
    free(s);
}

/* ------------------------------------------------------------------------ */
/* Scheduling                                                                */

/* How long a node takes to change. Unit timing (design.md §5.5): always one
 * tick. M2 adds the physical RC model. */
static uint64_t node_delay(const ClackSim *s, ClackNode n)
{
    (void)s;
    (void)n;
    return 1;
}

static uint64_t armature_delay(const ClackSim *s, uint32_t relay, bool pull_in)
{
    (void)s;
    (void)relay;
    (void)pull_in;
    return 1;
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

static void push_event(ClackSim *s, uint64_t t, uint8_t kind, uint32_t index, uint8_t value,
                       uint32_t gen)
{
    if (!clack_eventq_push(&s->q, t, kind, index, value, gen))
        s->failed = true;
}

/*
 * Schedules a node to take a new value after its delay, with inertial delay
 * (design.md §5.3): a newer decision replaces the pending one, and if the
 * node is told to keep its current value, the pending change is cancelled —
 * so pulses shorter than the delay are swallowed, as on real gates.
 */
void clack_sim_schedule_node(ClackSim *s, ClackNode n, uint8_t value)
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
    push_event(s, s->now + node_delay(s, n), EV_NODE, n, value, s->gen[n]);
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

static void schedule_armature(ClackSim *s, uint32_t r, uint8_t value)
{
    if (s->arm_pending[r]) {
        if (value == s->arm_pending_value[r])
            return;
        s->arm_gen[r]++;
        if (value == s->armature[r]) {
            s->arm_pending[r] = 0;
            return;
        }
    } else if (value == s->armature[r]) {
        return;
    } else {
        s->arm_gen[r]++;
    }
    s->arm_pending[r] = 1;
    s->arm_pending_value[r] = value;
    push_event(s, s->now + armature_delay(s, r, value), EV_ARMATURE, r, value, s->arm_gen[r]);
}

/* A load switched on or off. A relay's armature follows its coil after its
 * mechanical delay. */
void clack_sim_set_load(ClackSim *s, uint32_t load, bool on)
{
    s->load_on[load] = on;
    const Load *ld = &s->nl->loads[load];
    if (ld->kind == LOAD_COIL)
        schedule_armature(s, ld->owner, on);
}

static void apply_event(ClackSim *s, const ClackEvent *ev)
{
    if (ev->kind == EV_NODE) {
        ClackNode n = ev->index;
        if (ev->gen != s->gen[n])
            return; /* superseded */
        s->pending[n] = 0;
        if (s->value[n] != ev->value) {
            s->value[n] = ev->value;
            mark_controlled_dirty(s, n);
        }
    } else if (ev->kind == EV_ARMATURE) {
        uint32_t r = ev->index;
        if (ev->gen != s->arm_gen[r])
            return;
        s->arm_pending[r] = 0;
        if (s->armature[r] != ev->value) {
            s->armature[r] = ev->value;
            for (uint32_t i = s->con_start[r]; i < s->con_start[r + 1]; i++)
                clack_sim_mark_dirty(s, s->con[i]);
        }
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
    uint64_t limit = s->now > UINT64_MAX - max_ticks ? UINT64_MAX : s->now + max_ticks;
    return run_events(s, limit);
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
        s->armature[r] = 0; /* relays drop out */
        if (s->arm_pending[r]) {
            s->arm_pending[r] = 0;
            s->arm_gen[r]++;
        }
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

    /* Power on: every node wakes up with an arbitrary value, the rails and
     * driven inputs take theirs, and the whole circuit settles from there. */
    for (uint32_t n = 0; n < s->n_nodes; n++) {
        if (s->p.init == CLACK_INIT_RANDOM)
            s->value[n] = (uint8_t)(clack_rng_next(&s->rng) & 1);
        else
            s->value[n] = CLACK_X;
    }
    s->value[CLACK_GND] = CLACK_0;
    s->value[CLACK_VDD] = CLACK_1;
    for (uint32_t n = 0; n < s->n_nodes; n++)
        if (s->input[n] != CLACK_IN_Z)
            s->value[n] = input_value(s->input[n]);

    for (uint32_t e = 0; e < s->n_elems; e++)
        clack_sim_mark_dirty(s, e);
    clack_switch_settle_power_on(s);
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

bool clack_sim_relay_pulled_in(const ClackSim *s, uint32_t relay)
{
    return relay < s->n_relays && s->armature[relay];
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
