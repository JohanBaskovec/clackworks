/* Tests for the JSON Lines protocol (api/protocol_jsonl.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "protocol_jsonl.h"
#include "session.h"
#include "suites.h"
#include "testlib.h"

/* Sends one line through a fresh session and returns the parsed response
 * (NULL if there was no response). */
static cJSON *roundtrip(const char *line)
{
    ClackSession *s = clack_session_new();
    char *text = clack_jsonl_handle_line(s, line, strlen(line));
    clack_session_free(s);
    if (!text)
        return NULL;
    cJSON *resp = cJSON_Parse(text);
    CHECK(resp != NULL); /* responses must always be valid JSON */
    clack_jsonl_free(text);
    return resp;
}

static const char *error_code(const cJSON *resp)
{
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(resp, "error");
    const cJSON *code = cJSON_GetObjectItemCaseSensitive(e, "code");
    return cJSON_IsString(code) ? code->valuestring : NULL;
}

static void check_error(const char *line, const char *expected_code)
{
    cJSON *resp = roundtrip(line);
    CHECK(resp != NULL);
    CHECK(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(resp, "ok")));
    CHECK_STR_EQ(error_code(resp), expected_code);
    cJSON_Delete(resp);
}

static void test_blank_lines_get_no_response(void)
{
    CHECK(roundtrip("") == NULL);
    CHECK(roundtrip("   \t ") == NULL);
    CHECK(roundtrip("\r") == NULL);
}

static void test_success_echoes_numeric_id(void)
{
    cJSON *resp = roundtrip("{\"id\": 7, \"cmd\": \"protocol.info\"}");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(resp, "ok")));
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(resp, "id");
    CHECK(cJSON_IsNumber(id) && id->valueint == 7);
    CHECK(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(resp, "result")));
    CHECK(cJSON_GetObjectItemCaseSensitive(resp, "error") == NULL);
    cJSON_Delete(resp);
}

static void test_success_echoes_string_id(void)
{
    cJSON *resp = roundtrip("{\"id\": \"abc\", \"cmd\": \"protocol.info\", \"args\": {}}");
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(resp, "id");
    CHECK(cJSON_IsString(id) && strcmp(id->valuestring, "abc") == 0);
    cJSON_Delete(resp);
}

static void test_missing_id_is_null(void)
{
    cJSON *resp = roundtrip("{\"cmd\": \"protocol.info\"}");
    CHECK(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(resp, "id")));
    cJSON_Delete(resp);
}

static void test_error_keeps_id(void)
{
    cJSON *resp = roundtrip("{\"id\": 3, \"cmd\": \"no.such\"}");
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(resp, "id");
    CHECK(cJSON_IsNumber(id) && id->valueint == 3);
    CHECK_STR_EQ(error_code(resp), "unknown_command");
    cJSON_Delete(resp);
}

static void test_malformed_requests(void)
{
    check_error("{", "parse_error");
    check_error("not json", "parse_error");
    check_error("{\"cmd\": \"protocol.info\"} {\"cmd\": \"protocol.info\"}", "parse_error");
    check_error("[1, 2]", "invalid_request");
    check_error("42", "invalid_request");
    check_error("{}", "invalid_request");
    check_error("{\"cmd\": 5}", "invalid_request");
    check_error("{\"cmd\": \"\"}", "invalid_request");
    check_error("{\"cmd\": \"protocol.info\", \"args\": []}", "invalid_request");
    check_error("{\"cmd\": \"protocol.info\", \"arg\": {}}", "invalid_request");
}

static void test_unknown_argument_rejected(void)
{
    cJSON *resp = roundtrip("{\"cmd\": \"protocol.info\", \"args\": {\"verbose\": true}}");
    CHECK_STR_EQ(error_code(resp), "invalid_args");
    const cJSON *where =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(resp, "error"), "where");
    CHECK(cJSON_IsString(where) && strcmp(where->valuestring, "args.verbose") == 0);
    cJSON_Delete(resp);
}

