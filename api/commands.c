#include "commands.h"

#include <string.h>

#include "clack.h"
#include "commands_internal.h"
#include "protocol_jsonl.h"

/* ------------------------------------------------------------------------ */
/* protocol.* — about the protocol itself                                    */

static const char *const no_args[] = {NULL};

static bool cmd_protocol_info(ClackSession *session, const cJSON *args, cJSON *result,
                              ClackError *err)
{
    (void)session;
    (void)args;
    if (!cJSON_AddStringToObject(result, "name", "clackworks") ||
        !cJSON_AddStringToObject(result, "version", clack_version()) ||
        !cJSON_AddNumberToObject(result, "protocol", CLACK_PROTOCOL_VERSION)) {
        clack_error_set(err, CLACK_ERR_INTERNAL, "out of memory");
        return false;
    }
    return true;
}

static bool cmd_commands_list(ClackSession *session, const cJSON *args, cJSON *result,
                              ClackError *err)
{
    (void)session;
    (void)args;
    cJSON *list = cJSON_AddArrayToObject(result, "commands");
    if (!list)
        goto oom;
    for (size_t i = 0; i < clack_command_count(); i++) {
        const ClackCommand *c = clack_command_at(i);
        cJSON *entry = cJSON_CreateObject();
        if (!entry)
            goto oom;
        cJSON_AddItemToArray(list, entry);
        if (!cJSON_AddStringToObject(entry, "name", c->name) ||
            !cJSON_AddStringToObject(entry, "summary", c->summary))
            goto oom;
        cJSON *arg_names = cJSON_AddArrayToObject(entry, "args");
        if (!arg_names)
            goto oom;
        for (const char *const *a = c->args; *a; a++) {
            cJSON *s = cJSON_CreateString(*a);
            if (!s)
                goto oom;
            cJSON_AddItemToArray(arg_names, s);
        }
    }
    return true;
oom:
    clack_error_set(err, CLACK_ERR_INTERNAL, "out of memory");
    return false;
}

/* ------------------------------------------------------------------------ */
/* The command table. Keep it sorted by name: commands.list shows it as is. */

/* Argument lists. */
static const char *const args_time[] = {"time", NULL};
static const char *const args_since[] = {"since", NULL};
static const char *const args_grant_chip[] = {"grant", "chip", NULL};
static const char *const args_limit[] = {"limit", NULL};
static const char *const args_answer_page[] = {"answer", "page", NULL};
static const char *const args_item[] = {"item", NULL};
static const char *const args_id[] = {"id", NULL};
static const char *const args_role[] = {"role", NULL};
static const char *const args_chip_name[] = {"chip", "name", NULL};
static const char *const args_part_place[] = {"chip", "kind", "name", "at", "poles", "rot", NULL};
static const char *const args_chip_index[] = {"chip", "index", NULL};
static const char *const args_part_rename[] = {"chip", "part", "name", NULL};
static const char *const args_part_move[] = {"chip", "part", "at", "reroute", NULL};
static const char *const args_part_delete[] = {"chip", "part", "keep_wires", NULL};
static const char *const args_wire_draw[] = {"chip", "points", "width", NULL};
static const char *const args_chip_at[] = {"chip", "at", NULL};
static const char *const args_machine_sheet_job[] = {"machine", "sheet", "job", NULL};
static const char *const args_path_time[] = {"path", "time", NULL};
static const char *const args_path_on[] = {"path", "on", NULL};
static const char *const args_name[] = {"name", NULL};
static const char *const args_name_form[] = {"name", "form", NULL};
static const char *const args_from_to[] = {"from", "to", NULL};
static const char *const args_text[] = {"text", NULL};
static const char *const args_chip_from_to[] = {"chip", "from", "to", NULL};
static const char *const args_chip[] = {"chip", NULL};
static const char *const args_chip_prefix_limit[] = {"chip", "prefix", "limit", NULL};
static const char *const args_pins[] = {"pins", NULL};
static const char *const args_path_paths[] = {"path", "paths", NULL};
static const char *const args_path[] = {"path", NULL};
static const char *const args_top_timing_seed_hardware_seed[] = {"top", "timing", "seed", "hardware_seed", NULL};
static const char *const args_time_settle_limit[] = {"time", "settle", "limit", NULL};
static const char *const args_ticks[] = {"ticks", NULL};
static const char *const args_name_text[] = {"name", "text", NULL};

