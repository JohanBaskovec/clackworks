/* career.*: the computing business (design.md §2.5). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cmd_util.h"
#include "commands_internal.h"
#include "sheet.h"

#define CLACK_ERR_NO_CAREER "no_career"

static ClackCareer *career(ClackSession *s, ClackError *err)
{
    if (!s->project->career)
        clack_error_set(err, CLACK_ERR_NO_CAREER,
                        "this project is not a career (career.start starts one)");
    return s->project->career;
}

/* A refusal from the career, with its own stable code. */
static bool refused(ClackError *err, const ClackCareerError *ce)
{
    const char *code = ce->code;
    if (strcmp(code, "not_found") == 0)
        code = CLACK_ERR_NOT_FOUND;
    else if (strcmp(code, "internal") == 0)
        code = CLACK_ERR_INTERNAL;
    else if (strcmp(code, "test_error") == 0)
        code = CLACK_ERR_TEST;
    else if (strcmp(code, "invalid") == 0)
        code = CLACK_ERR_INVALID_ARGS;
    clack_error_set(err, code, "%s", ce->message);
    return false;
}

/* Money as dollars (a number) plus "$12.50" in <key>_text. */
static bool money(cJSON *o, const char *key, int64_t cents)
{
    char text[40], k[64];
    clack_format_money(text + 1, sizeof text - 1, cents);
    text[0] = '$';
    if (cents < 0) { /* "-$3.00" rather than "$-3.00" */
        text[0] = '-';
        text[1] = '$';
    }
    snprintf(k, sizeof k, "%s_text", key);
    return cJSON_AddNumberToObject(o, key, (double)cents / 100.0) &&
           cJSON_AddStringToObject(o, k, text);
}

static const char *staff_state(ClackStaffState st)
{
    switch (st) {
    case CLACK_STAFF_IDLE: return "idle";
    case CLACK_STAFF_TO_STACK: return "walking_to_stack";
    case CLACK_STAFF_WAITING: return "waiting_at_stack";
    case CLACK_STAFF_TO_DESK: return "walking_to_desk";
    case CLACK_STAFF_WORKING: return "working";
    }
    return "?";
}

static const char *event_kind(ClackCareerEventKind k)
{
    switch (k) {
    case CLACK_EV_PAGE_ARRIVED: return "page_arrived";
    case CLACK_EV_EARNED: return "earned";
    case CLACK_EV_MISTAKE: return "mistake";
    case CLACK_EV_WAGES: return "wages";
    case CLACK_EV_HIRED: return "hired";
    case CLACK_EV_FIRED: return "fired";
    case CLACK_EV_BOUGHT: return "bought";
    case CLACK_EV_GRANT: return "grant";
    case CLACK_EV_ERA: return "era";
    case CLACK_EV_BUILT: return "built";
    case CLACK_EV_COMMISSIONED: return "commissioned";
    case CLACK_EV_ASSIGNED: return "assigned";
    }
    return "?";
}

static const char *machine_name(const ClackCareer *c, uint32_t id)
{
    for (uint32_t i = 0; i < c->n_machines; i++)
        if (c->machines[i].id == id)
            return c->machines[i].name;
    return "?";
}

static bool add_status(const ClackCareer *c, cJSON *o)
{
    int64_t wages = 0;
    for (uint32_t i = 0; i < c->n_staff; i++)
        wages += c->data->roles[c->staff[i].role].wage;
    return cJSON_AddNumberToObject(o, "era", c->era) && money(o, "money", c->money) &&
           cJSON_AddNumberToObject(o, "reputation", c->reputation) &&
           clack_add_time(o, "clock", c->clock * UINT64_C(1000000000)) &&
           cJSON_AddNumberToObject(o, "pages_waiting", c->n_stack) &&
           cJSON_AddNumberToObject(o, "answered", c->answered) &&
           cJSON_AddNumberToObject(o, "wrong", c->wrong) &&
           cJSON_AddBoolToObject(o, "typewriter", c->typewriter) &&
           cJSON_AddNumberToObject(o, "staff", c->n_staff) &&
           cJSON_AddNumberToObject(o, "machines", c->n_machines) &&
           money(o, "wages_per_minute", wages) &&
           cJSON_AddNumberToObject(o, "last_event", (double)c->event_seq);
}

