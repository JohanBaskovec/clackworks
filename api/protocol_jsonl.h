/*
 * The headless protocol: JSON Lines over a pair of streams.
 *
 * One JSON object per line in each direction.
 *
 *   request:  {"id": 1, "cmd": "protocol.info", "args": {}}
 *   success:  {"id": 1, "ok": true, "result": {...}}
 *   failure:  {"id": 1, "ok": false, "error": {"code": "...", "message": "...", "where": "..."}}
 *
 * - `id` is optional and echoed back unchanged (any JSON value); it is null in
 *   the response when the request had none or could not be parsed.
 * - `args` is optional; when present it must be an object.
 * - Blank lines are ignored. A trailing "\r" is accepted (CRLF line endings).
 * - Asynchronous notifications ({"event": ...}) will be added with the
 *   simulator; none exist yet.
 *
 * See design.md §11.
 */
#ifndef CLACK_API_PROTOCOL_JSONL_H
#define CLACK_API_PROTOCOL_JSONL_H

#include <stddef.h>
#include <stdio.h>

#include "session.h"

/* Bumped whenever the protocol changes in a way clients can notice. */
#define CLACK_PROTOCOL_VERSION 1

/* Longest request line accepted, in bytes (without the newline). Enough for a
 * large .chip file sent with chip.write, small enough to stop runaway input. */
#define CLACK_JSONL_MAX_LINE ((size_t)16 * 1024 * 1024)

/*
 * Handles one request line (without its newline; need not be NUL-terminated).
 * Returns the response line (without newline), to be freed with
 * clack_jsonl_free(), or NULL if the line was blank and needs no response.
 * Never returns NULL for a non-blank line unless out of memory.
 */
char *clack_jsonl_handle_line(ClackSession *session, const char *line, size_t len);

void clack_jsonl_free(char *response);

/*
 * Reads requests from `in` until end of file and writes one response line to
 * `out` for each, flushing after every line so an interactive client sees the
 * answer at once. Returns 0 at end of input, nonzero on an output or memory
 * failure.
 */
int clack_jsonl_serve(ClackSession *session, FILE *in, FILE *out);

#endif
