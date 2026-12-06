/* edit.part.*, edit.wire.*: editing a chip's layout piece by piece, as the
 * drawing board does (design.md §11). Coordinates are grid steps, as in
 * chip files. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cmd_util.h"
#include "commands_internal.h"
#include "router.h"

#define MAX_PART_PINS 64

/* "at": [x, y] in grid steps. */
static bool arg_at(const cJSON *args, int64_t pitch, ClackPoint *at, ClackError *err)
{
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(args, "at");
    const cJSON *x = cJSON_GetArrayItem(a, 0), *y = cJSON_GetArrayItem(a, 1);
    if (!cJSON_IsArray(a) || cJSON_GetArraySize(a) != 2 || !cJSON_IsNumber(x) ||
        !cJSON_IsNumber(y) || x->valuedouble != (double)(int64_t)x->valuedouble ||
        y->valuedouble != (double)(int64_t)y->valuedouble || x->valuedouble < -100000 ||
        x->valuedouble > 100000 || y->valuedouble < -100000 || y->valuedouble > 100000) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS, "'at' is [x, y] in whole grid steps");
        clack_error_where(err, "args.at");
        return false;
    }
    *at = (ClackPoint){(int64_t)x->valuedouble * pitch, (int64_t)y->valuedouble * pitch};
    return true;
}

static bool add_at(cJSON *o, ClackPoint p, int64_t pitch)
{
    cJSON *a = cJSON_AddArrayToObject(o, "at");
    cJSON *x = cJSON_CreateNumber((double)(p.x / pitch)), *y = cJSON_CreateNumber((double)(p.y / pitch));
    if (x)
        cJSON_AddItemToArray(a, x);
    if (y)
        cJSON_AddItemToArray(a, y);
    return a && x && y;
}

static ClackPart *arg_part(ClackChip *c, const cJSON *args, ClackError *err)
{
    const char *name = NULL;
    if (!clack_arg_name(args, "part", true, &name, err))
        return NULL;
    for (uint32_t i = 0; i < c->n_parts; i++)
        if (strcmp(c->parts[i].name, name) == 0)
            return &c->parts[i];
    clack_error_set(err, CLACK_ERR_NOT_FOUND, "chip %s has no part %s", c->name, name);
    clack_error_where(err, "args.part");
    return NULL;
}

/* Where a placed part's pins are. */
static uint32_t pin_positions(const ClackDesign *d, const ClackChip *c, const ClackPart *p,
                              ClackPoint *pos, uint32_t max)
{
    if (!p->placed)
        return 0;
    const ClackChip *def = p->kind == CLACK_PART_CHIP ? clack_design_find(d, p->chip) : NULL;
    ClackPartPin pins[MAX_PART_PINS];
    uint32_t n = clack_part_pins(p, def, pins, MAX_PART_PINS);
    if (n > max)
        n = max;
    for (uint32_t i = 0; i < n; i++)
        pos[i] = clack_part_pin_position(p, pins[i].offset, clack_form_pitch(c->form));
    return n;
}

static bool same(ClackPoint a, ClackPoint b)
{
    return a.x == b.x && a.y == b.y;
}

static void remove_wire(ClackChip *c, uint32_t i)
{
    free(c->wires[i].pts);
    memmove(&c->wires[i], &c->wires[i + 1], (c->n_wires - i - 1) * sizeof *c->wires);
    c->n_wires--;
}

/* A fresh name for a part of this kind: K0, K1... for relays, and so on. */
static void auto_name(const ClackChip *c, ClackPartKind kind, char *out, size_t size)
{
    const char *prefix;
    switch (kind) {
    case CLACK_PART_RELAY: prefix = "K"; break;
    case CLACK_PART_SWITCH: prefix = "S"; break;
    case CLACK_PART_BUTTON: prefix = "B"; break;
    case CLACK_PART_LAMP: prefix = "L"; break;
    case CLACK_PART_VDD: prefix = "vdd"; break;
    case CLACK_PART_GND: prefix = "gnd"; break;
    case CLACK_PART_RESISTOR: prefix = "R"; break;
    case CLACK_PART_PULLUP: prefix = "pu"; break;
    case CLACK_PART_PULLDOWN: prefix = "pd"; break;
    case CLACK_PART_DIODE: prefix = "D"; break;
    case CLACK_PART_CHIP: prefix = "u"; break;
    default: prefix = "p"; break;
    }
    for (unsigned n = 0;; n++) {
        snprintf(out, size, "%s%u", prefix, n);
        if (!clack_chip_find_part(c, out))
            return;
    }
}

