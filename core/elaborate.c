#include "elaborate.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fixmath.h"
#include "units.h"

/*
 * How it works
 *
 * Nodes are built in two stages. While walking the hierarchy, every
 * connection point gets a *provisional* node id, and connections merge ids
 * with a union-find. At the end, each set of merged ids becomes one netlist
 * node. Provisional ids 0 and 1 are GND and VDD.
 *
 * Inside one chip, a second, local union-find works on "terminal bits": every
 * bit of every pin (the chip's own and its parts') and of every wire. Wires,
 * abstract nets and SPLIT parts merge terminal bits; then each local set is
 * given a provisional node (the one passed down from the parent for the
 * chip's own pins, or a new one), and the parts are turned into elements or,
 * for chip instances, expanded recursively.
 */

#define MAX_DEPTH 64 /* deeper than any sensible design; stops runaway recursion */

enum { ENTRY_NODE, ENTRY_RELAY, ENTRY_LAMP, ENTRY_SWITCH };
enum { PRIO_PIN, PRIO_NET, PRIO_PART_PIN }; /* naming preference, best first */

typedef struct {
    char *path;
    uint32_t width; /* bits, for nodes */
    uint32_t first; /* nodes: index into ids; relays and lamps: their index */
    uint8_t kind;
    uint8_t prio;
    uint16_t depth; /* instance depth: shallower names are preferred */
} Entry;

enum { PE_NMOS, PE_PMOS, PE_RESISTOR, PE_DIODE, PE_TRIODE };

typedef struct {
    uint8_t kind;
    uint32_t a, b, c; /* provisional ids; c is the gate or grid */
    uint64_t param;   /* width or resistance */
} PElem;

typedef struct {
    uint32_t c1, c2, poles;
    uint32_t com[4], no[4], nc[4];
} PRelay;

typedef struct {
    uint32_t a, b;
} PLamp;

typedef struct {
    uint32_t poles;
    uint32_t com[4], no[4], nc[4];
    bool button;
} PSwitch;

struct ClackElab {
    ClackNetlist *nl;
    ClackDiagnostic *diags;
    uint32_t n_diags, cap_diags, n_errors;
    Entry *entries;
    uint32_t n_entries, cap_entries;
    uint32_t *slots; /* hash table of entry indices + 1 (0 = empty) */
    uint32_t n_slots;
    uint32_t *ids; /* provisional ids while building, netlist nodes after */
    uint32_t n_ids, cap_ids;
    ClackPinDef *pins; /* the top chip's pins (names owned) */
    uint32_t n_pins;
    uint32_t *pin_first; /* into ids */
    uint8_t *switch_button; /* per switch: it is a push button */
    uint32_t n_switches;
};

typedef struct {
    ClackElab *e;
    const ClackDesign *d;
    bool oom;
    /* Provisional nodes. */
    uint32_t *parent;
    uint64_t *len;
    uint32_t n_nodes, cap_nodes;
    PElem *elems;
    uint32_t n_elems, cap_elems;
    PRelay *relays;
    uint32_t n_relays, cap_relays;
    PLamp *lamps;
    uint32_t n_lamps, cap_lamps;
    PSwitch *switches;
    uint32_t n_switches, cap_switches;
    const ClackChip *stack[MAX_DEPTH];
    uint32_t depth;
} Builder;

/* ------------------------------------------------------------------------ */
/* Small helpers                                                             */

static bool grow(Builder *b, void **items, uint32_t *cap, uint32_t need, size_t size)
{
    if (need <= *cap)
        return true;
    uint32_t n = *cap ? *cap : 16;
    while (n < need)
        n *= 2;
    void *p = realloc(*items, (size_t)n * size);
    if (!p) {
        b->oom = true;
        return false;
    }
    *items = p;
    *cap = n;
    return true;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 7, 8)))
#endif
static void diag(Builder *b, ClackSeverity sev, const char *code, const ClackChip *chip,
                 uint32_t line, const char *where, const char *fmt, ...)
{
    ClackElab *e = b->e;
    /* A problem in a chip definition is reported once, not once per
     * instance of the chip. */
    for (uint32_t i = 0; chip && line && i < e->n_diags; i++)
        if (e->diags[i].line == line && strcmp(e->diags[i].code, code) == 0 &&
            strcmp(e->diags[i].chip, chip->name) == 0)
            return;
    if (!grow(b, (void **)&e->diags, &e->cap_diags, e->n_diags + 1, sizeof *e->diags))
        return;
    ClackDiagnostic *d = &e->diags[e->n_diags++];
    memset(d, 0, sizeof *d);
    d->severity = sev;
    snprintf(d->code, sizeof d->code, "%s", code);
    snprintf(d->chip, sizeof d->chip, "%s", chip ? chip->name : "");
    d->line = line;
    snprintf(d->where, sizeof d->where, "%s", where ? where : "");
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(d->message, sizeof d->message, fmt, ap);
    va_end(ap);
    if (sev == CLACK_SEV_ERROR)
        e->n_errors++;
}

static char *join(Builder *b, const char *path, const char *sep, const char *name)
{
    size_t n = strlen(path) + strlen(sep) + strlen(name) + 1;
    char *s = malloc(n);
    if (!s) {
        b->oom = true;
        return NULL;
    }
    snprintf(s, n, "%s%s%s", path, sep, name);
    return s;
}

/* ------------------------------------------------------------------------ */
/* Provisional nodes                                                         */

static uint32_t gnew(Builder *b)
{
    if (b->n_nodes == b->cap_nodes) {
        uint32_t cap = b->cap_nodes ? b->cap_nodes * 2 : 256;
        uint32_t *parent = realloc(b->parent, (size_t)cap * sizeof *parent);
        if (parent)
            b->parent = parent;
        uint64_t *len = parent ? realloc(b->len, (size_t)cap * sizeof *len) : NULL;
        if (!len) {
            b->oom = true;
            return 0;
        }
        b->len = len;
        b->cap_nodes = cap;
    }
    b->parent[b->n_nodes] = b->n_nodes;
    b->len[b->n_nodes] = 0;
    return b->n_nodes++;
}