static cJSON *event_json(const ClackCareer *c, const ClackCareerEvent *e)
{
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return NULL;
    bool ok = cJSON_AddNumberToObject(o, "seq", (double)e->seq) &&
              cJSON_AddStringToObject(o, "kind", event_kind(e->kind)) &&
              clack_add_time(o, "time", e->time * UINT64_C(1000000000));
    if (ok && e->staff)
        ok = cJSON_AddNumberToObject(o, "staff", e->staff) != NULL;
    if (ok && e->page)
        ok = cJSON_AddNumberToObject(o, "page", e->page) != NULL;
    if (ok && e->amount)
        ok = money(o, "amount", e->amount);
    switch (e->kind) {
    case CLACK_EV_BOUGHT:
        ok = ok && cJSON_AddStringToObject(o, "item", c->data->items[e->index].id);
        break;
    case CLACK_EV_GRANT:
        ok = ok && cJSON_AddStringToObject(o, "grant", c->data->grants[e->index].id);
        break;
    case CLACK_EV_HIRED:
    case CLACK_EV_FIRED:
        ok = ok && cJSON_AddStringToObject(o, "role", c->data->roles[e->index].id);
        break;
    case CLACK_EV_ERA:
        ok = ok && cJSON_AddNumberToObject(o, "era", e->index);
        break;
    case CLACK_EV_BUILT:
    case CLACK_EV_COMMISSIONED:
    case CLACK_EV_ASSIGNED:
        ok = ok && cJSON_AddStringToObject(o, "machine", machine_name(c, e->index));
        break;
    default:
        break;
    }
    if (!ok) {
        cJSON_Delete(o);
        return NULL;
    }
    return o;
}

static bool add_events(const ClackCareer *c, uint64_t since, cJSON *result)
{
    cJSON *list = cJSON_AddArrayToObject(result, "events");
    if (!list)
        return false;
    ClackCareerEvent ev[CLACK_CAREER_EVENTS];
    uint32_t n = clack_career_events_since(c, since, ev, CLACK_CAREER_EVENTS);
    for (uint32_t i = 0; i < n; i++) {
        cJSON *o = event_json(c, &ev[i]);
        if (!o)
            return false;
        cJSON_AddItemToArray(list, o);
    }
    return true;
}

CMD(clack_cmd_career_start)
{
    (void)args;
    if (s->project->career) {
        clack_error_set(err, CLACK_ERR_EXISTS, "this project is already a career");
        return false;
    }
    if (!s->career_data) {
        clack_error_set(err, CLACK_ERR_INTERNAL, "the game data is broken: %s:%u: %s",
                        s->data_error.file, (unsigned)s->data_error.line,
                        s->data_error.message);
        return false;
    }
    s->project->career = clack_career_new(s->career_data, s->project->seed);
    if (!s->project->career)
        return clack_oom(err);
    clack_session_career_changed(s);
    return add_status(s->project->career, result) || clack_oom(err);
}

CMD(clack_cmd_career_status)
{
    (void)args;
    ClackCareer *c = career(s, err);
    return c && (add_status(c, result) || clack_oom(err));
}

CMD(clack_cmd_career_advance)
{
    uint64_t t = 0;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_time(args, "time", true, &t, err))
        return false;
    if (t % UINT64_C(1000000000) != 0 || t > UINT64_C(86400) * UINT64_C(1000000000000)) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                        "'time' is whole milliseconds, at most a day (\"30s\", \"5000ms\")");
        clack_error_where(err, "args.time");
        return false;
    }
    uint64_t since = c->event_seq;
    clack_career_advance(c, t / UINT64_C(1000000000));
    clack_session_career_changed(s);
    return (add_status(c, result) && add_events(c, since, result)) || clack_oom(err);
}

CMD(clack_cmd_career_events)
{
    uint64_t since = 0;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_uint(args, "since", false, UINT64_MAX, &since, err))
        return false;
    return (add_events(c, since, result) &&
            cJSON_AddNumberToObject(result, "last_event", (double)c->event_seq)) ||
           clack_oom(err);
}

static bool add_page(const ClackCareer *c, const ClackPage *pg, cJSON *list)
{
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return false;
    cJSON_AddItemToArray(list, o);
    const ClackJobType *j = &c->data->jobs[pg->job];
    return cJSON_AddNumberToObject(o, "page", pg->id) && cJSON_AddStringToObject(o, "job", j->id) &&
           cJSON_AddStringToObject(o, "title", j->title) &&
           cJSON_AddStringToObject(o, "text", pg->text) && money(o, "pay", j->pay);
}

