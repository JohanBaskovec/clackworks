#include "protocol_jsonl.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "commands.h"
#include "error.h"

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool is_blank(const char *s, size_t len)
{
    for (size_t i = 0; i < len; i++)
        if (!is_space(s[i]))
            return false;
    return true;
}

/* Builds {"id": <id or null>, "ok": false, "error": {...}} and prints it. */
static char *error_response(const cJSON *id, const ClackError *err)
{
    char *text = NULL;
    cJSON *resp = cJSON_CreateObject();
    if (!resp)
        return NULL;
    cJSON *id_copy = id ? cJSON_Duplicate(id, true) : cJSON_CreateNull();
    if (!id_copy)
        goto done;
    cJSON_AddItemToObject(resp, "id", id_copy);
    if (!cJSON_AddFalseToObject(resp, "ok"))
        goto done;
    cJSON *e = cJSON_AddObjectToObject(resp, "error");
    if (!e || !cJSON_AddStringToObject(e, "code", err->code) ||
        !cJSON_AddStringToObject(e, "message", err->message))
        goto done;
    if (err->where[0] && !cJSON_AddStringToObject(e, "where", err->where))
        goto done;
    text = cJSON_PrintUnformatted(resp);
done:
    cJSON_Delete(resp);
    return text;
}

/* Builds {"id": ..., "ok": true, "result": result}, taking ownership of result. */
static char *ok_response(const cJSON *id, cJSON *result)
{
    char *text = NULL;
    cJSON *resp = cJSON_CreateObject();
    if (!resp) {
        cJSON_Delete(result);
        return NULL;
    }
    cJSON *id_copy = id ? cJSON_Duplicate(id, true) : cJSON_CreateNull();
    if (!id_copy) {
        cJSON_Delete(result);
        goto done;
    }
    cJSON_AddItemToObject(resp, "id", id_copy);
    if (!cJSON_AddTrueToObject(resp, "ok")) {
        cJSON_Delete(result);
        goto done;
    }
    cJSON_AddItemToObject(resp, "result", result);
    text = cJSON_PrintUnformatted(resp);
done:
    cJSON_Delete(resp);
    return text;
}

char *clack_jsonl_handle_line(ClackSession *session, const char *line, size_t len)
{
    ClackError err;
    clack_error_clear(&err);

    if (is_blank(line, len))
        return NULL;

    /* Parse exactly one JSON value and allow only whitespace after it, so
     * two requests glued on one line are an error rather than half-ignored. */
    const char *end = NULL;
    cJSON *req = cJSON_ParseWithLengthOpts(line, len, &end, false);
    if (!req) {
        /* On failure cJSON points `end` at the error. (cJSON_GetErrorPtr()
         * would also work but reads a global, which isn't safe once several
         * sessions run on different threads.) */
        size_t offset = (end && end >= line && end <= line + len) ? (size_t)(end - line) : 0;
        clack_error_set(&err, CLACK_ERR_PARSE, "the line is not valid JSON (near byte %zu)",
                        offset);
        return error_response(NULL, &err);
    }
    if (end && !is_blank(end, len - (size_t)(end - line))) {
        clack_error_set(&err, CLACK_ERR_PARSE,
                        "unexpected text after the JSON value (one request per line)");
        cJSON_Delete(req);
        return error_response(NULL, &err);
    }

    char *text = NULL;
    const cJSON *id = NULL;

    if (!cJSON_IsObject(req)) {
        clack_error_set(&err, CLACK_ERR_INVALID_REQUEST, "a request must be a JSON object");
        goto fail;
    }

    id = cJSON_GetObjectItemCaseSensitive(req, "id");

    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(req, "cmd");
    if (!cJSON_IsString(cmd) || cmd->valuestring[0] == '\0') {
        clack_error_set(&err, CLACK_ERR_INVALID_REQUEST,
                        "a request needs a \"cmd\" string naming the command");
        clack_error_where(&err, "cmd");
        goto fail;
    }

    const cJSON *args = cJSON_GetObjectItemCaseSensitive(req, "args");
    if (args && !cJSON_IsObject(args)) {
        clack_error_set(&err, CLACK_ERR_INVALID_REQUEST, "\"args\" must be a JSON object");
        clack_error_where(&err, "args");
        goto fail;
    }

    /* Reject unknown top-level keys: a misspelt "args" would otherwise run
     * the command with no arguments. */
    const cJSON *field;
    cJSON_ArrayForEach(field, req) {
        if (strcmp(field->string, "id") != 0 && strcmp(field->string, "cmd") != 0 &&
            strcmp(field->string, "args") != 0) {
            clack_error_set(&err, CLACK_ERR_INVALID_REQUEST,
                            "unknown request field '%s' (expected id, cmd, args)", field->string);
            clack_error_where(&err, "%s", field->string);
            goto fail;
        }
    }

    cJSON *result = cJSON_CreateObject();
    if (!result) {
        clack_error_set(&err, CLACK_ERR_INTERNAL, "out of memory");
        goto fail;
    }
    if (!clack_command_run(session, cmd->valuestring, args, result, &err)) {
        cJSON_Delete(result);
        if (!clack_error_is_set(&err)) /* a command bug: failed without saying why */
            clack_error_set(&err, CLACK_ERR_INTERNAL, "%s failed without an error message",
                            cmd->valuestring);
        goto fail;
    }
    text = ok_response(id, result);
    cJSON_Delete(req);
    return text;

fail:
    text = error_response(id, &err);
    cJSON_Delete(req);
    return text;
}

