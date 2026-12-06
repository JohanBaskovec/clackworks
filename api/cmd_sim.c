/* sim.*, power.*, probe.* and the inspect commands that need elaboration. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cmd_util.h"
#include "commands_internal.h"
#include "fixmath.h"
#include "units.h"

#define DEFAULT_SETTLE_LIMIT UINT64_C(1000000000000) /* 1 s */
#define MAX_DIAGS_LISTED 200

static ClackBench *bench(ClackSession *s, ClackError *err)
{
    if (!s->bench.sim) {
        clack_error_set(err, CLACK_ERR_NO_SIMULATION,
                        "no chip is open on the bench (sim.open opens one)");
        return NULL;
    }
    return &s->bench;
}

static bool is_board(const ClackSession *s, const char *chip)
{
    return s->project->top && strcmp(s->project->top, chip) == 0;
}

static const char *runtime_kind(ClackDiagKind k)
{
    switch (k) {
    case CLACK_DIAG_SHORT: return "short";
    case CLACK_DIAG_SHORT_ELEMENT: return "short_element";
    case CLACK_DIAG_FIGHT: return "fight";
    case CLACK_DIAG_LOAD_UNCERTAIN: return "load_uncertain";
    case CLACK_DIAG_WEAK: return "weak";
    }
    return "?";
}

static const char *runtime_message(ClackDiagKind k)
{
    switch (k) {
    case CLACK_DIAG_SHORT: return "short circuit: strong paths to both 1 and 0";
    case CLACK_DIAG_SHORT_ELEMENT: return "short circuit through one element";
    case CLACK_DIAG_FIGHT: return "driven to 1 and 0 with similar strength: the level is unknown";
    case CLACK_DIAG_LOAD_UNCERTAIN: return "a relay coil or lamp depends on an unknown level";
    case CLACK_DIAG_WEAK: return "reached only through too many diodes: the level is too weak";
    }
    return "?";
}

static cJSON *runtime_json(const ClackBench *b, const ClackDiag *d)
{
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return NULL;
    bool ok = cJSON_AddStringToObject(o, "kind", runtime_kind(d->kind)) &&
              cJSON_AddStringToObject(o, "message", runtime_message(d->kind)) &&
              clack_add_time(o, "time", d->time);
    if (ok) {
        if (d->kind == CLACK_DIAG_SHORT || d->kind == CLACK_DIAG_FIGHT ||
            d->kind == CLACK_DIAG_WEAK) {
            const char *name = clack_netlist_node_name(clack_elab_netlist(b->elab), d->index);
            ok = cJSON_AddStringToObject(o, "where", name ? name : "?") != NULL;
        } else {
            ok = cJSON_AddNumberToObject(o, d->kind == CLACK_DIAG_LOAD_UNCERTAIN ? "load"
                                                                                  : "element",
                                         d->index) != NULL;
        }
    }
    if (!ok) {
        cJSON_Delete(o);
        return NULL;
    }
    return o;
}

/* Adds "diagnostics": the runtime problems found since the last report. */
static bool add_new_runtime(ClackBench *b, cJSON *result)
{
    cJSON *list = cJSON_AddArrayToObject(result, "diagnostics");
    if (!list)
        return false;
    uint32_t n = clack_sim_diag_count(b->sim);
    for (uint32_t i = b->diags_seen; i < n; i++) {
        if (i - b->diags_seen >= MAX_DIAGS_LISTED)
            break;
        cJSON *o = runtime_json(b, clack_sim_diag(b->sim, i));
        if (!o)
            return false;
        cJSON_AddItemToArray(list, o);
    }
    b->diags_seen = n;
    return true;
}

static bool add_state(const ClackSession *s, cJSON *result)
{
    const ClackBench *b = &s->bench;
    return cJSON_AddStringToObject(result, "chip", b->chip) &&
           cJSON_AddBoolToObject(result, "powered", clack_sim_powered(b->sim)) &&
           clack_add_time(result, "time", clack_sim_time(b->sim));
}