CMD(clack_cmd_edit_part_place)
{
    const char *kind_name = NULL, *name = NULL;
    uint64_t poles = 1, rot = 0;
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    if (!c || !clack_arg_str(args, "kind", true, &kind_name, err) ||
        !clack_arg_name(args, "name", false, &name, err) ||
        !clack_arg_uint(args, "poles", false, 4, &poles, err) ||
        !clack_arg_uint(args, "rot", false, 3, &rot, err))
        return false;
    int64_t pitch = clack_form_pitch(c->form);
    ClackPoint at;
    if (!arg_at(args, pitch, &at, err))
        return false;
    ClackPartKind kind;
    const char *sub = NULL;
    if (strncmp(kind_name, "chip:", 5) == 0) {
        kind = CLACK_PART_CHIP;
        sub = kind_name + 5;
        if (!clack_design_find(s->project->design, sub) || strcmp(sub, c->name) == 0) {
            clack_error_set(err, CLACK_ERR_NOT_FOUND, "there is no chip %s to place in %s", sub,
                            c->name);
            clack_error_where(err, "args.kind");
            return false;
        }
    } else {
        kind = clack_part_kind_from_name(kind_name);
        if (kind == CLACK_PART_KIND_COUNT || kind == CLACK_PART_CHIP) {
            clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                            "unknown part kind '%s' (chip instances are chip:NAME)", kind_name);
            clack_error_where(err, "args.kind");
            return false;
        }
        /* In a career, only parts of the eras reached so far. */
        if (s->project->career && clack_part_kind_era(kind) > s->project->career->era) {
            clack_error_set(err, CLACK_ERR_NOT_ALLOWED, "%s belongs to era %u", kind_name,
                            (unsigned)clack_part_kind_era(kind));
            clack_error_where(err, "args.kind");
            return false;
        }
    }
    if (poles == 0 || (poles > 1 && kind != CLACK_PART_RELAY && kind != CLACK_PART_SWITCH &&
                       kind != CLACK_PART_BUTTON)) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                        "'poles' (1 to 4) is for relays, switches and buttons");
        clack_error_where(err, "args.poles");
        return false;
    }
    char auto_buf[CLACK_NAME_MAX];
    if (name) {
        if (clack_chip_find_part(c, name)) {
            clack_error_set(err, CLACK_ERR_EXISTS, "chip %s already has a part %s", c->name, name);
            clack_error_where(err, "args.name");
            return false;
        }
    } else {
        auto_name(c, kind, auto_buf, sizeof auto_buf);
        name = auto_buf;
    }
    char *n = clack_strdup(name), *chip = sub ? clack_strdup(sub) : NULL;
    ClackPart *p = n && (!sub || chip) ? clack_chip_add_part(c) : NULL;
    if (!p) {
        free(n);
        free(chip);
        return clack_oom(err);
    }
    p->kind = kind;
    p->name = n;
    p->chip = chip;
    p->placed = true;
    p->at = at;
    p->rot = (uint8_t)rot;
    p->poles = (uint32_t)poles;
    if (kind == CLACK_PART_RESISTOR || kind == CLACK_PART_PULLUP || kind == CLACK_PART_PULLDOWN)
        p->r = CLACK_R_MEDIUM;
    clack_session_changed(s);
    return (cJSON_AddStringToObject(result, "part", name) && add_at(result, at, pitch)) ||
           clack_oom(err);
}

