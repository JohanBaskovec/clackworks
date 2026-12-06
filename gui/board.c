/* The drawing board (design.md §2.5, §13.2): the board chip at real scale,
 * running live, on a grid of squares. Every pin sits in the middle of a
 * square and parts cover whole squares. Wires are drawn by hand, square by
 * square (edit.wire.draw), and rubbed out the same way (edit.wire.erase);
 * nothing is routed for the player. Switches and buttons are worked through
 * devices.*; wire colours show the simulated values; relays click. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chipfile.h"
#include "elaborate.h"
#include "gui_internal.h"

#define TOP 40.0f
#define TOOLBAR_W 170.0f
#define INFO_H 64.0f
#define MAX_PINS 64
#define MAX_RELAYS 512
#define MAX_PATH 4096

typedef enum { TOOL_SELECT, TOOL_WIRE, TOOL_DELETE, TOOL_PART } Tool;

typedef struct Board {
    float zoom;         /* pixels per grid step */
    float pan_x, pan_y; /* where the grid origin is on screen */
    bool centred;
    Tool tool;
    ClackPartKind kind; /* for TOOL_PART */
    uint32_t poles;
    char selected[CLACK_NAME_MAX];
    bool dragging;
    float drag_gx, drag_gy; /* grab point inside the part, grid steps */
    /* A wire being drawn: the squares it passes, in order. */
    bool drawing;
    long path_x[MAX_PATH], path_y[MAX_PATH];
    int n_path;
    /* Rubbing out: the last square done. */
    bool erasing;
    long erase_x, erase_y;
    bool want_power;
    uint32_t relays[MAX_RELAYS]; /* the bench's relays... */
    bool pulled[MAX_RELAYS];     /* ...and whether each was pulled in */
    uint32_t n_relays;
    uint64_t bench_rev;
    bool panning;
    float pan_mx, pan_my;
    /* What is drawn where: the view's rectangle on screen, the design its
     * chips come from, and whether it shows a still copy (a built machine)
     * rather than the live board. */
    float vx, vy, vw, vh;
    const ClackDesign *design;
    bool still;
    /* A built machine's frozen design, parsed for showing. */
    ClackDesign *frozen;
    char *frozen_text;
    char frozen_machine[CLACK_NAME_MAX];
    /* Renaming the selected part: what is being typed, and for which part. */
    bool renaming;
    char rename_of[CLACK_NAME_MAX];
    char new_name[CLACK_NAME_MAX];
    char renamed_from[CLACK_NAME_MAX], renamed_to[CLACK_NAME_MAX]; /* the last rename */
} Board;

/* A pin on screen, with its value. */
typedef struct {
    float x, y;
    ClackPoint at;
    char path[CLACK_NAME_MAX * 2];
    int value; /* 0, 1, 2 = x, -1 = not simulated */
} ScreenPin;

static Board *board(Gui *g)
{
    if (!g->board) {
        g->board = calloc(1, sizeof *g->board);
        if (g->board) {
            g->board->zoom = 26;
            g->board->poles = 1;
            g->board->want_power = true;
        }
    }
    return g->board;
}

static void view_free(Board *b)
{
    if (!b)
        return;
    clack_design_free(b->frozen);
    free(b->frozen_text);
    free(b);
}

void board_free(Gui *g)
{
    view_free(g->board);
    view_free(g->machine_view);
    g->board = NULL;
    g->machine_view = NULL;
}

/* ------------------------------------------------------------------------ */
/* The board chip and its bench                                              */

static ClackChip *board_chip(Gui *g)
{
    ClackProject *p = g->s->project;
    if (p->top) {
        ClackChip *c = clack_design_find(p->design, p->top);
        if (c)
            return c;
    }
    /* A new career's drawing board: an empty panel. */
    const char *name = "BOARD";
    if (!clack_design_find(p->design, name) &&
        !gui_do(g, "chip.new", cJSON_Parse("{\"name\": \"BOARD\", \"form\": \"panel\"}")))
        return NULL;
    if (!gui_do(g, "project.settings.set", cJSON_Parse("{\"top\": \"BOARD\"}")))
        return NULL;
    return clack_design_find(p->design, name);
}

static void open_bench(Gui *g, Board *b, const ClackChip *chip)
{
    ClackBench *bench = &g->s->bench;
    if (bench->elab && bench->chip && strcmp(bench->chip, chip->name) == 0 &&
        bench->revision == g->s->design_revision)
        return;
    /* Switches stay where the player left them across an edit. */
    char (*on)[CLACK_NAME_MAX * 2] = NULL;
    uint32_t n_on = 0;
    bool same_chip =
        bench->elab && bench->sim && bench->chip && strcmp(bench->chip, chip->name) == 0;
    if (same_chip) {
        uint32_t n = clack_elab_entry_count(bench->elab);
        on = calloc(n ? n : 1, sizeof *on);
        for (uint32_t i = 0; on && i < n; i++) {
            int kind;
            const char *path = clack_elab_entry(bench->elab, i, NULL, &kind);
            bool button = false;
            if (kind != 3)
                continue;
            uint32_t sw = clack_elab_find_switch(bench->elab, path, &button);
            if (sw != CLACK_NONE && !button && clack_sim_switch_on(bench->sim, sw))
                snprintf(on[n_on++], sizeof on[0], "%s", path);
        }
    }
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "chip", chip->name);
    cJSON *r = gui_cmd(g, "sim.open", args);
    cJSON_Delete(r);
    b->n_relays = 0;
    if (!r || !bench->elab) {
        free(on);
        return;
    }
    for (uint32_t i = 0; i < clack_elab_entry_count(bench->elab) && b->n_relays < MAX_RELAYS;
         i++) {
        int kind;
        const char *path = clack_elab_entry(bench->elab, i, NULL, &kind);
        if (kind == 1) {
            b->relays[b->n_relays] = clack_elab_find_relay(bench->elab, path);
            b->pulled[b->n_relays++] = false;
        }
    }
    if (b->want_power)
        gui_do(g, "power.on", NULL);
    for (uint32_t i = 0; i < n_on; i++) {
        /* A path ends in the board part's name ("top/s"). */
        char *last = strrchr(on[i], '/');
        last = last ? last + 1 : on[i];
        if (b->renamed_from[0] && strcmp(last, b->renamed_from) == 0)
            snprintf(last, sizeof on[0] - (size_t)(last - on[i]), "%s", b->renamed_to);
        bool button = false;
        if (clack_elab_find_switch(bench->elab, on[i], &button) == CLACK_NONE || button)
            continue; /* deleted */
        cJSON *a = cJSON_CreateObject();
        cJSON_AddStringToObject(a, "path", on[i]);
        cJSON_AddBoolToObject(a, "on", true);
        gui_do(g, "devices.switch.set", a);
    }
    free(on);
    b->renamed_from[0] = '\0';
}

static void run_bench(Gui *g, Board *b)
{
    ClackBench *bench = &g->s->bench;
    if (!bench->sim || !clack_sim_powered(bench->sim))
        return;
    float dt = g->dt > 0.1f ? 0.1f : g->dt;
    uint64_t ticks = (uint64_t)((double)dt * 1e12);
    if (ticks) {
        cJSON *r = gui_cmdf(g, "sim.run", "{\"time\": %llu}", (unsigned long long)ticks);
        cJSON_Delete(r);
    }
    int clicks = 0;
    for (uint32_t i = 0; i < b->n_relays; i++) {
        bool p = clack_sim_relay_pulled_in(bench->sim, b->relays[i]);
        if (p != b->pulled[i] && clicks < 4) {
            audio_relay(g->audio, p);
            clicks++;
        }
        b->pulled[i] = p;
    }
}

