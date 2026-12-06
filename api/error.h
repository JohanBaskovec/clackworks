/*
 * Errors reported by commands.
 *
 * Every failing command reports a stable, machine-readable `code` (clients and
 * agents branch on it), a human-readable `message`, and optionally `where`: a
 * location such as an instance path or "args.name", so the person or agent
 * can find the problem without guessing.
 */
#ifndef CLACK_API_ERROR_H
#define CLACK_API_ERROR_H

#include <stdbool.h>
#include <stddef.h>

/* Stable error codes. Never change the text of an existing code. */
#define CLACK_ERR_PARSE           "parse_error"      /* the line is not valid JSON */
#define CLACK_ERR_INVALID_REQUEST "invalid_request"  /* valid JSON, but not a request */
#define CLACK_ERR_LINE_TOO_LONG   "line_too_long"    /* request line over the size limit */
#define CLACK_ERR_UNKNOWN_COMMAND "unknown_command"  /* no command with that name */
#define CLACK_ERR_INVALID_ARGS    "invalid_args"     /* arguments missing, unknown or wrong type */
#define CLACK_ERR_INTERNAL        "internal_error"   /* a bug or out of memory */
#define CLACK_ERR_NOT_FOUND       "not_found"        /* no chip, test, pin or path by that name */
#define CLACK_ERR_EXISTS          "already_exists"   /* the name is taken */
#define CLACK_ERR_SYNTAX          "syntax_error"     /* chip or test text doesn't parse; where = "text:LINE" */
#define CLACK_ERR_IO              "io_error"         /* a file or folder couldn't be read or written */
#define CLACK_ERR_NO_PATH         "no_project_path"  /* the project has no folder yet: give one */
#define CLACK_ERR_NO_SIMULATION   "no_simulation"    /* nothing is open on the bench (sim.open) */
#define CLACK_ERR_DESIGN          "design_errors"    /* the chip has errors (inspect.diagnostics) */
#define CLACK_ERR_NOT_ALLOWED     "not_allowed"      /* the game doesn't let anyone do that */
#define CLACK_ERR_ROUTE           "route_failed"     /* the auto-router found no path */
#define CLACK_ERR_TEST            "test_error"       /* a test bench couldn't run (not: failed) */

#if defined(__GNUC__) || defined(__clang__)
#define CLACK_PRINTF(fmt_index, first_arg) __attribute__((format(printf, fmt_index, first_arg)))
#else
#define CLACK_PRINTF(fmt_index, first_arg)
#endif

typedef struct ClackError {
    const char *code; /* one of CLACK_ERR_*; NULL means "no error" */
    char message[512];
    char where[256];  /* empty when there is no useful location */
} ClackError;

void clack_error_clear(ClackError *err);

/* Sets code and a printf-style message; clears `where`. */
void clack_error_set(ClackError *err, const char *code, const char *fmt, ...) CLACK_PRINTF(3, 4);

/* Sets the location of an error already set with clack_error_set. */
void clack_error_where(ClackError *err, const char *fmt, ...) CLACK_PRINTF(2, 3);

static inline bool clack_error_is_set(const ClackError *err)
{
    return err->code != NULL;
}

#endif
