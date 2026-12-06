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
    if (!arg_at(args, pitch, &at, err))
        return false;
    const ClackDesign *d = s->project->design;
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
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    ClackPart *p = c ? arg_part(c, args, err) : NULL;
    if (!p)
        return false;
    ClackPoint pins[MAX_PART_PINS];
    uint32_t np = pin_positions(s->project->design, c, p, pins, MAX_PART_PINS);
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
