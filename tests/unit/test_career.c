/* Career mode (design.md §2.5): orders, money, staff, the shop, grants. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "career.h"
#include "chipfile.h"
#include "commands.h"
#include "fsutil.h"
#include "session.h"
#include "suites.h"
#include "testlib.h"

static ClackCareerData *load(void)
{
    ClackDataError err;
    ClackCareerData *d = clack_career_data_load(&err);
    if (!d)
        CHECK_STR_EQ(err.message, "(no data error)");
    return d;
}

static const ClackPage *top(const ClackCareer *c)
{
    return c->n_stack ? &c->stack[c->n_stack - 1] : NULL;
}

/* Answers the top page right (or wrong). */
static bool answer(ClackCareer *c, bool right_answer)
{
    char text[32];
    snprintf(text, sizeof text, "%lld", (long long)(top(c)->answer + (right_answer ? 0 : 1)));
    bool right = !right_answer;
    ClackCareerError err;
    CHECK(clack_career_answer(c, 0, text, &right, &err));
    return right;
}

static void test_data_loads(void)
{
    ClackCareerData *d = load();
    if (!d)
        return;
    CHECK(d->n_jobs >= 7);
    CHECK(clack_career_find_job(d, "sum1") >= 0);
    CHECK(clack_career_find_item(d, "typewriter") >= 0);
    CHECK(clack_career_find_role(d, "computer") >= 0);
    CHECK(clack_career_find_grant(d, "half_adder") >= 0);
    CHECK_INT_EQ(clack_career_find_job(d, "nope"), -1);
    /* Every grant's test bench is there. */
    for (uint32_t i = 0; i < d->n_grants; i++)
        CHECK(d->grants[i].test[0] != '\0');
    clack_career_data_free(d);
}

static void test_opening_and_determinism(void)
{
    ClackCareerData *d = load();
    ClackCareer *a = clack_career_new(d, 42), *b = clack_career_new(d, 42);
    CHECK_INT_EQ(a->n_stack, d->stack);
    CHECK_INT_EQ(a->money, 0);
    CHECK_INT_EQ(a->era, 0);
    /* Only the first kind of work is open at the start. */
    for (uint32_t i = 0; i < a->n_stack; i++) {
        CHECK_STR_EQ(d->jobs[a->stack[i].job].id, "sum1");
        CHECK_STR_EQ(a->stack[i].text, b->stack[i].text);
        CHECK_INT_EQ(a->stack[i].answer, a->stack[i].operands[0] + a->stack[i].operands[1]);
    }
    clack_career_advance(a, 120000);
    clack_career_advance(b, 60000);
    clack_career_advance(b, 60000);
    CHECK_INT_EQ(a->n_stack, b->n_stack);
    CHECK(a->n_stack > d->stack);
    CHECK_STR_EQ(top(a)->text, top(b)->text);
    CHECK_INT_EQ(a->clock, 120000);
    clack_career_free(a);
    clack_career_free(b);
    clack_career_data_free(d);
}

static void test_answering(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 1);
    int32_t rep = c->reputation;
    uint32_t n = c->n_stack;
    CHECK(answer(c, true));
    CHECK_INT_EQ(c->money, 100);
    CHECK_INT_EQ(c->reputation, rep + 1);
    CHECK_INT_EQ(c->n_stack, n - 1);
    CHECK(!answer(c, false));
    CHECK_INT_EQ(c->money, 100);
    CHECK_INT_EQ(c->reputation, rep + 1 - 3);
    CHECK_INT_EQ(c->answered, 2);
    CHECK_INT_EQ(c->wrong, 1);

    /* A page by number, then bad input. */
    ClackCareerError err;
    bool right;
    char text[32];
    snprintf(text, sizeof text, "%lld", (long long)c->stack[0].answer);
    CHECK(clack_career_answer(c, c->stack[0].id, text, &right, &err));
    CHECK(right);
    CHECK(!clack_career_answer(c, 9999, "1", &right, &err));
    CHECK_STR_EQ(err.code, "not_found");
    CHECK(!clack_career_answer(c, 0, "twelve", &right, &err));
    CHECK_STR_EQ(err.code, "bad_answer");
    while (c->n_stack)
        answer(c, true);
    CHECK(!clack_career_answer(c, 0, "1", &right, &err));
    CHECK_STR_EQ(err.code, "empty_stack");

    /* Events: earned, mistake, earned... */
    ClackCareerEvent ev[16];
    uint32_t k = clack_career_events_since(c, 0, ev, 16);
    CHECK_INT_EQ(k, c->answered);
    CHECK_INT_EQ(ev[0].kind, CLACK_EV_EARNED);
    CHECK_INT_EQ(ev[0].amount, 100);
    CHECK_INT_EQ(ev[1].kind, CLACK_EV_MISTAKE);
    CHECK_INT_EQ(clack_career_events_since(c, 2, ev, 16), k - 2);
    CHECK_INT_EQ(ev[0].seq, 3);
    clack_career_free(c);
    clack_career_data_free(d);
}