CMD(clack_cmd_career_jobs_list)
{
    uint64_t limit = 10;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_uint(args, "limit", false, 1000, &limit, err))
        return false;
    cJSON *list = cJSON_AddArrayToObject(result, "pages");
    bool ok = list && cJSON_AddNumberToObject(result, "pages_waiting", c->n_stack);
    /* The top of the stack first. */
    for (uint32_t i = 0; ok && i < c->n_stack && i < limit; i++)
        ok = add_page(c, &c->stack[c->n_stack - 1 - i], list);
    cJSON *open = ok ? cJSON_AddArrayToObject(result, "open_jobs") : NULL;
    ok = open != NULL;
    for (uint32_t i = 0; ok && i < c->data->n_jobs; i++) {
        if (!clack_career_job_open(c, i))
            continue;
        cJSON *str = cJSON_CreateString(c->data->jobs[i].id);
        ok = str != NULL;
        if (str)
            cJSON_AddItemToArray(open, str);
    }
    return ok || clack_oom(err);
}

CMD(clack_cmd_career_job_answer)
{
    const char *answer = NULL;
    uint64_t page = 0;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_str(args, "answer", true, &answer, err) ||
        !clack_arg_uint(args, "page", false, UINT32_MAX, &page, err))
        return false;
    /* Look the page up first, to report what was right. */
    const ClackPage *pg = NULL;
    for (uint32_t i = 0; i < c->n_stack; i++)
        if (page ? c->stack[i].id == page : i == c->n_stack - 1)
            pg = &c->stack[i];
    ClackPage copy;
    memset(&copy, 0, sizeof copy);
    if (pg)
        copy = *pg;
    bool right = false;
    ClackCareerError ce;
    uint64_t since = c->event_seq;
    if (!clack_career_answer(c, (uint32_t)page, answer, &right, &ce))
        return refused(err, &ce);
    clack_session_career_changed(s);
    bool ok = cJSON_AddNumberToObject(result, "page", copy.id) &&
              cJSON_AddStringToObject(result, "text", copy.text) &&
              cJSON_AddBoolToObject(result, "right", right) &&
              money(result, "paid", right ? c->data->jobs[copy.job].pay : 0) &&
              cJSON_AddNumberToObject(result, "reputation", c->reputation) &&
              money(result, "money", c->money);
    /* A wrong answer comes back from the customer, corrected. */
    if (ok && !right)
        ok = cJSON_AddNumberToObject(result, "correct", (double)copy.answer) != NULL;
    ok = ok && add_events(c, since, result);
    return ok || clack_oom(err);
}

CMD(clack_cmd_career_shop_list)
{
    (void)args;
    ClackCareer *c = career(s, err);
    if (!c)
        return false;
    cJSON *list = cJSON_AddArrayToObject(result, "items");
    bool ok = list != NULL;
    for (uint32_t i = 0; ok && i < c->data->n_items; i++) {
        const ClackShopItem *it = &c->data->items[i];
        cJSON *o = cJSON_CreateObject();
        ok = o != NULL;
        if (!o)
            break;
        cJSON_AddItemToArray(list, o);
        ok = cJSON_AddStringToObject(o, "item", it->id) &&
             cJSON_AddStringToObject(o, "title", it->title) &&
             cJSON_AddStringToObject(o, "text", it->text) && money(o, "price", it->price) &&
             cJSON_AddBoolToObject(o, "owned", c->owned[i]) &&
             cJSON_AddBoolToObject(o, "on_sale", it->era <= c->era);
    }
    return ok || clack_oom(err);
}

CMD(clack_cmd_career_shop_buy)
{
    const char *item = NULL;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_str(args, "item", true, &item, err))
        return false;
    ClackCareerError ce;
    uint64_t since = c->event_seq;
    if (!clack_career_buy(c, item, &ce))
        return refused(err, &ce);
    clack_session_career_changed(s);
    return (add_status(c, result) && add_events(c, since, result)) || clack_oom(err);
}