void clack_jsonl_free(char *response)
{
    cJSON_free(response);
}

/* ------------------------------------------------------------------------ */
/* Line reading. Portable (no getline on Windows), any line length up to the  */
/* limit, and lines over the limit are skipped rather than buffered whole.    */

typedef enum { LINE_OK, LINE_EOF, LINE_TOO_LONG, LINE_NOMEM } LineStatus;

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} LineBuf;

static LineStatus read_line(FILE *in, LineBuf *buf)
{
    buf->len = 0;
    bool any = false;
    bool too_long = false;
    int c;
    while ((c = fgetc(in)) != EOF) {
        any = true;
        if (c == '\n')
            break;
        if (too_long)
            continue; /* discard the rest of an oversized line */
        if (buf->len >= CLACK_JSONL_MAX_LINE) {
            too_long = true;
            continue;
        }
        if (buf->len + 1 > buf->cap) {
            size_t cap = buf->cap ? buf->cap * 2 : 4096;
            char *p = realloc(buf->data, cap);
            if (!p)
                return LINE_NOMEM;
            buf->data = p;
            buf->cap = cap;
        }
        buf->data[buf->len++] = (char)c;
    }
    if (!any)
        return LINE_EOF;
    if (too_long)
        return LINE_TOO_LONG;
    if (buf->len > 0 && buf->data[buf->len - 1] == '\r')
        buf->len--;
    return LINE_OK;
}

static int write_line(FILE *out, const char *text)
{
    if (fputs(text, out) == EOF || fputc('\n', out) == EOF || fflush(out) == EOF)
        return 1;
    return 0;
}

int clack_jsonl_serve(ClackSession *session, FILE *in, FILE *out)
{
    LineBuf buf = {0};
    int rc = 0;

    for (;;) {
        LineStatus st = read_line(in, &buf);
        if (st == LINE_EOF)
            break;
        if (st == LINE_NOMEM) {
            rc = 1;
            break;
        }

        char *resp;
        if (st == LINE_TOO_LONG) {
            ClackError err;
            clack_error_set(&err, CLACK_ERR_LINE_TOO_LONG,
                            "request line longer than %zu bytes; it was skipped",
                            CLACK_JSONL_MAX_LINE);
            resp = error_response(NULL, &err);
            if (!resp) {
                rc = 1;
                break;
            }
        } else {
            resp = clack_jsonl_handle_line(session, buf.data ? buf.data : "", buf.len);
            if (!resp) {
                if (is_blank(buf.data ? buf.data : "", buf.len))
                    continue;
                rc = 1; /* out of memory building the response */
                break;
            }
        }

        int werr = write_line(out, resp);
        clack_jsonl_free(resp);
        if (werr) {
            rc = 1;
            break;
        }
    }

    free(buf.data);
    return rc;
}