CMD(clack_cmd_edit_part_move)
{
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    ClackPart *p = c ? arg_part(c, args, err) : NULL;
    if (!p)
        return false;
    int64_t pitch = clack_form_pitch(c->form);
    ClackPoint at;
    bool reroute = true;
    if (!arg_at(args, pitch, &at, err) || !clack_arg_bool(args, "reroute", false, &reroute, err))
        return false;
    const ClackDesign *d = s->project->design;
    if (!reroute) {
        /* Wires stay where they were drawn. */
        p->placed = true;
        p->at = at;
        clack_session_changed(s);
        return (cJSON_AddStringToObject(result, "part", p->name) && add_at(result, at, pitch)) ||
               clack_oom(err);
    }
    /* Wires ending on the part's pins follow it: remember their far ends,
     * remove them, move the part, and route them again. */
    ClackPoint old_pins[MAX_PART_PINS];
    uint32_t np = pin_positions(d, c, p, old_pins, MAX_PART_PINS);
    typedef struct {
        uint32_t pin, width;
        ClackPoint far;
    } Follow;
    Follow *follow = calloc((size_t)c->n_wires + 1, sizeof *follow);
    if (!follow)
        return clack_oom(err);
    uint32_t nf = 0;
    for (uint32_t w = c->n_wires; w-- > 0;) {
        const ClackWire *wire = &c->wires[w];
        if (wire->n_pts < 2)
            continue;
        for (uint32_t k = 0; k < np; k++) {
            bool first = same(wire->pts[0], old_pins[k]);
            bool last = same(wire->pts[wire->n_pts - 1], old_pins[k]);
            if (!first && !last)
                continue;
            if (!(first && last))
                follow[nf++] = (Follow){k, wire->width,
                                        first ? wire->pts[wire->n_pts - 1] : wire->pts[0]};
            remove_wire(c, w);
            break;
        }
    }
    p->placed = true;
    p->at = at;
    ClackPoint new_pins[MAX_PART_PINS];
    pin_positions(d, c, p, new_pins, MAX_PART_PINS);
    uint32_t rerouted = 0, dropped = 0;
    for (uint32_t i = 0; i < nf; i++) {
        ClackPoint *pts;
        uint32_t n;
        char why[160];
        ClackWire *w = NULL;
        if (clack_route(d, c, new_pins[follow[i].pin], follow[i].far, &pts, &n, why, sizeof why)) {
            w = clack_chip_add_wire(c);
            if (w) {
                w->pts = pts;
                w->n_pts = n;
                w->width = follow[i].width;
            } else {
                free(pts);
            }
        }
        if (w)
            rerouted++;
        else
            dropped++;
    }
    free(follow);
    clack_session_changed(s);
    return (cJSON_AddStringToObject(result, "part", p->name) && add_at(result, at, pitch) &&
            cJSON_AddNumberToObject(result, "wires_rerouted", rerouted) &&
            cJSON_AddNumberToObject(result, "wires_dropped", dropped)) ||
           clack_oom(err);
}

CMD(clack_cmd_edit_part_delete)
{
    bool keep_wires = false;
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    ClackPart *p = c ? arg_part(c, args, err) : NULL;
    if (!p || !clack_arg_bool(args, "keep_wires", false, &keep_wires, err))
        return false;
    ClackPoint pins[MAX_PART_PINS];
    uint32_t np = keep_wires ? 0 : pin_positions(s->project->design, c, p, pins, MAX_PART_PINS);
    uint32_t wires = 0;
    for (uint32_t w = c->n_wires; w-- > 0;) {
        const ClackWire *wire = &c->wires[w];
        bool touches = false;
        for (uint32_t k = 0; k < np && !touches && wire->n_pts; k++)
            touches = same(wire->pts[0], pins[k]) || same(wire->pts[wire->n_pts - 1], pins[k]);
        if (touches) {
            remove_wire(c, w);
            wires++;
        }
    }
    /* Net connections to the part go too. */
    for (uint32_t i = 0; i < c->n_nets; i++) {
        ClackNet *net = &c->nets[i];
        for (uint32_t k = net->n_eps; k-- > 0;) {
            if (!net->eps[k].part || strcmp(net->eps[k].part, p->name) != 0)
                continue;
            free(net->eps[k].part);
            free(net->eps[k].pin);
            memmove(&net->eps[k], &net->eps[k + 1], (net->n_eps - k - 1) * sizeof *net->eps);
            net->n_eps--;
        }
    }
    char name[CLACK_NAME_MAX];
    snprintf(name, sizeof name, "%s", p->name);
    free(p->name);
    free(p->chip);
    free(p->split);
    uint32_t i = (uint32_t)(p - c->parts);
    memmove(&c->parts[i], &c->parts[i + 1], (c->n_parts - i - 1) * sizeof *c->parts);
    c->n_parts--;
    clack_session_changed(s);
    return (cJSON_AddStringToObject(result, "part", name) &&
            cJSON_AddNumberToObject(result, "wires_removed", wires)) ||
           clack_oom(err);
}

CMD(clack_cmd_edit_wire_delete)
{
    uint64_t index = 0;
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    if (!c || !clack_arg_uint(args, "index", true, UINT32_MAX, &index, err))
        return false;
    if (index >= c->n_wires) {
        clack_error_set(err, CLACK_ERR_NOT_FOUND, "chip %s has %u wires", c->name,
                        (unsigned)c->n_wires);
        clack_error_where(err, "args.index");
        return false;
    }
    remove_wire(c, (uint32_t)index);
    clack_session_changed(s);
    return cJSON_AddNumberToObject(result, "wires", c->n_wires) || clack_oom(err);
}

