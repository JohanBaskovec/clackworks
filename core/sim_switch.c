/*
 * Tier 0 resolution: deciding node values from switches and resistances
 * (design.md §5.2 and §5.4).
 *
 * When an element changes (a transistor's gate, a relay's armature, an input),
 * we recompute the connected group around it:
 *
 * 1. Flood fill from the element's terminals through every element that
 *    conducts (or might conduct, if its control input is X). The fill stops at
 *    sources: the rails and driven inputs. The nodes reached form the group.
 *
 * 2. For each node, find the lowest-resistance path to a 1-source and to a
 *    0-source (Dijkstra). One-way elements pass a 1 only from anode to cathode
 *    and a 0 only from cathode to anode.
 *
 * 3. Decide each node's value: only one kind of source reachable -> that
 *    value; both -> the clearly stronger one (by ratio_min), else X ("fight"),
 *    or X and a short-circuit diagnostic if both paths are very strong.
 *    No source -> the node keeps its charge; connected undriven nodes share
 *    charge and the bigger capacitance wins.
 *
 * 4. Elements whose control is X might or might not conduct. Rather than try
 *    every combination, we resolve twice: with only the elements that surely
 *    conduct ("definite"), and with every element that might ("possible").
 *    Where the two disagree, the node is X. This is conservative: it can
 *    give X where trying every combination would find a value, never the
 *    other way round.
 *
 * 5. Loads (relay coils, lamps) are resistive elements in the group. A load
 *    is energised when the voltage across it is a large enough share of the
 *    supply. Node voltages are estimated from the same shortest paths, as a
 *    divider: V = R0 / (R0 + R1), where R1 and R0 are the resistances of the
 *    best paths to 1 and to 0. A load shunted by a contact therefore sees no
 *    voltage and releases, and two identical coils in series each get half.
 *
 * 6. Diode level drop: each diode on the winning path costs a level drop;
 *    with more than max_drops the signal is too weak and the node is X.
 *    Real diode logic needs an amplifier every few levels, and so does the
 *    game's. Transistors and triodes restore the level: their output paths
 *    start afresh from a rail.
 *
 *    A signal can't enter a one-way element from a node the opposite value
 *    clearly holds (by ratio_min): a diode's anode pulled hard to 0 passes
 *    no 1 to its cathode, whatever path the 1 could take to the anode. The
 *    search is repeated with that blocking until the values stop changing
 *    (only in groups that have one-way elements; two-way elements carry
 *    the opposite value along too, so the ratio rule already covers them).
 *
 * 7. Each node that changes is scheduled after its delay, k * R * C, where R
 *    is the resistance of the path that drives the change.
 *
 * Groups are usually small, so this is cheap; all scratch memory is
 * allocated once when the simulator is created.
 */
#include "sim_internal.h"

#include <string.h>

#define V_UNDRIVEN 3 /* scratch value: no source reaches the node */

static void next_round(ClackSim *s)
{
    if (++s->round == 0) { /* wrapped: reset the stamps */
        memset(s->node_stamp, 0, (size_t)s->n_nodes * sizeof *s->node_stamp);
        memset(s->elem_stamp, 0, (size_t)s->n_elems * sizeof *s->elem_stamp);
        s->round = 1;
    }
}

static uint8_t conduction(const ClackSim *s, uint32_t e)
{
    const Element *el = &s->nl->elems[e];
    switch (el->kind) {
    case EL_NMOS:
    case EL_TRIODE: {
        uint8_t v = s->value[el->ctrl];
        return v == CLACK_1 ? COND_ON : v == CLACK_0 ? COND_OFF : COND_MAYBE;
    }
    case EL_PMOS: {
        uint8_t v = s->value[el->ctrl];
        return v == CLACK_0 ? COND_ON : v == CLACK_1 ? COND_OFF : COND_MAYBE;
    }
    case EL_CONTACT_NO:
        return s->armature[el->ctrl] == ARM_PULLED && !s->bounce_open[el->ctrl] ? COND_ON
                                                                                : COND_OFF;
    case EL_CONTACT_NC:
        return s->armature[el->ctrl] == ARM_REST && !s->bounce_open[el->ctrl] ? COND_ON
                                                                              : COND_OFF;
    case EL_SWITCH_NO:
        return s->sw_on[el->ctrl] ? COND_ON : COND_OFF;
    case EL_SWITCH_NC:
        return s->sw_on[el->ctrl] ? COND_OFF : COND_ON;
    default: /* resistors, diodes and loads always conduct */
        return COND_ON;
    }
}