/* ------------------------------------------------------------------------ */
/* Geometry                                                                  */

static float sx(const Board *b, double gx)
{
    return b->pan_x + (float)gx * b->zoom;
}

static float sy(const Board *b, double gy)
{
    return b->pan_y + (float)gy * b->zoom;
}

static int value_of(Gui *g, const Board *b, const char *path)
{
    ClackBench *bench = &g->s->bench;
    if (b->still || !bench->sim || !bench->elab || bench->revision != g->s->design_revision)
        return -1;
    ClackNode n = CLACK_NONE;
    if (!clack_elab_lookup(bench->elab, path, &n, 1) || n == CLACK_NONE)
        return -1;
    return (int)clack_sim_value(bench->sim, n);
}

static Color value_color(int v)
{
    switch (v) {
    case 1: return (Color){222, 70, 40, 255};
    case 0: return (Color){40, 70, 150, 255};
    case 2: return (Color){150, 150, 150, 255};
    default: return (Color){70, 70, 80, 255};
    }
}

/* The pins of every placed part (and the chip's own placed pins). */
static uint32_t screen_pins(Gui *g, const Board *b, const ClackChip *c, ScreenPin *out,
                            uint32_t max)
{
    uint32_t n = 0;
    int64_t pitch = clack_form_pitch(c->form);
    for (uint32_t i = 0; i < c->n_parts; i++) {
        const ClackPart *p = &c->parts[i];
        if (!p->placed)
            continue;
        const ClackChip *def =
            p->kind == CLACK_PART_CHIP ? clack_design_find(b->design, p->chip) : NULL;
        ClackPartPin pins[MAX_PINS];
        uint32_t np = clack_part_pins(p, def, pins, MAX_PINS);
        for (uint32_t k = 0; k < np && n < max; k++) {
            ScreenPin *sp = &out[n++];
            sp->at = clack_part_pin_position(p, pins[k].offset, pitch);
            sp->x = sx(b, (double)sp->at.x / (double)pitch);
            sp->y = sy(b, (double)sp->at.y / (double)pitch);
            snprintf(sp->path, sizeof sp->path, "%.63s.%.63s", p->name, pins[k].name);
            sp->value = value_of(g, b, sp->path);
        }
    }
    for (uint32_t i = 0; i < c->n_pins && n < max; i++) {
        const ClackPinDef *d = &c->pins[i];
        if (!d->placed)
            continue;
        ScreenPin *sp = &out[n++];
        sp->at = d->at;
        sp->x = sx(b, (double)d->at.x / (double)pitch);
        sp->y = sy(b, (double)d->at.y / (double)pitch);
        snprintf(sp->path, sizeof sp->path, "%s", d->name);
        sp->value = value_of(g, b, sp->path);
    }
    return n;
}

static const ScreenPin *pin_at(const ScreenPin *pins, uint32_t n, ClackPoint at)
{
    for (uint32_t i = 0; i < n; i++)
        if (pins[i].at.x == at.x && pins[i].at.y == at.y)
            return &pins[i];
    return NULL;
}

/* A part's rectangle on screen. */
static void part_rect(const Board *b, const ClackChip *c, const ClackPart *p,
                      float *x0, float *y0, float *x1, float *y1)
{
    int64_t pitch = clack_form_pitch(c->form);
    const ClackChip *def =
        p->kind == CLACK_PART_CHIP ? clack_design_find(b->design, p->chip) : NULL;
    ClackPoint size = clack_part_size(p, def);
    ClackPoint a = clack_part_pin_position(p, (ClackPoint){0, 0}, pitch);
    ClackPoint z = clack_part_pin_position(p, size, pitch);
    double ax = (double)a.x / (double)pitch, ay = (double)a.y / (double)pitch;
    double zx = (double)z.x / (double)pitch, zy = (double)z.y / (double)pitch;
    float pad = 0.5f; /* parts cover whole squares */
    *x0 = sx(b, (ax < zx ? ax : zx) - pad);
    *y0 = sy(b, (ay < zy ? ay : zy) - pad);
    *x1 = sx(b, (ax < zx ? zx : ax) + pad);
    *y1 = sy(b, (ay < zy ? zy : ay) + pad);
}

/* Zooms and pans so the whole design is in view. */
static void fit_view(Board *b, const ClackChip *c)
{
    float m = b->vw > 400 ? 40.0f : 10.0f;
    float vx = b->vx + m, vy = b->vy + m, vw = b->vw - 2 * m, vh = b->vh - 2 * m;
    b->zoom = 1;
    b->pan_x = b->pan_y = 0;
    bool any = false;
    float lo_x = 0, lo_y = 0, hi_x = 0, hi_y = 0;
    for (uint32_t i = 0; i < c->n_parts; i++) {
        if (!c->parts[i].placed)
            continue;
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        part_rect(b, c, &c->parts[i], &x0, &y0, &x1, &y1);
        if (!any || x0 < lo_x)
            lo_x = x0;
        if (!any || y0 < lo_y)
            lo_y = y0;
        if (!any || x1 > hi_x)
            hi_x = x1;
        if (!any || y1 > hi_y)
            hi_y = y1;
        any = true;
    }
    double pitch = (double)clack_form_pitch(c->form);
    for (uint32_t i = 0; i < c->n_wires; i++)
        for (uint32_t k = 0; k < c->wires[i].n_pts; k++) {
            float x = sx(b, (double)c->wires[i].pts[k].x / pitch);
            float y = sy(b, (double)c->wires[i].pts[k].y / pitch);
            if (!any || x < lo_x)
                lo_x = x;
            if (!any || y < lo_y)
                lo_y = y;
            if (!any || x > hi_x)
                hi_x = x;
            if (!any || y > hi_y)
                hi_y = y;
            any = true;
        }
    if (!any) {
        b->zoom = 26;
        b->pan_x = vx + 20;
        b->pan_y = vy + 20;
        return;
    }
    float bw = hi_x - lo_x + 2, bh = hi_y - lo_y + 2; /* grid units, a margin each side */
    float z = vw / bw < vh / bh ? vw / bw : vh / bh;
    float zmin = b->still ? 4.0f : 12.0f;
    b->zoom = z < zmin ? zmin : z > 32.0f ? 32.0f : z;
    /* Centred in the view. */
    b->pan_x = vx + (vw - bw * b->zoom) * 0.5f - (lo_x - 1) * b->zoom;
    b->pan_y = vy + (vh - bh * b->zoom) * 0.5f - (lo_y - 1) * b->zoom;
}

static const ClackPart *part_under(const Board *b, const ClackChip *c, float x,
                                   float y)
{
    for (uint32_t i = c->n_parts; i-- > 0;) {
        const ClackPart *p = &c->parts[i];
        if (!p->placed)
            continue;
        float x0, y0, x1, y1;
        part_rect(b, c, p, &x0, &y0, &x1, &y1);
        if (x >= x0 && x <= x1 && y >= y0 && y <= y1)
            return p;
    }
    return NULL;
}

/* ------------------------------------------------------------------------ */
/* Drawing parts                                                             */

static const ScreenPin *find_pin(const ScreenPin *pins, uint32_t n, const char *part,
                                 const char *pin)
{
    char path[CLACK_NAME_MAX * 2];
    snprintf(path, sizeof path, "%s.%s", part, pin);
    for (uint32_t i = 0; i < n; i++)
        if (strcmp(pins[i].path, path) == 0)
            return &pins[i];
    return NULL;
}