/* ------------------------------------------------------------------------ */
/* sim.*                                                                     */

static const ClackDiagnostic *first_error(const ClackElab *e)
{
    for (uint32_t i = 0; i < clack_elab_diag_count(e); i++)
        if (clack_elab_diag(e, i)->severity == CLACK_SEV_ERROR)
            return clack_elab_diag(e, i);
    return NULL;
}

/* The chip a command is about: args.chip, else the bench's, else the top. */
static const char *default_chip(ClackSession *s, const cJSON *args, bool use_bench,
                                ClackError *err)
{
    const char *name = NULL;
    if (!clack_arg_str(args, "chip", false, &name, err))
        return NULL;
    if (!name && use_bench && s->bench.chip)
        name = s->bench.chip;
    if (!name)
        name = s->project->top;
    if (!name) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                        "give 'chip' (or set the project's top chip with project.settings.set)");
        clack_error_where(err, "args.chip");
        return NULL;
    }
    if (!clack_design_find(s->project->design, name)) {
        clack_error_set(err, CLACK_ERR_NOT_FOUND, "there is no chip named %s", name);
        clack_error_where(err, "args.chip");
        return NULL;
    }
    return name;
}

CMD(clack_cmd_sim_open)
{
    const char *name = default_chip(s, args, false, err);
    if (!name)
        return false;
    char *chip = clack_strdup(name);
    ClackElab *e = chip ? clack_elaborate(s->project->design, chip) : NULL;
    if (!e) {
        free(chip);
        return clack_oom(err);
    }
    if (!clack_elab_netlist(e)) {
        const ClackDiagnostic *d = first_error(e);
        clack_error_set(err, CLACK_ERR_DESIGN,
                        "chip %s has %u error(s) (inspect.diagnostics lists them); first: %s",
                        chip, (unsigned)clack_elab_error_count(e), d ? d->message : "?");
        if (d && d->where[0])
            clack_error_where(err, "%s", d->where);
        clack_elab_free(e);
        free(chip);
        return false;
    }
    ClackSimParams params;
    clack_session_sim_params(s, &params);
    ClackSim *sim = clack_sim_new(clack_elab_netlist(e), &params);
    if (!sim) {
        clack_elab_free(e);
        free(chip);
        return clack_oom(err);
    }
    clack_session_close_bench(s);
    s->bench = (ClackBench){chip, e, sim, s->design_revision, 0};

    const ClackNetlist *nl = clack_elab_netlist(e);
    cJSON *pins = NULL;
    bool ok = add_state(s, result) && cJSON_AddBoolToObject(result, "board", is_board(s, chip)) &&
              cJSON_AddNumberToObject(result, "nodes", clack_netlist_node_count(nl)) &&
              cJSON_AddNumberToObject(result, "relays", clack_netlist_relay_count(nl)) &&
              cJSON_AddNumberToObject(result, "lamps", clack_netlist_lamp_count(nl)) &&
              cJSON_AddNumberToObject(result, "warnings", clack_elab_diag_count(e)) &&
              (pins = cJSON_AddArrayToObject(result, "pins")) != NULL;
    for (uint32_t i = 0; ok && i < clack_elab_pin_count(e); i++) {
        const ClackPinDef *p = clack_elab_pin(e, i);
        cJSON *o = cJSON_CreateObject();
        ok = o != NULL;
        if (!o)
            break;
        cJSON_AddItemToArray(pins, o);
        ok = cJSON_AddStringToObject(o, "name", p->name) &&
             cJSON_AddStringToObject(o, "dir", p->dir == CLACK_DIR_IN    ? "in"
                                               : p->dir == CLACK_DIR_OUT ? "out"
                                                                         : "inout") &&
             cJSON_AddNumberToObject(o, "width", p->width);
    }
    return ok || clack_oom(err);
}

CMD(clack_cmd_sim_close)
{
    (void)args;
    (void)result;
    (void)err;
    clack_session_close_bench(s);
    return true;
}