CMD(clack_cmd_career_staff_list)
{
    (void)args;
    ClackCareer *c = career(s, err);
    if (!c)
        return false;
    cJSON *staff = cJSON_AddArrayToObject(result, "staff");
    cJSON *roles = staff ? cJSON_AddArrayToObject(result, "roles") : NULL;
    bool ok = roles != NULL;
    for (uint32_t i = 0; ok && i < c->n_staff; i++) {
        const ClackStaff *st = &c->staff[i];
        cJSON *o = cJSON_CreateObject();
        ok = o != NULL;
        if (!o)
            break;
        cJSON_AddItemToArray(staff, o);
        ok = cJSON_AddNumberToObject(o, "id", st->id) &&
             cJSON_AddStringToObject(o, "role", c->data->roles[st->role].id) &&
             cJSON_AddStringToObject(o, "doing", staff_state(st->state)) &&
             cJSON_AddNumberToObject(o, "pages_in_hand", st->n_pages) &&
             cJSON_AddNumberToObject(o, "pages_done", st->done) &&
             (!st->machine ||
              cJSON_AddStringToObject(o, "machine", machine_name(c, st->machine)));
    }
    for (uint32_t i = 0; ok && i < c->data->n_roles; i++) {
        const ClackRole *r = &c->data->roles[i];
        cJSON *o = cJSON_CreateObject();
        ok = o != NULL;
        if (!o)
            break;
        cJSON_AddItemToArray(roles, o);
        ok = cJSON_AddStringToObject(o, "role", r->id) &&
             cJSON_AddStringToObject(o, "title", r->title) &&
             cJSON_AddStringToObject(o, "text", r->text) && money(o, "hire", r->hire) &&
             money(o, "wage_per_minute", r->wage) &&
             cJSON_AddBoolToObject(o, "available", r->era <= c->era);
    }
    return ok || clack_oom(err);
}

CMD(clack_cmd_career_staff_hire)
{
    const char *role = NULL;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_str(args, "role", true, &role, err))
        return false;
    ClackCareerError ce;
    uint32_t id = 0;
    if (!clack_career_hire(c, role, &id, &ce))
        return refused(err, &ce);
    clack_session_career_changed(s);
    return (cJSON_AddNumberToObject(result, "id", id) && add_status(c, result)) || clack_oom(err);
}

CMD(clack_cmd_career_staff_fire)
{
    uint64_t id = 0;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_uint(args, "id", true, UINT32_MAX, &id, err))
        return false;
    ClackCareerError ce;
    if (!clack_career_fire(c, (uint32_t)id, &ce))
        return refused(err, &ce);
    clack_session_career_changed(s);
    return add_status(c, result) || clack_oom(err);
}

CMD(clack_cmd_career_grants_list)
{
    (void)args;
    ClackCareer *c = career(s, err);
    if (!c)
        return false;
    cJSON *list = cJSON_AddArrayToObject(result, "grants");
    bool ok = list != NULL;
    for (uint32_t i = 0; ok && i < c->data->n_grants; i++) {
        const ClackGrant *g = &c->data->grants[i];
        cJSON *o = cJSON_CreateObject();
        ok = o != NULL;
        if (!o)
            break;
        cJSON_AddItemToArray(list, o);
        cJSON *hints = NULL;
        ok = cJSON_AddStringToObject(o, "grant", g->id) &&
             cJSON_AddStringToObject(o, "title", g->title) &&
             cJSON_AddStringToObject(o, "giver", g->giver) && money(o, "pay", g->pay) &&
             cJSON_AddNumberToObject(o, "era", g->era) &&
             cJSON_AddBoolToObject(o, "open", g->era <= c->era) &&
             cJSON_AddBoolToObject(o, "paid", c->grant_paid[i]) &&
             cJSON_AddStringToObject(o, "brief", g->brief) &&
             (hints = cJSON_AddArrayToObject(o, "hints")) != NULL &&
             cJSON_AddStringToObject(o, "note", g->note);
        for (uint32_t k = 0; ok && k < g->n_hints; k++) {
            cJSON *h = cJSON_CreateString(g->hints[k]);
            ok = h != NULL;
            if (h)
                cJSON_AddItemToArray(hints, h);
        }
    }
    return ok || clack_oom(err);
}