static void test_work_opens_up(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 7);
    int32_t sum2 = clack_career_find_job(d, "sum2"), mul1 = clack_career_find_job(d, "mul1");
    CHECK(!clack_career_job_open(c, (uint32_t)sum2));
    c->answered = d->jobs[sum2].after;
    CHECK(clack_career_job_open(c, (uint32_t)sum2));
    c->answered = d->jobs[mul1].after;
    CHECK(!clack_career_job_open(c, (uint32_t)mul1)); /* needs the typewriter */

    ClackCareerError err;
    CHECK(!clack_career_buy(c, "typewriter", &err));
    CHECK_STR_EQ(err.code, "not_enough_money");
    c->money = 2500;
    CHECK(clack_career_buy(c, "typewriter", &err));
    CHECK(c->typewriter);
    CHECK_INT_EQ(c->money, 500);
    CHECK(clack_career_job_open(c, (uint32_t)mul1));
    CHECK(!clack_career_buy(c, "typewriter", &err));
    CHECK_STR_EQ(err.code, "already_owned");
    CHECK(!clack_career_buy(c, "pony", &err));
    CHECK_STR_EQ(err.code, "not_found");

    /* Machine work stays closed until machines can take it. */
    int32_t msum4 = clack_career_find_job(d, "msum4");
    c->money = 20000;
    CHECK(clack_career_buy(c, "relay_kit", &err));
    CHECK_INT_EQ(c->era, 1);
    CHECK(!clack_career_job_open(c, (uint32_t)msum4));
    clack_career_free(c);
    clack_career_data_free(d);
}

static void test_staff(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 3);
    ClackCareerError err;
    uint32_t id = 0;
    CHECK(!clack_career_hire(c, "computer", &id, &err));
    CHECK_STR_EQ(err.code, "not_enough_money");
    CHECK(!clack_career_hire(c, "operator", &id, &err));
    CHECK_STR_EQ(err.code, "not_available"); /* era 1 */
    c->money = 10000;
    CHECK(clack_career_hire(c, "computer", &id, &err));
    CHECK_INT_EQ(id, 1);
    CHECK_INT_EQ(c->money, 5000);
    CHECK_INT_EQ(c->staff[0].state, CLACK_STAFF_TO_STACK);

    /* Walks to the stack, takes pages, walks back, works them. */
    clack_career_advance(c, d->walk_ms);
    CHECK_INT_EQ(c->staff[0].state, CLACK_STAFF_TO_DESK);
    CHECK_INT_EQ(c->staff[0].n_pages, d->take);
    clack_career_advance(c, 10 * 60000);
    CHECK(c->staff[0].done >= 10);
    CHECK_INT_EQ(c->answered, c->staff[0].done);
    /* Paid for right pages, wages every minute. */
    int64_t earned = 0, wages = 0;
    ClackCareerEvent ev[CLACK_CAREER_EVENTS];
    uint32_t n = clack_career_events_since(c, 0, ev, CLACK_CAREER_EVENTS);
    uint32_t wage_events = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (ev[i].kind == CLACK_EV_EARNED) {
            CHECK_INT_EQ(ev[i].staff, 1);
            earned += ev[i].amount;
        } else if (ev[i].kind == CLACK_EV_WAGES) {
            wages += ev[i].amount;
            wage_events++;
        }
    }
    CHECK_INT_EQ(wage_events, 10);
    CHECK_INT_EQ(wages, -10 * 200);
    CHECK_INT_EQ(c->money, 5000 + earned + wages);

    /* Firing someone holding pages puts the pages back. */
    while (c->staff[0].n_pages == 0)
        clack_career_advance(c, 1000);
    uint32_t held = c->staff[0].n_pages, stack = c->n_stack;
    CHECK(clack_career_fire(c, 1, &err));
    CHECK_INT_EQ(c->n_staff, 0);
    CHECK_INT_EQ(c->n_stack, stack + held);
    CHECK(!clack_career_fire(c, 1, &err));
    CHECK_STR_EQ(err.code, "not_found");
    clack_career_free(c);
    clack_career_data_free(d);
}