CMD(clack_cmd_sim_status)
{
    (void)args;
    const ClackBench *b = &s->bench;
    if (!b->sim)
        return cJSON_AddBoolToObject(result, "open", false) || clack_oom(err);
    return (cJSON_AddBoolToObject(result, "open", true) && add_state(s, result) &&
            cJSON_AddBoolToObject(result, "board", is_board(s, b->chip)) &&
            /* The design changed since sim.open: open it again to see the edits. */
            cJSON_AddBoolToObject(result, "stale", b->revision != s->design_revision) &&
            cJSON_AddNumberToObject(result, "diagnostics", clack_sim_diag_count(b->sim))) ||
           clack_oom(err);
}

CMD(clack_cmd_sim_step)
{
    uint64_t ticks = 0;
    ClackBench *b = bench(s, err);
    if (!b || !clack_arg_uint(args, "ticks", true, UINT64_MAX, &ticks, err))
        return false;
    clack_sim_run_until(b->sim, clack_add_sat(clack_sim_time(b->sim), ticks));
    return (add_state(s, result) && add_new_runtime(b, result)) || clack_oom(err);
}

CMD(clack_cmd_sim_run)
{
    uint64_t t = 0, limit = DEFAULT_SETTLE_LIMIT;
    bool settle = false;
    bool has_time = cJSON_GetObjectItemCaseSensitive(args, "time") != NULL;
    ClackBench *b = bench(s, err);
    if (!b || !clack_arg_time(args, "time", false, &t, err) ||
        !clack_arg_bool(args, "settle", false, &settle, err) ||
        !clack_arg_time(args, "limit", false, &limit, err))
        return false;
    if (has_time == settle) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                        "give either 'time' (run for that long) or \"settle\": true (run until "
                        "nothing changes, at most 'limit', default 1s)");
        return false;
    }
    bool settled = true;
    if (settle)
        settled = clack_sim_settle(b->sim, limit);
    else
        clack_sim_run_until(b->sim, clack_add_sat(clack_sim_time(b->sim), t));
    return (add_state(s, result) && (!settle || cJSON_AddBoolToObject(result, "settled", settled)) &&
            add_new_runtime(b, result)) ||
           clack_oom(err);
}

/* ------------------------------------------------------------------------ */
/* power.*                                                                   */

static bool power(ClackSession *s, cJSON *result, ClackError *err, bool off, bool on)
{
    ClackBench *b = bench(s, err);
    if (!b)
        return false;
    if (off)
        clack_sim_power(b->sim, false);
    if (on)
        clack_sim_power(b->sim, true);
    return add_state(s, result) || clack_oom(err);
}

CMD(clack_cmd_power_on)
{
    (void)args;
    return power(s, result, err, false, true);
}

CMD(clack_cmd_power_off)
{
    (void)args;
    return power(s, result, err, true, false);
}

CMD(clack_cmd_power_cycle)
{
    (void)args;
    return power(s, result, err, true, true);
}

/* ------------------------------------------------------------------------ */
/* probe.*                                                                   */

/* A signal's value: 0, 1 or "x" for one bit; a number for a bus with no
 * unknown bits; else a bit string "0b1x01" (most significant bit first). */
static bool add_value(cJSON *o, const ClackSim *sim, const ClackNode *nodes, uint32_t w)
{
    char bits[CLACK_MAX_WIDTH + 3] = "0b";
    bool unknown = false;
    uint64_t v = 0;
    for (uint32_t i = 0; i < w; i++) {
        ClackValue x = clack_sim_value(sim, nodes[i]);
        bits[2 + w - 1 - i] = x == CLACK_X ? 'x' : x == CLACK_1 ? '1' : '0';
        unknown |= x == CLACK_X;
        if (x == CLACK_1)
            v |= UINT64_C(1) << i;
    }
    bits[2 + w] = '\0';
    if (w == 1)
        return unknown ? cJSON_AddStringToObject(o, "value", "x") != NULL
                       : cJSON_AddNumberToObject(o, "value", (double)v) != NULL;
    bool ok = (unknown || w > 53) ? cJSON_AddStringToObject(o, "value", bits) != NULL
                                  : cJSON_AddNumberToObject(o, "value", (double)v) != NULL;
    return ok && cJSON_AddStringToObject(o, "bits", bits + 2);
}

