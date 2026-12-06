#include "testbench.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "elaborate.h"
#include "units.h"

#define MAX_FAILURES 50  /* failures kept in detail; all are counted */
#define AUTO_SETTLE_LIMIT UINT64_C(10000000000000) /* 10 s of sim time */

enum { V_NUM, V_X, V_Z };

typedef struct {
    uint8_t kind;
    uint64_t num;
    char text[24]; /* as written, for messages */
} Val;

enum { S_VECTOR, S_SET, S_WAIT, S_EXPECT, S_CLOCK };

typedef struct {
    uint8_t kind;
    uint32_t line;
    Val *vals;    /* S_VECTOR: inputs then outputs; S_SET, S_EXPECT: one */
    uint32_t n;
    char *name;   /* S_SET, S_EXPECT */
    uint64_t t;   /* S_WAIT: ticks; S_CLOCK: cycles */
} Step;

struct ClackTestBench {
    char *chip;
    char **inputs, **outputs;
    uint32_t n_inputs, n_outputs;
    uint64_t settle; /* 0: until quiet */
    char *clock;
    uint64_t period;
    Step *steps;
    uint32_t n_steps, cap_steps;
};

/* ------------------------------------------------------------------------ */
/* Parsing                                                                   */

typedef struct {
    ClackTestBench *tb;
    ClackParseError *err;
    uint32_t line;
    bool failed;
} P;

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static bool fail(P *p, const char *fmt, ...)
{
    if (p->failed)
        return false;
    p->failed = true;
    p->err->line = p->line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->err->message, sizeof p->err->message, fmt, ap);
    va_end(ap);
    return false;
}

static uint32_t tokenize(char *s, char **tok, uint32_t max)
{
    uint32_t n = 0;
    while (*s) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s)
            break;
        if (n == max)
            return max + 1;
        tok[n++] = s;
        while (*s && *s != ' ' && *s != '\t')
            s++;
        if (*s)
            *s++ = '\0';
    }
    return n;
}

static bool parse_value(P *p, const char *s, bool input, Val *v)
{
    snprintf(v->text, sizeof v->text, "%s", s);
    if (strcmp(s, "x") == 0 || strcmp(s, "X") == 0) {
        if (input)
            return fail(p, "an input can't be x (use z to release it)");
        v->kind = V_X;
        return true;
    }
    if (strcmp(s, "z") == 0 || strcmp(s, "Z") == 0) {
        if (!input)
            return fail(p, "an output can't be expected to be z (use x for don't care)");
        v->kind = V_Z;
        return true;
    }
    v->kind = V_NUM;
    int base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
    } else if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        base = 2;
        s += 2;
    }
    if (!*s)
        return fail(p, "bad value '%s'", v->text);
    uint64_t n = 0;
    for (; *s; s++) {
        int d = *s >= '0' && *s <= '9'   ? *s - '0'
                : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10
                : *s >= 'A' && *s <= 'F' ? *s - 'A' + 10
                                         : 99;
        if (d >= base || n > (UINT64_MAX - (uint64_t)d) / (uint64_t)base)
            return fail(p, "bad value '%s' (0, 1, x, z, or a number like 12, 0xC, 0b1100)",
                        v->text);
        n = n * (uint64_t)base + (uint64_t)d;
    }
    v->num = n;
    return true;
}

static Step *add_step(P *p, uint8_t kind)
{
    ClackTestBench *tb = p->tb;
    if (tb->n_steps == tb->cap_steps) {
        uint32_t nc = tb->cap_steps ? tb->cap_steps * 2 : 16;
        Step *s = realloc(tb->steps, nc * sizeof *s);
        if (!s) {
            fail(p, "out of memory");
            return NULL;
        }
        tb->steps = s;
        tb->cap_steps = nc;
    }
    Step *s = &tb->steps[tb->n_steps++];
    memset(s, 0, sizeof *s);
    s->kind = kind;
    s->line = p->line;
    return s;
}

