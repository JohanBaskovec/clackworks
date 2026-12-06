#include "cmd_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "units.h"

static const cJSON *get(const cJSON *args, const char *name, bool required, ClackError *err)
{
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(args, name);
    if (!a && required) {
        clack_error_set(err, CLACK_ERR_INVALID_ARGS, "missing argument '%s'", name);
        clack_error_where(err, "args.%s", name);
    }
    return a;
}

static bool type_error(ClackError *err, const char *name, const char *what)
{
    clack_error_set(err, CLACK_ERR_INVALID_ARGS, "'%s' must be %s", name, what);
    clack_error_where(err, "args.%s", name);
    return false;
}

bool clack_arg_str(const cJSON *args, const char *name, bool required, const char **out,
                   ClackError *err)
{
    const cJSON *a = get(args, name, required, err);
    if (!a)
        return !required;
    if (!cJSON_IsString(a))
        return type_error(err, name, "a string");
    *out = a->valuestring;
    return true;
}

bool clack_arg_name(const cJSON *args, const char *name, bool required, const char **out,
                    ClackError *err)
{
    const char *s = NULL;
    if (!clack_arg_str(args, name, required, &s, err))
        return false;
    if (!s)
        return true;
    if (!clack_is_name(s))
        return type_error(err, name,
                          "a name: a letter or _, then letters, digits or _, at most 63 "
                          "characters");
    *out = s;
    return true;
}

bool clack_arg_uint(const cJSON *args, const char *name, bool required, uint64_t max,
                    uint64_t *out, ClackError *err)
{
    const cJSON *a = get(args, name, required, err);
    if (!a)
        return !required;
    /* Doubles hold integers exactly up to 2^53. */
    double v = cJSON_IsNumber(a) ? a->valuedouble : -1;
    if (!(v >= 0 && v <= 9007199254740992.0) || (double)(uint64_t)v != v || (uint64_t)v > max) {
        char what[64];
        snprintf(what, sizeof what, "a whole number from 0 to %llu",
                 (unsigned long long)(max < UINT64_C(9007199254740992) ? max
                                                                       : UINT64_C(9007199254740992)));
        return type_error(err, name, what);
    }
    *out = (uint64_t)v;
    return true;
}

bool clack_arg_bool(const cJSON *args, const char *name, bool required, bool *out,
                    ClackError *err)
{
    const cJSON *a = get(args, name, required, err);
    if (!a)
        return !required;
    if (!cJSON_IsBool(a))
        return type_error(err, name, "true or false");
    *out = cJSON_IsTrue(a);
    return true;
}

bool clack_arg_time(const cJSON *args, const char *name, bool required, uint64_t *out,
                    ClackError *err)
{
    const cJSON *a = get(args, name, required, err);
    if (!a)
        return !required;
    if (cJSON_IsString(a)) {
        if (!clack_parse_time(a->valuestring, out))
            return type_error(err, name, "a time: ticks, or a number with ps, ns, us, ms or s");
        return true;
    }
    return clack_arg_uint(args, name, required, UINT64_MAX, out, err);
}

bool clack_oom(ClackError *err)
{
    clack_error_set(err, CLACK_ERR_INTERNAL, "out of memory");
    return false;
}

/* An exact, readable time: the largest unit it reaches, with as many
 * decimals as it needs ("344ps", "1.345ns", "8ms"). */
static void format_time_text(char *out, size_t size, uint64_t ps)
{
    static const struct {
        const char *suffix;
        uint64_t mult;
        int digits;
    } units[] = {{"s", UINT64_C(1000000000000), 12},
                 {"ms", 1000000000, 9},
                 {"us", 1000000, 6},
                 {"ns", 1000, 3}};
    for (size_t i = 0; i < sizeof units / sizeof units[0]; i++) {
        if (ps < units[i].mult)
            continue;
        uint64_t whole = ps / units[i].mult, frac = ps % units[i].mult;
        if (!frac) {
            snprintf(out, size, "%llu%s", (unsigned long long)whole, units[i].suffix);
            return;
        }
        int digits = units[i].digits;
        while (frac % 10 == 0) {
            frac /= 10;
            digits--;
        }
        snprintf(out, size, "%llu.%0*llu%s", (unsigned long long)whole, digits,
                 (unsigned long long)frac, units[i].suffix);
        return;
    }
    snprintf(out, size, "%llups", (unsigned long long)ps);
}

bool clack_add_time(cJSON *obj, const char *key, uint64_t ticks)
{
    char text_key[64], text[48];
    snprintf(text_key, sizeof text_key, "%s_text", key);
    format_time_text(text, sizeof text, ticks);
    return cJSON_AddNumberToObject(obj, key, (double)ticks) &&
           cJSON_AddStringToObject(obj, text_key, text);
}

cJSON *clack_diag_json(const ClackDiagnostic *d)
{
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return NULL;
    bool ok = cJSON_AddStringToObject(o, "severity",
                                      d->severity == CLACK_SEV_ERROR ? "error" : "warning") &&
              cJSON_AddStringToObject(o, "code", d->code) &&
              cJSON_AddStringToObject(o, "message", d->message);
    if (ok && d->where[0])
        ok = cJSON_AddStringToObject(o, "where", d->where) != NULL;
    if (ok && d->chip[0])
        ok = cJSON_AddStringToObject(o, "chip", d->chip) != NULL;
    if (ok && d->line)
        ok = cJSON_AddNumberToObject(o, "line", d->line) != NULL;
    if (!ok) {
        cJSON_Delete(o);
        return NULL;
    }
    return o;
}

ClackChip *clack_arg_chip(ClackSession *s, const cJSON *args, const char *arg, bool required,
                          ClackError *err)
{
    const char *name = NULL;
    if (!clack_arg_str(args, arg, required, &name, err) || !name)
        return NULL;
    ClackChip *c = clack_design_find(s->project->design, name);
    if (!c) {
        clack_error_set(err, CLACK_ERR_NOT_FOUND, "there is no chip named %s (chip.list lists them)",
                        name);
        clack_error_where(err, "args.%s", arg);
    }
    return c;
}
