#include "model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *clack_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}

bool clack_is_name(const char *s)
{
    if (!s || strlen(s) >= CLACK_NAME_MAX || !((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || *s == '_'))
        return false;
    for (s++; *s; s++)
        if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') ||
              *s == '_'))
            return false;
    return true;
}

/* ------------------------------------------------------------------------ */
/* Part kinds                                                                */

static const struct {
    const char *name;
    uint32_t era;
} kinds[CLACK_PART_KIND_COUNT] = {
    [CLACK_PART_CHIP] = {"chip", 1},        [CLACK_PART_VDD] = {"VDD", 1},
    [CLACK_PART_GND] = {"GND", 1},          [CLACK_PART_RESISTOR] = {"RESISTOR", 1},
    [CLACK_PART_PULLUP] = {"PULLUP", 1},    [CLACK_PART_PULLDOWN] = {"PULLDOWN", 1},
    [CLACK_PART_RELAY] = {"RELAY", 1},      [CLACK_PART_LAMP] = {"LAMP", 1},
    [CLACK_PART_DIODE] = {"DIODE", 2},      [CLACK_PART_TRIODE] = {"TRIODE", 2},
    [CLACK_PART_NMOS] = {"NMOS", 3},        [CLACK_PART_PMOS] = {"PMOS", 5},
    [CLACK_PART_SPLIT] = {"SPLIT", 1},      [CLACK_PART_PROBE] = {"PROBE", 1},
    [CLACK_PART_SWITCH] = {"SWITCH", 1},    [CLACK_PART_BUTTON] = {"BUTTON", 1},
};

const char *clack_part_kind_name(ClackPartKind kind)
{
    return kind < CLACK_PART_KIND_COUNT ? kinds[kind].name : "?";
}

uint32_t clack_part_kind_era(ClackPartKind kind)
{
    return kind < CLACK_PART_KIND_COUNT ? kinds[kind].era : 0;
}

ClackPartKind clack_part_kind_from_name(const char *name)
{
    for (int k = CLACK_PART_VDD; k < CLACK_PART_KIND_COUNT; k++)
        if (strcmp(kinds[k].name, name) == 0)
            return (ClackPartKind)k;
    return CLACK_PART_KIND_COUNT;
}

int64_t clack_form_pitch(ClackForm form)
{
    switch (form) {
    case CLACK_FORM_PANEL:
    case CLACK_FORM_CHASSIS:
        return 5000000;
    case CLACK_FORM_DIE:
        return 1000;
    case CLACK_FORM_BOARD:
    default:
        return 2540000;
    }
}

const char *clack_form_name(ClackForm form)
{
    static const char *const names[] = {"panel", "chassis", "board", "die"};
    return form <= CLACK_FORM_DIE ? names[form] : "?";
}

/* ------------------------------------------------------------------------ */
/* Footprints                                                                */
/*
 * Footprints are laid out in grid steps with the part's origin at (0, 0) and
 * the pins on the edges. They are placeholders: the era data files will give
 * parts their real physical sizes (design.md §4.4).
 */

typedef struct {
    ClackPartPin *pins;
    uint32_t max, n;
} PinList;

static void add_pin(PinList *l, const char *name, uint32_t width, ClackPinDir dir, int64_t x,
                    int64_t y)
{
    if (l->pins && l->n < l->max) {
        ClackPartPin *p = &l->pins[l->n];
        snprintf(p->name, sizeof p->name, "%s", name);
        p->width = width;
        p->dir = dir;
        p->offset = (ClackPoint){x, y};
    }
    l->n++;
}

/* Pin layout of a chip instance: each side's pins in declaration order, two
 * steps apart. */
static void chip_layout(const ClackChip *def, int64_t *w, int64_t *h)
{
    uint32_t count[4] = {0, 0, 0, 0};
    for (uint32_t i = 0; def && i < def->n_pins; i++)
        count[def->pins[i].side]++;
    uint32_t lr = count[CLACK_SIDE_LEFT] > count[CLACK_SIDE_RIGHT] ? count[CLACK_SIDE_LEFT]
                                                                   : count[CLACK_SIDE_RIGHT];
    uint32_t tb = count[CLACK_SIDE_TOP] > count[CLACK_SIDE_BOTTOM] ? count[CLACK_SIDE_TOP]
                                                                   : count[CLACK_SIDE_BOTTOM];
    *h = 2 * (int64_t)(lr > 1 ? lr : 1);
    *w = 2 * (int64_t)(tb > 2 ? tb : 2);
}