static bool probe_one(ClackBench *b, const char *path, cJSON *list, const char *where,
                      ClackError *err)
{
    ClackNode nodes[CLACK_MAX_WIDTH];
    uint32_t w = clack_elab_lookup(b->elab, path, nodes, CLACK_MAX_WIDTH);
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return clack_oom(err);
    cJSON_AddItemToArray(list, o);
    if (!cJSON_AddStringToObject(o, "path", path))
        return clack_oom(err);
    if (w) {
        return (cJSON_AddNumberToObject(o, "width", w) && add_value(o, b->sim, nodes, w)) ||
               clack_oom(err);
    }
    uint32_t k = clack_elab_find_lamp(b->elab, path);
    if (k != CLACK_NONE)
        return (cJSON_AddStringToObject(o, "kind", "lamp") &&
                cJSON_AddBoolToObject(o, "lit", clack_sim_lamp_lit(b->sim, k))) ||
               clack_oom(err);
    bool button;
    k = clack_elab_find_switch(b->elab, path, &button);
    if (k != CLACK_NONE)
        return (cJSON_AddStringToObject(o, "kind", button ? "button" : "switch") &&
                cJSON_AddBoolToObject(o, "on", clack_sim_switch_on(b->sim, k))) ||
               clack_oom(err);
    k = clack_elab_find_relay(b->elab, path);
    if (k != CLACK_NONE)
        return (cJSON_AddStringToObject(o, "kind", "relay") &&
                cJSON_AddBoolToObject(o, "coil", clack_sim_coil_energised(b->sim, k)) &&
                cJSON_AddBoolToObject(o, "pulled_in", clack_sim_relay_pulled_in(b->sim, k))) ||
               clack_oom(err);
    clack_error_set(err, CLACK_ERR_NOT_FOUND,
                    "chip %s has nothing at %s (inspect.nets lists the paths)", b->chip, path);
    clack_error_where(err, "%s", where);
    return false;
}

CMD(clack_cmd_probe_read)
{
    ClackBench *b = bench(s, err);
    if (!b)
        return false;
    const char *path = NULL;
    const cJSON *paths = cJSON_GetObjectItemCaseSensitive(args, "paths");
    if (!clack_arg_str(args, "path", false, &path, err))
        return false;
    if (!path == !paths || (paths && !cJSON_IsArray(paths))) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                        "give either 'path' (a string) or 'paths' (an array of strings)");
        clack_error_where(err, paths ? "args.paths" : "args");
        return false;
    }
    cJSON *list = cJSON_AddArrayToObject(result, "values");
    if (!list || !clack_add_time(result, "time", clack_sim_time(b->sim)))
        return clack_oom(err);
    if (path)
        return probe_one(b, path, list, "args.path", err);
    int i = 0;
    const cJSON *p;
    cJSON_ArrayForEach(p, paths) {
        char where[32];
        snprintf(where, sizeof where, "args.paths[%d]", i++);
        if (!cJSON_IsString(p)) {
            clack_error_set(err, CLACK_ERR_INVALID_ARGS, "paths must be strings");
            clack_error_where(err, "%s", where);
            return false;
        }
        if (!probe_one(b, p->valuestring, list, where, err))
            return false;
    }
    return true;
}