static ClackOhms r_add(ClackOhms a, ClackOhms b)
{
    if (a == R_INF || b == R_INF)
        return R_INF;
    ClackOhms sum = a + b; /* both <= R_MAX, so no overflow */
    return sum > R_MAX ? R_MAX : sum;
}

/* ------------------------------------------------------------------------ */
/* 1. Building a group                                                       */

static void group_add_node(ClackSim *s, ClackNode n)
{
    s->node_stamp[n] = s->round;
    s->local[n] = s->g_n;
    s->g_nodes[s->g_n++] = n;
}

static void build_group(ClackSim *s, ClackNode start)
{
    s->g_n = s->g_e = 0;
    group_add_node(s, start);
    for (uint32_t i = 0; i < s->g_n; i++) {
        ClackNode n = s->g_nodes[i];
        for (uint32_t j = s->inc_start[n]; j < s->inc_start[n + 1]; j++) {
            uint32_t e = s->inc[j];
            if (s->elem_stamp[e] == s->round)
                continue;
            uint8_t c = conduction(s, e);
            if (c == COND_OFF)
                continue;
            s->elem_stamp[e] = s->round;
            s->dirty[e] = 0; /* resolved as part of this group */
            s->elem_short[e] = 0;
            s->g_cond[s->g_e] = c;
            s->g_elems[s->g_e++] = e;

            const Element *el = &s->nl->elems[e];
            ClackNode other = el->a == n ? el->b : el->a;
            if (other == n || clack_sim_is_source(s, other) || s->node_stamp[other] == s->round)
                continue;
            group_add_node(s, other);
        }
    }
}

static int32_t terminal(const ClackSim *s, ClackNode n)
{
    if (clack_sim_is_source(s, n))
        return s->value[n] == CLACK_1 ? T_SRC1 : T_SRC0;
    return (int32_t)s->local[n];
}

static void build_edges(ClackSim *s)
{
    s->n_edges = s->g_e;
    s->g_oneway = false;
    for (uint32_t i = 0; i < s->g_e; i++) {
        uint32_t e = s->g_elems[i];
        const Element *el = &s->nl->elems[e];
        s->edges[i] = (GroupEdge){terminal(s, el->a), terminal(s, el->b), s->res[e],
                                  clack_elem_is_oneway(el->kind), s->g_cond[i] == COND_ON,
                                  el->kind == EL_DIODE && s->p.diode_drop, e};
        s->g_oneway |= s->edges[i].oneway;
    }

    /* Adjacency between the group's own nodes (sources are handled when
     * seeding the searches). s->uf serves as a fill cursor here. */
    uint32_t k = s->g_n;
    memset(s->adj_start, 0, ((size_t)k + 1) * sizeof *s->adj_start);
    for (uint32_t i = 0; i < s->n_edges; i++) {
        const GroupEdge *g = &s->edges[i];
        if (g->ta >= 0 && g->tb >= 0 && g->ta != g->tb) {
            s->adj_start[g->ta + 1]++;
            s->adj_start[g->tb + 1]++;
        }
    }
    for (uint32_t i = 0; i < k; i++) {
        s->adj_start[i + 1] += s->adj_start[i];
        s->uf[i] = 0;
    }
    for (uint32_t i = 0; i < s->n_edges; i++) {
        const GroupEdge *g = &s->edges[i];
        if (g->ta >= 0 && g->tb >= 0 && g->ta != g->tb) {
            s->adj[s->adj_start[g->ta] + s->uf[g->ta]++] = i;
            s->adj[s->adj_start[g->tb] + s->uf[g->tb]++] = i;
        }
    }
}

/* ------------------------------------------------------------------------ */
/* 2. Shortest paths to the sources                                          */

static void heap_push(ClackSim *s, ClackOhms dist, uint32_t node)
{
    if (s->heap_len == s->heap_cap) { /* can't happen: the capacity is a proven bound */
        s->failed = true;
        return;
    }
    uint32_t i = s->heap_len++;
    while (i > 0) {
        uint32_t parent = (i - 1) / 2;
        if (s->heap[parent].dist <= dist)
            break;
        s->heap[i] = s->heap[parent];
        i = parent;
    }
    s->heap[i] = (HeapItem){dist, node};
}