uint32_t clack_part_pins(const ClackPart *part, const ClackChip *def, ClackPartPin *pins,
                         uint32_t max)
{
    PinList l = {pins, max, 0};
    char name[CLACK_NAME_MAX];
    switch (part->kind) {
    case CLACK_PART_VDD:
    case CLACK_PART_GND:
    case CLACK_PART_PULLUP:
    case CLACK_PART_PULLDOWN:
    case CLACK_PART_PROBE:
        add_pin(&l, "P", 1, CLACK_DIR_INOUT, 0, 0);
        break;
    case CLACK_PART_RESISTOR:
        add_pin(&l, "A", 1, CLACK_DIR_INOUT, 0, 0);
        add_pin(&l, "B", 1, CLACK_DIR_INOUT, 4, 0);
        break;
    case CLACK_PART_LAMP:
        add_pin(&l, "A", 1, CLACK_DIR_INOUT, 0, 0);
        add_pin(&l, "B", 1, CLACK_DIR_INOUT, 2, 0);
        break;
    case CLACK_PART_DIODE:
        add_pin(&l, "A", 1, CLACK_DIR_INOUT, 0, 0);
        add_pin(&l, "K", 1, CLACK_DIR_INOUT, 2, 0);
        break;
    case CLACK_PART_TRIODE:
        add_pin(&l, "P", 1, CLACK_DIR_INOUT, 2, 0);
        add_pin(&l, "G", 1, CLACK_DIR_IN, 0, 1);
        add_pin(&l, "K", 1, CLACK_DIR_INOUT, 2, 2);
        break;
    case CLACK_PART_NMOS:
    case CLACK_PART_PMOS:
        add_pin(&l, "G", 1, CLACK_DIR_IN, 0, 1);
        add_pin(&l, "A", 1, CLACK_DIR_INOUT, 2, 0);
        add_pin(&l, "B", 1, CLACK_DIR_INOUT, 2, 2);
        break;
    case CLACK_PART_RELAY:
        add_pin(&l, "C1", 1, CLACK_DIR_INOUT, 0, 0);
        add_pin(&l, "C2", 1, CLACK_DIR_INOUT, 0, 2);
        for (uint32_t i = 0; i < part->poles; i++) {
            int64_t y = 3 * (int64_t)i;
            snprintf(name, sizeof name, "COM%u", (unsigned)(i + 1));
            add_pin(&l, name, 1, CLACK_DIR_INOUT, 6, y);
            snprintf(name, sizeof name, "NO%u", (unsigned)(i + 1));
            add_pin(&l, name, 1, CLACK_DIR_INOUT, 6, y + 1);
            snprintf(name, sizeof name, "NC%u", (unsigned)(i + 1));
            add_pin(&l, name, 1, CLACK_DIR_INOUT, 6, y + 2);
        }
        break;
    case CLACK_PART_SWITCH:
    case CLACK_PART_BUTTON:
        for (uint32_t i = 0; i < part->poles; i++) {
            int64_t y = 3 * (int64_t)i;
            snprintf(name, sizeof name, "COM%u", (unsigned)(i + 1));
            add_pin(&l, name, 1, CLACK_DIR_INOUT, 0, y + 1);
            snprintf(name, sizeof name, "NO%u", (unsigned)(i + 1));
            add_pin(&l, name, 1, CLACK_DIR_INOUT, 2, y);
            snprintf(name, sizeof name, "NC%u", (unsigned)(i + 1));
            add_pin(&l, name, 1, CLACK_DIR_INOUT, 2, y + 2);
        }
        break;
    case CLACK_PART_SPLIT:
        add_pin(&l, "BUS", part->width, CLACK_DIR_INOUT, 0, 0);
        if (part->n_split) {
            for (uint32_t i = 0; i < part->n_split; i++) {
                snprintf(name, sizeof name, "B%u", (unsigned)i);
                add_pin(&l, name, part->split[i], CLACK_DIR_INOUT, 1, (int64_t)i);
            }
        } else {
            for (uint32_t i = 0; i < part->width; i++) {
                snprintf(name, sizeof name, "B%u", (unsigned)i);
                add_pin(&l, name, 1, CLACK_DIR_INOUT, 1, (int64_t)i);
            }
        }
        break;
    case CLACK_PART_CHIP: {
        if (!def)
            break;
        int64_t w, h;
        chip_layout(def, &w, &h);
        uint32_t index[4] = {0, 0, 0, 0};
        for (uint32_t i = 0; i < def->n_pins; i++) {
            const ClackPinDef *p = &def->pins[i];
            int64_t k = 1 + 2 * (int64_t)index[p->side]++;
            int64_t x = p->side == CLACK_SIDE_LEFT ? 0 : p->side == CLACK_SIDE_RIGHT ? w : k;
            int64_t y = p->side == CLACK_SIDE_TOP ? 0 : p->side == CLACK_SIDE_BOTTOM ? h : k;
            add_pin(&l, p->name, p->width, p->dir, x, y);
        }
        break;
    }
    default:
        break;
    }
    return l.n;
}