static bool name_list(P *p, char **tok, uint32_t n, char ***out, uint32_t *count)
{
    if (*out)
        return fail(p, "%s given twice", tok[0]);
    if (n < 2)
        return fail(p, "%s needs at least one pin", tok[0]);
    *out = calloc(n - 1, sizeof **out);
    if (!*out)
        return fail(p, "out of memory");
    *count = n - 1;
    for (uint32_t i = 1; i < n; i++)
        if (!((*out)[i - 1] = clack_strdup(tok[i])))
            return fail(p, "out of memory");
    return true;
}

static bool parse_time_arg(P *p, const char *s, uint64_t *t)
{
    if (!s || !clack_parse_time(s, t))
        return fail(p, "bad time '%s' (ticks, or a number with ps, ns, us, ms or s)",
                    s ? s : "");
    return true;
}

static bool parse_vector(P *p, char **tok, uint32_t n)
{
    ClackTestBench *tb = p->tb;
    if (!tb->inputs && !tb->outputs)
        return fail(p, "a vector needs 'inputs' and 'outputs' declared first");
    uint32_t arrow = n;
    for (uint32_t i = 0; i < n; i++)
        if (strcmp(tok[i], "->") == 0)
            arrow = i;
    if (arrow == n)
        return fail(p, "expected a vector like '0 1 -> 1', or a keyword");
    if (arrow != tb->n_inputs || n - arrow - 1 != tb->n_outputs)
        return fail(p, "this vector has %u input and %u output values; the bench declares %u "
                       "and %u",
                    (unsigned)arrow, (unsigned)(n - arrow - 1), (unsigned)tb->n_inputs,
                    (unsigned)tb->n_outputs);
    Step *s = add_step(p, S_VECTOR);
    if (!s)
        return false;
    s->n = n - 1;
    s->vals = calloc(s->n + 1, sizeof *s->vals);
    if (!s->vals)
        return fail(p, "out of memory");
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++)
        if (i != arrow && !parse_value(p, tok[i], i < arrow, &s->vals[k++]))
            return false;
    return true;
}

static bool parse_line(P *p, char *line)
{
    ClackTestBench *tb = p->tb;
    char *hash = strchr(line, '#');
    if (hash)
        *hash = '\0';
    char *tok[260];
    uint32_t n = tokenize(line, tok, 256);
    if (n == 0)
        return true;
    if (n > 256)
        return fail(p, "line too long");
    const char *kw = tok[0];

    if (!tb->chip) {
        if (strcmp(kw, "test") != 0 || n != 2)
            return fail(p, "a test bench starts with 'test CHIPNAME'");
        if (!clack_is_name(tok[1]))
            return fail(p, "'%s' is not a valid chip name", tok[1]);
        tb->chip = clack_strdup(tok[1]);
        return tb->chip ? true : fail(p, "out of memory");
    }
    if (strcmp(kw, "inputs") == 0)
        return name_list(p, tok, n, &tb->inputs, &tb->n_inputs);
    if (strcmp(kw, "outputs") == 0)
        return name_list(p, tok, n, &tb->outputs, &tb->n_outputs);
    if (strcmp(kw, "settle") == 0) {
        if (n != 2)
            return fail(p, "expected: settle TIME|auto");
        if (strcmp(tok[1], "auto") == 0) {
            tb->settle = 0;
            return true;
        }
        if (!parse_time_arg(p, tok[1], &tb->settle))
            return false;
        if (tb->settle == 0)
            return fail(p, "settle must be above zero (or auto)");
        return true;
    }
    if (strcmp(kw, "wait") == 0) {
        Step *s = n == 2 ? add_step(p, S_WAIT) : NULL;
        if (n != 2)
            return fail(p, "expected: wait TIME");
        return s && parse_time_arg(p, tok[1], &s->t);
    }
    if (strcmp(kw, "set") == 0 || strcmp(kw, "expect") == 0) {
        bool is_set = kw[0] == 's';
        if (n != 3)
            return fail(p, "expected: %s PIN VALUE", kw);
        Step *s = add_step(p, is_set ? S_SET : S_EXPECT);
        if (!s)
            return false;
        s->n = 1;
        s->vals = calloc(1, sizeof *s->vals);
        s->name = clack_strdup(tok[1]);
        if (!s->vals || !s->name)
            return fail(p, "out of memory");
        return parse_value(p, tok[2], is_set, &s->vals[0]);
    }
    if (strcmp(kw, "clock") == 0) {
        uint64_t cycles;
        if (n == 2 && clack_parse_uint(tok[1], UINT32_MAX, &cycles)) {
            if (!tb->clock)
                return fail(p, "declare the clock first: clock PIN period TIME");
            Step *s = add_step(p, S_CLOCK);
            if (s)
                s->t = cycles;
            return s != NULL;
        }
        if (n != 4 || strcmp(tok[2], "period") != 0)
            return fail(p, "expected: clock PIN period TIME, or clock N");
        if (tb->clock)
            return fail(p, "only one clock can be declared");
        if (!parse_time_arg(p, tok[3], &tb->period))
            return false;
        if (tb->period < 2)
            return fail(p, "the clock period must be at least 2 ticks");
        tb->clock = clack_strdup(tok[1]);
        return tb->clock ? true : fail(p, "out of memory");
    }
    if (strcmp(kw, "test") == 0)
        return fail(p, "one test bench per file");
    return parse_vector(p, tok, n);
}