CMD(clack_cmd_edit_part_rename)
{
    const char *name = NULL;
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    ClackPart *p = c ? arg_part(c, args, err) : NULL;
    if (!p || !clack_arg_name(args, "name", true, &name, err))
        return false;
    if (strcmp(p->name, name) == 0)
        return cJSON_AddStringToObject(result, "part", name) || clack_oom(err);
    if (clack_chip_find_part(c, name)) {
        clack_error_set(err, CLACK_ERR_EXISTS, "chip %s already has a part %s", c->name, name);
        clack_error_where(err, "args.name");
        return false;
    }
    char *n = clack_strdup(name);
    if (!n)
        return clack_oom(err);
    /* Nets name the part in their endpoints. */
    for (uint32_t i = 0; i < c->n_nets; i++)
        for (uint32_t k = 0; k < c->nets[i].n_eps; k++) {
            ClackEndpoint *ep = &c->nets[i].eps[k];
            if (ep->part && strcmp(ep->part, p->name) == 0) {
                char *m = clack_strdup(name);
                if (!m) {
                    free(n);
                    return clack_oom(err);
                }
                free(ep->part);
                ep->part = m;
            }
        }
    char old[CLACK_NAME_MAX];
    snprintf(old, sizeof old, "%s", p->name);
    free(p->name);
    p->name = n;
    clack_session_changed(s);
    return (cJSON_AddStringToObject(result, "part", name) &&
            cJSON_AddStringToObject(result, "was", old)) ||
           clack_oom(err);
}

/* ------------------------------------------------------------------------ */
/* Drawing wires as on the board                                             */

/* p on the straight piece a-b (ends included); the piece runs across or
 * down the grid. */
static bool on_piece(ClackPoint p, ClackPoint a, ClackPoint b)
{
    if (a.x == b.x)
        return p.x == a.x && p.y >= (a.y < b.y ? a.y : b.y) && p.y <= (a.y < b.y ? b.y : a.y);
    if (a.y == b.y)
        return p.y == a.y && p.x >= (a.x < b.x ? a.x : b.x) && p.x <= (a.x < b.x ? b.x : a.x);
    return false;
}

static bool on_wire(ClackPoint p, const ClackWire *w)
{
    for (uint32_t i = 0; i + 1 < w->n_pts; i++)
        if (on_piece(p, w->pts[i], w->pts[i + 1]))
            return true;
    return false;
}

/* The step from p to q is already a wire's. */
static bool step_taken(ClackPoint p, ClackPoint q, const ClackWire *wires, uint32_t n)
{
    for (uint32_t w = 0; w < n; w++)
        for (uint32_t i = 0; i + 1 < wires[w].n_pts; i++)
            if (on_piece(p, wires[w].pts[i], wires[w].pts[i + 1]) &&
                on_piece(q, wires[w].pts[i], wires[w].pts[i + 1]))
                return true;
    return false;
}

/* Drops the points where a wire goes straight on. */
static uint32_t corners_only(ClackPoint *p, uint32_t n)
{
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (k >= 2) {
            ClackPoint a = p[k - 2], b = p[k - 1];
            if ((a.x == b.x && b.x == p[i].x) || (a.y == b.y && b.y == p[i].y)) {
                p[k - 1] = p[i];
                continue;
            }
        }
        p[k++] = p[i];
    }
    return k;
}

/* Adds a wire through steps[0..n) (copied), all on the grid. */
static ClackWire *add_steps(ClackChip *c, const ClackPoint *steps, uint32_t n, uint32_t width)
{
    ClackPoint *p = malloc((size_t)n * sizeof *p);
    if (!p)
        return NULL;
    memcpy(p, steps, (size_t)n * sizeof *p);
    n = corners_only(p, n);
    ClackWire *w = clack_chip_add_wire(c);
    if (!w) {
        free(p);
        return NULL;
    }
    w->pts = p;
    w->n_pts = n;
    w->width = width;
    return w;
}

static bool add_wire_json(cJSON *list, const ClackWire *w, int64_t pitch)
{
    cJSON *pts = cJSON_CreateArray();
    if (!pts || !cJSON_AddItemToArray(list, pts))
        return false;
    for (uint32_t i = 0; i < w->n_pts; i++) {
        cJSON *xy = cJSON_CreateArray();
        if (!xy || !cJSON_AddItemToArray(pts, xy) ||
            !cJSON_AddItemToArray(xy, cJSON_CreateNumber((double)(w->pts[i].x / pitch))) ||
            !cJSON_AddItemToArray(xy, cJSON_CreateNumber((double)(w->pts[i].y / pitch))))
            return false;
    }
    return true;
}