static const ClackCommand commands[] = {
    {"career.advance", "Run the office for 'time' (the GUI does this with the wall clock).",
     args_time, clack_cmd_career_advance},
    {"career.events", "What happened in the office since event number 'since'.", args_since,
     clack_cmd_career_events},
    {"career.grant.submit", "Submit a chip for a grant; its test bench decides.",
     args_grant_chip, clack_cmd_career_grant_submit},
    {"career.grants.list", "Grants: what to build next, with briefs, hints and notes.", no_args,
     clack_cmd_career_grants_list},
    {"career.job.answer", "Answer the top page of the stack (or 'page') with a number.",
     args_answer_page, clack_cmd_career_job_answer},
    {"career.jobs.list", "The pages waiting on the stack, top first, and the kinds of work open.",
     args_limit, clack_cmd_career_jobs_list},
    {"career.machine.build", "Buy the parts for a chip (default: the top chip) and build it as "
     "a machine: a frozen copy of the design, named 'name'.",
     args_chip_name, clack_cmd_career_machine_build},
    {"career.machine.commission", "Run sample jobs of type 'job' through a machine as coding "
     "sheet 'sheet' says; once all come out right, an operator can run it for pay.",
     args_machine_sheet_job, clack_cmd_career_machine_commission},
    {"career.machine.list", "Your built machines: commissioned for what, how fast, who runs them.",
     no_args, clack_cmd_career_machine_list},
    {"career.sheet.delete", "Delete a coding sheet.", args_name, clack_cmd_career_sheet_delete},
    {"career.sheet.list", "The project's coding sheets.", no_args, clack_cmd_career_sheet_list},
    {"career.sheet.read", "A coding sheet's text.", args_name, clack_cmd_career_sheet_read},
    {"career.sheet.write", "Write a coding sheet: how operators run a machine on a job.",
     args_name_text, clack_cmd_career_sheet_write},
    {"career.shop.buy", "Buy an item from the shop.", args_item, clack_cmd_career_shop_buy},
    {"career.shop.list", "What the shop sells.", no_args, clack_cmd_career_shop_list},
    {"career.staff.fire", "Let a member of staff go.", args_id, clack_cmd_career_staff_fire},
    {"career.staff.hire", "Hire someone for a role (computer, operator...).", args_role,
     clack_cmd_career_staff_hire},
    {"career.staff.list", "Your staff and what they are doing, and the roles you can hire.",
     no_args, clack_cmd_career_staff_list},
    {"career.start", "Turn this project into a career: an empty desk and a stack of orders.",
     no_args, clack_cmd_career_start},
    {"career.status", "Money, era, the office clock and staff.", no_args,
     clack_cmd_career_status},
    {"chip.delete", "Delete a chip; lists the chips that used it.", args_name,
     clack_cmd_chip_delete},
    {"chip.list", "List the project's chips with their sizes.", no_args, clack_cmd_chip_list},
    {"chip.new", "Create an empty chip (form: panel, chassis, board or die).",
     args_name_form, clack_cmd_chip_new},
    {"chip.read", "A chip as canonical .chip text.", args_name, clack_cmd_chip_read},
    {"chip.rename", "Rename a chip and every instance of it.", args_from_to,
     clack_cmd_chip_rename},
    {"chip.write", "Add or replace chips from .chip text; returns each chip's diagnostics.",
     args_text, clack_cmd_chip_write},
    {"commands.list", "List every command with a one-line summary and its arguments.", no_args,
     cmd_commands_list},
    {"devices.button.press", "Press a push button; it is released after 'time' (default 200ms).",
     args_path_time, clack_cmd_devices_button_press},
    {"devices.switch.set", "Flip a toggle switch on or off.", args_path_on,
     clack_cmd_devices_switch_set},
    {"devices.view", "The lamps, switches and buttons on the bench and their states.", no_args,
     clack_cmd_devices_view},
    {"edit.connect", "Auto-route a wire between two pins of a chip (\"part.pin\" or a chip pin).",
     args_chip_from_to, clack_cmd_edit_connect},
    {"edit.part.delete", "Delete a part, with the wires ending on its pins (unless "
     "'keep_wires') and its net connections.",
     args_part_delete, clack_cmd_edit_part_delete},
    {"edit.part.move", "Move a part to 'at' ([x, y], grid steps); wires on its pins are routed "
     "again, or stay where they are with 'reroute': false.",
     args_part_move, clack_cmd_edit_part_move},
    {"edit.part.place", "Place a part of 'kind' at [x, y] (grid steps); named automatically "
     "unless 'name' is given.",
     args_part_place, clack_cmd_edit_part_place},
    {"edit.part.rename", "Give a part a new name (nets follow).", args_part_rename,
     clack_cmd_edit_part_rename},
    {"edit.wire.delete", "Delete wire number 'index' of a chip.", args_chip_index,
     clack_cmd_edit_wire_delete},
    {"edit.wire.draw", "Draw a wire through 'points' ([[x, y], ...], grid steps, across or down "
     "the grid) as on the board: it joins where it turns on a wire or passes a pin, and crosses "
     "wires it goes straight over.",
     args_wire_draw, clack_cmd_edit_wire_draw},
    {"edit.wire.erase", "Rub out the wire on grid point 'at' ([x, y]): wires through it are cut "
     "there.",
     args_chip_at, clack_cmd_edit_wire_erase},
    {"inspect.diagnostics", "Design problems of a chip, and runtime problems if it is on the bench.",
     args_chip, clack_cmd_inspect_diagnostics},
    {"inspect.nets", "The instance paths of a chip's nodes, relays and lamps.",
     args_chip_prefix_limit, clack_cmd_inspect_nets},
    {"inspect.parts", "A chip's pins and parts, with each part's pins and positions.",
     args_chip, clack_cmd_inspect_parts},
    {"power.cycle", "Switch the bench off and on again.", no_args, clack_cmd_power_cycle},
    {"power.off", "Switch the bench's power off.", no_args, clack_cmd_power_off},
    {"power.on", "Switch the bench's power on; the circuit starts from 0 V.", no_args,
     clack_cmd_power_on},
    {"probe.pins.set", "Drive or release input pins of a chip opened on its own.", args_pins,
     clack_cmd_probe_pins_set},
    {"probe.read", "Read signals, relays or lamps by instance path.", args_path_paths,
     clack_cmd_probe_read},
    {"project.info", "The project's folder, settings and size.", no_args, clack_cmd_project_info},
    {"project.new", "Create a project folder and switch to it.", args_path,
     clack_cmd_project_new},
    {"project.open", "Open a project folder.", args_path, clack_cmd_project_open},
    {"project.save", "Save the project (to 'path', or to its folder).", args_path,
     clack_cmd_project_save},
    {"project.settings.get", "The project's settings.", no_args, clack_cmd_project_settings_get},
    {"project.settings.set", "Change settings: top chip, timing (physical or unit), seeds.",
     args_top_timing_seed_hardware_seed, clack_cmd_project_settings_set},
    {"protocol.info", "Game name, game version and protocol version.", no_args,
     cmd_protocol_info},
    {"sim.close", "Take the chip off the bench.", no_args, clack_cmd_sim_close},
    {"sim.open", "Put a chip on the bench to simulate it (default: the top chip); power is off.",
     args_chip, clack_cmd_sim_open},
    {"sim.run", "Run for 'time', or until the circuit settles.", args_time_settle_limit,
     clack_cmd_sim_run},
    {"sim.status", "What is on the bench, the time and the power.", no_args,
     clack_cmd_sim_status},
    {"sim.step", "Run for a number of ticks (1 tick = 1 ps).", args_ticks,
     clack_cmd_sim_step},
    {"test.delete", "Delete a saved test bench.", args_name, clack_cmd_test_delete},
    {"test.list", "List the saved test benches and the chips they test.", no_args,
     clack_cmd_test_list},
    {"test.read", "A saved test bench's text.", args_name, clack_cmd_test_read},
    {"test.run", "Run a test bench (saved by 'name', or given as 'text').", args_name_text,
     clack_cmd_test_run},
    {"test.write", "Save a test bench under a name.", args_name_text, clack_cmd_test_write},
};