bool clack_testbench_parse(const char *text, ClackTestBench **out, ClackParseError *err)
{
    P p = {0};
    p.err = err;
    err->line = 0;
    err->message[0] = '\0';
    p.tb = calloc(1, sizeof *p.tb);
    *out = NULL;
    if (!p.tb) {
        snprintf(err->message, sizeof err->message, "out of memory");
        return false;
    }
    const char *s = text;
    char buf[4096];
    while (*s && !p.failed) {
        p.line++;
        const char *eol = strchr(s, '\n');
        size_t len = eol ? (size_t)(eol - s) : strlen(s);
        if (len > 0 && s[len - 1] == '\r')
            len--;
        if (len >= sizeof buf) {
            fail(&p, "line too long");
            break;
        }
        memcpy(buf, s, len);
        buf[len] = '\0';
        parse_line(&p, buf);
        s = eol ? eol + 1 : s + strlen(s);
    }
    if (!p.failed && !p.tb->chip)
        fail(&p, "a test bench starts with 'test CHIPNAME'");
    if (p.failed) {
        clack_testbench_free(p.tb);
        return false;
    }
    *out = p.tb;
    return true;
}

void clack_testbench_free(ClackTestBench *tb)
{
    if (!tb)
        return;
    free(tb->chip);
    for (uint32_t i = 0; tb->inputs && i < tb->n_inputs; i++)
        free(tb->inputs[i]);
    for (uint32_t i = 0; tb->outputs && i < tb->n_outputs; i++)
        free(tb->outputs[i]);
    free(tb->inputs);
    free(tb->outputs);
    free(tb->clock);
    for (uint32_t i = 0; i < tb->n_steps; i++) {
        free(tb->steps[i].vals);
        free(tb->steps[i].name);
    }
    free(tb->steps);
    free(tb);
}

bool clack_testbench_set_chip(ClackTestBench *tb, const char *chip)
{
    char *c = clack_strdup(chip);
    if (!c)
        return false;
    free(tb->chip);
    tb->chip = c;
    return true;
}

const char *clack_testbench_chip(const ClackTestBench *tb)
{
    return tb->chip;
}

/* ------------------------------------------------------------------------ */
/* Running                                                                   */

typedef struct {
    const ClackTestBench *tb;
    const ClackElab *e;
    ClackSim *sim;
    ClackTestResult *res;
} Run;

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
static bool run_error(Run *r, uint32_t line, const char *fmt, ...)
{
    int n = 0;
    if (line)
        n = snprintf(r->res->error, sizeof r->res->error, "line %u: ", (unsigned)line);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->res->error + n, sizeof r->res->error - (size_t)n, fmt, ap);
    va_end(ap);
    return false;
}