static void draw_part(Gui *g, const Board *b, const ClackChip *c, const ClackPart *p,
                      const ScreenPin *pins, uint32_t np)
{
    float x0, y0, x1, y1;
    part_rect(b, c, p, &x0, &y0, &x1, &y1);
    bool sel = strcmp(b->selected, p->name) == 0;
    ClackBench *bench = &g->s->bench;
    bool live = !b->still && bench->sim && bench->revision == g->s->design_revision;
    Color body = {226, 222, 208, 255}, edge = {60, 60, 70, 255};
    float z = b->zoom;
    switch (p->kind) {
    case CLACK_PART_RELAY: {
        ui_fill(g, x0, y0, x1 - x0, y1 - y0, body);
        ui_frame(g, x0, y0, x1 - x0, y1 - y0, edge);
        const ScreenPin *c1 = find_pin(pins, np, p->name, "C1"), *c2 = find_pin(pins, np, p->name, "C2");
        uint32_t k = live ? clack_elab_find_relay(bench->elab, p->name) : CLACK_NONE;
        bool pulled = k != CLACK_NONE && clack_sim_relay_pulled_in(bench->sim, k);
        bool energised = k != CLACK_NONE && clack_sim_coil_energised(bench->sim, k);
        if (c1 && c2) {
            /* The coil. */
            float cx = c1->x + z * 0.5f;
            ui_fill(g, cx, c1->y, z * 1.2f, c2->y - c1->y,
                    energised ? (Color){200, 120, 60, 255} : (Color){150, 110, 70, 255});
            ui_line(g, c1->x, c1->y, cx, c1->y, edge);
            ui_line(g, c2->x, c2->y, cx, c2->y, edge);
        }
        for (uint32_t pole = 1; pole <= p->poles; pole++) {
            char nm[8];
            snprintf(nm, sizeof nm, "COM%u", (unsigned)pole);
            const ScreenPin *com = find_pin(pins, np, p->name, nm);
            snprintf(nm, sizeof nm, "%s%u", pulled ? "NO" : "NC", (unsigned)pole);
            const ScreenPin *to = find_pin(pins, np, p->name, nm);
            if (com && to) {
                float mx = com->x - z * 1.6f;
                ui_line(g, com->x, com->y, mx, com->y, edge);
                ui_thick_line(g, mx, com->y, to->x - z * 0.4f, to->y, 3,
                              value_color(live ? com->value : -1));
                ui_line(g, to->x - z * 0.4f, to->y, to->x, to->y, edge);
            }
        }
        break;
    }
    case CLACK_PART_SWITCH:
    case CLACK_PART_BUTTON: {
        bool button = p->kind == CLACK_PART_BUTTON;
        ui_fill(g, x0, y0, x1 - x0, y1 - y0, button ? (Color){210, 200, 190, 255} : body);
        ui_frame(g, x0, y0, x1 - x0, y1 - y0, edge);
        bool is_button = false;
        uint32_t k = live ? clack_elab_find_switch(bench->elab, p->name, &is_button) : CLACK_NONE;
        bool on = k != CLACK_NONE && clack_sim_switch_on(bench->sim, k);
        for (uint32_t pole = 1; pole <= p->poles; pole++) {
            char nm[8];
            snprintf(nm, sizeof nm, "COM%u", (unsigned)pole);
            const ScreenPin *com = find_pin(pins, np, p->name, nm);
            snprintf(nm, sizeof nm, "%s%u", on ? "NO" : "NC", (unsigned)pole);
            const ScreenPin *to = find_pin(pins, np, p->name, nm);
            if (com && to)
                ui_thick_line(g, com->x, com->y, to->x, to->y, 4,
                              on ? (Color){230, 160, 60, 255} : (Color){90, 90, 100, 255});
        }
        if (button)
            ui_circle(g, (x0 + x1) * 0.5f, y0 - z * 0.1f, z * 0.35f,
                      on ? C_RED : (Color){170, 40, 40, 255}, true);
        break;
    }
    case CLACK_PART_LAMP: {
        uint32_t k = live ? clack_elab_find_lamp(bench->elab, p->name) : CLACK_NONE;
        bool lit = k != CLACK_NONE && clack_sim_lamp_lit(bench->sim, k);
        float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f, r = (y1 - y0) * 0.45f;
        if (lit)
            ui_circle(g, cx, cy, r * 1.7f, (Color){255, 220, 100, 70}, true);
        ui_circle(g, cx, cy, r, lit ? C_YELLOW : (Color){120, 115, 95, 255}, true);
        ui_circle(g, cx, cy, r, edge, false);
        break;
    }
    case CLACK_PART_VDD: {
        Color red = {222, 70, 40, 255};
        float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
        ui_thick_line(g, cx, cy, cx, y0 + z * 0.2f, 2, red);
        ui_thick_line(g, x0 + z * 0.1f, y0 + z * 0.2f, x1 - z * 0.1f, y0 + z * 0.2f, 3, red);
        if (z >= 14)
            ui_text(g, x1 + 2, y0, TEXT_SMALL, red, "+V");
        break;
    }
    case CLACK_PART_GND: {
        Color blue = {40, 70, 150, 255};
        float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
        ui_thick_line(g, cx, cy, cx, y1 - z * 0.3f, 2, blue);
        ui_thick_line(g, x0 + z * 0.1f, y1 - z * 0.3f, x1 - z * 0.1f, y1 - z * 0.3f, 3, blue);
        ui_line(g, x0 + z * 0.25f, y1 - z * 0.15f, x1 - z * 0.25f, y1 - z * 0.15f, blue);
        break;
    }
    default:
        ui_fill(g, x0, y0, x1 - x0, y1 - y0, body);
        ui_frame(g, x0, y0, x1 - x0, y1 - y0, edge);
    {
        const char *label = p->kind == CLACK_PART_CHIP ? p->chip : clack_part_kind_name(p->kind);
        /* Small parts get a short label when the full one doesn't fit. */
        if (ui_text_width(label, TEXT_SMALL) > x1 - x0 - 4)
            label = p->kind == CLACK_PART_PULLDOWN ? "pd"
                    : p->kind == CLACK_PART_PULLUP ? "pu"
                    : p->kind == CLACK_PART_RESISTOR ? "R"
                                                     : "";
        if (ui_text_width(label, TEXT_SMALL) <= x1 - x0 + 8)
            ui_text(g, x0 + 2, y0 + 2, TEXT_SMALL, edge, label);
        break;
    }
    }
    if (z >= 14)
        ui_text(g, x0, y1 + 3, TEXT_SMALL, (Color){50, 50, 60, 255}, p->name);
    if (sel)
        ui_frame(g, x0 - 3, y0 - 3, x1 - x0 + 6, y1 - y0 + 6, C_ACCENT);
}

/* ------------------------------------------------------------------------ */
/* Toolbar and editing                                                       */

static const ClackPartKind palette[] = {
    CLACK_PART_VDD,    CLACK_PART_GND,      CLACK_PART_RELAY,    CLACK_PART_SWITCH,
    CLACK_PART_BUTTON, CLACK_PART_LAMP,     CLACK_PART_PULLDOWN, CLACK_PART_PULLUP,
    CLACK_PART_RESISTOR, CLACK_PART_DIODE, CLACK_PART_TRIODE,   CLACK_PART_NMOS,
    CLACK_PART_PMOS,
};