CMD(clack_cmd_career_grant_submit)
{
    const char *grant = NULL, *chip = NULL;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_str(args, "grant", true, &grant, err) ||
        !clack_arg_str(args, "chip", true, &chip, err))
        return false;
    ClackSimParams params;
    clack_session_sim_params(s, &params);
    ClackGrantReport rep;
    ClackCareerError ce;
    uint64_t since = c->event_seq;
    if (!clack_career_submit_grant(c, grant, s->project->design, chip, &params, &rep, &ce)) {
        refused(err, &ce);
        if (strcmp(ce.code, "not_era_legal") == 0 || strcmp(ce.code, "test_failed") == 0)
            clack_error_where(err, "args.chip");
        return false;
    }
    clack_session_career_changed(s);
    const ClackGrant *g = &c->data->grants[clack_career_find_grant(c->data, grant)];
    return (cJSON_AddStringToObject(result, "grant", g->id) && money(result, "paid", g->pay) &&
            cJSON_AddNumberToObject(result, "checks", rep.checks) && add_status(c, result) &&
            add_events(c, since, result)) ||
           clack_oom(err);
}

/* ------------------------------------------------------------------------ */
/* Coding sheets                                                             */

static const ClackTestText *arg_sheet(ClackSession *s, const cJSON *args, ClackError *err)
{
    const char *name = NULL;
    if (!career(s, err) || !clack_arg_name(args, "name", true, &name, err))
        return NULL;
    const ClackTestText *t = clack_textset_find(&s->project->sheets, name);
    if (!t) {
        clack_error_set(err, CLACK_ERR_NOT_FOUND, "there is no coding sheet named %s", name);
        clack_error_where(err, "args.name");
    }
    return t;
}

CMD(clack_cmd_career_sheet_list)
{
    (void)args;
    if (!career(s, err))
        return false;
    cJSON *list = cJSON_AddArrayToObject(result, "sheets");
    bool ok = list != NULL;
    for (uint32_t i = 0; ok && i < s->project->sheets.n; i++) {
        cJSON *str = cJSON_CreateString(s->project->sheets.items[i].name);
        ok = str != NULL;
        if (str)
            cJSON_AddItemToArray(list, str);
    }
    return ok || clack_oom(err);
}

CMD(clack_cmd_career_sheet_read)
{
    const ClackTestText *t = arg_sheet(s, args, err);
    return t && ((cJSON_AddStringToObject(result, "name", t->name) &&
                  cJSON_AddStringToObject(result, "text", t->text)) ||
                 clack_oom(err));
}

CMD(clack_cmd_career_sheet_write)
{
    const char *name = NULL, *text = NULL;
    if (!career(s, err) || !clack_arg_name(args, "name", true, &name, err) ||
        !clack_arg_str(args, "text", true, &text, err))
        return false;
    ClackSheet sh;
    ClackParseError pe;
    if (!clack_sheet_parse(text, &sh, &pe)) {
        clack_error_set(err, CLACK_ERR_SYNTAX, "%s", pe.message);
        if (pe.line)
            clack_error_where(err, "text:%u", (unsigned)pe.line);
        else
            clack_error_where(err, "text");
        return false;
    }
    bool created = !clack_textset_find(&s->project->sheets, name);
    if (!clack_textset_set(&s->project->sheets, name, text))
        return clack_oom(err);
    clack_session_career_changed(s);
    return (cJSON_AddStringToObject(result, "name", name) &&
            cJSON_AddBoolToObject(result, "created", created) &&
            cJSON_AddNumberToObject(result, "inputs", sh.n_inputs) &&
            cJSON_AddNumberToObject(result, "steps", sh.n_steps)) ||
           clack_oom(err);
}

CMD(clack_cmd_career_sheet_delete)
{
    (void)result;
    const ClackTestText *t = arg_sheet(s, args, err);
    if (!t)
        return false;
    clack_textset_remove(&s->project->sheets, t->name);
    clack_session_career_changed(s);
    return true;
}

/* ------------------------------------------------------------------------ */
/* Machines                                                                  */

static bool machine_json(const ClackCareer *c, const ClackMachine *m, cJSON *o)
{
    uint32_t operator_id = 0;
    for (uint32_t i = 0; i < c->n_staff; i++)
        if (c->staff[i].machine == m->id)
            operator_id = c->staff[i].id;
    bool ok = cJSON_AddStringToObject(o, "machine", m->name) &&
              cJSON_AddStringToObject(o, "chip", m->chip) && money(o, "cost", m->cost) &&
              cJSON_AddBoolToObject(o, "commissioned", m->commissioned) &&
              cJSON_AddNumberToObject(o, "jobs_done", m->done);
    if (ok && m->commissioned)
        ok = cJSON_AddStringToObject(o, "job", c->data->jobs[m->job].id) &&
             cJSON_AddStringToObject(o, "sheet", m->sheet) &&
             clack_add_time(o, "time_per_job", m->ms_per_job * UINT64_C(1000000000));
    if (ok)
        ok = operator_id ? cJSON_AddNumberToObject(o, "operator", operator_id) != NULL
                         : cJSON_AddNullToObject(o, "operator") != NULL;
    return ok;
}