static void test_line_need_not_be_nul_terminated(void)
{
    const char buf[] = "{\"cmd\":\"protocol.info\"}GARBAGE";
    ClackSession *s = clack_session_new();
    char *text = clack_jsonl_handle_line(s, buf, strlen("{\"cmd\":\"protocol.info\"}"));
    CHECK(text != NULL && strstr(text, "\"ok\":true") != NULL);
    clack_jsonl_free(text);
    clack_session_free(s);
}

/* Runs clack_jsonl_serve on `input` and returns everything it wrote. */
static char *serve(const char *input, size_t len, int *rc)
{
    FILE *in = tmpfile();
    FILE *out = tmpfile();
    if (!in || !out) {
        tl_fail(__FILE__, __LINE__, "tmpfile() failed");
        return NULL;
    }
    fwrite(input, 1, len, in);
    rewind(in);

    ClackSession *s = clack_session_new();
    *rc = clack_jsonl_serve(s, in, out);
    clack_session_free(s);

    long n = ftell(out);
    rewind(out);
    char *text = calloc((size_t)n + 1, 1);
    if (text && n > 0 && fread(text, 1, (size_t)n, out) != (size_t)n)
        tl_fail(__FILE__, __LINE__, "short read of output");
    fclose(in);
    fclose(out);
    return text;
}

static int count_lines(const char *s)
{
    int n = 0;
    for (; *s; s++)
        n += (*s == '\n');
    return n;
}

static void test_serve_one_response_per_request(void)
{
    const char input[] = "{\"id\":1,\"cmd\":\"protocol.info\"}\n"
                         "\n"
                         "{\"id\":2,\"cmd\":\"commands.list\"}\r\n"
                         "oops\n"
                         "{\"id\":4,\"cmd\":\"protocol.info\"}"; /* no final newline */
    int rc = -1;
    char *out = serve(input, sizeof input - 1, &rc);
    CHECK_INT_EQ(rc, 0);
    CHECK(out != NULL);
    if (out) {
        CHECK_INT_EQ(count_lines(out), 4);
        CHECK(strstr(out, "{\"id\":1,\"ok\":true") == out);
        CHECK(strstr(out, "\"id\":2,\"ok\":true") != NULL);
        CHECK(strstr(out, "\"code\":\"parse_error\"") != NULL);
        CHECK(strstr(out, "\"id\":4,\"ok\":true") != NULL);
        CHECK(strchr(out, '\r') == NULL);
    }
    free(out);
}

static void test_serve_skips_oversized_line(void)
{
    size_t big = CLACK_JSONL_MAX_LINE + 10;
    size_t tail_len = strlen("{\"id\":9,\"cmd\":\"protocol.info\"}\n");
    char *input = malloc(big + 1 + tail_len);
    if (!input) {
        tl_fail(__FILE__, __LINE__, "out of memory");
        return;
    }
    memset(input, 'x', big);
    input[big] = '\n';
    memcpy(input + big + 1, "{\"id\":9,\"cmd\":\"protocol.info\"}\n", tail_len);

    int rc = -1;
    char *out = serve(input, big + 1 + tail_len, &rc);
    CHECK_INT_EQ(rc, 0);
    if (out) {
        CHECK_INT_EQ(count_lines(out), 2);
        CHECK(strstr(out, "\"code\":\"line_too_long\"") != NULL);
        CHECK(strstr(out, "\"id\":9,\"ok\":true") != NULL);
    }
    free(out);
    free(input);
}

void suite_jsonl(void)
{
    RUN_TEST(test_blank_lines_get_no_response);
    RUN_TEST(test_success_echoes_numeric_id);
    RUN_TEST(test_success_echoes_string_id);
    RUN_TEST(test_missing_id_is_null);
    RUN_TEST(test_error_keeps_id);
    RUN_TEST(test_malformed_requests);
    RUN_TEST(test_unknown_argument_rejected);
    RUN_TEST(test_line_need_not_be_nul_terminated);
    RUN_TEST(test_serve_one_response_per_request);
    RUN_TEST(test_serve_skips_oversized_line);
}
