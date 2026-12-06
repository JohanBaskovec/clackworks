/* chip.*, edit.*, inspect.parts and test.*: working on the design's text. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "career.h"
#include "chipfile.h"
#include "cmd_util.h"
#include "commands_internal.h"
#include "router.h"
#include "strbuf.h"
#include "testbench.h"
#include "units.h"

#define MAX_LISTED_DIAGS 20

static const char *dir_name(ClackPinDir d)
{
    return d == CLACK_DIR_IN ? "in" : d == CLACK_DIR_OUT ? "out" : "inout";
}

static const char *side_name(ClackSide s)
{
    static const char *const names[] = {"left", "right", "top", "bottom"};
    return s <= CLACK_SIDE_BOTTOM ? names[s] : "?";
}

/* "x,y" in the chip's units (grid steps when on the grid). */
static bool add_point(cJSON *obj, const char *key, ClackPoint p, int64_t pitch)
{
    ClackStrBuf sb;
    clack_sb_init(&sb);
    clack_format_length(&sb, p.x, pitch);
    clack_sb_append_char(&sb, ',');
    clack_format_length(&sb, p.y, pitch);
    char *t = clack_sb_take(&sb);
    bool ok = t && (key ? cJSON_AddStringToObject(obj, key, t) != NULL
                        : (cJSON_AddItemToArray(obj, cJSON_CreateString(t)), true));
    free(t);
    return ok;
}

static bool syntax_error(ClackError *err, const ClackParseError *pe)
{
    clack_error_set(err, CLACK_ERR_SYNTAX, "%s", pe->message);
    if (pe->line)
        clack_error_where(err, "text:%u", (unsigned)pe->line);
    else
        clack_error_where(err, "text");
    return false;
}

/* ------------------------------------------------------------------------ */
/* chip.*                                                                    */

CMD(clack_cmd_chip_list)
{
    (void)args;
    cJSON *list = cJSON_AddArrayToObject(result, "chips");
    if (!list)
        return clack_oom(err);
    const ClackDesign *d = s->project->design;
    for (uint32_t i = 0; i < d->n_chips; i++) {
        const ClackChip *c = d->chips[i];
        cJSON *o = cJSON_CreateObject();
        if (!o)
            return clack_oom(err);
        cJSON_AddItemToArray(list, o);
        if (!cJSON_AddStringToObject(o, "name", c->name) ||
            !cJSON_AddStringToObject(o, "form", clack_form_name(c->form)) ||
            !cJSON_AddBoolToObject(o, "integrated", c->integrated) ||
            !cJSON_AddNumberToObject(o, "pins", c->n_pins) ||
            !cJSON_AddNumberToObject(o, "parts", c->n_parts) ||
            !cJSON_AddNumberToObject(o, "wires", c->n_wires) ||
            !cJSON_AddNumberToObject(o, "nets", c->n_nets))
            return clack_oom(err);
    }
    return true;
}

CMD(clack_cmd_chip_read)
{
    ClackChip *c = clack_arg_chip(s, args, "name", true, err);
    if (!c)
        return false;
    char *text = clack_chipfile_write(c);
    bool ok = text && cJSON_AddStringToObject(result, "name", c->name) &&
              cJSON_AddStringToObject(result, "text", text);
    free(text);
    return ok || clack_oom(err);
}

/* Elaborates chip `name` and adds a summary of its diagnostics to o. */
static bool add_check(const ClackSession *s, const char *name, cJSON *o)
{
    ClackElab *e = clack_elaborate(s->project->design, name);
    if (!e)
        return false;
    uint32_t n = clack_elab_diag_count(e), errors = clack_elab_error_count(e);
    bool ok = cJSON_AddNumberToObject(o, "errors", errors) &&
              cJSON_AddNumberToObject(o, "warnings", n - errors);
    cJSON *list = ok ? cJSON_AddArrayToObject(o, "diagnostics") : NULL;
    ok = list != NULL;
    for (uint32_t i = 0; ok && i < n && i < MAX_LISTED_DIAGS; i++) {
        cJSON *d = clack_diag_json(clack_elab_diag(e, i));
        ok = d != NULL;
        if (d)
            cJSON_AddItemToArray(list, d);
    }
    clack_elab_free(e);
    return ok;
}