static void record(Run *r, uint32_t line, const char *signal, const char *expected,
                   const char *actual)
{
    ClackTestResult *res = r->res;
    res->failed++;
    if (res->n_failures >= MAX_FAILURES)
        return;
    ClackTestFailure *f = &res->failures[res->n_failures++];
    f->line = line;
    f->time = clack_sim_time(r->sim);
    snprintf(f->signal, sizeof f->signal, "%s", signal);
    snprintf(f->expected, sizeof f->expected, "%s", expected);
    snprintf(f->actual, sizeof f->actual, "%s", actual);
}

/* A board has no pins: an input can be a switch or button of that name,
 * worked the way a person would. */
static bool set_switch(Run *r, uint32_t line, const char *name, const Val *v)
{
    bool button = false;
    uint32_t sw = clack_elab_find_switch(r->e, name, &button);
    if (sw == CLACK_NONE)
        return run_error(r, line, "chip %s has no pin, switch or button %s", r->tb->chip, name);
    if (v->kind != V_NUM || v->num > 1)
        return run_error(r, line, "%s is a %s: it can only be 0 (off) or 1 (on)", name,
                         button ? "button" : "switch");
    clack_sim_set_switch(r->sim, sw, v->num == 1);
    return true;
}

static bool set_input(Run *r, uint32_t line, const char *name, const Val *v)
{
    ClackNode nodes[CLACK_MAX_WIDTH];
    uint32_t w = clack_elab_lookup(r->e, name, nodes, CLACK_MAX_WIDTH);
    if (w == 0)
        return set_switch(r, line, name, v);
    if (v->kind == V_NUM && w < 64 && v->num >> w)
        return run_error(r, line, "%s doesn't fit in %s (%u bits)", v->text, name, (unsigned)w);
    for (uint32_t i = 0; i < w; i++) {
        ClackInput level = v->kind == V_Z               ? CLACK_IN_Z
                           : (v->num >> i) & 1 ? CLACK_IN_1
                                               : CLACK_IN_0;
        if (!clack_sim_set_input(r->sim, nodes[i], level))
            return run_error(r, line, "%s is not an input of chip %s", name, r->tb->chip);
    }
    return true;
}

/* ...and an output a lamp: lit is 1, dark is 0. */
static bool check_lamp(Run *r, uint32_t line, const char *name, const Val *v)
{
    uint32_t lamp = clack_elab_find_lamp(r->e, name);
    if (lamp == CLACK_NONE)
        return run_error(r, line, "chip %s has no pin, lamp or path %s", r->tb->chip, name);
    if (v->kind == V_X)
        return true;
    if (v->num > 1)
        return run_error(r, line, "%s is a lamp: it can only be 0 (dark) or 1 (lit)", name);
    r->res->checks++;
    bool lit = clack_sim_lamp_lit(r->sim, lamp);
    if (lit != (v->num == 1))
        record(r, line, name, v->num ? "1 (lit)" : "0 (dark)", lit ? "1 (lit)" : "0 (dark)");
    return true;
}

static bool check(Run *r, uint32_t line, const char *name, const Val *v)
{
    ClackNode nodes[CLACK_MAX_WIDTH];
    uint32_t w = clack_elab_lookup(r->e, name, nodes, CLACK_MAX_WIDTH);
    if (w == 0)
        return check_lamp(r, line, name, v);
    if (v->kind == V_X)
        return true;
    if (w < 64 && v->num >> w)
        return run_error(r, line, "%s doesn't fit in %s (%u bits)", v->text, name, (unsigned)w);
    r->res->checks++;
    bool ok = true, unknown = false;
    uint64_t actual = 0;
    char bits[CLACK_MAX_WIDTH + 3];
    for (uint32_t i = 0; i < w; i++) {
        ClackValue x = clack_sim_value(r->sim, nodes[i]);
        bits[w - 1 - i] = x == CLACK_X ? 'X' : x == CLACK_1 ? '1' : '0';
        if (x == CLACK_X)
            unknown = true;
        else if (x == CLACK_1)
            actual |= UINT64_C(1) << i;
        if (x == CLACK_X || (uint64_t)(x == CLACK_1) != ((v->num >> i) & 1))
            ok = false;
    }
    bits[w] = '\0';
    if (!ok) {
        char a[80];
        if (w == 1)
            snprintf(a, sizeof a, "%c", bits[0]);
        else if (unknown)
            snprintf(a, sizeof a, "0b%s", bits);
        else
            snprintf(a, sizeof a, "%llu (0b%s)", (unsigned long long)actual, bits);
        record(r, line, name, v->text, a);
    }
    return true;
}

