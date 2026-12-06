/* The grants and machines screens. */
#include <stdio.h>
#include <string.h>

#include "gui_internal.h"
#include "sheet.h"

#define TOP 40.0f

/* The design's chips, for choosing one. */
static const char *chip_choice(Gui *g, int *sel)
{
    const ClackDesign *d = g->s->project->design;
    if (!d->n_chips)
        return NULL;
    if (*sel < 0)
        *sel = (int)d->n_chips - 1;
    if (*sel >= (int)d->n_chips)
        *sel = 0;
    return d->chips[*sel]->name;
}

/* A "< NAME >" chooser. */
static void chooser(Gui *g, float x, float y, float w, const char *label, const char *value,
                    int *sel)
{
    ui_text(g, x, y + 8, TEXT_NORMAL, C_DIM, label);
    float lx = x + ui_text_width(label, TEXT_NORMAL) + 10;
    if (ui_button(g, lx, y, 28, 30, "<", true))
        (*sel)--;
    ui_fill(g, lx + 32, y, w - (lx - x) - 64, 30, (Color){30, 31, 36, 255});
    ui_text(g, lx + 40, y + 8, TEXT_NORMAL, C_TEXT, value ? value : "(none)");
    if (ui_button(g, x + w - 28, y, 28, 30, ">", true))
        (*sel)++;
}

/* ------------------------------------------------------------------------ */
/* Grants                                                                    */

void grants_frame(Gui *g)
{
    ClackCareer *c = g->s->project->career;
    if (!c)
        return;
    const ClackCareerData *d = c->data;
    float lw = 330;
    ui_fill(g, 0, TOP, lw, (float)g->h - TOP, (Color){36, 37, 42, 255});
    ui_text(g, 14, TOP + 14, TEXT_NORMAL, C_TEXT, "Grants");
    float y = TOP + 40;
    y += ui_text_wrapped(g, 14, y, lw - 28, TEXT_SMALL * 1.5f, C_DIM,
                         "Paid once, for showing a component working on the drawing board.") +
         12;
    if (g->grant_sel >= (int)d->n_grants)
        g->grant_sel = 0;
    for (uint32_t i = 0; i < d->n_grants; i++) {
        const ClackGrant *gr = &d->grants[i];
        char label[96], pay[32];
        clack_format_money(pay, sizeof pay, gr->pay);
        snprintf(label, sizeof label, "%s%s", c->grant_paid[i] ? "[paid] " : "", gr->title);
        if (ui_toggle(g, 10, y, lw - 20, 30, label, g->grant_sel == (int)i))
            g->grant_sel = (int)i;
        y += 34;
    }
    if (!d->n_grants)
        return;
    const ClackGrant *gr = &d->grants[g->grant_sel];
    float x = lw + 24, w = (float)g->w - x - 24;
    y = TOP + 18;
    ui_text(g, x, y, TEXT_LARGE, C_TEXT, gr->title);
    y += 34;
    char pay[32];
    clack_format_money(pay, sizeof pay, gr->pay);
    ui_textf(g, x, y, TEXT_NORMAL, C_ACCENT, "$%s from the %s", pay, gr->giver);
    y += 30;
    if (gr->era > c->era) {
        ui_textf(g, x, y, TEXT_NORMAL, C_DIM, "Opens in era %u.", (unsigned)gr->era);
        y += 30;
    }
    y += ui_text_wrapped(g, x, y, w, TEXT_NORMAL, C_TEXT, gr->brief) + 14;
    int *shown = &g->hints_shown[g->grant_sel % 16];
    for (int i = 0; i < *shown && i < (int)gr->n_hints; i++)
        y += ui_text_wrapped(g, x + 16, y, w - 16, TEXT_NORMAL, (Color){180, 200, 230, 255},
                             gr->hints[i]) + 8;
    if (*shown < (int)gr->n_hints) {
        if (ui_button(g, x, y, 180, 30, "Show a hint", true))
            (*shown)++;
        y += 40;
    }
    y += 10;
    if (c->grant_paid[g->grant_sel]) {
        ui_text(g, x, y, TEXT_NORMAL, C_GREEN, "Received. Thank you for your work.");
        y += 34;
        ui_text_wrapped(g, x, y, w, TEXT_NORMAL, C_DIM, gr->note);
        return;
    }
    const char *chip = chip_choice(g, &g->grant_chip);
    chooser(g, x, y, 460, "Chip:", chip, &g->grant_chip);
    chip = chip_choice(g, &g->grant_chip);
    if (ui_button(g, x + 480, y, 160, 30, "Submit", chip && gr->era <= c->era)) {
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "grant", gr->id);
        cJSON_AddStringToObject(args, "chip", chip);
        cJSON *r = gui_cmd(g, "career.grant.submit", args);
        if (r)
            gui_status(g, false, "The %s accepts your %s: %s.", gr->giver, chip,
                       cJSON_GetStringValue(cJSON_GetObjectItem(r, "paid_text")));
        cJSON_Delete(r);
    }
    y += 44;
    ui_text_wrapped(g, x, y, w, TEXT_SMALL * 1.5f, C_DIM,
                    "Build the chip on the drawing board (or as its own chip), then submit it: "
                    "the grant's test bench drives its pins and checks the outputs. Designing "
                    "is free; nothing needs to be bought.");
}