CMD(clack_cmd_chip_write)
{
    const char *text;
    if (!clack_arg_str(args, "text", true, &text, err))
        return false;
    ClackChip **chips;
    uint32_t n;
    ClackParseError pe;
    if (!clack_chipfile_parse(text, &chips, &n, &pe))
        return syntax_error(err, &pe);
    if (n == 0) {
        free(chips);
        clack_error_set(err, CLACK_ERR_SYNTAX, "the text holds no chip");
        clack_error_where(err, "text");
        return false;
    }
    cJSON *list = cJSON_AddArrayToObject(result, "chips");
    bool ok = list != NULL;
    char **names = calloc(n, sizeof *names);
    ok = ok && names;
    for (uint32_t i = 0; i < n; i++) {
        cJSON *o = ok ? cJSON_CreateObject() : NULL;
        if (o)
            cJSON_AddItemToArray(list, o);
        bool created = !clack_design_find(s->project->design, chips[i]->name);
        ok = o && cJSON_AddStringToObject(o, "name", chips[i]->name) &&
             cJSON_AddBoolToObject(o, "created", created) &&
             (names[i] = clack_strdup(chips[i]->name)) != NULL;
        if (ok)
            ok = clack_design_put(s->project->design, chips[i]);
        else
            clack_chip_free(chips[i]);
    }
    free(chips);
    clack_session_changed(s);
    /* Check each chip now, so mistakes show up right away. */
    for (uint32_t i = 0; ok && i < n; i++)
        ok = add_check(s, names[i], cJSON_GetArrayItem(list, (int)i));
    /* In a career, say when a chip uses parts of an era not reached yet. */
    for (uint32_t i = 0; ok && s->project->career && i < n; i++) {
        cJSON *o = cJSON_GetArrayItem(list, (int)i);
        ClackPartKind bad = clack_career_illegal_part(s->project->design, names[i],
                                                      s->project->career->era);
        ok = cJSON_AddBoolToObject(o, "era_legal", bad == CLACK_PART_KIND_COUNT) &&
             (bad == CLACK_PART_KIND_COUNT ||
              cJSON_AddStringToObject(o, "first_illegal_part", clack_part_kind_name(bad)));
    }
    for (uint32_t i = 0; names && i < n; i++)
        free(names[i]);
    free(names);
    return ok || clack_oom(err);
}

static bool form_from_name(const char *name, ClackForm *form)
{
    for (int f = CLACK_FORM_PANEL; f <= CLACK_FORM_DIE; f++)
        if (strcmp(clack_form_name((ClackForm)f), name) == 0) {
            *form = (ClackForm)f;
            return true;
        }
    return false;
}

CMD(clack_cmd_chip_new)
{
    const char *name = NULL, *form_text = "board";
    if (!clack_arg_name(args, "name", true, &name, err) ||
        !clack_arg_str(args, "form", false, &form_text, err))
        return false;
    ClackForm form;
    if (!form_from_name(form_text, &form)) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS, "form is panel, chassis, board or die");
        clack_error_where(err, "args.form");
        return false;
    }
    if (clack_design_find(s->project->design, name)) {
        clack_error_set(err, CLACK_ERR_EXISTS, "there is already a chip named %s", name);
        clack_error_where(err, "args.name");
        return false;
    }
    ClackChip *c = clack_chip_new(name);
    if (!c)
        return clack_oom(err);
    c->form = form;
    if (!clack_design_put(s->project->design, c))
        return clack_oom(err);
    clack_session_changed(s);
    return (cJSON_AddStringToObject(result, "name", name) &&
            cJSON_AddStringToObject(result, "form", form_text)) ||
           clack_oom(err);
}

/* Adds "used_by": the chips that contain an instance of `name`. */
static bool add_users(const ClackDesign *d, const char *name, cJSON *result)
{
    cJSON *users = cJSON_AddArrayToObject(result, "used_by");
    if (!users)
        return false;
    for (uint32_t i = 0; i < d->n_chips; i++) {
        const ClackChip *c = d->chips[i];
        for (uint32_t k = 0; k < c->n_parts; k++)
            if (c->parts[k].kind == CLACK_PART_CHIP && strcmp(c->parts[k].chip, name) == 0) {
                cJSON *str = cJSON_CreateString(c->name);
                if (!str)
                    return false;
                cJSON_AddItemToArray(users, str);
                break;
            }
    }
    return true;
}

CMD(clack_cmd_chip_delete)
{
    ClackChip *c = clack_arg_chip(s, args, "name", true, err);
    if (!c)
        return false;
    char *name = clack_strdup(c->name);
    if (!name)
        return clack_oom(err);
    clack_design_remove(s->project->design, name);
    clack_session_changed(s);
    /* Chips that used it now have unknown parts: say which. */
    bool ok = cJSON_AddStringToObject(result, "name", name) &&
              add_users(s->project->design, name, result);
    free(name);
    return ok || clack_oom(err);
}

