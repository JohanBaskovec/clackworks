/* Career mode: building machines and commissioning them (see career.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "career.h"
#include "career_internal.h"
#include "chipfile.h"
#include "elaborate.h"
#include "sheet.h"
#include "strbuf.h"

#define MS_PS UINT64_C(1000000000)

int32_t clack_career_find_machine(const ClackCareer *c, const char *name)
{
    for (uint32_t i = 0; i < c->n_machines; i++)
        if (strcmp(c->machines[i].name, name) == 0)
            return (int32_t)i;
    return -1;
}

static int64_t part_price(const ClackCareerData *d, ClackPartKind kind)
{
    for (uint32_t i = 0; i < d->n_prices; i++)
        if (d->prices[i].kind == kind)
            return d->prices[i].price;
    return 0;
}

static int64_t cost_of(const ClackCareerData *d, const ClackDesign *design, const ClackChip *c,
                       uint32_t depth)
{
    if (!c || depth > 64)
        return 0;
    int64_t sum = 0;
    for (uint32_t i = 0; i < c->n_parts; i++) {
        const ClackPart *p = &c->parts[i];
        if (p->kind == CLACK_PART_CHIP)
            sum += cost_of(d, design, clack_design_find(design, p->chip), depth + 1);
        else
            sum += part_price(d, p->kind);
    }
    return sum;
}

int64_t clack_career_parts_cost(const ClackCareerData *d, const ClackDesign *design,
                                const char *chip)
{
    return cost_of(d, design, clack_design_find(design, chip), 0);
}

/* Contained chips first, each once. */
static bool collect(const ClackDesign *design, const ClackChip *c, const ClackChip **list,
                    uint32_t *n, uint32_t depth)
{
    if (!c || depth > 64)
        return true;
    for (uint32_t i = 0; i < *n; i++)
        if (list[i] == c)
            return true;
    for (uint32_t i = 0; i < c->n_parts; i++)
        if (c->parts[i].kind == CLACK_PART_CHIP)
            collect(design, clack_design_find(design, c->parts[i].chip), list, n, depth + 1);
    for (uint32_t i = 0; i < *n; i++) /* a cycle may have added it meanwhile */
        if (list[i] == c)
            return true;
    list[(*n)++] = c;
    return true;
}

char *clack_career_snapshot(const ClackDesign *design, const char *chip)
{
    const ClackChip **list = calloc(design->n_chips + 1, sizeof *list);
    if (!list)
        return NULL;
    uint32_t n = 0;
    collect(design, clack_design_find(design, chip), list, &n, 0);
    ClackStrBuf sb;
    clack_sb_init(&sb);
    bool ok = true;
    for (uint32_t i = 0; ok && i < n; i++) {
        char *text = clack_chipfile_write(list[i]);
        ok = text != NULL;
        if (text) {
            if (i)
                clack_sb_append_char(&sb, '\n');
            clack_sb_append(&sb, text);
        }
        free(text);
    }
    free(list);
    char *out = clack_sb_take(&sb);
    if (!ok) {
        free(out);
        return NULL;
    }
    return out;
}

bool clack_career_build(ClackCareer *c, const ClackDesign *design, const char *chip,
                        const char *name, char **snapshot, uint32_t *machine_id,
                        ClackCareerError *err)
{
    memset(err, 0, sizeof *err);
    *snapshot = NULL;
    if (c->era < 1)
        return clack_career_refuse(err, "not_available",
                                   "machines are built from parts, which come with era 1");
    if (!clack_design_find(design, chip))
        return clack_career_refuse(err, "not_found", "there is no chip named %s", chip);
    if (!clack_is_name(name) || strlen(name) >= sizeof c->machines->name)
        return clack_career_refuse(err, "invalid", "'%s' is not a valid machine name", name);
    if (clack_career_find_machine(c, name) >= 0)
        return clack_career_refuse(err, "already_exists", "there is already a machine named %s",
                                   name);
    if (strlen(chip) >= sizeof c->machines->chip)
        return clack_career_refuse(err, "invalid", "chip name too long");
    ClackPartKind bad = clack_career_illegal_part(design, chip, c->era);
    if (bad != CLACK_PART_KIND_COUNT)
        return clack_career_refuse(err, "not_era_legal", "chip %s uses %s, which belongs to era %u",
                                   chip, clack_part_kind_name(bad),
                                   (unsigned)clack_part_kind_era(bad));
    int64_t cost = clack_career_parts_cost(c->data, design, chip);
    if (!clack_career_afford(c, cost, err))
        return false;
    if (c->n_machines == c->cap_machines) {
        uint32_t cap = c->cap_machines ? c->cap_machines * 2 : 4;
        ClackMachine *m = realloc(c->machines, cap * sizeof *m);
        if (!m)
            return clack_career_refuse(err, "internal", "out of memory");
        c->machines = m;
        c->cap_machines = cap;
    }
    char *snap = clack_career_snapshot(design, chip);
    if (!snap)
        return clack_career_refuse(err, "internal", "out of memory");
    ClackMachine *m = &c->machines[c->n_machines++];
    memset(m, 0, sizeof *m);
    m->id = ++c->next_machine_id;
    snprintf(m->name, sizeof m->name, "%s", name);
    snprintf(m->chip, sizeof m->chip, "%s", chip);
    m->cost = cost;
    c->money -= cost;
    clack_career_emit(c, CLACK_EV_BUILT, 0, 0, m->id, -cost);
    *snapshot = snap;
    if (machine_id)
        *machine_id = m->id;
    return true;
}