static void settle(Run *r, uint32_t line)
{
    if (r->tb->settle) {
        clack_sim_run_until(r->sim, clack_sim_time(r->sim) + r->tb->settle);
        return;
    }
    if (!clack_sim_settle(r->sim, AUTO_SETTLE_LIMIT)) {
        r->res->checks++;
        record(r, line, "(settle)", "settles", "still changing after 10 s (give 'settle TIME')");
    }
}

static bool run_steps(Run *r)
{
    const ClackTestBench *tb = r->tb;
    settle(r, 0);
    for (uint32_t i = 0; i < tb->n_steps; i++) {
        const Step *s = &tb->steps[i];
        switch (s->kind) {
        case S_VECTOR:
            for (uint32_t k = 0; k < tb->n_inputs; k++)
                if (!set_input(r, s->line, tb->inputs[k], &s->vals[k]))
                    return false;
            settle(r, s->line);
            for (uint32_t k = 0; k < tb->n_outputs; k++)
                if (!check(r, s->line, tb->outputs[k], &s->vals[tb->n_inputs + k]))
                    return false;
            break;
        case S_SET:
            if (!set_input(r, s->line, s->name, &s->vals[0]))
                return false;
            clack_sim_run_until(r->sim, clack_sim_time(r->sim)); /* takes effect now */
            break;
        case S_EXPECT:
            if (!check(r, s->line, s->name, &s->vals[0]))
                return false;
            break;
        case S_WAIT:
            clack_sim_run_until(r->sim, clack_sim_time(r->sim) + s->t);
            break;
        case S_CLOCK: {
            Val hi = {V_NUM, 1, "1"}, lo = {V_NUM, 0, "0"};
            uint64_t half = tb->period / 2;
            for (uint64_t c = 0; c < s->t; c++) {
                if (!set_input(r, s->line, tb->clock, &hi))
                    return false;
                clack_sim_run_until(r->sim, clack_sim_time(r->sim) + half);
                if (!set_input(r, s->line, tb->clock, &lo))
                    return false;
                clack_sim_run_until(r->sim, clack_sim_time(r->sim) + tb->period - half);
            }
            break;
        }
        default:
            break;
        }
    }
    return true;
}

bool clack_testbench_run(const ClackTestBench *tb, const ClackDesign *design,
                         const ClackSimParams *params, ClackTestResult *res)
{
    memset(res, 0, sizeof *res);
    res->failures = calloc(MAX_FAILURES, sizeof *res->failures);
    if (!res->failures) {
        snprintf(res->error, sizeof res->error, "out of memory");
        return false;
    }
    ClackElab *e = clack_elaborate(design, tb->chip);
    if (!e) {
        snprintf(res->error, sizeof res->error, "out of memory");
        return false;
    }
    Run r = {tb, e, NULL, res};
    if (!clack_elab_netlist(e)) {
        const ClackDiagnostic *d = NULL;
        for (uint32_t i = 0; i < clack_elab_diag_count(e) && !d; i++)
            if (clack_elab_diag(e, i)->severity == CLACK_SEV_ERROR)
                d = clack_elab_diag(e, i);
        snprintf(res->error, sizeof res->error, "chip %s has errors: %s", tb->chip,
                 d ? d->message : "?");
        clack_elab_free(e);
        return false;
    }
    r.sim = clack_sim_new(clack_elab_netlist(e), params);
    if (!r.sim) {
        snprintf(res->error, sizeof res->error, "out of memory");
        clack_elab_free(e);
        return false;
    }
    clack_sim_power(r.sim, true);
    res->ran = run_steps(&r);
    res->end_time = clack_sim_time(r.sim);
    clack_sim_free(r.sim);
    clack_elab_free(e);
    return res->ran && res->failed == 0;
}

void clack_test_result_free(ClackTestResult *res)
{
    free(res->failures);
    res->failures = NULL;
    res->n_failures = 0;
}
