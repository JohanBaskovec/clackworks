/* Project folders (core/project.c) and the project.* commands. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "chipfile.h"
#include "commands.h"
#include "fsutil.h"
#include "project.h"
#include "session.h"
#include "suites.h"
#include "testlib.h"

/* A folder in the current directory, emptied of anything a project writes. */
#define DIR_A "clack_unit_project_a"
#define DIR_B "clack_unit_project_b"

static void remove_files(const char *dir, const char *sub, const char *suffix)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, sub);
    char **names;
    uint32_t n;
    if (!clack_fs_list(path, suffix, &names, &n))
        return;
    for (uint32_t i = 0; i < n; i++) {
        char f[600];
        snprintf(f, sizeof f, "%s/%s%s", path, names[i], suffix);
        clack_fs_remove(f);
    }
    clack_fs_free_list(names, n);
}

static void clean(const char *dir)
{
    remove_files(dir, "chips", ".chip");
    remove_files(dir, "chips", ".txt");
    remove_files(dir, "tests", ".test");
    char path[512];
    snprintf(path, sizeof path, "%s/project.clack", dir);
    clack_fs_remove(path);
}

static void write_text(const char *path, const char *text)
{
    CHECK(clack_fs_write(path, text, strlen(text)));
}

static const char lib[] = "chip INV\n  pin in A\n  pin out Y\n"
                          "  part VDD v\n  part GND g\n  part PMOS p\n  part NMOS n\n"
                          "  net a = A, p.G, n.G\n  net y = Y, p.B, n.A\n"
                          "  net vdd = v.P, p.A\n  net gnd = g.P, n.B\nend\n"
                          "chip BUF\n  pin in A\n  pin out Y\n"
                          "  part chip:INV i1\n  part chip:INV i2\n"
                          "  net a = A, i1.A\n  net m = i1.Y, i2.A\n  net y = i2.Y, Y\nend\n";

static ClackProject *sample(void)
{
    ClackProject *p = clack_project_new();
    ClackChip **chips;
    uint32_t n;
    ClackParseError pe;
    CHECK(clack_chipfile_parse(lib, &chips, &n, &pe));
    for (uint32_t i = 0; i < n; i++)
        clack_design_put(p->design, chips[i]);
    free(chips);
    p->top = clack_strdup("BUF");
    p->timing = CLACK_TIMING_UNIT;
    p->seed = 42;
    p->hardware_seed = 7;
    CHECK(clack_project_set_test(p, "buf", "test BUF\ninputs A\noutputs Y\n0 -> 0\n1 -> 1\n"));
    return p;
}

static void test_save_and_load(void)
{
    clean(DIR_A);
    ClackProject *p = sample();
    ClackProjectError err;
    CHECK(clack_project_save(p, DIR_A, &err));
    CHECK(clack_fs_is_dir(DIR_A "/chips"));

    ClackProject *q = NULL;
    CHECK(clack_project_load(DIR_A, &q, &err));
    if (!q) {
        CHECK_STR_EQ(err.message, "(no error)");
        clack_project_free(p);
        return;
    }
    CHECK_STR_EQ(q->top, "BUF");
    CHECK_INT_EQ(q->timing, CLACK_TIMING_UNIT);
    CHECK_INT_EQ(q->seed, 42);
    CHECK_INT_EQ(q->hardware_seed, 7);
    CHECK_INT_EQ(q->design->n_chips, 2);
    for (uint32_t i = 0; i < p->design->n_chips; i++) {
        char *a = clack_chipfile_write(p->design->chips[i]);
        ClackChip *c = clack_design_find(q->design, p->design->chips[i]->name);
        CHECK(c != NULL);
        char *b = c ? clack_chipfile_write(c) : NULL;
        CHECK_STR_EQ(b, a);
        free(a);
        free(b);
    }
    CHECK_INT_EQ(q->tests.n, 1);
    CHECK_STR_EQ(clack_project_find_test(q, "buf")->text, p->tests.items[0].text);

    /* Saving again changes nothing on disk. */
    char *before = NULL, *after = NULL;
    CHECK(clack_fs_read(DIR_A "/chips/BUF.chip", &before));
    CHECK(clack_project_save(q, DIR_A, &err));
    CHECK(clack_fs_read(DIR_A "/chips/BUF.chip", &after));
    CHECK_STR_EQ(after, before);
    free(before);
    free(after);
    clack_project_free(p);
    clack_project_free(q);
}