/* ------------------------------------------------------------------------ */
/* Commissioning                                                             */

/* The sheet's devices, found in the machine. */
typedef struct {
    uint32_t inputs[CLACK_SHEET_MAX_INPUTS][CLACK_SHEET_MAX_DEVICES]; /* switch indexes */
    uint32_t lamps[CLACK_SHEET_MAX_DEVICES];
    uint32_t buttons[CLACK_SHEET_MAX_STEPS];
} Wiring;

static bool bad_sheet(ClackCommissionReport *rep, ClackCareerError *err, uint32_t line,
                      const char *what, const char *name, const char *chip)
{
    rep->line = line;
    return clack_career_refuse(err, "bad_sheet", "the sheet uses %s %s, but chip %s has none",
                               what, name, chip);
}

static bool find_devices(const ClackElab *e, const ClackSheet *sh, const char *chip, Wiring *w,
                         ClackCommissionReport *rep, ClackCareerError *err)
{
    for (uint32_t i = 0; i < sh->n_inputs; i++)
        for (uint32_t b = 0; b < sh->inputs[i].n_devices; b++) {
            bool button = false;
            const char *name = sh->inputs[i].devices[b];
            uint32_t k = clack_elab_find_switch(e, name, &button);
            if (k == CLACK_NONE || button)
                return bad_sheet(rep, err, sh->inputs[i].line, "toggle switch", name, chip);
            w->inputs[i][b] = k;
        }
    for (uint32_t b = 0; b < sh->output.n_devices; b++) {
        uint32_t k = clack_elab_find_lamp(e, sh->output.devices[b]);
        if (k == CLACK_NONE)
            return bad_sheet(rep, err, sh->output.line, "lamp", sh->output.devices[b], chip);
        w->lamps[b] = k;
    }
    for (uint32_t s = 0; s < sh->n_steps; s++) {
        if (sh->steps[s].kind != CLACK_STEP_PRESS)
            continue;
        bool button = false;
        uint32_t k = clack_elab_find_switch(e, sh->steps[s].device, &button);
        if (k == CLACK_NONE || !button)
            return bad_sheet(rep, err, sh->steps[s].line, "push button", sh->steps[s].device,
                             chip);
        w->buttons[s] = k;
    }
    return true;
}

/* The largest value of each operand, and of the answer, for a job type. */
static void job_extremes(const ClackJobType *j, int64_t *operand_max, int64_t *answer_max)
{
    for (uint32_t i = 0; i < j->operands; i++)
        operand_max[i] = j->hi;
    switch (j->op) {
    case '/':
        operand_max[0] = j->hi * j->hi2;
        operand_max[1] = j->hi2;
        *answer_max = j->hi;
        break;
    case '-':
        *answer_max = j->hi - j->lo;
        break;
    case '*': {
        if (j->hi2) /* the second operand from range2 */
            operand_max[1] = j->hi2;
        int64_t a = 1;
        for (uint32_t i = 0; i < j->operands; i++) {
            int64_t m = operand_max[i] ? operand_max[i] : 1;
            a = a > INT64_MAX / m ? INT64_MAX : a * m;
        }
        *answer_max = a;
        break;
    }
    default:
        *answer_max = j->hi * (int64_t)j->operands;
        break;
    }
}

static bool fits(int64_t v, uint32_t bits)
{
    return v >= 0 && (bits >= 62 || v < ((int64_t)1 << bits));
}

