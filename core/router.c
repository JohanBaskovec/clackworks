#include "router.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CELLS 250000 /* search area limit: 500 x 500 grid cells */
#define MARGIN 4         /* free cells around everything, for detours */
#define BEND_COST 4      /* a bend costs as much as this many steps */

enum { F_BLOCKED = 1, F_H = 2, F_V = 4 }; /* cell flags; H/V: a wire runs through */

bool clack_endpoint_position(const ClackDesign *d, const ClackChip *c, const char *endpoint,
                             ClackPoint *pos, uint32_t *width)
{
    const char *dot = strchr(endpoint, '.');
    if (!dot) {
        const ClackPinDef *p = clack_chip_find_pin(c, endpoint);
        if (!p || !p->placed)
            return false;
        *pos = p->at;
        *width = p->width;
        return true;
    }
    char part_name[CLACK_NAME_MAX];
    size_t n = (size_t)(dot - endpoint);
    if (n >= sizeof part_name)
        return false;
    memcpy(part_name, endpoint, n);
    part_name[n] = '\0';
    const ClackPart *part = clack_chip_find_part(c, part_name);
    if (!part || !part->placed)
        return false;
    const ClackChip *def = part->kind == CLACK_PART_CHIP ? clack_design_find(d, part->chip) : NULL;
    uint32_t np = clack_part_pins(part, def, NULL, 0);
    ClackPartPin *pins = calloc((size_t)np + 1, sizeof *pins);
    if (!pins)
        return false;
    clack_part_pins(part, def, pins, np);
    bool found = false;
    for (uint32_t i = 0; i < np && !found; i++)
        if (strcmp(pins[i].name, dot + 1) == 0) {
            *pos = clack_part_pin_position(part, pins[i].offset, clack_form_pitch(c->form));
            *width = pins[i].width;
            found = true;
        }
    free(pins);
    return found;
}

typedef struct {
    int64_t x0, y0; /* grid coordinates of cell 0 */
    int64_t w, h;
    uint8_t *flags;
} Grid;

static bool in_grid(const Grid *g, int64_t x, int64_t y)
{
    return x >= g->x0 && y >= g->y0 && x < g->x0 + g->w && y < g->y0 + g->h;
}

static uint8_t *cell(Grid *g, int64_t x, int64_t y)
{
    return &g->flags[(y - g->y0) * g->w + (x - g->x0)];
}

/* Grid coordinates of a point, if it is on the grid. */
static bool to_grid(ClackPoint p, int64_t pitch, int64_t *x, int64_t *y)
{
    if (p.x % pitch || p.y % pitch)
        return false;
    *x = p.x / pitch;
    *y = p.y / pitch;
    return true;
}

typedef struct {
    int64_t minx, miny, maxx, maxy;
} Box;

static void box_add(Box *b, int64_t x, int64_t y)
{
    b->minx = x < b->minx ? x : b->minx;
    b->miny = y < b->miny ? y : b->miny;
    b->maxx = x > b->maxx ? x : b->maxx;
    b->maxy = y > b->maxy ? y : b->maxy;
}

/* A part's footprint in grid coordinates (floored/ceiled if off-grid). */
static Box part_box(const ClackDesign *d, const ClackPart *p, int64_t pitch)
{
    const ClackChip *def = p->kind == CLACK_PART_CHIP ? clack_design_find(d, p->chip) : NULL;
    ClackPoint size = clack_part_size(p, def);
    ClackPoint a = clack_part_pin_position(p, (ClackPoint){0, 0}, pitch);
    ClackPoint b = clack_part_pin_position(p, size, pitch);
    Box box = {INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN};
    ClackPoint corners[2] = {a, b};
    for (int i = 0; i < 2; i++) {
        int64_t fx = corners[i].x / pitch - (corners[i].x % pitch < 0);
        int64_t fy = corners[i].y / pitch - (corners[i].y % pitch < 0);
        box_add(&box, fx, fy);
        box_add(&box, fx + (corners[i].x % pitch != 0), fy + (corners[i].y % pitch != 0));
    }
    return box;
}

typedef struct {
    uint32_t f; /* cost so far + estimate */
    uint32_t state;
} Item;

typedef struct {
    Item *items;
    uint32_t n, cap;
} Heap;

static bool item_less(Item a, Item b)
{
    return a.f != b.f ? a.f < b.f : a.state < b.state; /* deterministic ties */
}

static bool heap_push(Heap *h, Item it)
{
    if (h->n == h->cap) {
        uint32_t nc = h->cap ? h->cap * 2 : 1024;
        Item *p = realloc(h->items, nc * sizeof *p);
        if (!p)
            return false;
        h->items = p;
        h->cap = nc;
    }
    uint32_t i = h->n++;
    while (i > 0 && item_less(it, h->items[(i - 1) / 2])) {
        h->items[i] = h->items[(i - 1) / 2];
        i = (i - 1) / 2;
    }
    h->items[i] = it;
    return true;
}