ClackPoint clack_part_size(const ClackPart *part, const ClackChip *def)
{
    switch (part->kind) {
    case CLACK_PART_RESISTOR:
        return (ClackPoint){4, 0};
    case CLACK_PART_LAMP:
    case CLACK_PART_DIODE:
        return (ClackPoint){2, 0};
    case CLACK_PART_TRIODE:
    case CLACK_PART_NMOS:
    case CLACK_PART_PMOS:
        return (ClackPoint){2, 2};
    case CLACK_PART_RELAY:
        return (ClackPoint){6, part->poles ? 3 * (int64_t)part->poles - 1 : 2};
    case CLACK_PART_SWITCH:
    case CLACK_PART_BUTTON:
        return (ClackPoint){2, part->poles ? 3 * (int64_t)part->poles - 1 : 2};
    case CLACK_PART_SPLIT: {
        uint32_t n = part->n_split ? part->n_split : part->width;
        return (ClackPoint){1, n > 1 ? (int64_t)n - 1 : 0};
    }
    case CLACK_PART_CHIP: {
        int64_t w, h;
        chip_layout(def, &w, &h);
        return (ClackPoint){w, h};
    }
    default:
        return (ClackPoint){0, 0};
    }
}

ClackPoint clack_part_pin_position(const ClackPart *part, ClackPoint offset, int64_t pitch)
{
    int64_t x = part->mirror ? -offset.x : offset.x, y = offset.y;
    for (uint8_t r = 0; r < (part->rot & 3); r++) { /* clockwise, y pointing down */
        int64_t t = x;
        x = -y;
        y = t;
    }
    return (ClackPoint){part->at.x + x * pitch, part->at.y + y * pitch};
}

/* ------------------------------------------------------------------------ */
/* Chips                                                                     */

ClackChip *clack_chip_new(const char *name)
{
    ClackChip *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->name = clack_strdup(name);
    if (!c->name) {
        free(c);
        return NULL;
    }
    c->form = CLACK_FORM_BOARD;
    return c;
}

static void free_part(ClackPart *p)
{
    free(p->chip);
    free(p->name);
    free(p->split);
}

static void free_net(ClackNet *n)
{
    free(n->name);
    for (uint32_t i = 0; i < n->n_eps; i++) {
        free(n->eps[i].part);
        free(n->eps[i].pin);
    }
    free(n->eps);
}

void clack_chip_free(ClackChip *c)
{
    if (!c)
        return;
    free(c->name);
    for (uint32_t i = 0; i < c->n_pins; i++)
        free(c->pins[i].name);
    free(c->pins);
    for (uint32_t i = 0; i < c->n_parts; i++)
        free_part(&c->parts[i]);
    free(c->parts);
    for (uint32_t i = 0; i < c->n_wires; i++)
        free(c->wires[i].pts);
    free(c->wires);
    for (uint32_t i = 0; i < c->n_nets; i++)
        free_net(&c->nets[i]);
    free(c->nets);
    free(c);
}

static void *add_item(void **items, uint32_t *n, uint32_t *cap, size_t size)
{
    if (*n == *cap) {
        uint32_t nc = *cap ? *cap * 2 : 8;
        void *p = realloc(*items, (size_t)nc * size);
        if (!p)
            return NULL;
        *items = p;
        *cap = nc;
    }
    void *item = (char *)*items + (size_t)(*n)++ * size;
    memset(item, 0, size);
    return item;
}

ClackPinDef *clack_chip_add_pin(ClackChip *c)
{
    return add_item((void **)&c->pins, &c->n_pins, &c->cap_pins, sizeof *c->pins);
}

ClackPart *clack_chip_add_part(ClackChip *c)
{
    ClackPart *p = add_item((void **)&c->parts, &c->n_parts, &c->cap_parts, sizeof *c->parts);
    if (p) {
        p->w = 1;
        p->poles = 1;
        p->width = 1;
    }
    return p;
}

ClackWire *clack_chip_add_wire(ClackChip *c)
{
    ClackWire *w = add_item((void **)&c->wires, &c->n_wires, &c->cap_wires, sizeof *c->wires);
    if (w)
        w->width = 1;
    return w;
}