static uint32_t bit_device(const ClackSheetField *f, uint32_t bit)
{
    return f->msb_first ? f->n_devices - 1 - bit : bit;
}

static void run_for(ClackSim *sim, uint64_t ps)
{
    clack_sim_run_until(sim, clack_sim_time(sim) + ps);
}

/* One sample job on the machine, as an operator follows the sheet. Returns
 * the value the lamps showed; *ps is the time it took. */
static uint64_t run_job(ClackCareer *c, ClackSim *sim, const ClackSheet *sh, const Wiring *w,
                        const ClackPage *pg, uint64_t *ps)
{
    uint64_t start = clack_sim_time(sim);
    /* Set each input's switches, one at a time, at an operator's pace. */
    for (uint32_t i = 0; i < sh->n_inputs; i++) {
        const ClackSheetField *f = &sh->inputs[i];
        for (uint32_t b = 0; b < f->n_devices; b++) {
            uint32_t sw = w->inputs[i][bit_device(f, b)];
            bool on = ((uint64_t)pg->operands[i] >> b) & 1;
            if (clack_sim_switch_on(sim, sw) != on) {
                clack_sim_set_switch(sim, sw, on);
                run_for(sim, c->data->op_switch_ms * MS_PS);
            }
        }
    }
    /* Start the machine. */
    for (uint32_t s = 0; s < sh->n_steps; s++) {
        const ClackSheetStep *st = &sh->steps[s];
        if (st->kind == CLACK_STEP_PRESS) {
            clack_sim_set_switch(sim, w->buttons[s], true);
            run_for(sim, st->ps);
            clack_sim_set_switch(sim, w->buttons[s], false);
            run_for(sim, 0);
        } else {
            run_for(sim, st->ps);
        }
    }
    /* Read the lamps. */
    uint64_t v = 0;
    for (uint32_t b = 0; b < sh->output.n_devices; b++)
        if (clack_sim_lamp_lit(sim, w->lamps[bit_device(&sh->output, b)]))
            v |= UINT64_C(1) << b;
    *ps = clack_sim_time(sim) - start +
          (sh->output.n_devices * c->data->op_lamp_ms + c->data->op_page_ms) * MS_PS;
    return v;
}

static void lamps_text(char *out, size_t size, uint64_t v, uint32_t bits)
{
    size_t n = 0;
    for (uint32_t b = bits; b-- > 0 && n + 1 < size;)
        out[n++] = (v >> b) & 1 ? '1' : '0';
    out[n] = '\0';
}

