#include "commands.h"

#include <string.h>

#include "clack.h"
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

static const ClackCommand commands[] = {
    {"commands.list", "List every command with a one-line summary and its arguments.", no_args,
     cmd_commands_list},
    {"protocol.info", "Game name, game version and protocol version.", no_args,
     cmd_protocol_info},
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