static void test_save_and_load(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 11);
    ClackCareerError err;
    c->money = 30000;
    CHECK(clack_career_buy(c, "typewriter", &err));
    CHECK(clack_career_hire(c, "computer", NULL, &err));
    clack_career_advance(c, 95000);
    answer(c, true);
    char *text = clack_career_write(c);
    ClackDataError derr;
    ClackCareer *r = clack_career_read(d, text, &derr);
    CHECK(r != NULL);
    if (r) {
        CHECK_INT_EQ(r->money, c->money);
        CHECK_INT_EQ(r->reputation, c->reputation);
        CHECK_INT_EQ(r->clock, c->clock);
        CHECK_INT_EQ(r->answered, c->answered);
        CHECK(r->typewriter);
        CHECK_INT_EQ(r->n_staff, 1);
        CHECK_INT_EQ(r->staff[0].done, c->staff[0].done);
        /* The pages in the computer's hands are back on the stack. */
        CHECK_INT_EQ(r->n_stack, c->n_stack + c->staff[0].n_pages);
        CHECK_STR_EQ(r->stack[0].text, c->stack[0].text);
        CHECK_INT_EQ(r->stack[0].answer, c->stack[0].answer);
        char *again = clack_career_write(r);
        ClackCareer *r2 = clack_career_read(d, again, &derr);
        CHECK(r2 != NULL);
        char *third = r2 ? clack_career_write(r2) : NULL;
        CHECK_STR_EQ(third, again);
        free(third);
        free(again);
        clack_career_free(r2);
    }
    clack_career_free(r);
    free(text);

    CHECK(clack_career_read(d, "not a career\n", &derr) == NULL);
    CHECK_INT_EQ(derr.line, 1);
    CHECK(clack_career_read(d, "# clackworks career v1\nmoney 5\npage 1 nope 3 4\n", &derr) ==
          NULL);
    CHECK_INT_EQ(derr.line, 3);
    CHECK(clack_career_read(d, "# clackworks career v1\npage 1 sum1 3\n", &derr) == NULL);
    clack_career_free(c);
    clack_career_data_free(d);
}

static ClackDesign *design(const char *src)
{
    ClackDesign *d = clack_design_new();
    ClackChip **chips;
    uint32_t n;
    ClackParseError err;
    if (!clack_chipfile_parse(src, &chips, &n, &err)) {
        CHECK_STR_EQ(err.message, "(no parse error)");
        return d;
    }
    for (uint32_t i = 0; i < n; i++)
        clack_design_put(d, chips[i]);
    free(chips);
    return d;
}