bool clack_career_commission(ClackCareer *c, const char *name, const char *snapshot,
                             const char *job, const char *sheet_name, const char *sheet_text,
                             const ClackSimParams *params, ClackCommissionReport *rep,
                             ClackCareerError *err)
{
    memset(err, 0, sizeof *err);
    memset(rep, 0, sizeof *rep);
    int32_t mi = clack_career_find_machine(c, name);
    if (mi < 0)
        return clack_career_refuse(err, "not_found", "there is no machine named %s", name);
    int32_t ji = clack_career_find_job(c->data, job);
    if (ji < 0)
        return clack_career_refuse(err, "not_found", "there is no job type '%s'", job);
    const ClackJobType *jt = &c->data->jobs[ji];
    if (jt->requires != CLACK_REQ_MACHINE)
        return clack_career_refuse(err, "not_available", "%s is work for people, not machines",
                                   jt->title);
    if (jt->era > c->era)
        return clack_career_refuse(err, "not_available", "nobody sends %s before era %u",
                                   jt->title, (unsigned)jt->era);
    if (strlen(sheet_name) >= sizeof c->machines->sheet)
        return clack_career_refuse(err, "invalid", "sheet name too long");

    ClackSheet sh;
    ClackParseError pe;
    if (!clack_sheet_parse(sheet_text, &sh, &pe)) {
        rep->line = pe.line;
        return clack_career_refuse(err, "bad_sheet", "%s", pe.message);
    }
    if (sh.n_inputs != jt->operands)
        return clack_career_refuse(err, "bad_sheet",
                                   "%s has %u numbers per page, and the sheet %u inputs",
                                   jt->title, (unsigned)jt->operands, (unsigned)sh.n_inputs);
    int64_t operand_max[CLACK_CAREER_MAX_OPERANDS], answer_max = 0;
    job_extremes(jt, operand_max, &answer_max);
    for (uint32_t i = 0; i < sh.n_inputs; i++)
        if (!fits(operand_max[i], sh.inputs[i].n_devices)) {
            rep->line = sh.inputs[i].line;
            return clack_career_refuse(err, "bad_sheet",
                                       "input %s has %u switches, too few for numbers up to %lld",
                                       sh.inputs[i].name, (unsigned)sh.inputs[i].n_devices,
                                       (long long)operand_max[i]);
        }
    if (!fits(answer_max, sh.output.n_devices)) {
        rep->line = sh.output.line;
        return clack_career_refuse(err, "bad_sheet",
                                   "output %s has %u lamps, too few for answers up to %lld",
                                   sh.output.name, (unsigned)sh.output.n_devices,
                                   (long long)answer_max);
    }

    /* The machine as it was built. */
    const ClackMachine *m = &c->machines[mi];
    ClackChip **chips = NULL;
    uint32_t n_chips = 0;
    if (!snapshot || !clack_chipfile_parse(snapshot, &chips, &n_chips, &pe))
        return clack_career_refuse(err, "design_errors", "machine %s's design is unreadable",
                                   name);
    ClackDesign *design = clack_design_new();
    bool ok = design != NULL;
    for (uint32_t i = 0; i < n_chips; i++) {
        if (ok)
            ok = clack_design_put(design, chips[i]);
        else
            clack_chip_free(chips[i]);
    }
    free(chips);
    if (!ok) {
        clack_design_free(design);
        return clack_career_refuse(err, "internal", "out of memory");
    }
    ClackElab *e = clack_elaborate(design, m->chip);
    ClackSim *sim = NULL;
    Wiring w;
    memset(&w, 0, sizeof w);
    if (!e || clack_elab_error_count(e) || !clack_elab_netlist(e)) {
        ok = clack_career_refuse(err, "design_errors", "machine %s's design has errors (%s)",
                                 name, e && clack_elab_diag_count(e)
                                           ? clack_elab_diag(e, 0)->message
                                           : "it can't be put together");
    } else if (!find_devices(e, &sh, m->chip, &w, rep, err)) {
        ok = false;
    } else if (!(sim = clack_sim_new(clack_elab_netlist(e), params))) {
        ok = clack_career_refuse(err, "internal", "out of memory");
    }
    if (ok) {
        /* Switch on and let it settle, then the samples. Sample numbers
         * come from the career's generator, so commissioning is repeatable. */
        clack_sim_power(sim, true);
        run_for(sim, UINT64_C(100) * MS_PS);
        uint64_t total_ps = 0;
        rep->samples = c->data->samples;
        for (uint32_t s = 0; s < rep->samples; s++) {
            ClackPage pg;
            clack_career_draw_page(c, (uint32_t)ji, &pg);
            uint64_t ps = 0;
            uint64_t v = run_job(c, sim, &sh, &w, &pg, &ps);
            total_ps += ps;
            if ((int64_t)v == pg.answer) {
                rep->right++;
            } else if (!rep->first_failure[0]) {
                char lit[CLACK_SHEET_MAX_DEVICES + 1];
                lamps_text(lit, sizeof lit, v, sh.output.n_devices);
                snprintf(rep->first_failure, sizeof rep->first_failure,
                         "%s %lld: the lamps showed %s (%llu)", pg.text, (long long)pg.answer, lit,
                         (unsigned long long)v);
            }
        }
        rep->ms_per_job = (total_ps / rep->samples + MS_PS - 1) / MS_PS;
        if (clack_sim_failed(sim))
            ok = clack_career_refuse(err, "internal", "the simulator ran out of memory");
        else if (rep->right < rep->samples)
            ok = clack_career_refuse(err, "commission_failed",
                                     "%u of %u sample jobs came out wrong; first, %s",
                                     (unsigned)(rep->samples - rep->right),
                                     (unsigned)rep->samples, rep->first_failure);
    }
    clack_sim_free(sim);
    clack_elab_free(e);
    clack_design_free(design);
    if (!ok)
        return false;
    ClackMachine *mm = &c->machines[mi];
    mm->commissioned = true;
    mm->job = (uint16_t)ji;
    snprintf(mm->sheet, sizeof mm->sheet, "%s", sheet_name);
    mm->ms_per_job = rep->ms_per_job ? rep->ms_per_job : 1;
    clack_career_emit(c, CLACK_EV_COMMISSIONED, 0, 0, mm->id, 0);
    /* An operator already running it keeps going; else someone idle starts. */
    clack_career_assign_operators(c);
    return true;
}