/* A pin value: a number, or a string "z" (release), "0x..", "0b.." or decimal. */
static bool pin_value(const cJSON *v, bool *release, uint64_t *num)
{
    *release = false;
    if (cJSON_IsNumber(v)) {
        double d = v->valuedouble;
        if (!(d >= 0 && d <= 9007199254740992.0) || (double)(uint64_t)d != d)
            return false;
        *num = (uint64_t)d;
        return true;
    }
    if (!cJSON_IsString(v))
        return false;
    const char *t = v->valuestring;
    if (strcmp(t, "z") == 0 || strcmp(t, "Z") == 0) {
        *release = true;
        return true;
    }
    if (t[0] == '0' && (t[1] == 'x' || t[1] == 'b')) {
        unsigned base = t[1] == 'x' ? 16 : 2;
        uint64_t x = 0;
        if (!t[2] || strlen(t + 2) > (base == 16 ? 16u : 64u))
            return false;
        for (const char *c = t + 2; *c; c++) {
            unsigned d = *c >= '0' && *c <= '9'   ? (unsigned)(*c - '0')
                         : *c >= 'a' && *c <= 'f' ? (unsigned)(*c - 'a' + 10)
                         : *c >= 'A' && *c <= 'F' ? (unsigned)(*c - 'A' + 10)
                                                  : 99;
            if (d >= base)
                return false;
            x = x * base + d;
        }
        *num = x;
        return true;
    }
    return clack_parse_uint(t, UINT64_MAX, num);
}

CMD(clack_cmd_probe_pins_set)
{
    ClackBench *b = bench(s, err);
    if (!b)
        return false;
    const cJSON *pins = cJSON_GetObjectItemCaseSensitive(args, "pins");
    if (!cJSON_IsObject(pins)) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                        "'pins' must be an object of pin names and values, e.g. "
                        "{\"A\": 1, \"D\": \"0x3\", \"EN\": \"z\"}");
        clack_error_where(err, "args.pins");
        return false;
    }
    if (is_board(s, b->chip)) {
        clack_error_set(err, CLACK_ERR_NOT_ALLOWED,
                        "%s is the board: its inputs come only from devices (open a chip on its "
                        "own to drive its pins)",
                        b->chip);
        return false;
    }
    /* Check every pin before driving any. */
    const cJSON *p;
    for (int pass = 0; pass < 2; pass++) {
        cJSON_ArrayForEach(p, pins) {
            uint32_t i, n = clack_elab_pin_count(b->elab);
            for (i = 0; i < n; i++)
                if (strcmp(clack_elab_pin(b->elab, i)->name, p->string) == 0)
                    break;
            if (i == n) {
                clack_error_set(err, CLACK_ERR_NOT_FOUND, "chip %s has no pin %s", b->chip,
                                p->string);
                clack_error_where(err, "args.pins.%s", p->string);
                return false;
            }
            const ClackPinDef *def = clack_elab_pin(b->elab, i);
            if (def->dir == CLACK_DIR_OUT) {
                clack_error_set(err, CLACK_ERR_NOT_ALLOWED, "%s is an output of chip %s",
                                p->string, b->chip);
                clack_error_where(err, "args.pins.%s", p->string);
                return false;
            }
            bool release;
            uint64_t v = 0;
            if (!pin_value(p, &release, &v) || (def->width < 64 && v >> def->width)) {
                clack_error_set(err, CLACK_ERR_INVALID_ARGS,
                                "%s takes 0 to %llu, or \"z\" to release it", p->string,
                                (unsigned long long)(def->width >= 64
                                                         ? UINT64_MAX
                                                         : (UINT64_C(1) << def->width) - 1));
                clack_error_where(err, "args.pins.%s", p->string);
                return false;
            }
            if (pass == 0)
                continue;
            const ClackNode *nodes = clack_elab_pin_nodes(b->elab, i);
            for (uint32_t k = 0; k < def->width; k++)
                clack_sim_set_input(b->sim, nodes[k],
                                    release ? CLACK_IN_Z
                                    : (v >> k) & 1 ? CLACK_IN_1
                                                   : CLACK_IN_0);
        }
    }
    clack_sim_run_until(b->sim, clack_sim_time(b->sim)); /* takes effect now */
    return add_state(s, result) || clack_oom(err);
}

/* ------------------------------------------------------------------------ */
/* inspect.diagnostics, inspect.nets                                         */

/* The elaboration of `chip`: the bench's when it is current, else a new one
 * (in *own, for the caller to free). */