/* ------------------------------------------------------------------------ */
/* Machines and coding sheets                                                */

static const char *default_sheet = "sheet ADD4\n"
                                   "  input  a   : switches S0..S3, binary, lsb first\n"
                                   "  input  b   : switches S4..S7, binary, lsb first\n"
                                   "  output sum : lamps L0..L4, binary, lsb first\n"
                                   "end\n";

static void load_sheet(Gui *g)
{
    const ClackTextSet *sheets = &g->s->project->sheets;
    if (!sheets->n) {
        snprintf(g->sheet_name, sizeof g->sheet_name, "ADD4");
        ui_text_area_set(&g->sheet_text, default_sheet);
        return;
    }
    if (g->sheet_sel < 0)
        g->sheet_sel = (int)sheets->n - 1;
    if (g->sheet_sel >= (int)sheets->n)
        g->sheet_sel = 0;
    snprintf(g->sheet_name, sizeof g->sheet_name, "%s", sheets->items[g->sheet_sel].name);
    ui_text_area_set(&g->sheet_text, sheets->items[g->sheet_sel].text);
}

void machines_frame(Gui *g)
{
    ClackCareer *c = g->s->project->career;
    if (!c)
        return;
    const ClackCareerData *d = c->data;
    float lx = 20, lw = (float)g->w * 0.5f - 30, y = TOP + 16;
    char m[32];

    /* Building. */
    ui_text(g, lx, y, TEXT_LARGE, C_TEXT, "Machines");
    y += 36;
    const char *top = g->s->project->top;
    int64_t cost = top ? clack_career_parts_cost(d, g->s->project->design, top) : 0;
    clack_format_money(m, sizeof m, cost);
    ui_textf(g, lx, y, TEXT_NORMAL, C_DIM, "The board (%s): parts $%s", top ? top : "none", m);
    y += 26;
    if (ui_button(g, lx, y, 200, 30, "Build it", top && c->money >= cost)) {
        char name[32];
        for (unsigned n = 1;; n++) {
            snprintf(name, sizeof name, "M%u", n);
            if (clack_career_find_machine(c, name) < 0)
                break;
        }
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "name", name);
        if (gui_do(g, "career.machine.build", args))
            g->machine_sel = (int)c->n_machines - 1;
    }
    y += 40;
    y += ui_text_wrapped(g, lx, y, lw, TEXT_SMALL * 1.5f, C_DIM,
                    "Building buys the board's parts and freezes a copy of its design. "
                    "Commissioning runs sample jobs through it the way an operator would, "
                    "following a coding sheet; once every sample comes out right, operators "
                    "can run it for pay.") +
         12;
    for (uint32_t i = 0; i < c->n_machines; i++) {
        const ClackMachine *mc = &c->machines[i];
        char label[160];
        if (mc->commissioned)
            snprintf(label, sizeof label, "%s: %s, %.1fs a job, %u done", mc->name,
                     d->jobs[mc->job].id, (double)mc->ms_per_job / 1000.0, (unsigned)mc->done);
        else
            snprintf(label, sizeof label, "%s: not commissioned", mc->name);
        if (ui_toggle(g, lx, y, lw, 30, label, g->machine_sel == (int)i))
            g->machine_sel = (int)i;
        y += 34;
    }

    /* Commissioning. */
    if (c->n_machines) {
        y += 10;
        if (g->machine_sel >= (int)c->n_machines || g->machine_sel < 0)
            g->machine_sel = 0;
        /* Machine work open in this era. */
        int jobs[16], nj = 0;
        for (uint32_t j = 0; j < d->n_jobs && nj < 16; j++)
            if (d->jobs[j].requires == CLACK_REQ_MACHINE && d->jobs[j].era <= c->era)
                jobs[nj++] = (int)j;
        if (nj) {
            if (g->job_sel < 0)
                g->job_sel = nj - 1;
            if (g->job_sel >= nj)
                g->job_sel = 0;
            const ClackJobType *jt = &d->jobs[jobs[g->job_sel]];
            chooser(g, lx, y, lw, "Job:", jt->title, &g->job_sel);
            y += 38;
            const ClackMachine *mc = &c->machines[g->machine_sel];
            char label[96];
            snprintf(label, sizeof label, "Commission %s with sheet %s", mc->name, g->sheet_name);
            if (ui_button(g, lx, y, lw, 34, label, g->s->project->sheets.n > 0)) {
                cJSON *args = cJSON_CreateObject();
                cJSON_AddStringToObject(args, "machine", mc->name);
                cJSON_AddStringToObject(args, "sheet", g->sheet_name);
                cJSON_AddStringToObject(args, "job", jt->id);
                cJSON *r = gui_cmd(g, "career.machine.commission", args);
                if (r) {
                    snprintf(g->commission_result, sizeof g->commission_result,
                             "%d of %d samples right, %s a job.",
                             (int)cJSON_GetNumberValue(cJSON_GetObjectItem(r, "right")),
                             (int)cJSON_GetNumberValue(cJSON_GetObjectItem(r, "samples")),
                             cJSON_GetStringValue(cJSON_GetObjectItem(r, "time_per_job_text")));
                    cJSON_Delete(r);
                } else {
                    snprintf(g->commission_result, sizeof g->commission_result, "%s", g->status);
                }
            }
            y += 44;
            if (g->commission_result[0])
                y += ui_text_wrapped(g, lx, y, lw, TEXT_NORMAL, C_TEXT, g->commission_result);
        }
        /* The machine as it was built. */
        const ClackMachine *mc = &c->machines[g->machine_sel];
        y += 12;
        ui_textf(g, lx, y, TEXT_SMALL * 1.5f, C_DIM, "%s as built (chip %s):", mc->name, mc->chip);
        y += 18;
        if ((float)g->h - 20 - y > 80)
            board_machine_view(g, mc->name, mc->chip, lx, y, lw, (float)g->h - 20 - y);
    }

    /* The coding sheet editor. */
    float rx = (float)g->w * 0.5f + 10, rw = (float)g->w - rx - 20;
    y = TOP + 16;
    ui_text(g, rx, y, TEXT_LARGE, C_TEXT, "Coding sheet");
    y += 36;
    if (!g->sheet_name[0])
        load_sheet(g);
    const ClackTextSet *sheets = &g->s->project->sheets;
    int before = g->sheet_sel;
    chooser(g, rx, y, rw - 170, "Sheet:", g->sheet_name, &g->sheet_sel);
    if (before != g->sheet_sel)
        load_sheet(g);
    if (ui_button(g, rx + rw - 160, y, 160, 30, "Save sheet", true)) {
        /* The sheet's own name, from its first line. */
        ClackSheet sh;
        ClackParseError pe;
        if (!clack_sheet_parse(g->sheet_text.text, &sh, &pe)) {
            gui_status(g, true, "Line %u: %s", (unsigned)pe.line, pe.message);
        } else {
            cJSON *args = cJSON_CreateObject();
            cJSON_AddStringToObject(args, "name", sh.name);
            cJSON_AddStringToObject(args, "text", g->sheet_text.text);
            if (gui_do(g, "career.sheet.write", args)) {
                snprintf(g->sheet_name, sizeof g->sheet_name, "%s", sh.name);
                for (uint32_t i = 0; i < sheets->n; i++)
                    if (strcmp(sheets->items[i].name, sh.name) == 0)
                        g->sheet_sel = (int)i;
                gui_status(g, false, "Sheet %s saved.", sh.name);
            }
        }
    }
    y += 40;
    float th = (float)g->h - y - 120;
    ui_text_area(g, &g->sheet_text, rx, y, rw, th);
    ui_text_wrapped(g, rx, y + th + 10, rw, TEXT_SMALL * 1.5f, C_DIM,
                    "input NAME : switches S0..S3, binary, lsb first   (one per number on the "
                    "page)\noutput NAME : lamps L0..L4, binary, lsb first   (the answer)\n"
                    "start : press GO, wait 1s   (optional)");
}