static void start_rename(Board *b, const ClackPart *p)
{
    b->renaming = true;
    snprintf(b->rename_of, sizeof b->rename_of, "%s", p->name);
    snprintf(b->new_name, sizeof b->new_name, "%s", p->name);
}

static void finish_rename(Gui *g, Board *b, const ClackChip *c)
{
    b->renaming = false;
    if (!b->new_name[0] || strcmp(b->new_name, b->rename_of) == 0)
        return;
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "chip", c->name);
    cJSON_AddStringToObject(args, "part", b->rename_of);
    cJSON_AddStringToObject(args, "name", b->new_name);
    if (gui_do(g, "edit.part.rename", args)) {
        snprintf(b->selected, sizeof b->selected, "%s", b->new_name);
        /* So a switch that was on stays on under its new name. */
        snprintf(b->renamed_from, sizeof b->renamed_from, "%s", b->rename_of);
        snprintf(b->renamed_to, sizeof b->renamed_to, "%s", b->new_name);
    }
}

/* Typing a part's new name: letters, digits and _; Enter keeps it, Esc
 * doesn't. Takes the keyboard while it lasts. */
static void rename_input(Gui *g, Board *b, const ClackChip *c)
{
    if (!b->renaming)
        return;
    if (strcmp(b->selected, b->rename_of) != 0 || !clack_chip_find_part(c, b->rename_of)) {
        b->renaming = false; /* the selection moved on */
        return;
    }
    size_t n = strlen(b->new_name);
    for (const char *t = g->typed; *t; t++) {
        char ch = *t;
        bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' ||
                  (ch >= '0' && ch <= '9');
        if (ok && n + 1 < sizeof b->new_name) {
            b->new_name[n++] = ch;
            b->new_name[n] = '\0';
        }
    }
    if (gui_key(g, SDLK_BACKSPACE) && n > 0)
        b->new_name[--n] = '\0';
    if (gui_key(g, SDLK_ESCAPE))
        b->renaming = false;
    if (gui_key(g, SDLK_RETURN) || gui_key(g, SDLK_KP_ENTER))
        finish_rename(g, b, c);
}

/* The selected part: what it is, and its name to change. */
static void selected_panel(Gui *g, Board *b, const ClackChip *c, float x, float y, float w)
{
    const ClackPart *p = b->selected[0] ? clack_chip_find_part(c, b->selected) : NULL;
    if (!p)
        return;
    ui_text(g, x, y, TEXT_SMALL * 1.5f, C_DIM,
            p->kind == CLACK_PART_CHIP ? p->chip : clack_part_kind_name(p->kind));
    y += 18;
    float fh = 26;
    if (b->renaming) {
        ui_fill(g, x, y, w, fh, C_PAPER);
        ui_frame(g, x, y, w, fh, C_ACCENT);
        /* The end of a long name stays in view. */
        const char *shown = b->new_name;
        while (*shown && ui_text_width(shown, TEXT_NORMAL) > w - 14)
            shown++;
        ui_text(g, x + 4, y + 5, TEXT_NORMAL, C_INK, shown);
        if ((g->now_ms / 500) % 2 == 0) {
            float cx = x + 5 + ui_text_width(shown, TEXT_NORMAL);
            ui_fill(g, cx, y + 4, 2, fh - 8, C_INK);
        }
        y += fh + 4;
        if (ui_button(g, x, y, w / 2 - 2, 24, "OK", true))
            finish_rename(g, b, c);
        if (ui_button(g, x + w / 2 + 2, y, w / 2 - 2, 24, "Cancel", true))
            b->renaming = false;
    } else {
        const char *shown = p->name;
        while (*shown && ui_text_width(shown, TEXT_NORMAL) > w)
            shown++;
        ui_text(g, x, y + 5, TEXT_NORMAL, C_TEXT, shown);
        y += fh + 4;
        if (ui_button(g, x, y, w, 24, "Rename (F2)", true))
            start_rename(b, p);
    }
}

static void path_reset(Board *b);

static void toolbar(Gui *g, Board *b, const ClackChip *c)
{
    float x = 8, y = TOP + 10, w = TOOLBAR_W - 16;
    ui_fill(g, 0, TOP, TOOLBAR_W, (float)g->h - TOP, (Color){36, 37, 42, 255});
    static const char *const tools[] = {"Select", "Wire", "Delete"};
    for (int i = 0; i < 3; i++) {
        if (ui_toggle(g, x, y, w, 28, tools[i], b->tool == (Tool)i)) {
            b->tool = (Tool)i;
            path_reset(b);
        }
        y += 32;
    }
    y += 8;
    ui_text(g, x, y, TEXT_SMALL * 1.5f, C_DIM, "PARTS");
    y += 16;
    uint32_t era = g->s->project->career ? g->s->project->career->era : 6;
    for (size_t i = 0; i < sizeof palette / sizeof palette[0]; i++) {
        if (clack_part_kind_era(palette[i]) > era)
            continue;
        if (ui_toggle(g, x, y, w, 26, clack_part_kind_name(palette[i]),
                      b->tool == TOOL_PART && b->kind == palette[i])) {
            b->tool = TOOL_PART;
            b->kind = palette[i];
        }
        y += 29;
    }
    y += 6;
    ui_textf(g, x, y + 6, TEXT_SMALL * 1.5f, C_DIM, "poles %u", (unsigned)b->poles);
    if (ui_button(g, x + 96, y, 24, 24, "-", b->poles > 1))
        b->poles--;
    if (ui_button(g, x + 124, y, 24, 24, "+", b->poles < 4))
        b->poles++;
    y += 40;
    ClackBench *bench = &g->s->bench;
    bool powered = bench->sim && clack_sim_powered(bench->sim);
    if (ui_toggle(g, x, y, w, 40, powered ? "POWER: ON" : "POWER: OFF", powered)) {
        b->want_power = !powered;
        gui_do(g, powered ? "power.off" : "power.on", NULL);
    }
    selected_panel(g, b, c, x, y + 54, w);
}

static void place_part(Gui *g, Board *b, const ClackChip *c, long gx, long gy)
{
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "chip", c->name);
    cJSON_AddStringToObject(args, "kind", clack_part_kind_name(b->kind));
    cJSON *at = cJSON_AddArrayToObject(args, "at");
    cJSON_AddItemToArray(at, cJSON_CreateNumber((double)gx));
    cJSON_AddItemToArray(at, cJSON_CreateNumber((double)gy));
    if (b->kind == CLACK_PART_RELAY || b->kind == CLACK_PART_SWITCH ||
        b->kind == CLACK_PART_BUTTON)
        cJSON_AddNumberToObject(args, "poles", b->poles);
    cJSON *r = gui_cmd(g, "edit.part.place", args);
    if (r)
        snprintf(b->selected, sizeof b->selected, "%s",
                 cJSON_GetStringValue(cJSON_GetObjectItem(r, "part")));
    cJSON_Delete(r);
}

/* Works a switch or button on the live board. True if it was one. */
static bool operate(Gui *g, const ClackPart *p)
{
    ClackBench *bench = &g->s->bench;
    if (!bench->sim || !clack_sim_powered(bench->sim) ||
        (p->kind != CLACK_PART_SWITCH && p->kind != CLACK_PART_BUTTON))
        return false;
    bool button = false;
    uint32_t k = clack_elab_find_switch(bench->elab, p->name, &button);
    if (k == CLACK_NONE)
        return false;
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "path", p->name);
    if (button) {
        gui_do(g, "devices.button.press", args);
    } else {
        cJSON_AddBoolToObject(args, "on", !clack_sim_switch_on(bench->sim, k));
        gui_do(g, "devices.switch.set", args);
    }
    return true;
}