static Item heap_pop(Heap *h)
{
    Item top = h->items[0], last = h->items[--h->n];
    uint32_t i = 0;
    for (;;) {
        uint32_t c = 2 * i + 1;
        if (c >= h->n)
            break;
        if (c + 1 < h->n && item_less(h->items[c + 1], h->items[c]))
            c++;
        if (!item_less(h->items[c], last))
            break;
        h->items[i] = h->items[c];
        i = c;
    }
    if (h->n)
        h->items[i] = last;
    return top;
}

static const int dx[4] = {1, 0, -1, 0}, dy[4] = {0, 1, 0, -1};

static void mark_wires(Grid *g, const ClackChip *c, int64_t pitch)
{
    for (uint32_t i = 0; i < c->n_wires; i++) {
        const ClackWire *w = &c->wires[i];
        for (uint32_t k = 0; k + 1 < w->n_pts; k++) {
            int64_t x1, y1, x2, y2;
            if (!to_grid(w->pts[k], pitch, &x1, &y1) || !to_grid(w->pts[k + 1], pitch, &x2, &y2))
                continue;
            if (y1 == y2 || x1 == x2) {
                int64_t sx = x1 < x2 ? 1 : x1 > x2 ? -1 : 0, sy = y1 < y2 ? 1 : y1 > y2 ? -1 : 0;
                uint8_t f = y1 == y2 ? F_H : F_V;
                for (int64_t x = x1, y = y1;; x += sx, y += sy) {
                    if (in_grid(g, x, y))
                        *cell(g, x, y) |= f;
                    if (x == x2 && y == y2)
                        break;
                }
            } else { /* diagonal: keep off it entirely */
                int64_t lx = x1 < x2 ? x1 : x2, hx = x1 < x2 ? x2 : x1;
                int64_t ly = y1 < y2 ? y1 : y2, hy = y1 < y2 ? y2 : y1;
                for (int64_t y = ly; y <= hy; y++)
                    for (int64_t x = lx; x <= hx; x++)
                        if (in_grid(g, x, y))
                            *cell(g, x, y) |= F_BLOCKED;
            }
        }
        for (int end = 0; end < 2; end++) {
            int64_t x, y;
            if (to_grid(w->pts[end ? w->n_pts - 1 : 0], pitch, &x, &y) && in_grid(g, x, y))
                *cell(g, x, y) |= F_BLOCKED;
        }
    }
}