static void test_save_removes_stale_files_only(void)
{
    clean(DIR_A);
    ClackProject *p = sample();
    ClackProjectError err;
    CHECK(clack_project_save(p, DIR_A, &err));
    write_text(DIR_A "/chips/notes.txt", "keep me\n");
    clack_design_remove(p->design, "INV");
    clack_project_remove_test(p, "buf");
    CHECK(clack_project_save(p, DIR_A, &err));
    char **names;
    uint32_t n;
    CHECK(clack_fs_list(DIR_A "/chips", ".chip", &names, &n));
    CHECK_INT_EQ(n, 1);
    if (n)
        CHECK_STR_EQ(names[0], "BUF");
    clack_fs_free_list(names, n);
    CHECK(clack_fs_list(DIR_A "/chips", ".txt", &names, &n));
    CHECK_INT_EQ(n, 1);
    clack_fs_free_list(names, n);
    CHECK(clack_fs_list(DIR_A "/tests", ".test", &names, &n));
    CHECK_INT_EQ(n, 0);
    clack_fs_free_list(names, n);
    clack_project_free(p);
}

static void check_load_error(const char *file, uint32_t line, const char *fragment)
{
    ClackProject *q = NULL;
    ClackProjectError err;
    CHECK(!clack_project_load(DIR_A, &q, &err));
    CHECK(q == NULL);
    CHECK_STR_EQ(err.file, file);
    CHECK_INT_EQ(err.line, line);
    if (!strstr(err.message, fragment))
        CHECK_STR_EQ(err.message, fragment);
}

static void test_load_errors(void)
{
    clean(DIR_A);
    ClackProject *q = NULL;
    ClackProjectError err;
    CHECK(!clack_project_load("clack_unit_no_such_folder", &q, &err));
    CHECK(err.io);
    CHECK(clack_fs_mkdir(DIR_A));
    check_load_error("project.clack", 0, "is this a project folder");

    write_text(DIR_A "/project.clack", "top X\n");
    check_load_error("project.clack", 1, "starts with");
    write_text(DIR_A "/project.clack", "# clackworks project v9\n");
    check_load_error("project.clack", 1, "unsupported project version");
    write_text(DIR_A "/project.clack", "# clackworks project v1\r\n\r\ntiming fast\r\n");
    check_load_error("project.clack", 3, "physical or unit");
    write_text(DIR_A "/project.clack", "# clackworks project v1\ncolour blue\n");
    check_load_error("project.clack", 2, "unknown setting");
    write_text(DIR_A "/project.clack", "# clackworks project v1\nseed 1 2\n");
    check_load_error("project.clack", 2, "KEY VALUE");

    write_text(DIR_A "/project.clack", "# clackworks project v1   \n# a comment\ntop BUF\n");
    CHECK(clack_fs_mkdir(DIR_A "/chips"));
    write_text(DIR_A "/chips/WRONG.chip", "chip RIGHT\nend\n");
    check_load_error("chips/WRONG.chip", 0, "should be named RIGHT.chip");
    clack_fs_remove(DIR_A "/chips/WRONG.chip");
    write_text(DIR_A "/chips/TWO.chip", "chip TWO\nend\nchip THREE\nend\n");
    check_load_error("chips/TWO.chip", 0, "exactly one chip");
    write_text(DIR_A "/chips/TWO.chip", "chip TWO\n  part BOGUS b\nend\n");
    check_load_error("chips/TWO.chip", 2, "unknown part kind");
    clack_fs_remove(DIR_A "/chips/TWO.chip");

    /* A project whose top chip doesn't exist yet still loads. */
    CHECK(clack_project_load(DIR_A, &q, &err));
    CHECK(q && strcmp(q->top, "BUF") == 0);
    clack_project_free(q);
}

/* Runs a command and returns its result (or NULL, with err filled in). */
static cJSON *run(ClackSession *s, const char *cmd, const char *args_json, ClackError *err)
{
    cJSON *args = args_json ? cJSON_Parse(args_json) : NULL;
    cJSON *result = cJSON_CreateObject();
    clack_error_clear(err);
    bool ok = clack_command_run(s, cmd, args, result, err);
    cJSON_Delete(args);
    if (!ok) {
        cJSON_Delete(result);
        return NULL;
    }
    return result;
}

static bool run_ok(ClackSession *s, const char *cmd, const char *args_json)
{
    ClackError err;
    cJSON *r = run(s, cmd, args_json, &err);
    if (!r)
        CHECK_STR_EQ(err.message, "(no error)");
    cJSON_Delete(r);
    return r != NULL;
}