static HeapItem heap_pop(ClackSim *s)
{
    HeapItem top = s->heap[0];
    HeapItem last = s->heap[--s->heap_len];
    uint32_t i = 0;
    for (;;) {
        uint32_t child = 2 * i + 1;
        if (child >= s->heap_len)
            break;
        if (child + 1 < s->heap_len && s->heap[child + 1].dist < s->heap[child].dist)
            child++;
        if (s->heap[child].dist >= last.dist)
            break;
        s->heap[i] = s->heap[child];
        i = child;
    }
    if (s->heap_len > 0)
        s->heap[i] = last;
    return top;
}

/* Can the edge carry a 1 (or a 0) when entered from terminal a (or b)?
 * A 1 flows from anode to cathode; a 0 from cathode to anode. */
static bool passes(const GroupEdge *g, bool from_a, bool one)
{
    if (!g->oneway)
        return true;
    return one ? from_a : !from_a;
}

/* Relaxes a node: a lower resistance wins; at equal resistance, fewer diodes. */
static void relax(ClackSim *s, ClackOhms *dist, uint16_t *drops, int32_t node, ClackOhms d,
                  uint16_t k)
{
    if (d < dist[node] || (d == dist[node] && k < drops[node])) {
        dist[node] = d;
        drops[node] = k;
        heap_push(s, d, (uint32_t)node);
    }
}

static uint16_t add_drop(uint16_t k, const GroupEdge *g)
{
    return g->diode && k < UINT16_MAX ? (uint16_t)(k + 1) : k;
}

/* Fills dist[] with each local node's lowest resistance to a 1-source (one)
 * or a 0-source (!one), and drops[] with the diodes on that path, using only
 * definite edges unless `possible`. With `block`, the signal doesn't enter a
 * one-way element from a node whose value there is the opposite one. */
static void shortest_paths(ClackSim *s, bool possible, bool one, ClackOhms *dist, uint16_t *drops,
                           const uint8_t *block)
{
    uint8_t opposite = one ? CLACK_0 : CLACK_1;
    int32_t src = one ? T_SRC1 : T_SRC0;
    for (uint32_t i = 0; i < s->g_n; i++) {
        dist[i] = R_INF;
        drops[i] = UINT16_MAX;
    }
    s->heap_len = 0;

    for (uint32_t i = 0; i < s->n_edges; i++) {
        const GroupEdge *g = &s->edges[i];
        if (!possible && !g->definite)
            continue;
        if (g->ta == src && g->tb >= 0 && passes(g, true, one))
            relax(s, dist, drops, g->tb, g->r, add_drop(0, g));
        if (g->tb == src && g->ta >= 0 && passes(g, false, one))
            relax(s, dist, drops, g->ta, g->r, add_drop(0, g));
    }

    while (s->heap_len > 0) {
        HeapItem it = heap_pop(s);
        if (it.dist != dist[it.node])
            continue; /* a better path was found after this was queued */
        int32_t u = (int32_t)it.node;
        bool blocked = block && block[u] == opposite;
        for (uint32_t j = s->adj_start[u]; j < s->adj_start[u + 1]; j++) {
            const GroupEdge *g = &s->edges[s->adj[j]];
            if (!possible && !g->definite)
                continue;
            if (blocked && g->oneway)
                continue;
            if (g->ta == u) {
                if (passes(g, true, one))
                    relax(s, dist, drops, g->tb, r_add(it.dist, g->r), add_drop(drops[u], g));
            } else if (passes(g, false, one)) {
                relax(s, dist, drops, g->ta, r_add(it.dist, g->r), add_drop(drops[u], g));
            }
        }
    }
}

/* ------------------------------------------------------------------------ */
/* 3. Node values                                                            */