ClackNet *clack_chip_add_net(ClackChip *c)
{
    return add_item((void **)&c->nets, &c->n_nets, &c->cap_nets, sizeof *c->nets);
}

const ClackPinDef *clack_chip_find_pin(const ClackChip *c, const char *name)
{
    for (uint32_t i = 0; i < c->n_pins; i++)
        if (strcmp(c->pins[i].name, name) == 0)
            return &c->pins[i];
    return NULL;
}

const ClackPart *clack_chip_find_part(const ClackChip *c, const char *name)
{
    for (uint32_t i = 0; i < c->n_parts; i++)
        if (strcmp(c->parts[i].name, name) == 0)
            return &c->parts[i];
    return NULL;
}

static char *dup_or_null(const char *s, bool *ok)
{
    if (!s)
        return NULL;
    char *d = clack_strdup(s);
    if (!d)
        *ok = false;
    return d;
}

ClackChip *clack_chip_clone(const ClackChip *src)
{
    ClackChip *c = clack_chip_new(src->name);
    if (!c)
        return NULL;
    bool ok = true;
    c->form = src->form;
    c->integrated = src->integrated;
    for (uint32_t i = 0; ok && i < src->n_pins; i++) {
        ClackPinDef *p = clack_chip_add_pin(c);
        if (!p) {
            ok = false;
            break;
        }
        *p = src->pins[i];
        p->name = dup_or_null(src->pins[i].name, &ok);
    }
    for (uint32_t i = 0; ok && i < src->n_parts; i++) {
        ClackPart *p = clack_chip_add_part(c);
        if (!p) {
            ok = false;
            break;
        }
        *p = src->parts[i];
        p->chip = dup_or_null(src->parts[i].chip, &ok);
        p->name = dup_or_null(src->parts[i].name, &ok);
        p->split = NULL;
        if (src->parts[i].n_split) {
            p->split = malloc(src->parts[i].n_split * sizeof *p->split);
            if (p->split)
                memcpy(p->split, src->parts[i].split, src->parts[i].n_split * sizeof *p->split);
            else
                ok = false;
        }
    }
    for (uint32_t i = 0; ok && i < src->n_wires; i++) {
        ClackWire *w = clack_chip_add_wire(c);
        if (!w) {
            ok = false;
            break;
        }
        *w = src->wires[i];
        w->pts = malloc(((size_t)w->n_pts + 1) * sizeof *w->pts);
        if (w->pts)
            memcpy(w->pts, src->wires[i].pts, w->n_pts * sizeof *w->pts);
        else
            ok = false;
    }
    for (uint32_t i = 0; ok && i < src->n_nets; i++) {
        ClackNet *n = clack_chip_add_net(c);
        if (!n) {
            ok = false;
            break;
        }
        *n = src->nets[i];
        n->name = dup_or_null(src->nets[i].name, &ok);
        n->eps = calloc((size_t)n->n_eps + 1, sizeof *n->eps);
        if (!n->eps) {
            n->n_eps = 0;
            ok = false;
            break;
        }
        for (uint32_t j = 0; j < n->n_eps; j++) {
            n->eps[j].part = dup_or_null(src->nets[i].eps[j].part, &ok);
            n->eps[j].pin = dup_or_null(src->nets[i].eps[j].pin, &ok);
        }
    }
    if (!ok) {
        clack_chip_free(c);
        return NULL;
    }
    return c;
}

static int cmp_part(const void *a, const void *b)
{
    return strcmp(((const ClackPart *)a)->name, ((const ClackPart *)b)->name);
}

static int cmp_net(const void *a, const void *b)
{
    return strcmp(((const ClackNet *)a)->name, ((const ClackNet *)b)->name);
}

static int cmp_ep(const void *a, const void *b)
{
    const ClackEndpoint *x = a, *y = b;
    /* The chip's own pins first, then part pins by part and pin name. */
    if (!x->part != !y->part)
        return x->part ? 1 : -1;
    int c = x->part ? strcmp(x->part, y->part) : 0;
    return c ? c : strcmp(x->pin, y->pin);
}

static int cmp_point(ClackPoint a, ClackPoint b)
{
    if (a.x != b.x)
        return a.x < b.x ? -1 : 1;
    if (a.y != b.y)
        return a.y < b.y ? -1 : 1;
    return 0;
}

static int cmp_wire(const void *a, const void *b)
{
    const ClackWire *x = a, *y = b;
    uint32_t n = x->n_pts < y->n_pts ? x->n_pts : y->n_pts;
    for (uint32_t i = 0; i < n; i++) {
        int c = cmp_point(x->pts[i], y->pts[i]);
        if (c)
            return c;
    }
    if (x->n_pts != y->n_pts)
        return x->n_pts < y->n_pts ? -1 : 1;
    return x->width < y->width ? -1 : x->width > y->width;
}