bool clack_route(const ClackDesign *d, const ClackChip *c, ClackPoint a, ClackPoint b,
                 ClackPoint **pts, uint32_t *n_pts, char *why, size_t why_size)
{
    int64_t pitch = clack_form_pitch(c->form);
    int64_t ax, ay, bx, by;
    *pts = NULL;
    *n_pts = 0;
    if (!to_grid(a, pitch, &ax, &ay) || !to_grid(b, pitch, &bx, &by)) {
        snprintf(why, why_size, "both ends must be on the chip's grid");
        return false;
    }
    if (ax == bx && ay == by) {
        snprintf(why, why_size, "the two ends are at the same place");
        return false;
    }

    /* The search area: everything in the chip, plus a margin. */
    Box box = {INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN};
    box_add(&box, ax, ay);
    box_add(&box, bx, by);
    for (uint32_t i = 0; i < c->n_parts; i++)
        if (c->parts[i].placed) {
            Box pb = part_box(d, &c->parts[i], pitch);
            box_add(&box, pb.minx, pb.miny);
            box_add(&box, pb.maxx, pb.maxy);
        }
    for (uint32_t i = 0; i < c->n_wires; i++)
        for (uint32_t k = 0; k < c->wires[i].n_pts; k++) {
            int64_t x, y;
            if (to_grid(c->wires[i].pts[k], pitch, &x, &y))
                box_add(&box, x, y);
        }
    Grid g = {box.minx - MARGIN, box.miny - MARGIN, box.maxx - box.minx + 1 + 2 * MARGIN,
              box.maxy - box.miny + 1 + 2 * MARGIN, NULL};
    if (g.w <= 0 || g.h <= 0 || g.w > MAX_CELLS / g.h) {
        snprintf(why, why_size, "the chip is too big to auto-route (more than %d grid cells)",
                 MAX_CELLS);
        return false;
    }
    uint32_t n_cells = (uint32_t)(g.w * g.h), n_states = n_cells * 4;
    g.flags = calloc(n_cells, 1);
    uint32_t *dist = malloc(n_states * sizeof *dist);
    uint32_t *from = malloc(n_states * sizeof *from);
    Heap heap = {0};
    bool ok = false;
    if (!g.flags || !dist || !from) {
        snprintf(why, why_size, "out of memory");
        goto done;
    }

    /* Obstacles: part bodies, the chip's own pins, existing wires. */
    for (uint32_t i = 0; i < c->n_parts; i++) {
        if (!c->parts[i].placed)
            continue;
        Box pb = part_box(d, &c->parts[i], pitch);
        for (int64_t y = pb.miny; y <= pb.maxy; y++)
            for (int64_t x = pb.minx; x <= pb.maxx; x++)
                if (in_grid(&g, x, y))
                    *cell(&g, x, y) |= F_BLOCKED;
    }
    for (uint32_t i = 0; i < c->n_pins; i++) {
        int64_t x, y;
        if (c->pins[i].placed && to_grid(c->pins[i].at, pitch, &x, &y) && in_grid(&g, x, y))
            *cell(&g, x, y) |= F_BLOCKED;
    }
    mark_wires(&g, c, pitch);
    *cell(&g, ax, ay) = 0;
    *cell(&g, bx, by) = 0;

    for (uint32_t i = 0; i < n_states; i++)
        dist[i] = UINT32_MAX;
    uint32_t start = (uint32_t)((ay - g.y0) * g.w + (ax - g.x0));
    uint32_t goal = (uint32_t)((by - g.y0) * g.w + (bx - g.x0));
    uint64_t hx = (uint64_t)(ax > bx ? ax - bx : bx - ax), hy = (uint64_t)(ay > by ? ay - by : by - ay);
    for (uint32_t dir = 0; dir < 4; dir++) {
        dist[start * 4 + dir] = 0;
        from[start * 4 + dir] = UINT32_MAX;
        if (!heap_push(&heap, (Item){(uint32_t)(hx + hy), start * 4 + dir})) {
            snprintf(why, why_size, "out of memory");
            goto done;
        }
    }

    uint32_t found = UINT32_MAX;
    while (heap.n > 0) {
        Item it = heap_pop(&heap);
        uint32_t s = it.state, cu = s / 4, dir = s % 4;
        int64_t x = g.x0 + cu % (uint32_t)g.w, y = g.y0 + cu / (uint32_t)g.w;
        uint32_t gcost = dist[s];
        uint64_t est = (uint64_t)(x > bx ? x - bx : bx - x) + (uint64_t)(y > by ? y - by : by - y);
        if (it.f != gcost + est)
            continue; /* stale */
        if (cu == goal) {
            found = s;
            break;
        }
        uint8_t here = g.flags[cu];
        for (uint32_t nd = 0; nd < 4; nd++) {
            bool bend = nd != dir;
            if (bend && cu != start && (here & (F_H | F_V)))
                continue; /* never turn on another wire */
            if (nd == (dir + 2) % 4 && cu != start)
                continue; /* no U-turns */
            int64_t nx = x + dx[nd], ny = y + dy[nd];
            if (!in_grid(&g, nx, ny))
                continue;
            uint32_t nc = (uint32_t)((ny - g.y0) * g.w + (nx - g.x0));
            uint8_t f = g.flags[nc];
            if (f & F_BLOCKED)
                continue;
            if ((nd % 2 == 0 && (f & F_H)) || (nd % 2 == 1 && (f & F_V)))
                continue; /* would run along an existing wire */
            if (nc == goal && (f & (F_H | F_V)))
                continue;
            uint32_t ng = gcost + 1 + (bend && cu != start ? BEND_COST : 0);
            uint32_t ns = nc * 4 + nd;
            if (ng < dist[ns]) {
                dist[ns] = ng;
                from[ns] = s;
                uint64_t e2 = (uint64_t)(nx > bx ? nx - bx : bx - nx) +
                              (uint64_t)(ny > by ? ny - by : by - ny);
                if (!heap_push(&heap, (Item){ng + (uint32_t)e2, ns})) {
                    snprintf(why, why_size, "out of memory");
                    goto done;
                }
            }
        }
    }
    if (found == UINT32_MAX) {
        snprintf(why, why_size, "no free path between the two points");
        goto done;
    }

    /* Walk back from b to a, then keep only the ends and the corners. */
    uint32_t steps = 0;
    for (uint32_t st = found; st != UINT32_MAX; st = from[st])
        steps++;
    ClackPoint *path = malloc((size_t)steps * sizeof *path);
    if (!path) {
        snprintf(why, why_size, "out of memory");
        goto done;
    }
    uint32_t m = 0;
    for (uint32_t st = found; st != UINT32_MAX; st = from[st]) {
        uint32_t cu = st / 4;
        path[steps - 1 - m++] = (ClackPoint){(g.x0 + cu % (uint32_t)g.w) * pitch,
                                             (g.y0 + cu / (uint32_t)g.w) * pitch};
    }
    uint32_t n = 1;
    for (uint32_t i = 1; i + 1 < steps; i++) {
        bool straight = (path[i - 1].x == path[i].x && path[i].x == path[i + 1].x) ||
                        (path[i - 1].y == path[i].y && path[i].y == path[i + 1].y);
        if (!straight)
            path[n++] = path[i];
    }
    path[n++] = path[steps - 1];
    *pts = path;
    *n_pts = n;
    ok = true;

done:
    free(g.flags);
    free(dist);
    free(from);
    free(heap.items);
    return ok;
}