/* ------------------------------------------------------------------------ */
/* Drawing and rubbing out wires, square by square                           */

static void path_reset(Board *b)
{
    b->drawing = false;
    b->n_path = 0;
}

/* Grows the path towards square (tx, ty) one square at a time, across or
 * down, carrying on in the direction it was going; stepping back onto the
 * square before takes the last step back. */
static void path_extend(Board *b, long tx, long ty)
{
    for (int guard = 0; guard < 400 && b->n_path > 0; guard++) {
        long lx = b->path_x[b->n_path - 1], ly = b->path_y[b->n_path - 1];
        long dx = tx - lx, dy = ty - ly;
        if (dx == 0 && dy == 0)
            return;
        bool across = labs(dx) > labs(dy);
        if (b->n_path >= 2 && dx != 0 && dy != 0) {
            bool was_across = b->path_y[b->n_path - 2] == ly;
            across = was_across;
        }
        long nx = lx, ny = ly;
        if (across)
            nx += dx > 0 ? 1 : -1;
        else
            ny += dy > 0 ? 1 : -1;
        if (b->n_path >= 2 && b->path_x[b->n_path - 2] == nx && b->path_y[b->n_path - 2] == ny) {
            b->n_path--;
            continue;
        }
        if (b->n_path == MAX_PATH)
            return;
        b->path_x[b->n_path] = nx;
        b->path_y[b->n_path] = ny;
        b->n_path++;
    }
}

static void path_commit(Gui *g, Board *b, const ClackChip *c)
{
    if (b->n_path >= 2) {
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "chip", c->name);
        cJSON *pts = cJSON_AddArrayToObject(args, "points");
        for (int i = 0; i < b->n_path; i++) {
            /* Corners and ends only. */
            if (i > 0 && i + 1 < b->n_path) {
                bool straight = (b->path_x[i - 1] == b->path_x[i + 1]) ||
                                (b->path_y[i - 1] == b->path_y[i + 1]);
                if (straight)
                    continue;
            }
            cJSON *xy = cJSON_CreateArray();
            cJSON_AddItemToArray(xy, cJSON_CreateNumber((double)b->path_x[i]));
            cJSON_AddItemToArray(xy, cJSON_CreateNumber((double)b->path_y[i]));
            cJSON_AddItemToArray(pts, xy);
        }
        gui_do(g, "edit.wire.draw", args);
    }
    path_reset(b);
}

static void erase_at(Gui *g, const ClackChip *c, long x, long y)
{
    cJSON *r = gui_cmdf(g, "edit.wire.erase", "{\"chip\": \"%s\", \"at\": [%ld, %ld]}", c->name,
                        x, y);
    cJSON_Delete(r);
}

/* Rubs out every square from the last one done to (tx, ty). */
static void erase_to(Gui *g, Board *b, const ClackChip *c, long tx, long ty)
{
    for (int guard = 0; guard < 400 && (b->erase_x != tx || b->erase_y != ty); guard++) {
        long dx = tx - b->erase_x, dy = ty - b->erase_y;
        if (labs(dx) >= labs(dy))
            b->erase_x += dx > 0 ? 1 : -1;
        else
            b->erase_y += dy > 0 ? 1 : -1;
        erase_at(g, c, b->erase_x, b->erase_y);
    }
}

/* ------------------------------------------------------------------------ */
/* Input                                                                     */

static void canvas_input(Gui *g, Board *b, const ClackChip *c, bool typing)
{
    float cx0 = TOOLBAR_W, cy0 = TOP, cx1 = (float)g->w, cy1 = (float)g->h - INFO_H;
    bool in = g->mx >= cx0 && g->mx < cx1 && g->my >= cy0 && g->my < cy1 && !g->ui_hot;
    double gx = (g->mx - b->pan_x) / b->zoom, gy = (g->my - b->pan_y) / b->zoom;
    long rgx = lround(gx), rgy = lround(gy);

    /* Zoom around the mouse; pan with the right button or the arrow keys. */
    if (in && g->wheel != 0) {
        float nz = b->zoom * (g->wheel > 0 ? 1.15f : 1.0f / 1.15f);
        nz = nz < 6.0f ? 6.0f : nz > 80.0f ? 80.0f : nz;
        b->pan_x = g->mx - (float)gx * nz;
        b->pan_y = g->my - (float)gy * nz;
        b->zoom = nz;
    }
    if (g->right_pressed && (b->drawing || b->erasing)) {
        path_reset(b); /* right-click drops the wire being drawn */
        b->erasing = false;
    } else if (in && g->right_pressed) {
        b->panning = true;
        b->pan_mx = g->mx;
        b->pan_my = g->my;
    }
    if (b->panning) {
        if (!g->right_down) {
            b->panning = false;
        } else {
            b->pan_x += g->mx - b->pan_mx;
            b->pan_y += g->my - b->pan_my;
            b->pan_mx = g->mx;
            b->pan_my = g->my;
        }
    }
    bool keys = !b->renaming && !typing;
    float pan = 400.0f * g->dt;
    if (keys && gui_key(g, SDLK_LEFT))
        b->pan_x += pan * 8;
    if (keys && gui_key(g, SDLK_RIGHT))
        b->pan_x -= pan * 8;
    if (keys && gui_key(g, SDLK_UP))
        b->pan_y += pan * 8;
    if (keys && gui_key(g, SDLK_DOWN))
        b->pan_y -= pan * 8;
    if (keys && gui_key(g, SDLK_F2) && b->selected[0]) {
        const ClackPart *p = clack_chip_find_part(c, b->selected);
        if (p)
            start_rename(b, p);
        keys = false;
    }
    if (keys && gui_key(g, SDLK_ESCAPE)) {
        if (b->drawing) {
            path_reset(b);
        } else {
            b->selected[0] = '\0';
            b->tool = TOOL_SELECT;
        }
    }
    if (keys && (gui_key(g, SDLK_DELETE) || gui_key(g, SDLK_BACKSPACE)) && b->selected[0] &&
        clack_chip_find_part(c, b->selected)) {
        cJSON *r = gui_cmdf(g, "edit.part.delete",
                            "{\"chip\": \"%s\", \"part\": \"%s\", \"keep_wires\": true}", c->name,
                            b->selected);
        cJSON_Delete(r);
        b->selected[0] = '\0';
        return;
    }

    const ClackPart *under = in ? part_under(b, c, g->mx, g->my) : NULL;
    switch (b->tool) {
    case TOOL_SELECT:
        if (in && g->mouse_pressed) {
            bool shift = (g->mods & SDL_KMOD_SHIFT) != 0;
            if (under && !shift && operate(g, under)) {
                snprintf(b->selected, sizeof b->selected, "%s", under->name);
                break;
            }
            if (under) {
                snprintf(b->selected, sizeof b->selected, "%s", under->name);
                double pitch = (double)clack_form_pitch(c->form);
                b->dragging = true;
                b->drag_gx = (float)(gx - (double)under->at.x / pitch);
                b->drag_gy = (float)(gy - (double)under->at.y / pitch);
            } else {
                b->selected[0] = '\0';
            }
        }
        if (b->dragging && g->mouse_released) {
            b->dragging = false;
            const ClackPart *p = clack_chip_find_part(c, b->selected);
            if (p) {
                double pitch = (double)clack_form_pitch(c->form);
                long nx = lround(gx - b->drag_gx), ny = lround(gy - b->drag_gy);
                if (nx != lround((double)p->at.x / pitch) || ny != lround((double)p->at.y / pitch)) {
                    /* Wires stay where they were drawn. */
                    cJSON *r = gui_cmdf(g, "edit.part.move",
                                        "{\"chip\": \"%s\", \"part\": \"%s\", \"at\": [%ld, %ld], "
                                        "\"reroute\": false}",
                                        c->name, p->name, nx, ny);
                    cJSON_Delete(r);
                }
            }
        }
        break;
    case TOOL_PART:
        if (in && g->mouse_pressed && !under)
            place_part(g, b, c, rgx, rgy);
        break;
    case TOOL_WIRE:
        if (in && g->mouse_pressed) {
            b->drawing = true;
            b->n_path = 1;
            b->path_x[0] = rgx;
            b->path_y[0] = rgy;
        }
        if (b->drawing && g->mouse_down)
            path_extend(b, rgx, rgy);
        if (b->drawing && g->mouse_released) {
            path_extend(b, rgx, rgy);
            path_commit(g, b, c);
        }
        break;
    case TOOL_DELETE:
        if (in && g->mouse_pressed) {
            if (under) {
                cJSON *r = gui_cmdf(g, "edit.part.delete",
                                    "{\"chip\": \"%s\", \"part\": \"%s\", \"keep_wires\": true}",
                                    c->name, under->name);
                cJSON_Delete(r);
            } else {
                b->erasing = true;
                b->erase_x = rgx;
                b->erase_y = rgy;
                erase_at(g, c, rgx, rgy);
            }
        }
        if (b->erasing && g->mouse_down)
            erase_to(g, b, c, rgx, rgy);
        if (b->erasing && !g->mouse_down)
            b->erasing = false;
        break;
    }
}