CMD(clack_cmd_chip_rename)
{
    const char *to = NULL;
    ClackChip *c = clack_arg_chip(s, args, "from", true, err);
    if (!c || !clack_arg_name(args, "to", true, &to, err))
        return false;
    if (clack_design_find(s->project->design, to)) {
        clack_error_set(err, CLACK_ERR_EXISTS, "there is already a chip named %s", to);
        clack_error_where(err, "args.to");
        return false;
    }
    char *from = clack_strdup(c->name);
    char *top = clack_strdup(to);
    if (!from || !top || !clack_design_rename(s->project->design, from, to)) {
        free(from);
        free(top);
        return clack_oom(err);
    }
    ClackProject *p = s->project;
    if (p->top && strcmp(p->top, from) == 0) {
        free(p->top);
        p->top = top;
    } else {
        free(top);
    }
    clack_session_changed(s);
    bool ok = cJSON_AddStringToObject(result, "from", from) &&
              cJSON_AddStringToObject(result, "to", to);
    free(from);
    return ok || clack_oom(err);
}

/* ------------------------------------------------------------------------ */
/* edit.connect                                                              */

CMD(clack_cmd_edit_connect)
{
    const char *from = NULL, *to = NULL;
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    if (!c || !clack_arg_str(args, "from", true, &from, err) ||
        !clack_arg_str(args, "to", true, &to, err))
        return false;
    const ClackDesign *d = s->project->design;
    ClackPoint a, b;
    uint32_t wa, wb;
    const char *ends[2] = {from, to};
    ClackPoint *pos[2] = {&a, &b};
    uint32_t *width[2] = {&wa, &wb};
    for (int i = 0; i < 2; i++) {
        if (!clack_endpoint_position(d, c, ends[i], pos[i], width[i])) {
            clack_error_set(err, CLACK_ERR_NOT_FOUND,
                            "chip %s has no placed pin %s (give \"part.pin\" or a chip pin; both "
                            "ends need positions)",
                            c->name, ends[i]);
            clack_error_where(err, "args.%s", i ? "to" : "from");
            return false;
        }
    }
    if (wa != wb) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS, "%s is %u bits wide but %s is %u", from,
                        (unsigned)wa, to, (unsigned)wb);
        clack_error_where(err, "args.to");
        return false;
    }
    ClackPoint *pts;
    uint32_t n;
    char why[160];
    if (!clack_route(d, c, a, b, &pts, &n, why, sizeof why)) {
        clack_error_set(err, CLACK_ERR_ROUTE, "can't route %s to %s: %s", from, to, why);
        return false;
    }
    ClackWire *w = clack_chip_add_wire(c);
    if (!w) {
        free(pts);
        return clack_oom(err);
    }
    w->width = wa;
    w->pts = pts;
    w->n_pts = n;
    clack_session_changed(s);
    int64_t pitch = clack_form_pitch(c->form);
    cJSON *wire = cJSON_AddObjectToObject(result, "wire");
    cJSON *points = wire ? cJSON_AddArrayToObject(wire, "points") : NULL;
    bool ok = points && cJSON_AddNumberToObject(wire, "width", wa);
    for (uint32_t i = 0; ok && i < n; i++)
        ok = add_point(points, NULL, pts[i], pitch);
    return ok || clack_oom(err);
}

/* ------------------------------------------------------------------------ */
/* inspect.parts                                                             */