size_t clack_command_count(void)
{
    return sizeof commands / sizeof commands[0];
}

const ClackCommand *clack_command_at(size_t index)
{
    return index < clack_command_count() ? &commands[index] : NULL;
}

const ClackCommand *clack_command_find(const char *name)
{
    for (size_t i = 0; i < clack_command_count(); i++)
        if (strcmp(commands[i].name, name) == 0)
            return &commands[i];
    return NULL;
}

static bool arg_is_accepted(const ClackCommand *c, const char *name)
{
    for (const char *const *a = c->args; *a; a++)
        if (strcmp(*a, name) == 0)
            return true;
    return false;
}

bool clack_command_run(ClackSession *session, const char *name, const cJSON *args, cJSON *result,
                       ClackError *err)
{
    session->requests_handled++;

    const ClackCommand *c = clack_command_find(name);
    if (!c) {
        clack_error_set(err, CLACK_ERR_UNKNOWN_COMMAND,
                        "unknown command '%s' (commands.list lists them)", name);
        clack_error_where(err, "cmd");
        return false;
    }

    cJSON empty = {0};
    empty.type = cJSON_Object;
    if (!args)
        args = &empty;

    const cJSON *arg;
    cJSON_ArrayForEach(arg, args) {
        if (!arg_is_accepted(c, arg->string)) {
            clack_error_set(err, CLACK_ERR_INVALID_ARGS, "%s does not take an argument named '%s'",
                            c->name, arg->string);
            clack_error_where(err, "args.%s", arg->string);
            return false;
        }
    }

    return c->run(session, args, result, err);
}