static uint32_t gfind(Builder *b, uint32_t x)
{
    while (b->parent[x] != x) {
        b->parent[x] = b->parent[b->parent[x]];
        x = b->parent[x];
    }
    return x;
}

static void gunion(Builder *b, uint32_t x, uint32_t y)
{
    x = gfind(b, x);
    y = gfind(b, y);
    if (x == y)
        return;
    /* The lower id becomes the root, so GND and VDD stay roots of their sets
     * and results don't depend on the order of merges. */
    if (y < x) {
        uint32_t t = x;
        x = y;
        y = t;
    }
    b->parent[y] = x;
    b->len[x] = clack_add_sat(b->len[x], b->len[y]);
}

/* ------------------------------------------------------------------------ */
/* Named entries (the instance-path side table)                              */

static uint32_t hash_str(const char *s)
{
    uint32_t h = 2166136261u; /* FNV-1a */
    for (; *s; s++)
        h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

static bool rehash(ClackElab *e, uint32_t n_slots)
{
    uint32_t *slots = calloc(n_slots, sizeof *slots);
    if (!slots)
        return false;
    for (uint32_t i = 0; i < e->n_entries; i++) {
        uint32_t h = hash_str(e->entries[i].path) & (n_slots - 1);
        while (slots[h])
            h = (h + 1) & (n_slots - 1);
        slots[h] = i + 1;
    }
    free(e->slots);
    e->slots = slots;
    e->n_slots = n_slots;
    return true;
}

static int64_t find_entry(const ClackElab *e, const char *path)
{
    if (!e->n_slots)
        return -1;
    uint32_t h = hash_str(path) & (e->n_slots - 1);
    while (e->slots[h]) {
        const Entry *en = &e->entries[e->slots[h] - 1];
        if (strcmp(en->path, path) == 0)
            return e->slots[h] - 1;
        h = (h + 1) & (e->n_slots - 1);
    }
    return -1;
}

/* Adds an entry; takes ownership of path. */
static Entry *add_entry(Builder *b, char *path, uint8_t kind, uint8_t prio)
{
    ClackElab *e = b->e;
    if (!path)
        return NULL;
    if (find_entry(e, path) >= 0) { /* can't happen: names in a chip are unique */
        free(path);
        return NULL;
    }
    if (!grow(b, (void **)&e->entries, &e->cap_entries, e->n_entries + 1, sizeof *e->entries)) {
        free(path);
        return NULL;
    }
    if ((e->n_entries + 1) * 2 > e->n_slots && !rehash(e, e->n_slots ? e->n_slots * 2 : 256)) {
        b->oom = true;
        free(path);
        return NULL;
    }
    Entry *en = &e->entries[e->n_entries];
    memset(en, 0, sizeof *en);
    en->path = path;
    en->kind = kind;
    en->prio = prio;
    en->depth = (uint16_t)b->depth;
    uint32_t h = hash_str(path) & (e->n_slots - 1);
    while (e->slots[h])
        h = (h + 1) & (e->n_slots - 1);
    e->slots[h] = ++e->n_entries;
    return en;
}

/* A node entry over `width` provisional ids. */
static void add_node_entry(Builder *b, char *path, uint8_t prio, const uint32_t *gids,
                           uint32_t width)
{
    ClackElab *e = b->e;
    if (!path || !grow(b, (void **)&e->ids, &e->cap_ids, e->n_ids + width, sizeof *e->ids)) {
        free(path);
        return;
    }
    Entry *en = add_entry(b, path, ENTRY_NODE, prio);
    if (!en)
        return;
    en->width = width;
    en->first = e->n_ids;
    memcpy(e->ids + e->n_ids, gids, width * sizeof *gids);
    e->n_ids += width;
}

/* ------------------------------------------------------------------------ */
/* Elements                                                                  */

static void add_elem(Builder *b, uint8_t kind, uint32_t a, uint32_t bb, uint32_t c, uint64_t param)
{
    if (grow(b, (void **)&b->elems, &b->cap_elems, b->n_elems + 1, sizeof *b->elems))
        b->elems[b->n_elems++] = (PElem){kind, a, bb, c, param};
}

/* ------------------------------------------------------------------------ */
/* Geometry                                                                  */

static bool same_point(ClackPoint a, ClackPoint b)
{
    return a.x == b.x && a.y == b.y;
}

/* Is p on the segment from a to b (end points included)? */
static bool on_segment(ClackPoint p, ClackPoint a, ClackPoint b)
{
    int64_t minx = a.x < b.x ? a.x : b.x, maxx = a.x < b.x ? b.x : a.x;
    int64_t miny = a.y < b.y ? a.y : b.y, maxy = a.y < b.y ? b.y : a.y;
    if (p.x < minx || p.x > maxx || p.y < miny || p.y > maxy)
        return false;
    /* Collinear: (b - a) x (p - a) == 0, computed exactly. */
    return clack_products_equal(b.x - a.x, p.y - a.y, b.y - a.y, p.x - a.x);
}

static bool point_on_wire(ClackPoint p, const ClackWire *w)
{
    for (uint32_t i = 0; i + 1 < w->n_pts; i++)
        if (on_segment(p, w->pts[i], w->pts[i + 1]))
            return true;
    return false;
}

static uint64_t abs64(int64_t v)
{
    return v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
}

/* Length of a wire. Diagonal segments use an integer octagonal estimate
 * (within 4%), so the result is exact for the usual horizontal and vertical
 * wiring and never needs floating point. */
static uint64_t wire_length(const ClackWire *w)
{
    uint64_t total = 0;
    for (uint32_t i = 0; i + 1 < w->n_pts; i++) {
        uint64_t dx = abs64(w->pts[i + 1].x - w->pts[i].x);
        uint64_t dy = abs64(w->pts[i + 1].y - w->pts[i].y);
        uint64_t hi = dx > dy ? dx : dy, lo = dx > dy ? dy : dx;
        total = clack_add_sat(total, clack_add_sat(hi, clack_mul_div(lo, 4142, 10000)));
    }
    return total;
}

/* ------------------------------------------------------------------------ */
/* One chip                                                                  */

enum { T_OWN_PIN, T_PART_PIN, T_WIRE };

typedef struct {
    uint8_t type;
    uint32_t base, width;
    uint32_t part; /* T_PART_PIN: the part; else the pin or wire index */
    ClackPartPin pin;
    bool placed;
    ClackPoint pos;
} Term;

typedef struct {
    Builder *b;
    const ClackChip *c;
    const char *path;
    Term *t;
    uint32_t n_terms;
    uint32_t *part_first; /* first term of each part, plus one past the end */
    const ClackChip **defs;
    uint32_t *luf;   /* local union-find over terminal bits */
    uint64_t *llen;  /* wire length gathered per local set */
    uint32_t *lgid;  /* provisional node of each local set (at its root) */
    uint32_t *count; /* terminals touching each local set */
    uint32_t n_bits;
} Local;

static uint32_t local_find(Local *l, uint32_t x)
{
    while (l->luf[x] != x) {
        l->luf[x] = l->luf[l->luf[x]];
        x = l->luf[x];
    }
    return x;
}

static void lunion(Local *l, uint32_t x, uint32_t y)
{
    x = local_find(l, x);
    y = local_find(l, y);
    if (x != y)
        l->luf[x > y ? x : y] = x < y ? x : y;
}

static const char *term_name(const Local *l, const Term *t, char *buf, size_t n)
{
    if (t->type == T_PART_PIN)
        snprintf(buf, n, "%s.%s", l->c->parts[t->part].name, t->pin.name);
    else if (t->type == T_OWN_PIN)
        snprintf(buf, n, "%s", l->c->pins[t->part].name);
    else
        snprintf(buf, n, "wire at line %u", (unsigned)l->c->wires[t->part].line);
    return buf;
}

static void connect(Local *l, const Term *x, const Term *y, uint32_t line)
{
    uint32_t w = x->width < y->width ? x->width : y->width;
    if (x->width != y->width) {
        char a[160], bb[160];
        diag(l->b, CLACK_SEV_WARNING, "width_mismatch", l->c, line, l->path,
             "%s is %u bits wide but %s is %u; only the low %u bits are connected",
             term_name(l, x, a, sizeof a), (unsigned)x->width, term_name(l, y, bb, sizeof bb),
             (unsigned)y->width, (unsigned)w);
    }
    for (uint32_t i = 0; i < w; i++)
        lunion(l, x->base + i, y->base + i);
}

/* The provisional node of a terminal bit. */
static uint32_t gid_of(Local *l, uint32_t bit)
{
    uint32_t r = local_find(l, bit);
    if (l->lgid[r] == UINT32_MAX)
        l->lgid[r] = gnew(l->b);
    return l->lgid[r];
}

static const Term *find_term(const Local *l, const ClackEndpoint *ep)
{
    if (!ep->part) {
        for (uint32_t i = 0; i < l->c->n_pins; i++)
            if (strcmp(l->c->pins[i].name, ep->pin) == 0)
                return &l->t[i];
        return NULL;
    }
    for (uint32_t p = 0; p < l->c->n_parts; p++) {
        if (strcmp(l->c->parts[p].name, ep->part) != 0)
            continue;
        for (uint32_t k = l->part_first[p]; k < l->part_first[p + 1]; k++)
            if (strcmp(l->t[k].pin.name, ep->pin) == 0)
                return &l->t[k];
        return NULL;
    }
    return NULL;
}

static bool on_stack(const Builder *b, const ClackChip *c)
{
    for (uint32_t i = 0; i < b->depth; i++)
        if (b->stack[i] == c)
            return true;
    return false;
}

static bool part_allowed_on_die(ClackPartKind k)
{
    return k != CLACK_PART_RELAY && k != CLACK_PART_LAMP && k != CLACK_PART_TRIODE &&
           k != CLACK_PART_SWITCH && k != CLACK_PART_BUTTON;
}

/* Builds the terminal list: the chip's pins, its parts' pins, its wires. */
static bool build_terms(Local *l)
{
    Builder *b = l->b;
    const ClackChip *c = l->c;
    int64_t pitch = clack_form_pitch(c->form);
    l->part_first = calloc((size_t)c->n_parts + 1, sizeof *l->part_first);
    l->defs = calloc((size_t)c->n_parts + 1, sizeof *l->defs);
    if (!l->part_first || !l->defs)
        return false;

    uint32_t n = c->n_pins + c->n_wires;
    for (uint32_t p = 0; p < c->n_parts; p++) {
        const ClackPart *part = &c->parts[p];
        if (part->kind == CLACK_PART_CHIP) {
            l->defs[p] = clack_design_find(b->d, part->chip);
            if (!l->defs[p])
                diag(b, CLACK_SEV_ERROR, "unknown_chip", c, part->line, l->path,
                     "part %s is an instance of chip %s, which doesn't exist", part->name,
                     part->chip);
        }
        n += clack_part_pins(part, l->defs[p], NULL, 0);
    }
    l->t = calloc((size_t)n + 1, sizeof *l->t);
    if (!l->t)
        return false;

    uint32_t k = 0, bits = 0;
    for (uint32_t i = 0; i < c->n_pins; i++, k++) {
        Term *t = &l->t[k];
        t->type = T_OWN_PIN;
        t->part = i;
        t->width = c->pins[i].width;
        t->placed = c->pins[i].placed;
        t->pos = c->pins[i].at;
        t->pin.dir = c->pins[i].dir;
        t->base = bits;
        bits += t->width;
    }
    for (uint32_t p = 0; p < c->n_parts; p++) {
        const ClackPart *part = &c->parts[p];
        l->part_first[p] = k;
        uint32_t np = clack_part_pins(part, l->defs[p], NULL, 0);
        ClackPartPin *pins = calloc((size_t)np + 1, sizeof *pins);
        if (!pins)
            return false;
        clack_part_pins(part, l->defs[p], pins, np);
        for (uint32_t i = 0; i < np; i++, k++) {
            Term *t = &l->t[k];
            t->type = T_PART_PIN;
            t->part = p;
            t->pin = pins[i];
            t->width = pins[i].width;
            t->placed = part->placed;
            t->pos = clack_part_pin_position(part, pins[i].offset, pitch);
            t->base = bits;
            bits += t->width;
        }
        free(pins);
    }
    l->part_first[c->n_parts] = k;
    for (uint32_t i = 0; i < c->n_wires; i++, k++) {
        Term *t = &l->t[k];
        t->type = T_WIRE;
        t->part = i;
        t->width = c->wires[i].width;
        t->base = bits;
        bits += t->width;
    }
    l->n_terms = k;
    l->n_bits = bits;
    l->luf = malloc(((size_t)bits + 1) * sizeof *l->luf);
    l->llen = calloc((size_t)bits + 1, sizeof *l->llen);
    l->lgid = malloc(((size_t)bits + 1) * sizeof *l->lgid);
    l->count = calloc((size_t)bits + 1, sizeof *l->count);
    if (!l->luf || !l->llen || !l->lgid || !l->count)
        return false;
    for (uint32_t i = 0; i < bits; i++) {
        l->luf[i] = i;
        l->lgid[i] = UINT32_MAX;
    }
    return true;
}

static void connect_wires(Local *l)
{
    const ClackChip *c = l->c;
    uint32_t first_wire = l->n_terms - c->n_wires;
    for (uint32_t wi = 0; wi < c->n_wires; wi++) {
        const ClackWire *w = &c->wires[wi];
        const Term *tw = &l->t[first_wire + wi];
        for (int end = 0; end < 2; end++) {
            ClackPoint p = w->pts[end ? w->n_pts - 1 : 0];
            bool touched = false;
            for (uint32_t k = 0; k < first_wire; k++) {
                const Term *t = &l->t[k];
                if (t->placed && same_point(t->pos, p)) {
                    connect(l, tw, t, w->line);
                    touched = true;
                }
            }
            for (uint32_t wj = 0; wj < c->n_wires; wj++)
                if (wj != wi && point_on_wire(p, &c->wires[wj])) {
                    connect(l, tw, &l->t[first_wire + wj], w->line);
                    touched = true;
                }
            if (!touched) {
                ClackStrBuf sb;
                clack_sb_init(&sb);
                clack_format_length(&sb, p.x, clack_form_pitch(c->form));
                clack_sb_append_char(&sb, ',');
                clack_format_length(&sb, p.y, clack_form_pitch(c->form));
                char *at = clack_sb_take(&sb);
                diag(l->b, CLACK_SEV_WARNING, "dangling_wire", c, w->line, l->path,
                     "a wire end at %s connects to nothing", at ? at : "?");
                free(at);
            }
        }
        uint64_t len = wire_length(w);
        for (uint32_t i = 0; i < tw->width; i++)
            l->llen[tw->base + i] = clack_add_sat(l->llen[tw->base + i], len);
    }
}

static void connect_nets(Local *l)
{
    const ClackChip *c = l->c;
    for (uint32_t ni = 0; ni < c->n_nets; ni++) {
        const ClackNet *net = &c->nets[ni];
        const Term *anchor = NULL;
        int64_t minx = INT64_MAX, miny = INT64_MAX, maxx = INT64_MIN, maxy = INT64_MIN;
        uint32_t placed = 0;
        for (uint32_t k = 0; k < net->n_eps; k++) {
            const ClackEndpoint *ep = &net->eps[k];
            const Term *t = find_term(l, ep);
            if (!t) {
                const ClackPart *part = ep->part ? clack_chip_find_part(c, ep->part) : NULL;
                bool unknown_def = part && part->kind == CLACK_PART_CHIP &&
                                   !clack_design_find(l->b->d, part->chip);
                if (!unknown_def) /* already reported as unknown_chip */
                    diag(l->b, CLACK_SEV_ERROR, ep->part && !part ? "unknown_part" : "unknown_pin",
                         c, net->line, l->path, "net %s: %s%s%s doesn't exist", net->name,
                         ep->part ? ep->part : "", ep->part ? "." : "", ep->pin);
                continue;
            }
            if (t->placed) {
                placed++;
                minx = t->pos.x < minx ? t->pos.x : minx;
                miny = t->pos.y < miny ? t->pos.y : miny;
                maxx = t->pos.x > maxx ? t->pos.x : maxx;
                maxy = t->pos.y > maxy ? t->pos.y : maxy;
            }
            if (anchor)
                connect(l, anchor, t, net->line);
            else
                anchor = t;
        }
        if (!anchor)
            continue;
        /* Length: as given, or the half-perimeter of the pins' bounding box
         * (design.md §4.3). */
        uint64_t len = 0;
        if (net->has_length)
            len = (uint64_t)net->length;
        else if (placed >= 2)
            len = clack_add_sat((uint64_t)(maxx - minx), (uint64_t)(maxy - miny));
        for (uint32_t i = 0; i < anchor->width; i++)
            l->llen[anchor->base + i] = clack_add_sat(l->llen[anchor->base + i], len);
    }
}

static void connect_splits(Local *l)
{
    const ClackChip *c = l->c;
    for (uint32_t p = 0; p < c->n_parts; p++) {
        if (c->parts[p].kind != CLACK_PART_SPLIT)
            continue;
        const Term *bus = &l->t[l->part_first[p]];
        uint32_t bit = 0;
        for (uint32_t k = l->part_first[p] + 1; k < l->part_first[p + 1]; k++)
            for (uint32_t i = 0; i < l->t[k].width && bit < bus->width; i++, bit++)
                lunion(l, bus->base + bit, l->t[k].base + i);
    }
}

static void elab_chip(Builder *b, const ClackChip *c, const char *path, const uint32_t *bound);

/* Turns part p into elements (or expands it, for a chip instance). */
static void elab_part(Local *l, uint32_t p)
{
    Builder *b = l->b;
    const ClackChip *c = l->c;
    const ClackPart *part = &c->parts[p];
    uint32_t t0 = l->part_first[p], nt = l->part_first[p + 1] - t0;
#define G(i) gid_of(l, l->t[t0 + (i)].base)

    if (c->form == CLACK_FORM_DIE && !part_allowed_on_die(part->kind)) {
        diag(b, CLACK_SEV_ERROR, "not_on_die", c, part->line, l->path,
             "a %s can't go on a chip die (part %s)", clack_part_kind_name(part->kind),
             part->name);
        return;
    }

    switch (part->kind) {
    case CLACK_PART_VDD:
        gunion(b, G(0), 1);
        break;
    case CLACK_PART_GND:
        gunion(b, G(0), 0);
        break;
    case CLACK_PART_RESISTOR:
        add_elem(b, PE_RESISTOR, G(0), G(1), 0, part->r);
        break;
    case CLACK_PART_PULLUP:
        add_elem(b, PE_RESISTOR, 1, G(0), 0, part->r);
        break;
    case CLACK_PART_PULLDOWN:
        add_elem(b, PE_RESISTOR, G(0), 0, 0, part->r);
        break;
    case CLACK_PART_DIODE:
        add_elem(b, PE_DIODE, G(0), G(1), 0, 0);
        break;
    case CLACK_PART_TRIODE: /* pins: P, G, K */
        add_elem(b, PE_TRIODE, G(0), G(2), G(1), 0);
        break;
    case CLACK_PART_NMOS: /* pins: G, A, B */
    case CLACK_PART_PMOS:
        add_elem(b, part->kind == CLACK_PART_NMOS ? PE_NMOS : PE_PMOS, G(1), G(2), G(0),
                 part->w);
        break;
    case CLACK_PART_LAMP: {
        if (!grow(b, (void **)&b->lamps, &b->cap_lamps, b->n_lamps + 1, sizeof *b->lamps))
            return;
        b->lamps[b->n_lamps] = (PLamp){G(0), G(1)};
        Entry *en = add_entry(b, join(b, l->path, "/", part->name), ENTRY_LAMP, PRIO_PART_PIN);
        if (en)
            en->first = b->n_lamps;
        b->n_lamps++;
        break;
    }
    case CLACK_PART_RELAY: {
        if (!grow(b, (void **)&b->relays, &b->cap_relays, b->n_relays + 1, sizeof *b->relays))
            return;
        PRelay *r = &b->relays[b->n_relays];
        memset(r, 0, sizeof *r);
        r->c1 = G(0);
        r->c2 = G(1);
        r->poles = part->poles;
        for (uint32_t i = 0; i < part->poles; i++) {
            r->com[i] = G(2 + 3 * i);
            r->no[i] = G(3 + 3 * i);
            r->nc[i] = G(4 + 3 * i);
        }
        Entry *en = add_entry(b, join(b, l->path, "/", part->name), ENTRY_RELAY, PRIO_PART_PIN);
        if (en)
            en->first = b->n_relays;
        b->n_relays++;
        break;
    }
    case CLACK_PART_SWITCH:
    case CLACK_PART_BUTTON: {
        if (!grow(b, (void **)&b->switches, &b->cap_switches, b->n_switches + 1,
                  sizeof *b->switches))
            return;
        PSwitch *sw = &b->switches[b->n_switches];
        memset(sw, 0, sizeof *sw);
        sw->poles = part->poles;
        sw->button = part->kind == CLACK_PART_BUTTON;
        for (uint32_t i = 0; i < part->poles; i++) {
            sw->com[i] = G(3 * i);
            sw->no[i] = G(1 + 3 * i);
            sw->nc[i] = G(2 + 3 * i);
        }
        Entry *en = add_entry(b, join(b, l->path, "/", part->name), ENTRY_SWITCH, PRIO_PART_PIN);
        if (en)
            en->first = b->n_switches;
        b->n_switches++;
        break;
    }
    case CLACK_PART_PROBE: {
        uint32_t g = G(0);
        add_node_entry(b, join(b, l->path, "/", part->name), PRIO_PART_PIN, &g, 1);
        break;
    }
    case CLACK_PART_CHIP: {
        const ClackChip *def = l->defs[p];
        if (!def)
            break;
        if (on_stack(b, def)) {
            diag(b, CLACK_SEV_ERROR, "recursive_chip", c, part->line, l->path,
                 "chip %s contains itself (through part %s)", def->name, part->name);
            break;
        }
        if (b->depth >= MAX_DEPTH) {
            diag(b, CLACK_SEV_ERROR, "too_deep", c, part->line, l->path,
                 "chips are nested more than %d deep", MAX_DEPTH);
            break;
        }
        if (def->form == CLACK_FORM_DIE && !def->integrated && c->form != CLACK_FORM_DIE) {
            diag(b, CLACK_SEV_ERROR, "die_outside_chip", c, part->line, l->path,
                 "chip %s is laid out on a die; it can only be used inside another die or an "
                 "integrated chip (part %s)",
                 def->name, part->name);
            break;
        }
        uint32_t bits = 0;
        for (uint32_t i = 0; i < nt; i++)
            bits += l->t[t0 + i].width;
        uint32_t *bound = malloc(((size_t)bits + 1) * sizeof *bound);
        char *child = join(b, l->path, "/", part->name);
        if (!bound || !child) {
            b->oom = true;
            free(bound);
            free(child);
            break;
        }
        uint32_t k = 0;
        for (uint32_t i = 0; i < nt; i++)
            for (uint32_t j = 0; j < l->t[t0 + i].width; j++)
                bound[k++] = gid_of(l, l->t[t0 + i].base + j);
        elab_chip(b, def, child, bound);
        free(bound);
        free(child);
        break;
    }
    default: /* SPLIT: wiring only, handled in connect_splits */
        break;
    }
#undef G
}

static void register_names(Local *l)
{
    Builder *b = l->b;
    const ClackChip *c = l->c;
    uint32_t gids[CLACK_MAX_WIDTH];
    for (uint32_t k = 0; k < l->n_terms; k++) {
        const Term *t = &l->t[k];
        if (t->type == T_WIRE)
            continue;
        /* A chip instance's pins are registered by the instance itself, as
         * its own pins ("top/u1/A"). */
        if (t->type == T_PART_PIN && c->parts[t->part].kind == CLACK_PART_CHIP)
            continue;
        for (uint32_t i = 0; i < t->width; i++)
            gids[i] = gid_of(l, t->base + i);
        if (t->type == T_OWN_PIN) {
            add_node_entry(b, join(b, l->path, "/", c->pins[t->part].name), PRIO_PIN, gids,
                           t->width);
        } else {
            char *pp = join(b, l->path, "/", c->parts[t->part].name);
            if (pp)
                add_node_entry(b, join(b, pp, ".", t->pin.name), PRIO_PART_PIN, gids, t->width);
            free(pp);
        }
    }
    for (uint32_t ni = 0; ni < c->n_nets; ni++) {
        const ClackNet *net = &c->nets[ni];
        const Term *t = NULL;
        for (uint32_t k = 0; !t && k < net->n_eps; k++)
            t = find_term(l, &net->eps[k]);
        if (!t)
            continue;
        for (uint32_t i = 0; i < t->width; i++)
            gids[i] = gid_of(l, t->base + i);
        add_node_entry(b, join(b, l->path, "/", net->name), PRIO_NET, gids, t->width);
    }
}

static void check_unconnected(Local *l)
{
    const ClackChip *c = l->c;
    for (uint32_t k = 0; k < l->n_terms; k++)
        for (uint32_t i = 0; i < l->t[k].width; i++)
            l->count[local_find(l, l->t[k].base + i)]++;
    char name[160];
    for (uint32_t k = 0; k < l->n_terms; k++) {
        const Term *t = &l->t[k];
        bool alone = true;
        for (uint32_t i = 0; alone && i < t->width; i++)
            alone = l->count[local_find(l, t->base + i)] == 1;
        if (!alone)
            continue;
        if (t->type == T_OWN_PIN) {
            diag(l->b, CLACK_SEV_WARNING, "unconnected_pin", c, c->pins[t->part].line, l->path,
                 "pin %s of chip %s connects to nothing inside the chip", c->pins[t->part].name,
                 c->name);
        } else if (t->type == T_PART_PIN && t->pin.dir == CLACK_DIR_IN) {
            const ClackPart *part = &c->parts[t->part];
            snprintf(name, sizeof name, "%s/%s.%s", l->path, part->name, t->pin.name);
            diag(l->b, CLACK_SEV_WARNING, "floating_input", c, part->line, name,
                 "input %s.%s connects to nothing: it floats (X)", part->name, t->pin.name);
        }
    }
}

static void elab_chip(Builder *b, const ClackChip *c, const char *path, const uint32_t *bound)
{
    Local l = {0};
    l.b = b;
    l.c = c;
    l.path = path;
    b->stack[b->depth++] = c;

    if (c->integrated && c->form != CLACK_FORM_DIE)
        diag(b, CLACK_SEV_ERROR, "integrated_not_die", c, 1, path,
             "chip %s is integrated, so its form must be die", c->name);

    if (!build_terms(&l)) {
        b->oom = true;
        goto done;
    }
    connect_wires(&l);
    connect_nets(&l);
    connect_splits(&l);

    /* The chip's own pins take the nodes the parent gave them; at the top,
     * new ones. */
    uint32_t k = 0;
    for (uint32_t i = 0; i < c->n_pins; i++)
        for (uint32_t j = 0; j < l.t[i].width; j++, k++) {
            uint32_t r = local_find(&l, l.t[i].base + j);
            uint32_t g = bound ? bound[k] : gnew(b);
            if (l.lgid[r] == UINT32_MAX)
                l.lgid[r] = g;
            else
                gunion(b, l.lgid[r], g);
        }
    for (uint32_t i = 0; i < l.n_bits; i++)
        if (l.llen[i]) {
            uint32_t g = gfind(b, gid_of(&l, i));
            b->len[g] = clack_add_sat(b->len[g], l.llen[i]);
        }

    register_names(&l);
    check_unconnected(&l);
    for (uint32_t p = 0; p < c->n_parts && !b->oom; p++)
        elab_part(&l, p);

done:
    b->depth--;
    free(l.t);
    free(l.part_first);
    free(l.defs);
    free(l.luf);
    free(l.llen);
    free(l.lgid);
    free(l.count);
}

/* ------------------------------------------------------------------------ */
/* Building the netlist                                                      */

/* Is entry a (bit i) a better name for a node than entry b (bit j)? */
static bool better_name(const Entry *a, const Entry *b)
{
    if (a->depth != b->depth)
        return a->depth < b->depth;
    if (a->prio != b->prio)
        return a->prio < b->prio;
    size_t la = strlen(a->path), lb = strlen(b->path);
    if (la != lb)
        return la < lb;
    return strcmp(a->path, b->path) < 0;
}

static bool finish(Builder *b, const ClackChip *top)
{
    ClackElab *e = b->e;
    uint32_t g0 = gfind(b, 0), g1 = gfind(b, 1);
    if (g0 == g1)
        diag(b, CLACK_SEV_ERROR, "supply_short", NULL, 0, "top",
             "VDD and GND are wired together");
    if (e->n_errors > 0 || b->oom)
        return !b->oom;

    /* Netlist node of each provisional root, and the best name for it. */
    uint32_t *node = malloc(((size_t)b->n_nodes + 1) * sizeof *node);
    int64_t *best = malloc(((size_t)b->n_nodes + 1) * sizeof *best);
    uint32_t *best_bit = malloc(((size_t)b->n_nodes + 1) * sizeof *best_bit);
    ClackNetlist *nl = clack_netlist_new();
    if (!node || !best || !best_bit || !nl) {
        free(node);
        free(best);
        free(best_bit);
        clack_netlist_free(nl);
        return false;
    }
    for (uint32_t i = 0; i < b->n_nodes; i++) {
        node[i] = CLACK_NONE;
        best[i] = -1;
    }
    for (uint32_t en = 0; en < e->n_entries; en++) {
        const Entry *x = &e->entries[en];
        if (x->kind != ENTRY_NODE)
            continue;
        for (uint32_t i = 0; i < x->width; i++) {
            uint32_t r = gfind(b, e->ids[x->first + i]);
            if (best[r] < 0 || better_name(x, &e->entries[best[r]])) {
                best[r] = en;
                best_bit[r] = i;
            }
        }
    }
    node[g0] = CLACK_GND;
    node[g1] = CLACK_VDD;
    char name[300];
    for (uint32_t i = 0; i < b->n_nodes; i++) {
        uint32_t r = gfind(b, i);
        if (node[r] != CLACK_NONE)
            continue;
        const char *nm = NULL;
        if (best[r] >= 0) {
            const Entry *x = &e->entries[best[r]];
            if (x->width > 1)
                snprintf(name, sizeof name, "%s[%u]", x->path, (unsigned)best_bit[r]);
            else
                snprintf(name, sizeof name, "%s", x->path);
            nm = name;
        }
        node[r] = clack_netlist_add_node(nl, nm);
    }
    for (uint32_t i = 0; i < b->n_nodes; i++)
        if (gfind(b, i) == i && b->len[i])
            clack_netlist_set_length(nl, node[i], b->len[i]);
#define N(id) node[gfind(b, (id))]

    for (uint32_t i = 0; i < b->n_elems; i++) {
        const PElem *x = &b->elems[i];
        switch (x->kind) {
        case PE_NMOS:
            clack_netlist_add_nmos(nl, N(x->c), N(x->a), N(x->b), (uint32_t)x->param);
            break;
        case PE_PMOS:
            clack_netlist_add_pmos(nl, N(x->c), N(x->a), N(x->b), (uint32_t)x->param);
            break;
        case PE_RESISTOR:
            clack_netlist_add_resistor(nl, N(x->a), N(x->b), x->param);
            break;
        case PE_DIODE:
            clack_netlist_add_diode(nl, N(x->a), N(x->b));
            break;
        case PE_TRIODE:
            clack_netlist_add_triode(nl, N(x->a), N(x->c), N(x->b));
            break;
        default:
            break;
        }
    }
    for (uint32_t i = 0; i < b->n_relays; i++) {
        const PRelay *r = &b->relays[i];
        uint32_t k = clack_netlist_add_relay(nl, N(r->c1), N(r->c2));
        for (uint32_t p = 0; p < r->poles; p++)
            clack_netlist_add_relay_pole(nl, k, N(r->com[p]), N(r->no[p]), N(r->nc[p]));
    }
    for (uint32_t i = 0; i < b->n_lamps; i++)
        clack_netlist_add_lamp(nl, N(b->lamps[i].a), N(b->lamps[i].b));
    e->switch_button = calloc((size_t)b->n_switches + 1, 1);
    if (!e->switch_button)
        b->oom = true;
    for (uint32_t i = 0; e->switch_button && i < b->n_switches; i++) {
        const PSwitch *sw = &b->switches[i];
        uint32_t k = clack_netlist_add_switch(nl);
        for (uint32_t p = 0; p < sw->poles; p++)
            clack_netlist_add_switch_pole(nl, k, N(sw->com[p]), N(sw->no[p]), N(sw->nc[p]));
        e->switch_button[i] = sw->button;
    }
    if (e->switch_button)
        e->n_switches = b->n_switches;

    /* The top chip's inputs can be driven from outside. */
    for (uint32_t i = 0; i < e->n_pins; i++) {
        if (top->pins[i].dir == CLACK_DIR_OUT)
            continue;
        for (uint32_t j = 0; j < top->pins[i].width; j++) {
            uint32_t n = N(e->ids[e->pin_first[i] + j]);
            if (n == CLACK_GND || n == CLACK_VDD)
                diag(b, CLACK_SEV_WARNING, "input_on_supply", top, top->pins[i].line, "top",
                     "input %s is wired to %s, so it can't be driven", top->pins[i].name,
                     n == CLACK_GND ? "GND" : "VDD");
            else
                clack_netlist_mark_input(nl, n);
        }
    }
    for (uint32_t i = 0; i < e->n_ids; i++)
        e->ids[i] = N(e->ids[i]);
#undef N
    free(node);
    free(best);
    free(best_bit);
    if (clack_netlist_error(nl)) {
        diag(b, CLACK_SEV_ERROR, "internal", NULL, 0, "top", "netlist: %s",
             clack_netlist_error(nl));
        clack_netlist_free(nl);
        return true;
    }
    e->nl = nl;
    return true;
}

ClackElab *clack_elaborate(const ClackDesign *design, const char *top_chip)
{
    ClackElab *e = calloc(1, sizeof *e);
    if (!e)
        return NULL;
    Builder b = {0};
    b.e = e;
    b.d = design;
    gnew(&b); /* GND */
    gnew(&b); /* VDD */

    const ClackChip *top = clack_design_find(design, top_chip);
    if (!top) {
        diag(&b, CLACK_SEV_ERROR, "unknown_chip", NULL, 0, "top", "there is no chip named %s",
             top_chip);
    } else {
        e->n_pins = top->n_pins;
        e->pins = calloc((size_t)top->n_pins + 1, sizeof *e->pins);
        e->pin_first = calloc((size_t)top->n_pins + 1, sizeof *e->pin_first);
        if (!e->pins || !e->pin_first)
            b.oom = true;
        for (uint32_t i = 0; !b.oom && i < top->n_pins; i++) {
            e->pins[i] = top->pins[i];
            e->pins[i].name = clack_strdup(top->pins[i].name);
            if (!e->pins[i].name)
                b.oom = true;
        }
        if (!b.oom)
            elab_chip(&b, top, "top", NULL);
        /* The top pins' entries were registered first, in pin order. */
        for (uint32_t i = 0; !b.oom && i < top->n_pins; i++)
            e->pin_first[i] = e->entries[i].first;
        if (!b.oom && !finish(&b, top))
            b.oom = true;
    }
    free(b.parent);
    free(b.len);
    free(b.elems);
    free(b.relays);
    free(b.lamps);
    free(b.switches);
    if (b.oom) {
        clack_elab_free(e);
        return NULL;
    }
    return e;
}

void clack_elab_free(ClackElab *e)
{
    if (!e)
        return;
    clack_netlist_free(e->nl);
    free(e->switch_button);
    free(e->diags);
    for (uint32_t i = 0; i < e->n_entries; i++)
        free(e->entries[i].path);
    free(e->entries);
    free(e->slots);
    free(e->ids);
    for (uint32_t i = 0; e->pins && i < e->n_pins; i++)
        free(e->pins[i].name);
    free(e->pins);
    free(e->pin_first);
    free(e);
}

const ClackNetlist *clack_elab_netlist(const ClackElab *e)
{
    return e->nl;
}

uint32_t clack_elab_diag_count(const ClackElab *e)
{
    return e->n_diags;
}

const ClackDiagnostic *clack_elab_diag(const ClackElab *e, uint32_t i)
{
    return i < e->n_diags ? &e->diags[i] : NULL;
}

uint32_t clack_elab_error_count(const ClackElab *e)
{
    return e->n_errors;
}

/*
 * Finds an entry, trying the spellings people use: with or without "top/",
 * and "part/pin" or "instance.pin" for "part.pin" or "instance/pin".
 */
static int64_t lookup_entry(const ClackElab *e, const char *path)
{
    char buf[512];
    for (int prefix = 0; prefix < 2; prefix++) {
        if (prefix && strncmp(path, "top/", 4) == 0)
            break;
        int n = snprintf(buf, sizeof buf, "%s%s", prefix ? "top/" : "", path);
        if (n < 0 || (size_t)n >= sizeof buf)
            return -1;
        int64_t i = find_entry(e, buf);
        if (i >= 0)
            return i;
        char *slash = strrchr(buf, '/'), *dot = strrchr(buf, '.');
        if (dot && (!slash || dot > slash)) {
            *dot = '/';
            if ((i = find_entry(e, buf)) >= 0)
                return i;
            *dot = '.';
        }
        if (slash && (!dot || slash > dot)) {
            *slash = '.';
            if ((i = find_entry(e, buf)) >= 0)
                return i;
        }
    }
    return -1;
}

uint32_t clack_elab_lookup(const ClackElab *e, const char *path, ClackNode *nodes, uint32_t max)
{
    int64_t i = e->nl ? lookup_entry(e, path) : -1;
    if (i < 0 || e->entries[i].kind != ENTRY_NODE)
        return 0;
    const Entry *x = &e->entries[i];
    for (uint32_t k = 0; nodes && k < x->width && k < max; k++)
        nodes[k] = e->ids[x->first + k];
    return x->width;
}

static uint32_t find_kind(const ClackElab *e, const char *path, uint8_t kind)
{
    int64_t i = e->nl ? lookup_entry(e, path) : -1;
    return i >= 0 && e->entries[i].kind == kind ? e->entries[i].first : CLACK_NONE;
}

uint32_t clack_elab_find_relay(const ClackElab *e, const char *path)
{
    return find_kind(e, path, ENTRY_RELAY);
}

uint32_t clack_elab_find_lamp(const ClackElab *e, const char *path)
{
    return find_kind(e, path, ENTRY_LAMP);
}

uint32_t clack_elab_find_switch(const ClackElab *e, const char *path, bool *button)
{
    uint32_t k = find_kind(e, path, ENTRY_SWITCH);
    if (button)
        *button = k != CLACK_NONE && k < e->n_switches && e->switch_button[k];
    return k;
}

bool clack_elab_switch_is_button(const ClackElab *e, uint32_t sw)
{
    return sw < e->n_switches && e->switch_button[sw];
}

uint32_t clack_elab_pin_count(const ClackElab *e)
{
    return e->n_pins;
}

const ClackPinDef *clack_elab_pin(const ClackElab *e, uint32_t i)
{
    return i < e->n_pins ? &e->pins[i] : NULL;
}

const ClackNode *clack_elab_pin_nodes(const ClackElab *e, uint32_t i)
{
    return i < e->n_pins && e->nl ? e->ids + e->pin_first[i] : NULL;
}

uint32_t clack_elab_entry_count(const ClackElab *e)
{
    return e->n_entries;
}

const char *clack_elab_entry(const ClackElab *e, uint32_t i, uint32_t *width, int *kind)
{
    if (i >= e->n_entries)
        return NULL;
    if (width)
        *width = e->entries[i].width;
    if (kind)
        *kind = e->entries[i].kind;
    return e->entries[i].path;
}