static bool add_part(cJSON *list, const ClackDesign *d, const ClackChip *c, const ClackPart *p)
{
    int64_t pitch = clack_form_pitch(c->form);
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return false;
    cJSON_AddItemToArray(list, o);
    bool ok = cJSON_AddStringToObject(o, "name", p->name) &&
              cJSON_AddStringToObject(o, "kind", clack_part_kind_name(p->kind));
    if (ok && p->kind == CLACK_PART_CHIP)
        ok = cJSON_AddStringToObject(o, "chip", p->chip) &&
             (!p->tier || cJSON_AddNumberToObject(o, "tier", p->tier));
    if (ok && p->placed)
        ok = add_point(o, "at", p->at, pitch) && cJSON_AddNumberToObject(o, "rot", p->rot) &&
             cJSON_AddBoolToObject(o, "mirror", p->mirror);
    switch (p->kind) {
    case CLACK_PART_NMOS:
    case CLACK_PART_PMOS:
        ok = ok && cJSON_AddNumberToObject(o, "w", p->w);
        break;
    case CLACK_PART_RESISTOR:
    case CLACK_PART_PULLUP:
    case CLACK_PART_PULLDOWN: {
        ClackStrBuf sb;
        clack_sb_init(&sb);
        clack_format_resistance(&sb, p->r);
        char *r = clack_sb_take(&sb);
        ok = ok && r && cJSON_AddStringToObject(o, "r", r);
        free(r);
        break;
    }
    case CLACK_PART_RELAY:
    case CLACK_PART_SWITCH:
    case CLACK_PART_BUTTON:
        ok = ok && cJSON_AddNumberToObject(o, "poles", p->poles);
        break;
    case CLACK_PART_SPLIT: {
        cJSON *sp = ok && cJSON_AddNumberToObject(o, "width", p->width)
                        ? cJSON_AddArrayToObject(o, "split")
                        : NULL;
        ok = sp != NULL;
        for (uint32_t i = 0; ok && i < p->n_split; i++) {
            cJSON *num = cJSON_CreateNumber(p->split[i]);
            ok = num != NULL;
            if (num)
                cJSON_AddItemToArray(sp, num);
        }
        break;
    }
    default:
        break;
    }
    /* The part's pins, so a client knows what it can connect to. */
    const ClackChip *def = p->kind == CLACK_PART_CHIP ? clack_design_find(d, p->chip) : NULL;
    uint32_t np = clack_part_pins(p, def, NULL, 0);
    ClackPartPin *pins = np ? calloc(np, sizeof *pins) : NULL;
    if (np && !pins)
        return false;
    clack_part_pins(p, def, pins, np);
    cJSON *pl = ok ? cJSON_AddArrayToObject(o, "pins") : NULL;
    ok = pl != NULL;
    for (uint32_t i = 0; ok && i < np; i++) {
        cJSON *q = cJSON_CreateObject();
        ok = q != NULL;
        if (!q)
            break;
        cJSON_AddItemToArray(pl, q);
        ok = cJSON_AddStringToObject(q, "name", pins[i].name) &&
             cJSON_AddStringToObject(q, "dir", dir_name(pins[i].dir)) &&
             cJSON_AddNumberToObject(q, "width", pins[i].width) &&
             (!p->placed || add_point(q, "at", clack_part_pin_position(p, pins[i].offset, pitch),
                                      pitch));
    }
    free(pins);
    return ok;
}

CMD(clack_cmd_inspect_parts)
{
    ClackChip *c = clack_arg_chip(s, args, "chip", true, err);
    if (!c)
        return false;
    int64_t pitch = clack_form_pitch(c->form);
    cJSON *pins = cJSON_AddArrayToObject(result, "pins");
    cJSON *parts = pins ? cJSON_AddArrayToObject(result, "parts") : NULL;
    bool ok = parts && cJSON_AddStringToObject(result, "chip", c->name);
    for (uint32_t i = 0; ok && i < c->n_pins; i++) {
        const ClackPinDef *p = &c->pins[i];
        cJSON *o = cJSON_CreateObject();
        ok = o != NULL;
        if (!o)
            break;
        cJSON_AddItemToArray(pins, o);
        ok = cJSON_AddStringToObject(o, "name", p->name) &&
             cJSON_AddStringToObject(o, "dir", dir_name(p->dir)) &&
             cJSON_AddNumberToObject(o, "width", p->width) &&
             cJSON_AddStringToObject(o, "side", side_name(p->side)) &&
             (!p->placed || add_point(o, "at", p->at, pitch));
    }
    for (uint32_t i = 0; ok && i < c->n_parts; i++)
        ok = add_part(parts, s->project->design, c, &c->parts[i]);
    return ok || clack_oom(err);
}

/* ------------------------------------------------------------------------ */
/* test.*                                                                    */

static const ClackTestText *arg_test(ClackSession *s, const cJSON *args, ClackError *err)
{
    const char *name = NULL;
    if (!clack_arg_str(args, "name", true, &name, err))
        return NULL;
    const ClackTestText *t = clack_project_find_test(s->project, name);
    if (!t) {
        clack_error_set(err, CLACK_ERR_NOT_FOUND, "there is no test named %s (test.list lists them)",
                        name);
        clack_error_where(err, "args.name");
    }
    return t;
}

