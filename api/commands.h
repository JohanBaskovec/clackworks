/*
 * The command layer: one function per protocol command.
 *
 * Commands are the only way clients change or inspect the game. The headless
 * protocol, the MCP server and the GUI all call them, so a feature can't exist
 * in only one client (design rule: no feature exists only in the GUI).
 *
 * A command receives its arguments as a JSON object and fills in a result
 * object, or reports an error. Transport details (lines, ids, framing) are the
 * client's business, not the command's.
 */
#ifndef CLACK_API_COMMANDS_H
#define CLACK_API_COMMANDS_H

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"
#include "error.h"
#include "session.h"

/*
 * Runs a command. `args` is the request's argument object (never NULL; the
 * dispatcher passes an empty object when the request had none). On success,
 * fill `result` (an empty object) and return true. On failure, set `err` and
 * return false; `result` is then discarded.
 */
typedef bool (*ClackCommandFn)(ClackSession *session, const cJSON *args, cJSON *result,
                               ClackError *err);

typedef struct ClackCommand {
    const char *name;    /* "group.verb", e.g. "sim.run" */
    const char *summary; /* one line, shown by commands.list */
    /* Names of the arguments the command accepts, NULL-terminated. Requests
     * with any other argument are rejected before the command runs, so a
     * typo in an argument name is an error rather than silently ignored. */
    const char *const *args;
    ClackCommandFn run;
} ClackCommand;

size_t clack_command_count(void);
const ClackCommand *clack_command_at(size_t index);

/* Returns NULL if there is no command with that name. */
const ClackCommand *clack_command_find(const char *name);

/*
 * Looks up and runs a command, checking its argument names first.
 * `args` may be NULL (no arguments).
 */
bool clack_command_run(ClackSession *session, const char *name, const cJSON *args, cJSON *result,
                       ClackError *err);

#endif