/* Two relays in series: AND. With `or`, side by side. */
static const char *relay_gates = "chip AND\n"
                                 "  pin in A\n  pin in B\n  pin out Y\n"
                                 "  part VDD v\n  part GND g\n  part PULLDOWN pd\n"
                                 "  part RELAY ka\n  part RELAY kb\n"
                                 "  net a = A, ka.C1\n  net b = B, kb.C1\n"
                                 "  net gnd = g.P, ka.C2, kb.C2\n"
                                 "  net vdd = v.P, ka.COM1\n  net mid = ka.NO1, kb.COM1\n"
                                 "  net y = Y, kb.NO1, pd.P\n"
                                 "end\n"
                                 "chip OR\n"
                                 "  pin in A\n  pin in B\n  pin out Y\n"
                                 "  part VDD v\n  part GND g\n  part PULLDOWN pd\n"
                                 "  part RELAY ka\n  part RELAY kb\n"
                                 "  net a = A, ka.C1\n  net b = B, kb.C1\n"
                                 "  net gnd = g.P, ka.C2, kb.C2\n"
                                 "  net vdd = v.P, ka.COM1, kb.COM1\n"
                                 "  net y = Y, ka.NO1, kb.NO1, pd.P\n"
                                 "end\n"
                                 "chip CMOS\n  pin in A\n  pin out Y\n  part NMOS n\nend\n"
                                 "chip WRAP\n  pin in A\n  pin out Y\n  part chip:CMOS c\nend\n";