static const char *run_err(ClackSession *s, const char *cmd, const char *args_json)
{
    static ClackError err;
    cJSON *r = run(s, cmd, args_json, &err);
    CHECK(r == NULL);
    cJSON_Delete(r);
    return err.code ? err.code : "(none)";
}

static void test_project_commands(void)
{
    clean(DIR_A);
    clean(DIR_B);
    ClackSession *s = clack_session_new();
    CHECK(run_ok(s, "project.new", "{\"path\": \"" DIR_B "\"}"));
    CHECK_STR_EQ(run_err(s, "project.new", "{\"path\": \"" DIR_B "\"}"), CLACK_ERR_EXISTS);
    CHECK(run_ok(s, "chip.write",
                 "{\"text\": \"chip LAMPS\\n  part VDD v\\n  part LAMP l\\n  part GND g\\n"
                 "  net a = v.P, l.A\\n  net b = l.B, g.P\\nend\\n\"}"));
    CHECK(run_ok(s, "test.write", "{\"name\": \"t1\", \"text\": \"test LAMPS\\nexpect l.A 1\\n\"}"));
    CHECK(run_ok(s, "project.settings.set", "{\"top\": \"LAMPS\", \"seed\": 5}"));
    ClackError err;
    cJSON *info = run(s, "project.info", NULL, &err);
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(info, "unsaved_changes")));
    cJSON_Delete(info);
    CHECK(run_ok(s, "project.save", NULL));
    info = run(s, "project.info", NULL, &err);
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(info, "unsaved_changes")));
    CHECK_STR_EQ(cJSON_GetStringValue(cJSON_GetObjectItem(info, "path")), DIR_B);
    cJSON_Delete(info);
    /* Save as: the project moves to the new folder. */
    CHECK(run_ok(s, "project.save", "{\"path\": \"" DIR_A "\"}"));
    clack_session_free(s);

    s = clack_session_new();
    CHECK_STR_EQ(run_err(s, "project.open", "{\"path\": \"clack_unit_no_such_folder\"}"),
                 CLACK_ERR_IO);
    CHECK(run_ok(s, "project.open", "{\"path\": \"" DIR_A "\"}"));
    cJSON *r = run(s, "project.settings.get", NULL, &err);
    CHECK_STR_EQ(cJSON_GetStringValue(cJSON_GetObjectItem(r, "top")), "LAMPS");
    CHECK_INT_EQ(cJSON_GetObjectItem(r, "seed")->valueint, 5);
    cJSON_Delete(r);
    r = run(s, "test.run", "{\"name\": \"t1\"}", &err);
    CHECK(r && cJSON_IsTrue(cJSON_GetObjectItem(r, "passed")));
    cJSON_Delete(r);
    /* The top chip is the board: it runs, lamps can be read, its pins can't be driven. */
    CHECK(run_ok(s, "sim.open", NULL));
    CHECK(run_ok(s, "power.on", NULL));
    CHECK(run_ok(s, "sim.run", "{\"time\": \"1us\"}"));
    r = run(s, "probe.read", "{\"path\": \"l\"}", &err);
    cJSON *v = r ? cJSON_GetArrayItem(cJSON_GetObjectItem(r, "values"), 0) : NULL;
    CHECK(v && cJSON_IsTrue(cJSON_GetObjectItem(v, "lit")));
    cJSON_Delete(r);
    CHECK_STR_EQ(run_err(s, "probe.pins.set", "{\"pins\": {}}"), CLACK_ERR_NOT_ALLOWED);
    CHECK_STR_EQ(run_err(s, "project.settings.set", "{\"top\": \"NOPE\"}"), CLACK_ERR_NOT_FOUND);
    CHECK_STR_EQ(run_err(s, "project.settings.set", "{\"timing\": \"fast\"}"),
                 CLACK_ERR_INVALID_ARGS);
    /* Opening another project closes the bench. */
    CHECK(run_ok(s, "project.open", "{\"path\": \"" DIR_B "\"}"));
    CHECK_STR_EQ(run_err(s, "power.on", NULL), CLACK_ERR_NO_SIMULATION);
    clack_session_free(s);
    clean(DIR_A);
    clean(DIR_B);
}

void suite_project(void)
{
    RUN_TEST(test_save_and_load);
    RUN_TEST(test_save_removes_stale_files_only);
    RUN_TEST(test_load_errors);
    RUN_TEST(test_project_commands);
}