CMD(clack_cmd_career_machine_list)
{
    (void)args;
    ClackCareer *c = career(s, err);
    if (!c)
        return false;
    cJSON *list = cJSON_AddArrayToObject(result, "machines");
    bool ok = list != NULL;
    for (uint32_t i = 0; ok && i < c->n_machines; i++) {
        cJSON *o = cJSON_CreateObject();
        ok = o != NULL;
        if (o) {
            cJSON_AddItemToArray(list, o);
            ok = machine_json(c, &c->machines[i], o);
        }
    }
    return ok || clack_oom(err);
}

CMD(clack_cmd_career_machine_build)
{
    const char *chip = NULL, *name = NULL;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_str(args, "chip", false, &chip, err) ||
        !clack_arg_str(args, "name", false, &name, err))
        return false;
    if (!chip)
        chip = s->project->top;
    if (!chip) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                        "name the chip to build ('chip'), or set the project's top chip");
        clack_error_where(err, "args.chip");
        return false;
    }
    if (!name)
        name = chip;
    uint64_t since = c->event_seq;
    char *snapshot = NULL;
    uint32_t id = 0;
    ClackCareerError ce;
    if (!clack_career_build(c, s->project->design, chip, name, &snapshot, &id, &ce)) {
        refused(err, &ce);
        if (strcmp(ce.code, "not_era_legal") == 0 || strcmp(ce.code, "not_found") == 0)
            clack_error_where(err, "args.chip");
        else if (strcmp(ce.code, "already_exists") == 0 || strcmp(ce.code, "invalid") == 0)
            clack_error_where(err, "args.name");
        return false;
    }
    bool ok = clack_textset_set(&s->project->machines, name, snapshot);
    free(snapshot);
    if (!ok)
        return clack_oom(err);
    clack_session_career_changed(s);
    int32_t mi = clack_career_find_machine(c, name);
    return (machine_json(c, &c->machines[mi], result) && money(result, "money", c->money) &&
            add_events(c, since, result)) ||
           clack_oom(err);
}

CMD(clack_cmd_career_machine_commission)
{
    const char *name = NULL, *sheet = NULL, *job = NULL;
    ClackCareer *c = career(s, err);
    if (!c || !clack_arg_name(args, "machine", true, &name, err) ||
        !clack_arg_name(args, "sheet", true, &sheet, err) ||
        !clack_arg_name(args, "job", true, &job, err))
        return false;
    const ClackTestText *sh = clack_textset_find(&s->project->sheets, sheet);
    if (!sh) {
        clack_error_set(err, CLACK_ERR_NOT_FOUND, "there is no coding sheet named %s", sheet);
        clack_error_where(err, "args.sheet");
        return false;
    }
    const ClackTestText *snap = clack_textset_find(&s->project->machines, name);
    ClackSimParams params;
    clack_session_sim_params(s, &params);
    uint64_t since = c->event_seq;
    ClackCommissionReport rep;
    ClackCareerError ce;
    if (!clack_career_commission(c, name, snap ? snap->text : NULL, job, sheet, sh->text, &params,
                                 &rep, &ce)) {
        refused(err, &ce);
        if (strcmp(ce.code, "bad_sheet") == 0) {
            if (rep.line)
                clack_error_where(err, "sheet %s:%u", sheet, (unsigned)rep.line);
            else
                clack_error_where(err, "args.sheet");
        } else if (strcmp(ce.code, "commission_failed") == 0 ||
                   strcmp(ce.code, "design_errors") == 0) {
            clack_error_where(err, "args.machine");
        } else if (strcmp(ce.code, "not_available") == 0) {
            clack_error_where(err, "args.job");
        }
        /* Commissioning draws sample jobs: the career changed. */
        clack_session_career_changed(s);
        return false;
    }
    clack_session_career_changed(s);
    int32_t mi = clack_career_find_machine(c, name);
    return (machine_json(c, &c->machines[mi], result) &&
            cJSON_AddNumberToObject(result, "samples", rep.samples) &&
            cJSON_AddNumberToObject(result, "right", rep.right) &&
            add_events(c, since, result)) ||
           clack_oom(err);
}