static void test_grants(void)
{
    ClackCareerData *d = load();
    ClackCareer *c = clack_career_new(d, 5);
    ClackDesign *des = design(relay_gates);
    ClackGrantReport rep;
    ClackCareerError err;
    CHECK(!clack_career_submit_grant(c, "relay_and", des, "AND", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "not_available"); /* still era 0 */
    c->era = 1;
    CHECK(!clack_career_submit_grant(c, "nope", des, "AND", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "not_found");
    CHECK(!clack_career_submit_grant(c, "relay_and", des, "NOPE", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "not_found");

    /* The OR chip fails the AND bench. */
    CHECK(!clack_career_submit_grant(c, "relay_and", des, "OR", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "test_failed");
    CHECK(rep.failed > 0);
    CHECK(strstr(rep.first_failure, "Y should be 0 but is 1") != NULL);
    CHECK_INT_EQ(c->money, 0);

    CHECK(clack_career_submit_grant(c, "relay_and", des, "AND", NULL, &rep, &err));
    CHECK_INT_EQ(rep.failed, 0);
    CHECK(rep.checks >= 4);
    CHECK_INT_EQ(c->money, 1000);
    CHECK(!clack_career_submit_grant(c, "relay_and", des, "AND", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "already_paid");
    CHECK(clack_career_submit_grant(c, "relay_or", des, "OR", NULL, &rep, &err));
    CHECK_INT_EQ(c->money, 2000);

    /* Transistors are era 3, even inside another chip. */
    CHECK_INT_EQ(clack_career_illegal_part(des, "WRAP", 1), CLACK_PART_NMOS);
    CHECK_INT_EQ(clack_career_illegal_part(des, "AND", 1), CLACK_PART_KIND_COUNT);
    CHECK(!clack_career_submit_grant(c, "relay_not", des, "WRAP", NULL, &rep, &err));
    CHECK_STR_EQ(err.code, "not_era_legal");

    ClackCareerEvent ev[8];
    uint32_t n = clack_career_events_since(c, 0, ev, 8);
    CHECK_INT_EQ(n, 2);
    CHECK_INT_EQ(ev[0].kind, CLACK_EV_GRANT);
    CHECK_INT_EQ(ev[0].amount, 1000);
    clack_design_free(des);
    clack_career_free(c);
    clack_career_data_free(d);
}

/* ------------------------------------------------------------------------ */
/* The career.* commands                                                     */

#define DIR_C "clack_unit_career"

static void clean_dir(void)
{
    const char *files[] = {"project.clack", "career.clack", "chips/AND.chip", "chips/OR.chip",
                           "chips/CMOS.chip", "chips/WRAP.chip"};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        char path[256];
        snprintf(path, sizeof path, "%s/%s", DIR_C, files[i]);
        clack_fs_remove(path);
    }
}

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

static double num(const cJSON *o, const char *key)
{
    return cJSON_GetNumberValue(cJSON_GetObjectItem(o, key));
}

static void test_career_commands(void)
{
    clean_dir();
    ClackSession *s = clack_session_new();
    CHECK_STR_EQ(run_err(s, "career.status", NULL), "no_career");
    CHECK(run_ok(s, "project.new", "{\"path\": \"" DIR_C "\"}"));
    CHECK(run_ok(s, "career.start", NULL));
    CHECK_STR_EQ(run_err(s, "career.start", NULL), CLACK_ERR_EXISTS);

    /* Write the gates and reach era 1 (by hand: earning $150 takes a while). */
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "text", relay_gates);
    char *json = cJSON_PrintUnformatted(args);
    CHECK(run_ok(s, "chip.write", json));
    free(json);
    cJSON_Delete(args);
    CHECK_STR_EQ(run_err(s, "career.grant.submit", "{\"grant\": \"relay_and\", \"chip\": \"AND\"}"),
                 "not_available");
    s->project->career->money = 20000;
    CHECK(run_ok(s, "career.shop.buy", "{\"item\": \"relay_kit\"}"));
    CHECK_STR_EQ(run_err(s, "career.shop.buy", "{\"item\": \"relay_kit\"}"), "already_owned");

    ClackError err;
    cJSON *r = run(s, "career.grant.submit", "{\"grant\": \"relay_and\", \"chip\": \"AND\"}", &err);
    CHECK(r != NULL);
    CHECK_INT_EQ(num(r, "paid"), 10);
    CHECK_INT_EQ(num(r, "money"), 60);
    cJSON_Delete(r);
    r = run(s, "career.grant.submit", "{\"grant\": \"relay_or\", \"chip\": \"AND\"}", &err);
    CHECK(r == NULL);
    CHECK_STR_EQ(err.code, "test_failed");
    CHECK(strstr(err.message, "checks failed") != NULL);
    CHECK_STR_EQ(run_err(s, "career.grant.submit", "{\"grant\": \"relay_not\", \"chip\": \"WRAP\"}"),
                 "not_era_legal");
    CHECK(run_ok(s, "career.staff.hire", "{\"role\": \"operator\"}"));
    CHECK(run_ok(s, "career.advance", "{\"time\": \"61s\"}"));
    r = run(s, "career.status", NULL, &err);
    int64_t money = (int64_t)(num(r, "money") * 100 + 0.5);
    CHECK_INT_EQ(num(r, "era"), 1);
    CHECK_INT_EQ(num(r, "staff"), 1);
    cJSON_Delete(r);
    CHECK(run_ok(s, "project.save", NULL));
    clack_session_free(s);

    /* The career comes back with the project. */
    s = clack_session_new();
    CHECK(run_ok(s, "project.open", "{\"path\": \"" DIR_C "\"}"));
    r = run(s, "project.info", NULL, &err);
    CHECK_STR_EQ(cJSON_GetStringValue(cJSON_GetObjectItem(r, "mode")), "career");
    cJSON_Delete(r);
    r = run(s, "career.status", NULL, &err);
    CHECK_INT_EQ((int64_t)(num(r, "money") * 100 + 0.5), money);
    CHECK_INT_EQ(num(r, "era"), 1);
    cJSON_Delete(r);
    r = run(s, "career.grants.list", NULL, &err);
    const cJSON *g = cJSON_GetArrayItem(cJSON_GetObjectItem(r, "grants"), 0);
    CHECK_STR_EQ(cJSON_GetStringValue(cJSON_GetObjectItem(g, "grant")), "relay_and");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(g, "paid")));
    cJSON_Delete(r);
    clack_session_free(s);
    clean_dir();
}

static void test_money_format(void)
{
    char s[32];
    clack_format_money(s, sizeof s, 1250);
    CHECK_STR_EQ(s, "12.50");
    clack_format_money(s, sizeof s, -5);
    CHECK_STR_EQ(s, "-0.05");
    clack_format_money(s, sizeof s, 0);
    CHECK_STR_EQ(s, "0.00");
}

void suite_career(void)
{
    RUN_TEST(test_data_loads);
    RUN_TEST(test_opening_and_determinism);
    RUN_TEST(test_answering);
    RUN_TEST(test_work_opens_up);
    RUN_TEST(test_staff);
    RUN_TEST(test_save_and_load);
    RUN_TEST(test_grants);
    RUN_TEST(test_career_commands);
    RUN_TEST(test_money_format);
}