static const ClackElab *elab_for(ClackSession *s, const char *chip, ClackElab **own)
{
    *own = NULL;
    const ClackBench *b = &s->bench;
    if (b->elab && strcmp(b->chip, chip) == 0 && b->revision == s->design_revision)
        return b->elab;
    *own = clack_elaborate(s->project->design, chip);
    return *own;
}

CMD(clack_cmd_inspect_diagnostics)
{
    const char *chip = default_chip(s, args, true, err);
    if (!chip)
        return false;
    ClackElab *own;
    const ClackElab *e = elab_for(s, chip, &own);
    if (!e)
        return clack_oom(err);
    uint32_t n = clack_elab_diag_count(e), errors = clack_elab_error_count(e);
    cJSON *list = NULL;
    bool ok = cJSON_AddStringToObject(result, "chip", chip) &&
              cJSON_AddNumberToObject(result, "errors", errors) &&
              cJSON_AddNumberToObject(result, "warnings", n - errors) &&
              (list = cJSON_AddArrayToObject(result, "diagnostics")) != NULL;
    for (uint32_t i = 0; ok && i < n && i < MAX_DIAGS_LISTED; i++) {
        cJSON *d = clack_diag_json(clack_elab_diag(e, i));
        ok = d != NULL;
        if (d)
            cJSON_AddItemToArray(list, d);
    }
    /* Problems seen while running, when this chip is on the bench. */
    if (ok && !own && s->bench.sim) {
        cJSON *rt = cJSON_AddArrayToObject(result, "runtime");
        ok = rt != NULL;
        uint32_t m = clack_sim_diag_count(s->bench.sim);
        for (uint32_t i = 0; ok && i < m && i < MAX_DIAGS_LISTED; i++) {
            cJSON *d = runtime_json(&s->bench, clack_sim_diag(s->bench.sim, i));
            ok = d != NULL;
            if (d)
                cJSON_AddItemToArray(rt, d);
        }
    }
    clack_elab_free(own);
    return ok || clack_oom(err);
}

CMD(clack_cmd_inspect_nets)
{
    const char *prefix = "";
    uint64_t limit = 200;
    const char *chip = default_chip(s, args, true, err);
    if (!chip || !clack_arg_str(args, "prefix", false, &prefix, err) ||
        !clack_arg_uint(args, "limit", false, 100000, &limit, err))
        return false;
    ClackElab *own;
    const ClackElab *e = elab_for(s, chip, &own);
    if (!e)
        return clack_oom(err);
    static const char *const kinds[] = {"node", "relay", "lamp", "switch"};
    size_t pl = strlen(prefix);
    uint32_t total = 0;
    cJSON *list = cJSON_AddArrayToObject(result, "nets");
    bool ok = list && cJSON_AddStringToObject(result, "chip", chip);
    for (uint32_t i = 0; ok && i < clack_elab_entry_count(e); i++) {
        uint32_t w;
        int kind;
        const char *path = clack_elab_entry(e, i, &w, &kind);
        if (strncmp(path, prefix, pl) != 0)
            continue;
        if (total++ >= limit)
            continue;
        bool button = false;
        if (kind == 3)
            clack_elab_find_switch(e, path, &button);
        const char *kind_name = button ? "button" : kinds[kind >= 0 && kind <= 3 ? kind : 0];
        cJSON *o = cJSON_CreateObject();
        ok = o != NULL;
        if (!o)
            break;
        cJSON_AddItemToArray(list, o);
        ok = cJSON_AddStringToObject(o, "path", path) &&
             cJSON_AddStringToObject(o, "kind", kind_name) &&
             (kind != 0 || cJSON_AddNumberToObject(o, "width", w));
    }
    ok = ok && cJSON_AddNumberToObject(result, "total", total);
    clack_elab_free(own);
    return ok || clack_oom(err);
}

/* ------------------------------------------------------------------------ */
/* devices.* — what a person can do from outside the machine (design.md §11) */

#define DEFAULT_PRESS UINT64_C(200000000000) /* a press lasts 200 ms */