/* ------------------------------------------------------------------------ */
/* Drawing wires                                                             */

/* Where wires meet, cross and end, worked out from the chip as the
 * elaborator joins them (design.md §4.3): a wire's end joins pins on that
 * spot and any wire running through or ending there; elsewhere wires only
 * cross. */
typedef struct {
    uint32_t *group;   /* per wire: the wires it is joined to share a group */
    int *value;        /* per group: the value of a pin it touches, or -1 */
} WireNets;

static bool on_piece(ClackPoint p, ClackPoint a, ClackPoint z)
{
    if (a.x == z.x)
        return p.x == a.x && p.y >= (a.y < z.y ? a.y : z.y) && p.y <= (a.y < z.y ? z.y : a.y);
    if (a.y == z.y)
        return p.y == a.y && p.x >= (a.x < z.x ? a.x : z.x) && p.x <= (a.x < z.x ? z.x : a.x);
    return false;
}

static bool on_wire(ClackPoint p, const ClackWire *w)
{
    for (uint32_t i = 0; i + 1 < w->n_pts; i++)
        if (on_piece(p, w->pts[i], w->pts[i + 1]))
            return true;
    return false;
}

static uint32_t find_group(uint32_t *g, uint32_t i)
{
    while (g[i] != i)
        i = g[i] = g[g[i]];
    return i;
}

static bool wire_nets(const ClackChip *c, const ScreenPin *pins, uint32_t np, WireNets *wn)
{
    uint32_t n = c->n_wires;
    wn->group = malloc(((size_t)n + 1) * sizeof *wn->group);
    wn->value = malloc(((size_t)n + 1) * sizeof *wn->value);
    if (!wn->group || !wn->value)
        return false;
    for (uint32_t i = 0; i < n; i++) {
        wn->group[i] = i;
        wn->value[i] = -1;
    }
    for (uint32_t i = 0; i < n; i++) {
        const ClackWire *w = &c->wires[i];
        if (w->n_pts < 2)
            continue;
        for (int end = 0; end < 2; end++) {
            ClackPoint p = w->pts[end ? w->n_pts - 1 : 0];
            for (uint32_t k = 0; k < n; k++)
                if (k != i && on_wire(p, &c->wires[k]))
                    wn->group[find_group(wn->group, i)] = find_group(wn->group, k);
        }
    }
    for (uint32_t i = 0; i < n; i++) {
        const ClackWire *w = &c->wires[i];
        if (w->n_pts < 2)
            continue;
        uint32_t gi = find_group(wn->group, i);
        for (int end = 0; end < 2; end++) {
            const ScreenPin *sp = pin_at(pins, np, w->pts[end ? w->n_pts - 1 : 0]);
            if (sp && sp->value > wn->value[gi])
                wn->value[gi] = sp->value;
        }
    }
    return true;
}

static void draw_wires(Gui *g, const Board *b, const ClackChip *c, const ScreenPin *pins,
                       uint32_t np)
{
    WireNets wn = {0};
    double pitch = (double)clack_form_pitch(c->form);
    float ww = b->zoom * 0.16f < 2.0f ? 2.0f : b->zoom * 0.16f;
    Color paper = {236, 232, 218, 255};
    if (!wire_nets(c, pins, np, &wn)) {
        free(wn.group);
        free(wn.value);
        return;
    }
#define WX(p) sx(b, (double)(p).x / pitch)
#define WY(p) sy(b, (double)(p).y / pitch)
    for (uint32_t i = 0; i < c->n_wires; i++) {
        const ClackWire *w = &c->wires[i];
        Color col = value_color(wn.value[find_group(wn.group, i)]);
        for (uint32_t k = 0; k + 1 < w->n_pts; k++)
            ui_thick_line(g, WX(w->pts[k]), WY(w->pts[k]), WX(w->pts[k + 1]), WY(w->pts[k + 1]),
                          ww, col);
        /* Round the corners off. */
        for (uint32_t k = 1; k + 1 < w->n_pts; k++)
            ui_fill(g, WX(w->pts[k]) - ww * 0.5f, WY(w->pts[k]) - ww * 0.5f, ww, ww, col);
    }
    /* Crossings: the wire running down goes under, with a gap either side. */
    for (uint32_t i = 0; i < c->n_wires; i++) {
        const ClackWire *wa = &c->wires[i];
        for (uint32_t ka = 0; ka + 1 < wa->n_pts; ka++) {
            ClackPoint a0 = wa->pts[ka], a1 = wa->pts[ka + 1];
            if (a0.x != a1.x || a0.y == a1.y)
                continue; /* only pieces running down */
            for (uint32_t j = 0; j < c->n_wires; j++) {
                const ClackWire *wb = &c->wires[j];
                for (uint32_t kb = 0; kb + 1 < wb->n_pts; kb++) {
                    ClackPoint b0 = wb->pts[kb], b1 = wb->pts[kb + 1];
                    if (b0.y != b1.y || b0.x == b1.x)
                        continue;
                    ClackPoint x = {a0.x, b0.y};
                    bool inside_a = x.y > (a0.y < a1.y ? a0.y : a1.y) && x.y < (a0.y < a1.y ? a1.y : a0.y);
                    bool inside_b = x.x > (b0.x < b1.x ? b0.x : b1.x) && x.x < (b0.x < b1.x ? b1.x : b0.x);
                    if (!inside_a || !inside_b)
                        continue;
                    float px = WX(x), py = WY(x), gap = b->zoom * 0.32f;
                    Color col = value_color(wn.value[find_group(wn.group, j)]);
                    ui_fill(g, px - ww, py - gap, ww * 2, gap * 2, paper);
                    ui_thick_line(g, px - gap * 1.2f, py, px + gap * 1.2f, py, ww, col);
                    /* The bridge's kerbs. */
                    Color kerb = {120, 116, 104, 255};
                    ui_line(g, px - ww, py - gap, px + ww, py - gap, kerb);
                    ui_line(g, px - ww, py + gap, px + ww, py + gap, kerb);
                }
            }
        }
    }
    /* Junctions get a dot; loose ends a ring. */
    for (uint32_t i = 0; i < c->n_wires; i++) {
        const ClackWire *w = &c->wires[i];
        if (w->n_pts < 2)
            continue;
        for (int end = 0; end < 2; end++) {
            ClackPoint p = w->pts[end ? w->n_pts - 1 : 0];
            int arms = 0;
            for (uint32_t k = 0; k < c->n_wires; k++) {
                const ClackWire *o = &c->wires[k];
                for (uint32_t q = 0; q + 1 < o->n_pts; q++)
                    if (on_piece(p, o->pts[q], o->pts[q + 1]))
                        arms += (o->pts[q].x == p.x && o->pts[q].y == p.y) ||
                                        (o->pts[q + 1].x == p.x && o->pts[q + 1].y == p.y)
                                    ? 1
                                    : 2;
            }
            /* A corner of another wire counts twice above, once per piece. */
            bool pin = pin_at(pins, np, p) != NULL;
            Color col = value_color(wn.value[find_group(wn.group, i)]);
            if (arms + (pin ? 1 : 0) >= 3)
                ui_circle(g, WX(p), WY(p), ww * 1.4f, col, true);
            else if (arms == 1 && !pin)
                ui_circle(g, WX(p), WY(p), ww * 1.1f, col, false);
        }
    }
#undef WX
#undef WY
    free(wn.group);
    free(wn.value);
}