/* Every placed pin's position: the chip's own and its parts'. */
static ClackPoint *all_pins(const ClackDesign *d, const ClackChip *c, uint32_t *n)
{
    uint32_t cap = c->n_pins + 1, k = 0;
    for (uint32_t i = 0; i < c->n_parts; i++)
        cap += MAX_PART_PINS;
    ClackPoint *pos = malloc((size_t)cap * sizeof *pos);
    if (!pos)
        return NULL;
    for (uint32_t i = 0; i < c->n_pins; i++)
        if (c->pins[i].placed)
            pos[k++] = c->pins[i].at;
    for (uint32_t i = 0; i < c->n_parts; i++)
        k += pin_positions(d, c, &c->parts[i], pos + k, MAX_PART_PINS);
    *n = k;
    return pos;
}

/*
 * "points": [[x, y], ...] in grid steps, each step across or down the grid,
 * as a person drags a wire over the board. Wires join only at their ends, so
 * the path is cut where it should join: where it turns on top of another
 * wire, and where it passes over a pin. Going straight across a wire crosses
 * it. Steps that run along an existing wire are left out (it's there
 * already), and the path joins it at both ends.
 */
CMD(clack_cmd_edit_wire_draw)
{
    uint64_t width = 1;
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    if (!c || !clack_arg_uint(args, "width", false, CLACK_MAX_WIDTH, &width, err))
        return false;
    if (width == 0) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS, "'width' is 1 to %u", CLACK_MAX_WIDTH);
        clack_error_where(err, "args.width");
        return false;
    }
    const cJSON *pts = cJSON_GetObjectItemCaseSensitive(args, "points");
    int n = cJSON_IsArray(pts) ? cJSON_GetArraySize(pts) : 0;
    if (n < 2 || n > 10000) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                        "'points' is a list of at least two [x, y] grid positions");
        clack_error_where(err, "args.points");
        return false;
    }
    int64_t pitch = clack_form_pitch(c->form);
    /* Every grid point along the way, one step apart. */
    enum { MAX_STEPS = 100000 };
    ClackPoint *step = malloc(MAX_STEPS * sizeof *step);
    if (!step)
        return clack_oom(err);
    uint32_t ns = 0;
    for (int i = 0; i < n; i++) {
        const cJSON *a = cJSON_GetArrayItem(pts, i);
        const cJSON *x = cJSON_GetArrayItem(a, 0), *y = cJSON_GetArrayItem(a, 1);
        if (!cJSON_IsArray(a) || cJSON_GetArraySize(a) != 2 || !cJSON_IsNumber(x) ||
            !cJSON_IsNumber(y) || x->valuedouble != (double)(int64_t)x->valuedouble ||
            y->valuedouble != (double)(int64_t)y->valuedouble || x->valuedouble < -100000 ||
            x->valuedouble > 100000 || y->valuedouble < -100000 || y->valuedouble > 100000) {
            free(step);
            clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                            "points[%d] is not an [x, y] position in whole grid steps", i);
            clack_error_where(err, "args.points");
            return false;
        }
        ClackPoint q = {(int64_t)x->valuedouble * pitch, (int64_t)y->valuedouble * pitch};
        if (ns == 0) {
            step[ns++] = q;
            continue;
        }
        ClackPoint p = step[ns - 1];
        if (p.x != q.x && p.y != q.y) {
            free(step);
            clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                            "points[%d] is diagonal from the one before: wires run across or "
                            "down the grid",
                            i);
            clack_error_where(err, "args.points");
            return false;
        }
        int64_t dx = q.x > p.x ? pitch : q.x < p.x ? -pitch : 0;
        int64_t dy = q.y > p.y ? pitch : q.y < p.y ? -pitch : 0;
        while (p.x != q.x || p.y != q.y) {
            if (ns == MAX_STEPS) {
                free(step);
                clack_error_set(err, CLACK_ERR_INVALID_ARGS, "the wire is too long");
                clack_error_where(err, "args.points");
                return false;
            }
            p.x += dx;
            p.y += dy;
            step[ns++] = p;
        }
    }
    if (ns < 2) {
        free(step);
        clack_error_set(err, CLACK_ERR_INVALID_ARGS, "a wire needs two different points");
        clack_error_where(err, "args.points");
        return false;
    }
    uint32_t npins = 0;
    ClackPoint *pins = all_pins(s->project->design, c, &npins);
    if (!pins) {
        free(step);
        return clack_oom(err);
    }
    /* The wires before this one: only they decide where it joins. */
    uint32_t old = c->n_wires;
    cJSON *list = cJSON_AddArrayToObject(result, "wires");
    bool ok = list != NULL;
    uint32_t start = 0; /* the piece being laid starts here */
    for (uint32_t i = 1; ok && i < ns; i++) {
        bool taken = step_taken(step[i - 1], step[i], c->wires, old);
        bool cut = false;
        if (!taken && i + 1 < ns) {
            ClackPoint a = step[i - 1], b = step[i], q = step[i + 1];
            bool turns = !((a.x == b.x && b.x == q.x) || (a.y == b.y && b.y == q.y));
            for (uint32_t k = 0; k < npins && !cut; k++)
                cut = same(pins[k], b);
            for (uint32_t w = 0; w < old && turns && !cut; w++)
                cut = on_wire(b, &c->wires[w]);
        }
        if (taken || cut || i + 1 == ns) {
            uint32_t end = taken ? i - 1 : i;
            if (end > start) {
                ClackWire *w = add_steps(c, step + start, end - start + 1, (uint32_t)width);
                ok = w && add_wire_json(list, w, pitch);
            }
            start = taken ? i : end;
        }
    }
    free(pins);
    free(step);
    if (c->n_wires != old)
        clack_session_changed(s);
    return ok || clack_oom(err);
}