void clack_chip_sort(ClackChip *c)
{
    if (c->n_parts > 1)
        qsort(c->parts, c->n_parts, sizeof *c->parts, cmp_part);
    if (c->n_wires > 1)
        qsort(c->wires, c->n_wires, sizeof *c->wires, cmp_wire);
    if (c->n_nets > 1)
        qsort(c->nets, c->n_nets, sizeof *c->nets, cmp_net);
    for (uint32_t i = 0; i < c->n_nets; i++)
        if (c->nets[i].n_eps > 1)
            qsort(c->nets[i].eps, c->nets[i].n_eps, sizeof *c->nets[i].eps, cmp_ep);
}

/* ------------------------------------------------------------------------ */
/* Designs                                                                   */

ClackDesign *clack_design_new(void)
{
    return calloc(1, sizeof(ClackDesign));
}

void clack_design_free(ClackDesign *d)
{
    if (!d)
        return;
    for (uint32_t i = 0; i < d->n_chips; i++)
        clack_chip_free(d->chips[i]);
    free(d->chips);
    free(d);
}

static int64_t find_index(const ClackDesign *d, const char *name)
{
    for (uint32_t i = 0; i < d->n_chips; i++)
        if (strcmp(d->chips[i]->name, name) == 0)
            return i;
    return -1;
}

ClackChip *clack_design_find(const ClackDesign *d, const char *name)
{
    int64_t i = find_index(d, name);
    return i < 0 ? NULL : d->chips[i];
}

static int cmp_chip(const void *a, const void *b)
{
    return strcmp((*(ClackChip *const *)a)->name, (*(ClackChip *const *)b)->name);
}

bool clack_design_put(ClackDesign *d, ClackChip *chip)
{
    int64_t i = find_index(d, chip->name);
    if (i >= 0) {
        clack_chip_free(d->chips[i]);
        d->chips[i] = chip;
        return true;
    }
    if (d->n_chips == d->cap_chips) {
        uint32_t nc = d->cap_chips ? d->cap_chips * 2 : 8;
        ClackChip **p = realloc(d->chips, nc * sizeof *p);
        if (!p) {
            clack_chip_free(chip);
            return false;
        }
        d->chips = p;
        d->cap_chips = nc;
    }
    d->chips[d->n_chips++] = chip;
    qsort(d->chips, d->n_chips, sizeof *d->chips, cmp_chip); /* listings by name */
    return true;
}

bool clack_design_remove(ClackDesign *d, const char *name)
{
    int64_t i = find_index(d, name);
    if (i < 0)
        return false;
    clack_chip_free(d->chips[i]);
    memmove(&d->chips[i], &d->chips[i + 1], (d->n_chips - (uint32_t)i - 1) * sizeof *d->chips);
    d->n_chips--;
    return true;
}

bool clack_design_rename(ClackDesign *d, const char *from, const char *to)
{
    ClackChip *c = clack_design_find(d, from);
    if (!c || clack_design_find(d, to))
        return false;
    /* Allocate everything first, so a failure changes nothing. */
    uint32_t refs = 0;
    for (uint32_t i = 0; i < d->n_chips; i++)
        for (uint32_t j = 0; j < d->chips[i]->n_parts; j++) {
            const ClackPart *p = &d->chips[i]->parts[j];
            refs += p->kind == CLACK_PART_CHIP && strcmp(p->chip, from) == 0;
        }
    char **names = calloc((size_t)refs + 1, sizeof *names);
    bool ok = names != NULL;
    for (uint32_t k = 0; ok && k <= refs; k++)
        ok = (names[k] = clack_strdup(to)) != NULL;
    if (!ok) {
        for (uint32_t k = 0; names && k <= refs; k++)
            free(names[k]);
        free(names);
        return false;
    }
    uint32_t k = 0;
    for (uint32_t i = 0; i < d->n_chips; i++)
        for (uint32_t j = 0; j < d->chips[i]->n_parts; j++) {
            ClackPart *p = &d->chips[i]->parts[j];
            if (p->kind == CLACK_PART_CHIP && strcmp(p->chip, from) == 0) {
                free(p->chip);
                p->chip = names[k++];
            }
        }
    free(c->name);
    c->name = names[k];
    free(names);
    qsort(d->chips, d->n_chips, sizeof *d->chips, cmp_chip);
    return true;
}
