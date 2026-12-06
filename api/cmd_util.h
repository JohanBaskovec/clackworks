/*
 * Helpers shared by the command implementations: reading arguments with
 * precise errors, and building results.
 *
 * Argument readers leave *out untouched when an optional argument is absent,
 * so callers set the default first. They return false (with err set) when
 * the argument is missing but required, or has the wrong type or value.
 */
#ifndef CLACK_API_CMD_UTIL_H
#define CLACK_API_CMD_UTIL_H

#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"
#include "elaborate.h"
#include "error.h"
#include "session.h"

bool clack_arg_str(const cJSON *args, const char *name, bool required, const char **out,
                   ClackError *err);
/* A string that is a valid chip, part or test name. */
bool clack_arg_name(const cJSON *args, const char *name, bool required, const char **out,
                    ClackError *err);
bool clack_arg_uint(const cJSON *args, const char *name, bool required, uint64_t max,
                    uint64_t *out, ClackError *err);
bool clack_arg_bool(const cJSON *args, const char *name, bool required, bool *out,
                    ClackError *err);
/* A duration: a number of ticks, or a string with a unit ("10ms"). */
bool clack_arg_time(const cJSON *args, const char *name, bool required, uint64_t *out,
                    ClackError *err);

/* Sets an internal "out of memory" error; returns false. */
bool clack_oom(ClackError *err);

/* Adds a time as ticks ("<key>") and as text ("<key>_text"). */
bool clack_add_time(cJSON *obj, const char *key, uint64_t ticks);

/* Elaboration diagnostics as JSON objects. */
cJSON *clack_diag_json(const ClackDiagnostic *d);

/* The chip named by args.<arg>, or an error naming the argument. */
ClackChip *clack_arg_chip(ClackSession *s, const cJSON *args, const char *arg, bool required,
                          ClackError *err);

#endif