/* A node's value from its best paths to 1 and 0 (resistance r, diodes k). */
static uint8_t decide(const ClackSim *s, ClackOhms r1, uint16_t k1, ClackOhms r0, uint16_t k0,
                      uint8_t *flags)
{
    uint8_t v;
    uint16_t k;
    if (r1 == R_INF && r0 == R_INF)
        return V_UNDRIVEN;
    if (r0 == R_INF) {
        v = CLACK_1, k = k1;
    } else if (r1 == R_INF) {
        v = CLACK_0, k = k0;
    } else if (r1 < s->p.r_short && r0 < s->p.r_short) {
        *flags |= NODE_SHORT;
        return CLACK_X;
    } else if (r0 <= r1 / s->p.ratio_min) { /* r0 * ratio <= r1, without overflow */
        v = CLACK_0, k = k0;
    } else if (r1 <= r0 / s->p.ratio_min) {
        v = CLACK_1, k = k1;
    } else {
        *flags |= NODE_FIGHT;
        return CLACK_X;
    }
    if (s->p.diode_drop && k > s->p.max_drops) {
        *flags |= NODE_WEAK;
        return CLACK_X;
    }
    return v;
}

static uint32_t uf_find(uint32_t *uf, uint32_t i)
{
    while (uf[i] != i) {
        uf[i] = uf[uf[i]];
        i = uf[i];
    }
    return i;
}

/*
 * Undriven nodes keep their charge. Undriven nodes joined by conducting
 * two-way elements share it: if they disagree, the side with the larger
 * total capacitance wins (a tie, or X winning, gives X).
 */
static void share_charge(ClackSim *s, bool possible, uint8_t *val)
{
    uint32_t k = s->g_n;
    for (uint32_t i = 0; i < k; i++)
        s->uf[i] = i;
    for (uint32_t i = 0; i < s->n_edges; i++) {
        const GroupEdge *g = &s->edges[i];
        if ((!possible && !g->definite) || g->oneway || g->ta < 0 || g->tb < 0)
            continue;
        if (val[g->ta] == V_UNDRIVEN && val[g->tb] == V_UNDRIVEN) {
            uint32_t ra = uf_find(s->uf, (uint32_t)g->ta);
            uint32_t rb = uf_find(s->uf, (uint32_t)g->tb);
            if (ra != rb)
                s->uf[ra] = rb;
        }
    }

    /* Total capacitance holding 0, 1 and X in each connected set, summed at
     * the set's root. */
    uint64_t *c0 = s->cs0, *c1 = s->cs1, *cx = s->csx;
    for (uint32_t i = 0; i < k; i++)
        if (val[i] == V_UNDRIVEN) {
            uint32_t r = uf_find(s->uf, i);
            c0[r] = c1[r] = cx[r] = 0;
        }
    for (uint32_t i = 0; i < k; i++)
        if (val[i] == V_UNDRIVEN) {
            uint32_t r = uf_find(s->uf, i);
            ClackNode n = s->g_nodes[i];
            uint8_t v = s->value[n];
            (v == CLACK_0 ? c0 : v == CLACK_1 ? c1 : cx)[r] += s->cap[n];
        }
    for (uint32_t i = 0; i < k; i++)
        if (val[i] == V_UNDRIVEN) {
            uint32_t r = uf_find(s->uf, i);
            if (c1[r] > c0[r] && c1[r] > cx[r])
                val[i] = CLACK_1;
            else if (c0[r] > c1[r] && c0[r] > cx[r])
                val[i] = CLACK_0;
            else
                val[i] = CLACK_X;
        }
}

/* ------------------------------------------------------------------------ */
/* 5. Loads                                                                  */

/* A terminal's voltage in thousandths of the supply, or -1 if no source
 * reaches it (so no current can flow). */
static int32_t voltage(int32_t t, const ClackOhms *d1, const ClackOhms *d0)
{
    if (t == T_SRC1)
        return 1000;
    if (t == T_SRC0)
        return 0;
    ClackOhms r1 = d1[t], r0 = d0[t];
    if (r1 == R_INF && r0 == R_INF)
        return -1;
    if (r0 == R_INF)
        return 1000;
    if (r1 == R_INF)
        return 0;
    if (r0 + r1 == 0)
        return 500;
    return (int32_t)((r0 * 1000u) / (r0 + r1)); /* r0 <= 10^15, so no overflow */
}

/* Whether a load is on, given the voltages at its terminals and whether it is
 * on now (relays pull in at a higher voltage than they hold at). */
