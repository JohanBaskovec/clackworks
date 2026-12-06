/* Tests for the command layer (api/commands.c). */
#include <string.h>

#include "cJSON.h"
#include "clack.h"
#include "commands.h"
#include "protocol_jsonl.h"
#include "session.h"
#include "suites.h"
#include "testlib.h"

static void test_table_sorted_and_complete(void)
{
    size_t n = clack_command_count();
    CHECK(n > 0);
    for (size_t i = 0; i < n; i++) {
        const ClackCommand *c = clack_command_at(i);
        CHECK(c->name && c->summary && c->args && c->run);
        CHECK(strchr(c->name, '.') != NULL); /* "group.verb" */
        if (i > 0)
            CHECK(strcmp(clack_command_at(i - 1)->name, c->name) < 0);
    }
    CHECK(clack_command_at(n) == NULL);
}

static void test_find(void)
{
    CHECK(clack_command_find("protocol.info") != NULL);
    CHECK(clack_command_find("protocol") == NULL);
    CHECK(clack_command_find("") == NULL);
}

static void test_protocol_info(void)
{
    ClackSession *s = clack_session_new();
    cJSON *result = cJSON_CreateObject();
    ClackError err;
    clack_error_clear(&err);

    CHECK(clack_command_run(s, "protocol.info", NULL, result, &err));
    CHECK(!clack_error_is_set(&err));
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(result, "name");
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(result, "version");
    const cJSON *protocol = cJSON_GetObjectItemCaseSensitive(result, "protocol");
    CHECK(cJSON_IsString(name) && strcmp(name->valuestring, "clackworks") == 0);
    CHECK(cJSON_IsString(version) && strcmp(version->valuestring, clack_version()) == 0);
    CHECK(cJSON_IsNumber(protocol) && protocol->valueint == CLACK_PROTOCOL_VERSION);
    CHECK_INT_EQ(s->requests_handled, 1);

    cJSON_Delete(result);
    clack_session_free(s);
}

static void test_commands_list_matches_table(void)
{
    ClackSession *s = clack_session_new();
    cJSON *result = cJSON_CreateObject();
    ClackError err;
    clack_error_clear(&err);

    CHECK(clack_command_run(s, "commands.list", NULL, result, &err));
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(result, "commands");
    CHECK(cJSON_IsArray(list));
    CHECK_INT_EQ(cJSON_GetArraySize(list), clack_command_count());
    const cJSON *entry;
    size_t i = 0;
    cJSON_ArrayForEach(entry, list) {
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(entry, "name");
        CHECK(cJSON_IsString(name) &&
              strcmp(name->valuestring, clack_command_at(i)->name) == 0);
        CHECK(cJSON_IsString(cJSON_GetObjectItemCaseSensitive(entry, "summary")));
        CHECK(cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(entry, "args")));
        i++;
    }

    cJSON_Delete(result);
    clack_session_free(s);
}

static void test_unknown_command(void)
{
    ClackSession *s = clack_session_new();
    cJSON *result = cJSON_CreateObject();
    ClackError err;
    clack_error_clear(&err);

    CHECK(!clack_command_run(s, "sim.warp", NULL, result, &err));
    CHECK_STR_EQ(err.code, CLACK_ERR_UNKNOWN_COMMAND);
    CHECK(strstr(err.message, "sim.warp") != NULL);
    CHECK_STR_EQ(err.where, "cmd");

    cJSON_Delete(result);
    clack_session_free(s);
}

void suite_commands(void)
{
    RUN_TEST(test_table_sorted_and_complete);
    RUN_TEST(test_find);
    RUN_TEST(test_protocol_info);
    RUN_TEST(test_commands_list_matches_table);
    RUN_TEST(test_unknown_command);
}