/* Abstract nets (from chip files, no wires drawn yet): thin dashed lines
 * across and down from the net's first pin to the others. */
static void dashed(Gui *g, float x0, float y0, float x1, float y1, Color c)
{
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    for (float t = 0; t < len; t += 10) {
        float e = t + 6 < len ? t + 6 : len;
        ui_line(g, x0 + dx * t / len, y0 + dy * t / len, x0 + dx * e / len, y0 + dy * e / len, c);
    }
}

static void draw_nets(Gui *g, const ClackChip *c, const ScreenPin *pins, uint32_t np)
{
    for (uint32_t i = 0; i < c->n_nets; i++) {
        const ClackNet *net = &c->nets[i];
        const ScreenPin *first = NULL;
        for (uint32_t k = 0; k < net->n_eps; k++) {
            char path[CLACK_NAME_MAX * 2];
            if (net->eps[k].part)
                snprintf(path, sizeof path, "%s.%s", net->eps[k].part, net->eps[k].pin);
            else
                snprintf(path, sizeof path, "%s", net->eps[k].pin);
            const ScreenPin *sp = NULL;
            for (uint32_t q = 0; q < np && !sp; q++)
                if (strcmp(pins[q].path, path) == 0)
                    sp = &pins[q];
            if (!sp)
                continue;
            if (!first) {
                first = sp;
                continue;
            }
            Color col = value_color(sp->value);
            dashed(g, first->x, first->y, sp->x, first->y, col);
            dashed(g, sp->x, first->y, sp->x, sp->y, col);
        }
    }
}

/* ------------------------------------------------------------------------ */
/* The board                                                                 */

/* Draws chip `c` in the view's rectangle: paper ruled in squares, a pin in
 * the middle of each, then parts, wires and pins. Fills pins[]. */
static uint32_t draw_view(Gui *g, const Board *b, const ClackChip *c, ScreenPin *pins,
                          uint32_t max)
{
    float x0 = b->vx, y0 = b->vy, x1 = b->vx + b->vw, y1 = b->vy + b->vh;
    SDL_Rect clip = {(int)x0, (int)y0, (int)b->vw, (int)b->vh};
    SDL_SetRenderClipRect(g->r, &clip);
    ui_fill(g, x0, y0, b->vw, b->vh, (Color){236, 232, 218, 255});
    if (b->zoom >= 8) {
        long gx0 = (long)floorf((x0 - b->pan_x) / b->zoom) - 1;
        long gx1 = (long)ceilf((x1 - b->pan_x) / b->zoom) + 1;
        long gy0 = (long)floorf((y0 - b->pan_y) / b->zoom) - 1;
        long gy1 = (long)ceilf((y1 - b->pan_y) / b->zoom) + 1;
        for (long gx = gx0; gx <= gx1; gx++)
            ui_line(g, sx(b, (double)gx + 0.5), y0, sx(b, (double)gx + 0.5), y1,
                    (gx + 1) % 5 ? (Color){224, 219, 202, 255} : (Color){210, 204, 185, 255});
        for (long gy = gy0; gy <= gy1; gy++)
            ui_line(g, x0, sy(b, (double)gy + 0.5), x1, sy(b, (double)gy + 0.5),
                    (gy + 1) % 5 ? (Color){224, 219, 202, 255} : (Color){210, 204, 185, 255});
    }
    uint32_t np = screen_pins(g, b, c, pins, max);
    for (uint32_t i = 0; i < c->n_parts; i++)
        if (c->parts[i].placed)
            draw_part(g, b, c, &c->parts[i], pins, np);
    draw_wires(g, b, c, pins, np);
    draw_nets(g, c, pins, np);
    for (uint32_t i = 0; i < np; i++)
        ui_circle(g, pins[i].x, pins[i].y, b->zoom >= 20 ? 3.5f : 2.5f, value_color(pins[i].value),
                  true);
    SDL_SetRenderClipRect(g->r, NULL);
    return np;
}


static void square(Gui *g, const Board *b, long x, long y, Color c)
{
    float h = b->zoom * 0.5f;
    ui_frame(g, sx(b, (double)x) - h, sy(b, (double)y) - h, b->zoom, b->zoom, c);
}