static bool load_next(const ClackSim *s, uint32_t load, int32_t va, int32_t vb, bool on)
{
    if (va < 0 || vb < 0)
        return false;
    int32_t across = va > vb ? va - vb : vb - va;
    const Load *ld = &s->nl->loads[load];
    if (ld->kind == LOAD_COIL)
        return (uint32_t)across >= (on ? s->p.coil_hold : s->p.coil_pull);
    return (uint32_t)across >= s->p.lamp_on;
}

static void update_load(ClackSim *s, uint32_t load, bool next_definite, bool next_possible)
{
    if (next_definite != next_possible) {
        /* Depends on an X: keep the current state and say so. */
        if (!s->load_uncertain[load])
            clack_sim_diag_add(s, CLACK_DIAG_LOAD_UNCERTAIN, load);
        s->load_uncertain[load] = 1;
        return;
    }
    s->load_uncertain[load] = 0;
    if (next_definite != (bool)s->load_on[load])
        clack_sim_set_load(s, load, next_definite);
}

/* Shortest paths and values for the definite or possible edges, repeating
 * with one-way blocking until the values settle (step 6). */
static void solve(ClackSim *s, bool possible, ClackOhms *d1, uint16_t *k1, ClackOhms *d0,
                  uint16_t *k0, uint8_t *val)
{
    uint32_t k = s->g_n;
    const uint8_t *block = NULL;
    /* Usually two passes do it; the bound guards against a cycle. */
    for (int pass = 0; pass < 8; pass++) {
        shortest_paths(s, possible, true, d1, k1, block);
        shortest_paths(s, possible, false, d0, k0, block);
        bool changed = false;
        for (uint32_t i = 0; i < k; i++) {
            uint8_t unused = 0;
            uint8_t v = decide(s, d1[i], k1[i], d0[i], k0[i], &unused);
            changed |= block && v != block[i];
            val[i] = v;
        }
        if (!s->g_oneway || (block && !changed))
            return;
        memcpy(s->val_prev, val, k);
        block = s->val_prev;
    }
}

/* ------------------------------------------------------------------------ */
/* Putting it together                                                       */

static void resolve_group(ClackSim *s, bool settle)
{
    build_edges(s);
    solve(s, false, s->d1d, s->k1d, s->d0d, s->k0d, s->val_d);
    solve(s, true, s->d1p, s->k1p, s->d0p, s->k0p, s->val_p);

    uint32_t k = s->g_n;
    for (uint32_t i = 0; i < k; i++) {
        ClackNode n = s->g_nodes[i];
        uint8_t flags = 0;
        (void)decide(s, s->d1d[i], s->k1d[i], s->d0d[i], s->k0d[i], &flags);

        /* Log a short, fight or weak signal when it starts. */
        uint8_t started = flags & (uint8_t)~s->flags[n];
        if (started & NODE_SHORT)
            clack_sim_diag_add(s, CLACK_DIAG_SHORT, n);
        if (started & NODE_FIGHT)
            clack_sim_diag_add(s, CLACK_DIAG_FIGHT, n);
        if (started & NODE_WEAK)
            clack_sim_diag_add(s, CLACK_DIAG_WEAK, n);
        s->flags[n] = flags;
    }
    share_charge(s, false, s->val_d);
    share_charge(s, true, s->val_p);

    for (uint32_t i = 0; i < s->n_edges; i++) {
        const GroupEdge *g = &s->edges[i];
        const Element *el = &s->nl->elems[g->elem];
        if (el->kind != EL_LOAD)
            continue;
        uint32_t load = el->ctrl;
        bool on = s->load_on[load];
        bool nd = load_next(s, load, voltage(g->ta, s->d1d, s->d0d),
                            voltage(g->tb, s->d1d, s->d0d), on);
        bool np = load_next(s, load, voltage(g->ta, s->d1p, s->d0p),
                            voltage(g->tb, s->d1p, s->d0p), on);
        update_load(s, load, nd, np);
    }

    /* Charge moving between undriven nodes goes through the group's slowest
     * element. */
    ClackOhms r_charge = 0;
    for (uint32_t i = 0; i < s->n_edges; i++)
        if (s->edges[i].r > r_charge)
            r_charge = s->edges[i].r;

    for (uint32_t i = 0; i < k; i++) {
        ClackNode n = s->g_nodes[i];
        uint8_t v = s->val_d[i] == s->val_p[i] ? s->val_d[i] : (uint8_t)CLACK_X;
        if (settle) {
            clack_sim_set_node_now(s, n, v);
            continue;
        }
        /* The path that drives the change sets its speed. */
        ClackOhms r1 = s->d1d[i], r0 = s->d0d[i];
        ClackOhms r = v == CLACK_1 ? r1 : v == CLACK_0 ? r0 : (r1 < r0 ? r1 : r0);
        if (r == R_INF)
            r = r_charge;
        clack_sim_schedule_node(s, n, v, clack_sim_node_delay(s, n, r));
    }
}