CMD(clack_cmd_devices_view)
{
    (void)args;
    ClackBench *b = bench(s, err);
    if (!b)
        return false;
    cJSON *lamps = cJSON_AddArrayToObject(result, "lamps");
    cJSON *switches = lamps ? cJSON_AddArrayToObject(result, "switches") : NULL;
    bool ok = switches && clack_add_time(result, "time", clack_sim_time(b->sim));
    for (uint32_t i = 0; ok && i < clack_elab_entry_count(b->elab); i++) {
        int kind;
        const char *path = clack_elab_entry(b->elab, i, NULL, &kind);
        cJSON *o = NULL;
        if (kind == 2) {
            uint32_t k = clack_elab_find_lamp(b->elab, path);
            ok = (o = cJSON_CreateObject()) != NULL;
            if (o) {
                cJSON_AddItemToArray(lamps, o);
                ok = cJSON_AddStringToObject(o, "path", path) &&
                     cJSON_AddBoolToObject(o, "lit", clack_sim_lamp_lit(b->sim, k));
            }
        } else if (kind == 3) {
            bool button;
            uint32_t k = clack_elab_find_switch(b->elab, path, &button);
            ok = (o = cJSON_CreateObject()) != NULL;
            if (o) {
                cJSON_AddItemToArray(switches, o);
                ok = cJSON_AddStringToObject(o, "path", path) &&
                     cJSON_AddStringToObject(o, "kind", button ? "button" : "switch") &&
                     cJSON_AddBoolToObject(o, "on", clack_sim_switch_on(b->sim, k));
            }
        }
    }
    return ok || clack_oom(err);
}

static uint32_t arg_switch(ClackBench *b, const cJSON *args, bool want_button, ClackError *err)
{
    const char *path = NULL;
    if (!clack_arg_str(args, "path", true, &path, err))
        return CLACK_NONE;
    bool button;
    uint32_t k = clack_elab_find_switch(b->elab, path, &button);
    if (k == CLACK_NONE) {
        clack_error_set(err, CLACK_ERR_NOT_FOUND, "chip %s has no switch or button at %s",
                        b->chip, path);
        clack_error_where(err, "args.path");
    } else if (button != want_button) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS, "%s is a %s: use %s", path,
                        button ? "push button" : "toggle switch",
                        button ? "devices.button.press" : "devices.switch.set");
        clack_error_where(err, "args.path");
        k = CLACK_NONE;
    }
    return k;
}

CMD(clack_cmd_devices_switch_set)
{
    ClackBench *b = bench(s, err);
    bool on = false;
    if (!b)
        return false;
    uint32_t k = arg_switch(b, args, false, err);
    if (k == CLACK_NONE || !clack_arg_bool(args, "on", true, &on, err))
        return false;
    clack_sim_set_switch(b->sim, k, on);
    clack_sim_run_until(b->sim, clack_sim_time(b->sim));
    return add_state(s, result) || clack_oom(err);
}

CMD(clack_cmd_devices_button_press)
{
    ClackBench *b = bench(s, err);
    uint64_t hold = DEFAULT_PRESS;
    if (!b)
        return false;
    uint32_t k = arg_switch(b, args, true, err);
    if (k == CLACK_NONE || !clack_arg_time(args, "time", false, &hold, err))
        return false;
    if (hold == 0) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS, "a press lasts longer than 0");
        clack_error_where(err, "args.time");
        return false;
    }
    /* Pressed now, released by itself later; the simulation must run past
     * the release for it to happen (sim.run). With the power off there is
     * nothing to time it, so it is just pressed and released. */
    uint64_t now = clack_sim_time(b->sim);
    if (clack_sim_powered(b->sim)) {
        clack_sim_set_switch(b->sim, k, true);
        clack_sim_set_switch_at(b->sim, k, false, clack_add_sat(now, hold));
        clack_sim_run_until(b->sim, now);
    }
    return (add_state(s, result) && clack_add_time(result, "release_time",
                                                   clack_add_sat(now, hold))) ||
           clack_oom(err);
}