void board_frame(Gui *g)
{
    Board *b = board(g);
    ClackChip *c = b ? board_chip(g) : NULL;
    if (!c) {
        ui_text(g, 40, 80, TEXT_NORMAL, C_TEXT, "No board.");
        return;
    }
    b->vx = TOOLBAR_W;
    b->vy = TOP;
    b->vw = (float)g->w - TOOLBAR_W;
    b->vh = (float)g->h - INFO_H - TOP;
    b->design = g->s->project->design;
    b->still = false;
    if (!b->centred) {
        fit_view(b, c);
        b->centred = true;
    }
    open_bench(g, b, c);
    run_bench(g, b);

    /* The drawing board fills the space beside the toolbar. */
    float cx0 = TOOLBAR_W, cy1 = (float)g->h - INFO_H;
    static ScreenPin pins[4096];
    uint32_t np = draw_view(g, b, c, pins, 4096);

    /* Typing a name takes the keys before the board's shortcuts see them. */
    bool typing = b->renaming;
    rename_input(g, b, c);
    toolbar(g, b, c);
    canvas_input(g, b, c, typing);

    /* What the mouse would do: the wire being drawn, the square under it,
     * the part being placed or moved. */
    bool over = g->mx > TOOLBAR_W && g->my > TOP && g->my < cy1;
    long mgx = lround((g->mx - b->pan_x) / b->zoom), mgy = lround((g->my - b->pan_y) / b->zoom);
    if (b->tool == TOOL_WIRE && b->drawing) {
        float ww = b->zoom * 0.16f < 2.0f ? 2.0f : b->zoom * 0.16f;
        for (int i = 0; i + 1 < b->n_path; i++)
            ui_thick_line(g, sx(b, (double)b->path_x[i]), sy(b, (double)b->path_y[i]),
                          sx(b, (double)b->path_x[i + 1]), sy(b, (double)b->path_y[i + 1]), ww,
                          C_ACCENT);
        for (int i = 0; i < b->n_path; i++)
            square(g, b, b->path_x[i], b->path_y[i], (Color){200, 150, 60, 120});
    }
    if ((b->tool == TOOL_WIRE || b->tool == TOOL_DELETE) && over) {
        square(g, b, mgx, mgy, b->tool == TOOL_DELETE ? C_RED : C_ACCENT);
        int64_t pitch = clack_form_pitch(c->form);
        const ScreenPin *sp = pin_at(pins, np, (ClackPoint){mgx * pitch, mgy * pitch});
        if (sp)
            ui_text(g, sp->x + b->zoom * 0.5f + 2, sp->y - b->zoom * 0.5f - 10,
                    TEXT_SMALL * 1.5f, C_INK, sp->path);
    }
    if (b->tool == TOOL_PART && over) {
        ClackPart ghost = {.kind = b->kind, .poles = b->poles, .placed = true};
        int64_t pitch = clack_form_pitch(c->form);
        ghost.at = (ClackPoint){mgx * pitch, mgy * pitch};
        float x0, y0, x1, y1;
        part_rect(b, c, &ghost, &x0, &y0, &x1, &y1);
        ui_frame(g, x0, y0, x1 - x0, y1 - y0, C_ACCENT);
        ui_text(g, x0, y1 + 3, TEXT_SMALL * 1.5f, C_INK, clack_part_kind_name(b->kind));
    }
    if (b->dragging) {
        const ClackPart *p = clack_chip_find_part(c, b->selected);
        if (p) {
            double gx = (g->mx - b->pan_x) / b->zoom, gy = (g->my - b->pan_y) / b->zoom;
            ClackPart ghost = *p;
            int64_t pitch = clack_form_pitch(c->form);
            ghost.at = (ClackPoint){lround(gx - b->drag_gx) * pitch, lround(gy - b->drag_gy) * pitch};
            float x0, y0, x1, y1;
            part_rect(b, c, &ghost, &x0, &y0, &x1, &y1);
            ui_frame(g, x0, y0, x1 - x0, y1 - y0, C_ACCENT);
        }
    }

    /* Information. */
    float iy = cy1;
    ui_fill(g, cx0, iy, (float)g->w - cx0, INFO_H, (Color){36, 37, 42, 255});
    ClackBench *bench = &g->s->bench;
    char cost[32] = "";
    const ClackCareer *career = g->s->project->career;
    if (career)
        clack_format_money(cost, sizeof cost,
                           clack_career_parts_cost(career->data, g->s->project->design, c->name));
    uint32_t errors = bench->elab ? clack_elab_error_count(bench->elab) : 0;
    ui_textf(g, cx0 + 10, iy + 8, TEXT_NORMAL, C_TEXT, "%s   %u parts   %u wires%s%s%s", c->name,
             (unsigned)c->n_parts, (unsigned)c->n_wires, career ? "   parts cost $" : "", cost,
             errors ? "   (has errors)" : "");
    static const char *const hints[] = {
        "Click a switch to work it. Drag parts to move them (Shift for switches). F2 renames.",
        "Drag to draw a wire. Turning on a wire or passing a pin joins; straight over crosses.",
        "Click a part to delete it. Click or drag along a wire to rub it out.",
        "Click on the board to place the part. Esc to stop.",
    };
    ui_text(g, cx0 + 10, iy + 34, TEXT_SMALL * 1.5f, C_DIM, hints[b->tool]);
    if (bench->sim) {
        uint64_t t = clack_sim_time(bench->sim);
        ui_textf(g, (float)g->w - 200, iy + 8, TEXT_NORMAL, C_DIM, "t=%.3fs",
                 (double)t / 1e12);
    }
}

/* ------------------------------------------------------------------------ */
/* A built machine                                                           */

void board_machine_view(Gui *g, const char *machine, const char *chip, float x, float y,
                        float w, float h)
{
    if (!g->machine_view) {
        g->machine_view = calloc(1, sizeof *g->machine_view);
        if (!g->machine_view)
            return;
    }
    Board *b = g->machine_view;
    const ClackTestText *snap = clack_textset_find(&g->s->project->machines, machine);
    if (!snap) {
        ui_text(g, x, y, TEXT_SMALL * 1.5f, C_DIM, "No design kept for this machine.");
        return;
    }
    /* Parse the frozen design again only when it is another one. */
    bool moved = b->vx != x || b->vy != y || b->vw != w || b->vh != h;
    if (!b->frozen_text || strcmp(b->frozen_text, snap->text) != 0 ||
        strcmp(b->frozen_machine, machine) != 0) {
        clack_design_free(b->frozen);
        free(b->frozen_text);
        b->frozen = clack_design_new();
        b->frozen_text = malloc(strlen(snap->text) + 1);
        if (b->frozen_text)
            memcpy(b->frozen_text, snap->text, strlen(snap->text) + 1);
        snprintf(b->frozen_machine, sizeof b->frozen_machine, "%s", machine);
        ClackChip **chips = NULL;
        uint32_t n = 0;
        ClackParseError pe;
        if (b->frozen && clack_chipfile_parse(snap->text, &chips, &n, &pe)) {
            for (uint32_t i = 0; i < n; i++)
                clack_design_put(b->frozen, chips[i]);
            free(chips);
        }
        b->centred = false;
    }
    const ClackChip *c = b->frozen ? clack_design_find(b->frozen, chip) : NULL;
    if (!c) {
        ui_text(g, x, y, TEXT_SMALL * 1.5f, C_DIM, "This machine's design can't be read.");
        return;
    }
    b->vx = x;
    b->vy = y;
    b->vw = w;
    b->vh = h;
    b->design = b->frozen;
    b->still = true;
    if (!b->centred || moved) {
        fit_view(b, c);
        b->centred = true;
    }
    /* Zoom around the mouse and pan with the right button, as on the board. */
    bool in = g->mx >= x && g->mx < x + w && g->my >= y && g->my < y + h && !g->ui_hot;
    if (in && g->wheel != 0) {
        double gx = (g->mx - b->pan_x) / b->zoom, gy = (g->my - b->pan_y) / b->zoom;
        float nz = b->zoom * (g->wheel > 0 ? 1.15f : 1.0f / 1.15f);
        nz = nz < 4.0f ? 4.0f : nz > 80.0f ? 80.0f : nz;
        b->pan_x = g->mx - (float)gx * nz;
        b->pan_y = g->my - (float)gy * nz;
        b->zoom = nz;
    }
    if (in && g->right_pressed) {
        b->panning = true;
        b->pan_mx = g->mx;
        b->pan_my = g->my;
    }
    if (b->panning) {
        if (!g->right_down) {
            b->panning = false;
        } else {
            b->pan_x += g->mx - b->pan_mx;
            b->pan_y += g->my - b->pan_my;
            b->pan_mx = g->mx;
            b->pan_my = g->my;
        }
    }
    static ScreenPin pins[4096];
    draw_view(g, b, c, pins, 4096);
    ui_frame(g, x, y, w, h, (Color){90, 90, 100, 255});
}