/* An element joining two sources directly has no node of its own to resolve,
 * but it can still be a short circuit, or a load across the supply. */
static void resolve_standalone(ClackSim *s, uint32_t e)
{
    const Element *el = &s->nl->elems[e];
    uint8_t c = conduction(s, e);
    uint8_t va = s->value[el->a], vb = s->value[el->b];

    if (el->kind == EL_LOAD) {
        uint32_t load = el->ctrl;
        int32_t a = va == CLACK_1 ? 1000 : 0, b = vb == CLACK_1 ? 1000 : 0;
        bool next = load_next(s, load, a, b, s->load_on[load]);
        update_load(s, load, next, next);
        return;
    }

    bool shorted = false;
    if (c != COND_OFF && va != vb && s->res[e] < s->p.r_short)
        shorted = !clack_elem_is_oneway(el->kind) || va == CLACK_1; /* forward only */
    if (shorted && !s->elem_short[e])
        clack_sim_diag_add(s, CLACK_DIAG_SHORT_ELEMENT, e);
    s->elem_short[e] = shorted;
}

static void resolve_element(ClackSim *s, uint32_t e, bool settle)
{
    const Element *el = &s->nl->elems[e];
    bool sa = clack_sim_is_source(s, el->a);
    bool sb = clack_sim_is_source(s, el->b);
    s->dirty[e] = 0;
    if (sa && sb) {
        resolve_standalone(s, e);
        return;
    }
    /* The element may join one group, or (if it doesn't conduct) separate
     * two: resolve whatever group each terminal is in, once per round. */
    if (!sa && s->node_stamp[el->a] != s->round) {
        build_group(s, el->a);
        resolve_group(s, settle);
    }
    if (!sb && s->node_stamp[el->b] != s->round) {
        build_group(s, el->b);
        resolve_group(s, settle);
    }
}

void clack_switch_process_dirty(ClackSim *s)
{
    if (s->work_len == 0)
        return;
    next_round(s);
    /* Resolving schedules changes for later ticks; it never marks elements
     * dirty, so the worklist doesn't grow while we walk it. */
    for (uint32_t i = 0; i < s->work_len; i++) {
        uint32_t e = s->work[i];
        s->in_work[e] = 0;
        if (s->dirty[e])
            resolve_element(s, e, false);
    }
    s->work_len = 0;
}

/*
 * Settling at power-on.
 *
 * In unit-delay simulation a perfectly symmetric circuit can oscillate
 * forever: an SR latch that wakes up with Q = Q' = 1 flips both outputs at
 * once, every tick. Real latches don't, because no two gates are exactly
 * alike: one side wins and the latch settles into an arbitrary state.
 *
 * We reproduce that by settling the electronics in a random (seeded) order,
 * applying each group's new values at once, so simultaneous symmetric flips
 * can't happen. Relays still move on their own, timed schedule. A circuit
 * that never settles (a ring oscillator) stops after a budget and carries on
 * as a normal timed simulation, oscillating as it should.
 */
void clack_switch_settle_power_on(ClackSim *s)
{
    uint64_t budget = 64u * ((uint64_t)s->n_elems + s->n_nodes) + 1024u;
    while (s->work_len > 0 && budget-- > 0) {
        uint32_t i = clack_rng_below(&s->rng, s->work_len);
        uint32_t e = s->work[i];
        s->work[i] = s->work[--s->work_len];
        s->in_work[e] = 0;
        if (!s->dirty[e])
            continue;
        next_round(s);
        resolve_element(s, e, true);
    }
    clack_switch_process_dirty(s);
}