CMD(clack_cmd_test_list)
{
    (void)args;
    cJSON *list = cJSON_AddArrayToObject(result, "tests");
    if (!list)
        return clack_oom(err);
    for (uint32_t i = 0; i < s->project->tests.n; i++) {
        const ClackTestText *t = &s->project->tests.items[i];
        ClackTestBench *tb;
        ClackParseError pe;
        cJSON *o = cJSON_CreateObject();
        if (!o)
            return clack_oom(err);
        cJSON_AddItemToArray(list, o);
        bool parsed = clack_testbench_parse(t->text, &tb, &pe);
        bool ok = cJSON_AddStringToObject(o, "name", t->name) &&
                  (parsed ? cJSON_AddStringToObject(o, "chip", clack_testbench_chip(tb)) != NULL
                          : cJSON_AddStringToObject(o, "syntax_error", pe.message) != NULL);
        if (parsed)
            clack_testbench_free(tb);
        if (!ok)
            return clack_oom(err);
    }
    return true;
}

CMD(clack_cmd_test_read)
{
    const ClackTestText *t = arg_test(s, args, err);
    if (!t)
        return false;
    return (cJSON_AddStringToObject(result, "name", t->name) &&
            cJSON_AddStringToObject(result, "text", t->text)) ||
           clack_oom(err);
}

CMD(clack_cmd_test_write)
{
    const char *name = NULL, *text = NULL;
    if (!clack_arg_name(args, "name", true, &name, err) ||
        !clack_arg_str(args, "text", true, &text, err))
        return false;
    ClackTestBench *tb;
    ClackParseError pe;
    if (!clack_testbench_parse(text, &tb, &pe))
        return syntax_error(err, &pe);
    bool created = !clack_project_find_test(s->project, name);
    bool ok = clack_project_set_test(s->project, name, text) &&
              cJSON_AddStringToObject(result, "name", name) &&
              cJSON_AddStringToObject(result, "chip", clack_testbench_chip(tb)) &&
              cJSON_AddBoolToObject(result, "created", created);
    clack_testbench_free(tb);
    clack_session_changed(s);
    return ok || clack_oom(err);
}

CMD(clack_cmd_test_delete)
{
    const ClackTestText *t = arg_test(s, args, err);
    if (!t)
        return false;
    if (!cJSON_AddStringToObject(result, "name", t->name))
        return clack_oom(err);
    clack_project_remove_test(s->project, cJSON_GetObjectItem(result, "name")->valuestring);
    clack_session_changed(s);
    return true;
}

CMD(clack_cmd_test_run)
{
    const char *name = NULL, *text = NULL;
    if (!clack_arg_str(args, "name", false, &name, err) ||
        !clack_arg_str(args, "text", false, &text, err))
        return false;
    if (!name == !text) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                        "give either 'name' (a saved test) or 'text' (a test bench)");
        return false;
    }
    if (name) {
        const ClackTestText *t = arg_test(s, args, err);
        if (!t)
            return false;
        text = t->text;
    }
    ClackTestBench *tb;
    ClackParseError pe;
    if (!clack_testbench_parse(text, &tb, &pe)) {
        syntax_error(err, &pe);
        if (name)
            clack_error_where(err, "tests/%s.test:%u", name, (unsigned)pe.line);
        return false;
    }
    ClackSimParams params;
    clack_session_sim_params(s, &params);
    ClackTestResult res;
    bool passed = clack_testbench_run(tb, s->project->design, &params, &res);
    bool ok = true;
    if (!res.ran) {
        clack_error_set(err, CLACK_ERR_TEST, "%s", res.error);
        ok = false;
    } else {
        cJSON *fails = NULL;
        ok = cJSON_AddStringToObject(result, "chip", clack_testbench_chip(tb)) &&
             cJSON_AddBoolToObject(result, "passed", passed) &&
             cJSON_AddNumberToObject(result, "checks", res.checks) &&
             cJSON_AddNumberToObject(result, "failed", res.failed) &&
             clack_add_time(result, "end_time", res.end_time) &&
             (fails = cJSON_AddArrayToObject(result, "failures")) != NULL;
        for (uint32_t i = 0; ok && i < res.n_failures; i++) {
            const ClackTestFailure *f = &res.failures[i];
            cJSON *o = cJSON_CreateObject();
            ok = o != NULL;
            if (!o)
                break;
            cJSON_AddItemToArray(fails, o);
            ok = cJSON_AddNumberToObject(o, "line", f->line) && clack_add_time(o, "time", f->time) &&
                 cJSON_AddStringToObject(o, "signal", f->signal) &&
                 cJSON_AddStringToObject(o, "expected", f->expected) &&
                 cJSON_AddStringToObject(o, "actual", f->actual);
        }
        if (!ok)
            clack_oom(err);
    }
    clack_test_result_free(&res);
    clack_testbench_free(tb);
    return ok;
}