/* Wire pieces as unit steps, if the wire lies on the grid; else NULL. */
static ClackPoint *wire_steps(const ClackWire *w, int64_t pitch, uint32_t *n)
{
    uint64_t total = 1;
    for (uint32_t i = 0; i < w->n_pts; i++) {
        ClackPoint p = w->pts[i];
        if (p.x % pitch || p.y % pitch)
            return NULL;
        if (i) {
            ClackPoint a = w->pts[i - 1];
            if (a.x != p.x && a.y != p.y)
                return NULL;
            int64_t d = (a.x != p.x ? a.x - p.x : a.y - p.y) / pitch;
            total += (uint64_t)(d < 0 ? -d : d);
        }
    }
    if (total > 1000000)
        return NULL;
    ClackPoint *step = malloc((size_t)total * sizeof *step);
    if (!step)
        return NULL;
    uint32_t k = 0;
    step[k++] = w->pts[0];
    for (uint32_t i = 1; i < w->n_pts; i++) {
        ClackPoint p = w->pts[i - 1], q = w->pts[i];
        int64_t dx = q.x > p.x ? pitch : q.x < p.x ? -pitch : 0;
        int64_t dy = q.y > p.y ? pitch : q.y < p.y ? -pitch : 0;
        while (p.x != q.x || p.y != q.y) {
            p.x += dx;
            p.y += dy;
            step[k++] = p;
        }
    }
    *n = k;
    return step;
}

/* "at": [x, y]. Takes the wire off that grid point, as a person rubs out
 * one square of it: wires through it are cut there, wires ending there get
 * shorter. Rubbing out an empty square does nothing. */
CMD(clack_cmd_edit_wire_erase)
{
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    if (!c)
        return false;
    int64_t pitch = clack_form_pitch(c->form);
    ClackPoint at;
    if (!arg_at(args, pitch, &at, err))
        return false;
    uint32_t changed = 0;
    for (uint32_t wi = c->n_wires; wi-- > 0;) {
        if (!on_wire(at, &c->wires[wi]))
            continue;
        changed++;
        uint32_t ns = 0;
        ClackPoint *step = wire_steps(&c->wires[wi], pitch, &ns);
        uint32_t width = c->wires[wi].width;
        remove_wire(c, wi);
        if (!step)
            continue; /* off the grid: the whole wire goes */
        /* What is left: the runs of steps that don't touch `at`. */
        uint32_t start = 0;
        bool ok = true;
        for (uint32_t i = 0; i <= ns && ok; i++) {
            if (i < ns && !same(step[i], at))
                continue;
            if (i > start + 1)
                ok = add_steps(c, step + start, i - start, width) != NULL;
            start = i + 1;
        }
        free(step);
        if (!ok) {
            clack_session_changed(s);
            return clack_oom(err);
        }
    }
    if (changed)
        clack_session_changed(s);
    return cJSON_AddNumberToObject(result, "wires_cut", changed) || clack_oom(err);
}
