#include "career.h"
#include "career_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data.h"
#include "strbuf.h"
#include "testbench.h"
#include "units.h"


/* ======================================================================== */
/* Data files                                                                */

typedef struct {
    ClackCareerData *d;
    ClackDataError *err;
    const char *file;
    uint32_t line;
    bool failed;
} DP;

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static bool dfail(DP *p, const char *fmt, ...)
{
    if (p->failed)
        return false;
    p->failed = true;
    snprintf(p->err->file, sizeof p->err->file, "%s", p->file);
    p->err->line = p->line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->err->message, sizeof p->err->message, fmt, ap);
    va_end(ap);
    return false;
}

/* "12.50", "3", "0.2" -> cents. */
static bool parse_money(const char *s, int64_t *cents)
{
    bool neg = *s == '-';
    if (neg)
        s++;
    int64_t whole = 0, frac = 0;
    int digits = 0, fdigits = 0;
    for (; *s >= '0' && *s <= '9'; s++, digits++) {
        if (whole > INT64_C(100000000000))
            return false;
        whole = whole * 10 + (*s - '0');
    }
    if (*s == '.') {
        for (s++; *s >= '0' && *s <= '9'; s++, fdigits++) {
            if (fdigits >= 2)
                return false;
            frac = frac * 10 + (*s - '0');
        }
        if (fdigits == 0)
            return false;
        if (fdigits == 1)
            frac *= 10;
    }
    if (*s || digits == 0)
        return false;
    *cents = (whole * 100 + frac) * (neg ? -1 : 1);
    return true;
}

void clack_format_money(char *out, size_t size, int64_t cents)
{
    uint64_t a = cents < 0 ? (uint64_t)0 - (uint64_t)cents : (uint64_t)cents;
    snprintf(out, size, "%s%llu.%02u", cents < 0 ? "-" : "", (unsigned long long)(a / 100),
             (unsigned)(a % 100));
}

static bool parse_ms(DP *p, const char *s, uint64_t *ms)
{
    uint64_t ps;
    if (!clack_parse_time(s, &ps) || ps % UINT64_C(1000000000) != 0)
        return dfail(p, "bad time '%s' (whole milliseconds: 20s, 500ms)", s);
    *ms = ps / UINT64_C(1000000000);
    return true;
}

static bool parse_int(DP *p, const char *s, int64_t lo, int64_t hi, int64_t *out)
{
    bool neg = *s == '-';
    uint64_t v = 0;
    if (!clack_parse_uint(neg ? s + 1 : s, UINT64_C(1) << 62, &v))
        return dfail(p, "'%s' is not a whole number", s);
    int64_t x = neg ? -(int64_t)v : (int64_t)v;
    if (x < lo || x > hi)
        return dfail(p, "%s is out of range (%lld to %lld)", s, (long long)lo, (long long)hi);
    *out = x;
    return true;
}

static bool parse_u32(DP *p, const char *s, uint32_t hi, uint32_t *out)
{
    int64_t v = 0;
    if (!parse_int(p, s, 0, hi, &v))
        return false;
    *out = (uint32_t)v;
    return true;
}

static void copy_text(char *dst, size_t size, const char *src)
{
    snprintf(dst, size, "%s", src);
}

/* Appends a line of text to a paragraph, with a space between lines. */
static void append_text(char *dst, size_t size, const char *src)
{
    size_t n = strlen(dst);
    if (n && n + 1 < size)
        dst[n++] = ' ', dst[n] = '\0';
    snprintf(dst + n, size - n, "%s", src);
}

static void *grow_array(DP *p, void **items, uint32_t *n, size_t size)
{
    void *q = realloc(*items, (*n + 1) * size);
    if (!q) {
        dfail(p, "out of memory");
        return NULL;
    }
    *items = q;
    char *item = (char *)q + *n * size;
    memset(item, 0, size);
    (*n)++;
    return item;
}

enum { B_NONE, B_CAREER, B_JOB, B_ITEM, B_ROLE, B_GRANT };

static bool block_line(DP *p, int block, void *item, const char *key, const char *val)
{
    ClackCareerData *d = p->d;
    if (!val[0])
        return dfail(p, "'%s' needs a value", key);
    switch (block) {
    case B_CAREER: {
        if (strcmp(key, "money") == 0)
            return parse_money(val, &d->money) || dfail(p, "bad amount '%s'", val);
        if (strcmp(key, "stack") == 0)
            return parse_u32(p, val, 1000, &d->stack);
        if (strcmp(key, "min_stack") == 0)
            return parse_u32(p, val, 1000, &d->min_stack);
        if (strcmp(key, "refill") == 0)
            return parse_ms(p, val, &d->refill_ms);
        if (strcmp(key, "max_stack") == 0)
            return parse_u32(p, val, 10000, &d->max_stack);
        if (strcmp(key, "take") == 0)
            return parse_u32(p, val, CLACK_STAFF_MAX_PAGES, &d->take);
        if (strcmp(key, "arrival") == 0)
            return parse_ms(p, val, &d->arrival_ms);
        if (strcmp(key, "walk") == 0)
            return parse_ms(p, val, &d->walk_ms);
        if (strcmp(key, "mistakes") == 0)
            return parse_u32(p, val, 1000, &d->mistakes_milli);
        if (strcmp(key, "samples") == 0)
            return parse_u32(p, val, 100, &d->samples);
        if (strcmp(key, "operator_switch") == 0)
            return parse_ms(p, val, &d->op_switch_ms);
        if (strcmp(key, "operator_lamp") == 0)
            return parse_ms(p, val, &d->op_lamp_ms);
        if (strcmp(key, "operator_page") == 0)
            return parse_ms(p, val, &d->op_page_ms);
        break;
    }
    case B_JOB: {
        ClackJobType *j = item;
        if (strcmp(key, "era") == 0)
            return parse_u32(p, val, 6, &j->era);
        if (strcmp(key, "title") == 0)
            return copy_text(j->title, sizeof j->title, val), true;
        if (strcmp(key, "op") == 0) {
            if (strlen(val) != 1 || !strchr("+-*/", val[0]))
                return dfail(p, "op is one of + - * /");
            j->op = val[0];
            return true;
        }
        if (strcmp(key, "operands") == 0)
            return parse_u32(p, val, CLACK_CAREER_MAX_OPERANDS, &j->operands);
        if (strcmp(key, "range") == 0 || strcmp(key, "range2") == 0) {
            char lo[32], hi[32];
            if (sscanf(val, "%31s %31s", lo, hi) != 2)
                return dfail(p, "expected: %s LOW HIGH", key);
            int64_t *a = key[5] ? &j->lo2 : &j->lo, *b = key[5] ? &j->hi2 : &j->hi;
            if (!parse_int(p, lo, 0, 1000000000, a) || !parse_int(p, hi, *a, 1000000000, b))
                return false;
            return true;
        }
        if (strcmp(key, "pay") == 0)
            return parse_money(val, &j->pay) || dfail(p, "bad amount '%s'", val);
        if (strcmp(key, "human") == 0)
            return parse_ms(p, val, &j->human_ms);
        if (strcmp(key, "after") == 0)
            return parse_u32(p, val, 1000000, &j->after);
        if (strcmp(key, "requires") == 0) {
            if (strcmp(val, "none") == 0)
                j->requires = CLACK_REQ_NONE;
            else if (strcmp(val, "typewriter") == 0)
                j->requires = CLACK_REQ_TYPEWRITER;
            else if (strcmp(val, "machine") == 0)
                j->requires = CLACK_REQ_MACHINE;
            else
                return dfail(p, "requires is none, typewriter or machine");
            return true;
        }
        break;
    }
    case B_ITEM: {
        ClackShopItem *it = item;
        if (strcmp(key, "era") == 0)
            return parse_u32(p, val, 6, &it->era);
        if (strcmp(key, "title") == 0)
            return copy_text(it->title, sizeof it->title, val), true;
        if (strcmp(key, "text") == 0)
            return append_text(it->text, sizeof it->text, val), true;
        if (strcmp(key, "price") == 0)
            return parse_money(val, &it->price) || dfail(p, "bad amount '%s'", val);
        if (strcmp(key, "gives") == 0) {
            if (strcmp(val, "typewriter") == 0) {
                it->gives = CLACK_GIVES_TYPEWRITER;
                return true;
            }
            if (strncmp(val, "era ", 4) == 0) {
                it->gives = CLACK_GIVES_ERA;
                return parse_u32(p, val + 4, 6, &it->gives_era);
            }
            return dfail(p, "gives is 'typewriter' or 'era N'");
        }
        break;
    }
    case B_ROLE: {
        ClackRole *r = item;
        if (strcmp(key, "era") == 0)
            return parse_u32(p, val, 6, &r->era);
        if (strcmp(key, "title") == 0)
            return copy_text(r->title, sizeof r->title, val), true;
        if (strcmp(key, "text") == 0)
            return append_text(r->text, sizeof r->text, val), true;
        if (strcmp(key, "hire") == 0)
            return parse_money(val, &r->hire) || dfail(p, "bad amount '%s'", val);
        if (strcmp(key, "wage") == 0)
            return parse_money(val, &r->wage) || dfail(p, "bad amount '%s'", val);
        break;
    }
    case B_GRANT: {
        ClackGrant *g = item;
        if (strcmp(key, "era") == 0)
            return parse_u32(p, val, 6, &g->era);
        if (strcmp(key, "title") == 0)
            return copy_text(g->title, sizeof g->title, val), true;
        if (strcmp(key, "giver") == 0)
            return copy_text(g->giver, sizeof g->giver, val), true;
        if (strcmp(key, "pay") == 0)
            return parse_money(val, &g->pay) || dfail(p, "bad amount '%s'", val);
        if (strcmp(key, "test") == 0) {
            if (!clack_data_get(val))
                return dfail(p, "there is no data file %s", val);
            return copy_text(g->test, sizeof g->test, val), true;
        }
        if (strcmp(key, "brief") == 0)
            return append_text(g->brief, sizeof g->brief, val), true;
        if (strcmp(key, "hint") == 0) {
            if (g->n_hints >= 3)
                return dfail(p, "at most 3 hints");
            return copy_text(g->hints[g->n_hints++], sizeof g->hints[0], val), true;
        }
        if (strcmp(key, "note") == 0)
            return append_text(g->note, sizeof g->note, val), true;
        break;
    }
    default:
        break;
    }
    return dfail(p, "unknown setting '%s'", key);
}

static bool check_block(DP *p, int block, void *item)
{
    switch (block) {
    case B_JOB: {
        ClackJobType *j = item;
        if (!j->op || !j->operands || !j->pay || !j->human_ms || j->hi < j->lo)
            return dfail(p, "job %s needs op, operands, range, pay and human", j->id);
        if (j->op == '/' && (j->operands != 2 || j->lo2 < 1 || j->hi2 < j->lo2))
            return dfail(p, "a division job has 2 operands and a range2 above 0");
        if (j->op == '*' && j->hi2 && (j->operands != 2 || j->hi2 < j->lo2))
            return dfail(p, "a multiplication job with a range2 has 2 operands");
        if (j->op == '-' && j->operands != 2)
            return dfail(p, "a subtraction job has 2 operands");
        return true;
    }
    case B_ITEM:
        return ((ClackShopItem *)item)->title[0] || dfail(p, "an item needs a title");
    case B_ROLE:
        return ((ClackRole *)item)->title[0] || dfail(p, "a role needs a title");
    case B_GRANT: {
        ClackGrant *g = item;
        return (g->title[0] && g->test[0] && g->pay) ||
               dfail(p, "grant %s needs a title, a test and pay", g->id);
    }
    default:
        return true;
    }
}

static bool parse_file(DP *p, const char *text)
{
    const char *header = "# clackworks data v1";
    if (strncmp(text, header, strlen(header)) != 0) {
        p->line = 1;
        return dfail(p, "a data file starts with '%s'", header);
    }
    int block = B_NONE;
    void *item = NULL;
    p->line = 0;
    for (const char *s = text; *s && !p->failed;) {
        p->line++;
        const char *eol = strchr(s, '\n');
        size_t len = eol ? (size_t)(eol - s) : strlen(s);
        char line[700];
        if (len >= sizeof line)
            return dfail(p, "line too long");
        memcpy(line, s, len);
        line[len] = '\0';
        s = eol ? eol + 1 : s + len;
        /* Comments: from a '#' at the start or after a space. */
        for (char *c = line; *c; c++)
            if (*c == '#' && (c == line || c[-1] == ' ' || c[-1] == '\t')) {
                *c = '\0';
                break;
            }
        size_t n = strlen(line);
        while (n && (line[n - 1] == ' ' || line[n - 1] == '\t' || line[n - 1] == '\r'))
            line[--n] = '\0';
        char *k = line;
        while (*k == ' ' || *k == '\t')
            k++;
        if (!*k)
            continue;
        char *v = k;
        while (*v && *v != ' ' && *v != '\t')
            v++;
        if (*v) {
            *v++ = '\0';
            while (*v == ' ' || *v == '\t')
                v++;
        }

        if (block == B_NONE) {
            ClackCareerData *d = p->d;
            if (strcmp(k, "career") == 0 && !*v) {
                block = B_CAREER;
            } else if (strcmp(k, "price") == 0) {
                char kind[32], amount[32];
                if (sscanf(v, "%31s %31s", kind, amount) != 2)
                    return dfail(p, "expected: price PART AMOUNT");
                ClackPartKind pk = clack_part_kind_from_name(kind);
                if (pk == CLACK_PART_KIND_COUNT)
                    return dfail(p, "unknown part kind %s", kind);
                ClackPartPrice *pp = grow_array(p, (void **)&d->prices, &d->n_prices, sizeof *pp);
                if (!pp)
                    return false;
                pp->kind = pk;
                if (!parse_money(amount, &pp->price))
                    return dfail(p, "bad amount '%s'", amount);
            } else {
                int b = strcmp(k, "job") == 0     ? B_JOB
                        : strcmp(k, "item") == 0  ? B_ITEM
                        : strcmp(k, "role") == 0  ? B_ROLE
                        : strcmp(k, "grant") == 0 ? B_GRANT
                                                  : B_NONE;
                if (b == B_NONE)
                    return dfail(p, "unknown block '%s'", k);
                if (!clack_is_name(v))
                    return dfail(p, "'%s' is not a valid id", v);
                switch (b) {
                case B_JOB:
                    item = grow_array(p, (void **)&d->jobs, &d->n_jobs, sizeof *d->jobs);
                    break;
                case B_ITEM:
                    item = grow_array(p, (void **)&d->items, &d->n_items, sizeof *d->items);
                    break;
                case B_ROLE:
                    item = grow_array(p, (void **)&d->roles, &d->n_roles, sizeof *d->roles);
                    break;
                default:
                    item = grow_array(p, (void **)&d->grants, &d->n_grants, sizeof *d->grants);
                    break;
                }
                if (!item)
                    return false;
                /* Every item kind starts with its id. */
                copy_text((char *)item, 32, v);
                block = b;
            }
            continue;
        }
        if (strcmp(k, "end") == 0) {
            if (!check_block(p, block, item))
                return false;
            block = B_NONE;
            item = NULL;
            continue;
        }
        if (!block_line(p, block, item, k, v))
            return false;
    }
    if (!p->failed && block != B_NONE)
        return dfail(p, "missing 'end'");
    return !p->failed;
}

ClackCareerData *clack_career_data_load(ClackDataError *err)
{
    memset(err, 0, sizeof *err);
    ClackCareerData *d = calloc(1, sizeof *d);
    if (!d) {
        snprintf(err->message, sizeof err->message, "out of memory");
        return NULL;
    }
    static const char *const files[] = {"career/career.txt", "career/grants.txt"};
    DP p = {d, err, NULL, 0, false};
    for (size_t i = 0; i < sizeof files / sizeof files[0] && !p.failed; i++) {
        const char *text = clack_data_get(files[i]);
        p.file = files[i];
        if (!text)
            dfail(&p, "missing data file");
        else
            parse_file(&p, text);
    }
    if (!p.failed && (!d->n_jobs || !d->arrival_ms || !d->refill_ms || !d->take || !d->samples)) {
        p.file = files[0];
        p.line = 0;
        dfail(&p, "the career data needs job types, arrival and refill times, a take and samples");
    }
    if (!p.failed && (d->min_stack > d->max_stack || d->stack > d->max_stack)) {
        p.file = files[0];
        p.line = 0;
        dfail(&p, "the career's stack and min_stack can't be more than max_stack");
    }
    if (p.failed) {
        clack_career_data_free(d);
        return NULL;
    }
    return d;
}

void clack_career_data_free(ClackCareerData *d)
{
    if (!d)
        return;
    free(d->jobs);
    free(d->items);
    free(d->roles);
    free(d->grants);
    free(d->prices);
    free(d);
}

#define FIND(fn, field, n_field)                                                                   \
    int32_t fn(const ClackCareerData *d, const char *id)                                           \
    {                                                                                              \
        for (uint32_t i = 0; i < d->n_field; i++)                                                  \
            if (strcmp(d->field[i].id, id) == 0)                                                   \
                return (int32_t)i;                                                                 \
        return -1;                                                                                 \
    }
FIND(clack_career_find_job, jobs, n_jobs)
FIND(clack_career_find_item, items, n_items)
FIND(clack_career_find_role, roles, n_roles)
FIND(clack_career_find_grant, grants, n_grants)

/* ======================================================================== */
/* State                                                                     */

void clack_career_emit(ClackCareer *c, ClackCareerEventKind kind, uint32_t staff, uint32_t page,
                       uint32_t index, int64_t amount)
{
    ClackCareerEvent *e = &c->events[c->event_seq % CLACK_CAREER_EVENTS];
    *e = (ClackCareerEvent){++c->event_seq, c->clock, kind, staff, page, index, amount};
}

uint32_t clack_career_events_since(const ClackCareer *c, uint64_t seq, ClackCareerEvent *out,
                                   uint32_t max)
{
    uint64_t first = c->event_seq > CLACK_CAREER_EVENTS ? c->event_seq - CLACK_CAREER_EVENTS : 0;
    if (seq > first)
        first = seq;
    uint32_t n = 0;
    for (uint64_t s = first; s < c->event_seq && n < max; s++)
        out[n++] = c->events[s % CLACK_CAREER_EVENTS];
    return n;
}

bool clack_career_job_open(const ClackCareer *c, uint32_t job)
{
    const ClackJobType *j = &c->data->jobs[job];
    if (j->era > c->era || c->answered < j->after)
        return false;
    if (j->requires == CLACK_REQ_TYPEWRITER && !c->typewriter)
        return false;
    if (j->requires == CLACK_REQ_MACHINE) {
        for (uint32_t i = 0; i < c->n_machines; i++)
            if (c->machines[i].commissioned && c->machines[i].job == job)
                return true;
        return false;
    }
    return true;
}

static int64_t draw(ClackCareer *c, int64_t lo, int64_t hi)
{
    return lo + (int64_t)clack_rng_below(&c->rng, (uint32_t)(hi - lo + 1));
}

/* Computes a page's answer and text from its job type and operands. */
static void finish_page(const ClackCareerData *d, ClackPage *pg)
{
    const ClackJobType *j = &d->jobs[pg->job];
    int64_t a = 0;
    switch (j->op) {
    case '-':
        a = pg->operands[0] - pg->operands[1];
        break;
    case '*':
        a = 1;
        for (uint32_t i = 0; i < pg->n; i++)
            a *= pg->operands[i];
        break;
    case '/':
        a = pg->operands[1] ? pg->operands[0] / pg->operands[1] : 0;
        break;
    default:
        for (uint32_t i = 0; i < pg->n; i++)
            a += pg->operands[i];
        break;
    }
    pg->answer = a;
    const char *sym = j->op == '*' ? " x " : j->op == '/' ? " / " : j->op == '-' ? " - " : " + ";
    size_t len = 0;
    pg->text[0] = '\0';
    for (uint32_t i = 0; i < pg->n && len < sizeof pg->text; i++)
        len += (size_t)snprintf(pg->text + len, sizeof pg->text - len, "%s%lld", i ? sym : "",
                                (long long)pg->operands[i]);
    if (len < sizeof pg->text)
        snprintf(pg->text + len, sizeof pg->text - len, " =");
}

/* Fills pg (but its id) with a calculation of job type `job`. */
void clack_career_draw_page(ClackCareer *c, uint32_t job, ClackPage *pg)
{
    const ClackJobType *j = &c->data->jobs[job];
    memset(pg, 0, sizeof *pg);
    pg->job = (uint16_t)job;
    pg->n = (uint8_t)j->operands;
    for (uint32_t i = 0; i < j->operands; i++)
        pg->operands[i] = draw(c, j->lo, j->hi);
    if (j->op == '-' && pg->operands[0] < pg->operands[1]) {
        int64_t t = pg->operands[0];
        pg->operands[0] = pg->operands[1];
        pg->operands[1] = t;
    } else if (j->op == '*' && j->hi2) {
        pg->operands[1] = draw(c, j->lo2, j->hi2); /* e.g. 47 x 6 */
    } else if (j->op == '/') {
        int64_t dv = draw(c, j->lo2, j->hi2);
        pg->operands[0] *= dv; /* the quotient times the divisor: divides exactly */
        pg->operands[1] = dv;
    }
    finish_page(c->data, pg);
}

/* Writes a page of job type `job` with fresh operands. */
static void make_page(ClackCareer *c, uint32_t job, ClackPage *pg)
{
    clack_career_draw_page(c, job, pg);
    pg->id = ++c->next_page_id;
}

/* Room for `extra` more pages on the stack. */
static bool stack_reserve(ClackCareer *c, uint32_t extra)
{
    if (c->n_stack + extra <= c->cap_stack)
        return true;
    uint32_t cap = c->cap_stack ? c->cap_stack : 32;
    while (cap < c->n_stack + extra)
        cap *= 2;
    ClackPage *p = realloc(c->stack, cap * sizeof *p);
    if (!p)
        return false;
    c->stack = p;
    c->cap_stack = cap;
    return true;
}

static bool suits_job(ClackCareer *c, const ClackStaff *st, uint32_t job);

/* Customers pick among the kinds of work currently open to you (only kinds
 * `for_staff` can do, when given). */
static bool push_page_for(ClackCareer *c, const ClackStaff *for_staff)
{
    uint32_t open[64], n = 0;
    for (uint32_t i = 0; i < c->data->n_jobs && n < 64; i++)
        if (clack_career_job_open(c, i) && (!for_staff || suits_job(c, for_staff, i)))
            open[n++] = i;
    if (!n)
        return true;
    if (!stack_reserve(c, 1))
        return false;
    /* Newer kinds of work are a little more likely, so progress shows. */
    uint32_t total = n * (n + 1) / 2, r = clack_rng_below(&c->rng, total), k = 0;
    while (r >= k + 1) {
        r -= k + 1;
        k++;
    }
    make_page(c, open[k], &c->stack[c->n_stack++]);
    clack_career_emit(c, CLACK_EV_PAGE_ARRIVED, 0, c->stack[c->n_stack - 1].id, 0, 0);
    return true;
}

static bool push_random_page(ClackCareer *c)
{
    return push_page_for(c, NULL);
}

static uint64_t arrival_interval(const ClackCareer *c)
{
    return c->data->arrival_ms;
}

ClackCareer *clack_career_new(const ClackCareerData *data, uint64_t seed)
{
    ClackCareer *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->data = data;
    c->owned = calloc((size_t)data->n_items + 1, 1);
    c->grant_paid = calloc((size_t)data->n_grants + 1, 1);
    if (!c->owned || !c->grant_paid) {
        clack_career_free(c);
        return NULL;
    }
    c->money = data->money;
    clack_rng_seed(&c->rng, seed ^ UINT64_C(0xC1AC4C0AC4E3));
    for (uint32_t i = 0; i < data->stack; i++)
        if (!push_random_page(c)) {
            clack_career_free(c);
            return NULL;
        }
    c->event_seq = 0; /* the opening stack isn't news */
    c->next_arrival = arrival_interval(c);
    return c;
}

void clack_career_free(ClackCareer *c)
{
    if (!c)
        return;
    free(c->owned);
    free(c->grant_paid);
    free(c->stack);
    free(c->staff);
    free(c->machines);
    free(c);
}

/* A finished page: paid if right, nothing if not. */
static void page_done(ClackCareer *c, const ClackPage *pg, bool right, uint32_t staff)
{
    c->answered++;
    if (right) {
        int64_t pay = c->data->jobs[pg->job].pay;
        c->money += pay;
        clack_career_emit(c, CLACK_EV_EARNED, staff, pg->id, pg->job, pay);
    } else {
        c->wrong++;
        clack_career_emit(c, CLACK_EV_MISTAKE, staff, pg->id, pg->job, 0);
    }
}

/* ------------------------------------------------------------------------ */
/* Staff                                                                     */

static ClackMachine *machine_by_id(ClackCareer *c, uint32_t id)
{
    for (uint32_t i = 0; id && i < c->n_machines; i++)
        if (c->machines[i].id == id)
            return &c->machines[i];
    return NULL;
}

/* How long the page takes: a human computer's speed varies; an operator
 * takes what commissioning measured. */
static uint64_t page_time(ClackCareer *c, const ClackStaff *st, const ClackPage *pg)
{
    const ClackMachine *m = machine_by_id(c, st->machine);
    if (m)
        return m->ms_per_job;
    uint64_t t = c->data->jobs[pg->job].human_ms;
    return t * (800 + clack_rng_below(&c->rng, 401)) / 1000;
}

/* Can this member of staff work this page? Operators take their machine's
 * kind of work; human computers leave machine work alone. */
static bool suits_job(ClackCareer *c, const ClackStaff *st, uint32_t job)
{
    const ClackMachine *m = machine_by_id(c, st->machine);
    if (m)
        return job == m->job;
    return c->data->jobs[job].requires != CLACK_REQ_MACHINE;
}

static bool suits(ClackCareer *c, const ClackStaff *st, const ClackPage *pg)
{
    return suits_job(c, st, pg->job);
}

/* At the stack: take pages if there are any for them (newest first). */
static void staff_take(ClackCareer *c, ClackStaff *st)
{
    st->n_pages = 0;
    for (uint32_t i = c->n_stack; i-- > 0 && st->n_pages < c->data->take;) {
        if (!suits(c, st, &c->stack[i]))
            continue;
        st->pages[st->n_pages++] = c->stack[i];
        memmove(&c->stack[i], &c->stack[i + 1], (c->n_stack - i - 1) * sizeof *c->stack);
        c->n_stack--;
    }
    if (st->n_pages == 0) {
        st->state = CLACK_STAFF_WAITING;
        return;
    }
    /* Worked in the order taken: the last page in the array first. */
    for (uint32_t a = 0, b = st->n_pages - 1; a < b; a++, b--) {
        ClackPage t = st->pages[a];
        st->pages[a] = st->pages[b];
        st->pages[b] = t;
    }
    st->state = CLACK_STAFF_TO_DESK;
    st->until = c->clock + c->data->walk_ms;
}

void clack_career_assign_operators(ClackCareer *c)
{
    for (uint32_t m = 0; m < c->n_machines; m++) {
        ClackMachine *mc = &c->machines[m];
        if (!mc->commissioned)
            continue;
        bool manned = false;
        for (uint32_t i = 0; i < c->n_staff && !manned; i++)
            manned = c->staff[i].machine == mc->id;
        for (uint32_t i = 0; i < c->n_staff && !manned; i++) {
            ClackStaff *st = &c->staff[i];
            if (strcmp(c->data->roles[st->role].id, "operator") != 0 || st->machine)
                continue;
            st->machine = mc->id;
            st->state = CLACK_STAFF_TO_STACK;
            st->until = c->clock + c->data->walk_ms;
            clack_career_emit(c, CLACK_EV_ASSIGNED, st->id, 0, mc->id, 0);
            manned = true;
        }
    }
}

/* The current activity of st just finished. */
static void staff_step(ClackCareer *c, ClackStaff *st)
{
    switch (st->state) {
    case CLACK_STAFF_TO_STACK:
        staff_take(c, st);
        break;
    case CLACK_STAFF_TO_DESK:
        st->state = CLACK_STAFF_WORKING;
        st->until = c->clock + page_time(c, st, &st->pages[st->n_pages - 1]);
        break;
    case CLACK_STAFF_WORKING: {
        const ClackPage *pg = &st->pages[--st->n_pages];
        /* A commissioned machine gets every sample right; people slip. */
        ClackMachine *m = machine_by_id(c, st->machine);
        bool right = m || clack_rng_below(&c->rng, 1000) >= c->data->mistakes_milli;
        if (m)
            m->done++;
        page_done(c, pg, right, st->id);
        st->done++;
        if (st->n_pages) {
            st->until = c->clock + page_time(c, st, &st->pages[st->n_pages - 1]);
        } else {
            st->state = CLACK_STAFF_TO_STACK;
            st->until = c->clock + c->data->walk_ms;
        }
        break;
    }
    default:
        break;
    }
}

static bool staff_timed(const ClackStaff *st)
{
    return st->state == CLACK_STAFF_TO_STACK || st->state == CLACK_STAFF_TO_DESK ||
           st->state == CLACK_STAFF_WORKING;
}

static int64_t wages_per_minute(const ClackCareer *c)
{
    int64_t w = 0;
    for (uint32_t i = 0; i < c->n_staff; i++)
        w += c->data->roles[c->staff[i].role].wage;
    return w;
}

/* Someone waiting at the stack for work they can do, if anyone. */
static ClackStaff *waiting_staff(ClackCareer *c)
{
    for (uint32_t i = 0; i < c->n_staff; i++)
        if (c->staff[i].state == CLACK_STAFF_WAITING)
            return &c->staff[i];
    return NULL;
}

/* There is always work: when few orders are waiting, or someone is waiting
 * for work they can do, the next one comes soon. */
static void hurry_orders(ClackCareer *c)
{
    if (c->n_stack < c->data->min_stack || waiting_staff(c)) {
        uint64_t soon = c->clock + c->data->refill_ms;
        if (c->next_arrival > soon)
            c->next_arrival = soon;
    }
}

void clack_career_advance(ClackCareer *c, uint64_t ms)
{
    uint64_t end = c->clock + ms;
    for (;;) {
        hurry_orders(c);
        /* The next thing to happen. */
        uint64_t t = c->next_arrival;
        int who = -1; /* -1 arrival, -2 wages, else staff index */
        if (c->n_staff && c->next_wages < t) {
            t = c->next_wages;
            who = -2;
        }
        for (uint32_t i = 0; i < c->n_staff; i++)
            if (staff_timed(&c->staff[i]) && c->staff[i].until < t) {
                t = c->staff[i].until;
                who = (int)i;
            }
        if (t > end)
            break;
        c->clock = t;
        if (who == -1) {
            /* Work for whoever is waiting comes first, even on a full
             * stack. */
            ClackStaff *w = waiting_staff(c);
            if (w) {
                /* A whole armful, so they don't walk back with one page. */
                for (uint32_t k = 0; k < c->data->take; k++)
                    push_page_for(c, w);
            } else if (c->n_stack < c->data->max_stack)
                push_random_page(c);
            c->next_arrival = c->clock + arrival_interval(c);
            /* Anyone waiting at the stack takes the new page if it suits them. */
            for (uint32_t i = 0; i < c->n_staff && c->n_stack; i++)
                if (c->staff[i].state == CLACK_STAFF_WAITING)
                    staff_take(c, &c->staff[i]);
        } else if (who == -2) {
            int64_t w = wages_per_minute(c);
            c->money -= w;
            clack_career_emit(c, CLACK_EV_WAGES, 0, 0, 0, -w);
            c->next_wages = c->clock + MINUTE_MS;
        } else {
            staff_step(c, &c->staff[who]);
        }
    }
    c->clock = end;
}

/* ------------------------------------------------------------------------ */
/* Actions                                                                   */

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
bool clack_career_refuse(ClackCareerError *err, const char *code, const char *fmt, ...)
{
    err->code = code;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err->message, sizeof err->message, fmt, ap);
    va_end(ap);
    return false;
}

bool clack_career_afford(const ClackCareer *c, int64_t price, ClackCareerError *err)
{
    if (c->money >= price)
        return true;
    char p[32], m[32];
    clack_format_money(p, sizeof p, price);
    clack_format_money(m, sizeof m, c->money);
    return clack_career_refuse(err, "not_enough_money", "that costs $%s and you have $%s", p, m);
}

static bool parse_answer(const char *s, int64_t *out)
{
    while (*s == ' ')
        s++;
    bool neg = *s == '-';
    if (neg)
        s++;
    if (!*s)
        return false;
    int64_t v = 0;
    for (; *s >= '0' && *s <= '9'; s++) {
        if (v > INT64_C(100000000000000))
            return false;
        v = v * 10 + (*s - '0');
    }
    while (*s == ' ')
        s++;
    if (*s)
        return false;
    *out = neg ? -v : v;
    return true;
}

bool clack_career_answer(ClackCareer *c, uint32_t page_id, const char *answer, bool *right,
                         ClackCareerError *err)
{
    memset(err, 0, sizeof *err);
    if (c->n_stack == 0)
        return clack_career_refuse(err, "empty_stack", "there are no pages waiting");
    uint32_t i = c->n_stack - 1;
    if (page_id) {
        for (i = 0; i < c->n_stack && c->stack[i].id != page_id; i++)
            ;
        if (i == c->n_stack)
            return clack_career_refuse(err, "not_found", "page %u is not on the stack", (unsigned)page_id);
    }
    int64_t v = 0;
    if (!parse_answer(answer, &v))
        return clack_career_refuse(err, "bad_answer", "an answer is a whole number, like 42 or -7");
    ClackPage pg = c->stack[i];
    memmove(&c->stack[i], &c->stack[i + 1], (c->n_stack - i - 1) * sizeof *c->stack);
    c->n_stack--;
    *right = v == pg.answer;
    page_done(c, &pg, *right, 0);
    return true;
}

bool clack_career_buy(ClackCareer *c, const char *id, ClackCareerError *err)
{
    memset(err, 0, sizeof *err);
    int32_t i = clack_career_find_item(c->data, id);
    if (i < 0)
        return clack_career_refuse(err, "not_found", "the shop has no item '%s'", id);
    const ClackShopItem *it = &c->data->items[i];
    if (c->owned[i])
        return clack_career_refuse(err, "already_owned", "you already have %s", it->title);
    if (it->era > c->era)
        return clack_career_refuse(err, "not_available", "%s isn't on sale yet", it->title);
    if (!clack_career_afford(c, it->price, err))
        return false;
    c->money -= it->price;
    c->owned[i] = 1;
    clack_career_emit(c, CLACK_EV_BOUGHT, 0, 0, (uint32_t)i, -it->price);
    if (it->gives == CLACK_GIVES_TYPEWRITER) {
        c->typewriter = true;
    } else if (it->gives_era > c->era) {
        c->era = it->gives_era;
        clack_career_emit(c, CLACK_EV_ERA, 0, 0, c->era, 0);
    }
    return true;
}

bool clack_career_hire(ClackCareer *c, const char *role, uint32_t *staff_id,
                       ClackCareerError *err)
{
    memset(err, 0, sizeof *err);
    int32_t r = clack_career_find_role(c->data, role);
    if (r < 0)
        return clack_career_refuse(err, "not_found", "there is no staff role '%s'", role);
    const ClackRole *ro = &c->data->roles[r];
    if (ro->era > c->era)
        return clack_career_refuse(err, "not_available", "nobody is looking for work as a %s yet",
                      ro->title);
    if (!clack_career_afford(c, ro->hire, err))
        return false;
    if (c->n_staff == c->cap_staff) {
        uint32_t cap = c->cap_staff ? c->cap_staff * 2 : 8;
        ClackStaff *s = realloc(c->staff, cap * sizeof *s);
        if (!s)
            return clack_career_refuse(err, "internal", "out of memory");
        c->staff = s;
        c->cap_staff = cap;
    }
    if (c->n_staff == 0)
        c->next_wages = c->clock + MINUTE_MS;
    c->money -= ro->hire;
    ClackStaff *st = &c->staff[c->n_staff++];
    memset(st, 0, sizeof *st);
    st->id = ++c->next_staff_id;
    st->role = (uint16_t)r;
    /* Computers go straight to the stack; operators wait for a machine. */
    if (strcmp(ro->id, "computer") == 0) {
        st->state = CLACK_STAFF_TO_STACK;
        st->until = c->clock + c->data->walk_ms;
    } else {
        st->state = CLACK_STAFF_IDLE;
    }
    if (staff_id)
        *staff_id = st->id;
    clack_career_emit(c, CLACK_EV_HIRED, st->id, 0, (uint32_t)r, -ro->hire);
    clack_career_assign_operators(c);
    return true;
}

bool clack_career_fire(ClackCareer *c, uint32_t staff_id, ClackCareerError *err)
{
    memset(err, 0, sizeof *err);
    for (uint32_t i = 0; i < c->n_staff; i++) {
        ClackStaff *st = &c->staff[i];
        if (st->id != staff_id)
            continue;
        /* Pages they were holding go back on the stack. */
        if (!stack_reserve(c, st->n_pages))
            return clack_career_refuse(err, "internal", "out of memory");
        while (st->n_pages)
            c->stack[c->n_stack++] = st->pages[--st->n_pages];
        clack_career_emit(c, CLACK_EV_FIRED, staff_id, 0, st->role, 0);
        memmove(st, st + 1, (c->n_staff - i - 1) * sizeof *st);
        c->n_staff--;
        clack_career_assign_operators(c); /* someone else takes over the machine */
        return true;
    }
    return clack_career_refuse(err, "not_found", "there is nobody with staff id %u", (unsigned)staff_id);
}

/* ------------------------------------------------------------------------ */
/* Grants                                                                    */

static ClackPartKind illegal_in(const ClackDesign *d, const ClackChip *c, uint32_t era,
                                uint32_t depth)
{
    if (!c || depth > 64)
        return CLACK_PART_KIND_COUNT;
    for (uint32_t i = 0; i < c->n_parts; i++) {
        const ClackPart *p = &c->parts[i];
        if (p->kind == CLACK_PART_CHIP) {
            ClackPartKind k = illegal_in(d, clack_design_find(d, p->chip), era, depth + 1);
            if (k != CLACK_PART_KIND_COUNT)
                return k;
        } else if (clack_part_kind_era(p->kind) > era) {
            return p->kind;
        }
    }
    return CLACK_PART_KIND_COUNT;
}

ClackPartKind clack_career_illegal_part(const ClackDesign *design, const char *chip, uint32_t era)
{
    return illegal_in(design, clack_design_find(design, chip), era, 0);
}

bool clack_career_submit_grant(ClackCareer *c, const char *grant, const ClackDesign *design,
                               const char *chip, const ClackSimParams *params,
                               ClackGrantReport *report, ClackCareerError *err)
{
    memset(err, 0, sizeof *err);
    memset(report, 0, sizeof *report);
    int32_t gi = clack_career_find_grant(c->data, grant);
    if (gi < 0)
        return clack_career_refuse(err, "not_found", "there is no grant '%s'", grant);
    const ClackGrant *g = &c->data->grants[gi];
    if (g->era > c->era)
        return clack_career_refuse(err, "not_available", "the %s grant opens in era %u", g->id,
                      (unsigned)g->era);
    if (c->grant_paid[gi])
        return clack_career_refuse(err, "already_paid", "you already received the %s grant", g->id);
    if (!clack_design_find(design, chip))
        return clack_career_refuse(err, "not_found", "there is no chip named %s", chip);
    ClackPartKind bad = clack_career_illegal_part(design, chip, c->era);
    if (bad != CLACK_PART_KIND_COUNT)
        return clack_career_refuse(err, "not_era_legal", "chip %s uses %s, which belongs to era %u", chip,
                      clack_part_kind_name(bad), (unsigned)clack_part_kind_era(bad));

    ClackTestBench *tb;
    ClackParseError pe;
    if (!clack_testbench_parse(clack_data_get(g->test), &tb, &pe))
        return clack_career_refuse(err, "test_error", "the grant's test bench is broken: %s", pe.message);
    if (!clack_testbench_set_chip(tb, chip)) {
        clack_testbench_free(tb);
        return clack_career_refuse(err, "internal", "out of memory");
    }
    ClackTestResult res;
    bool passed = clack_testbench_run(tb, design, params, &res);
    clack_testbench_free(tb);
    report->checks = res.checks;
    report->failed = res.failed;
    bool ok = true;
    if (!res.ran) {
        ok = clack_career_refuse(err, "test_error", "%s", res.error);
    } else if (!passed) {
        const ClackTestFailure *f = res.n_failures ? &res.failures[0] : NULL;
        if (f)
            snprintf(report->first_failure, sizeof report->first_failure,
                     "step %u: %s should be %s but is %s", (unsigned)f->line, f->signal,
                     f->expected, f->actual);
        ok = clack_career_refuse(err, "test_failed", "chip %s doesn't do the job yet: %u of %u checks failed%s%s",
                    chip, (unsigned)res.failed, (unsigned)res.checks, f ? "; first, " : "",
                    report->first_failure);
    }
    clack_test_result_free(&res);
    if (!ok)
        return false;
    c->grant_paid[gi] = 1;
    c->money += g->pay;
    clack_career_emit(c, CLACK_EV_GRANT, 0, 0, (uint32_t)gi, g->pay);
    return true;
}

/* ======================================================================== */
/* Saving and loading                                                        */

static void write_page(ClackStrBuf *sb, const ClackCareer *c, const ClackPage *pg)
{
    clack_sb_printf(sb, "page %u %s", (unsigned)pg->id, c->data->jobs[pg->job].id);
    for (uint32_t i = 0; i < pg->n; i++)
        clack_sb_printf(sb, " %lld", (long long)pg->operands[i]);
    clack_sb_append_char(sb, '\n');
}

char *clack_career_write(const ClackCareer *c)
{
    ClackStrBuf sb;
    clack_sb_init(&sb);
    clack_sb_append(&sb, "# clackworks career v1\n");
    clack_sb_printf(&sb, "era %u\n", (unsigned)c->era);
    clack_sb_printf(&sb, "money %lld\n", (long long)c->money);
    clack_sb_printf(&sb, "clock %llu\n", (unsigned long long)c->clock);
    clack_sb_printf(&sb, "next_arrival %llu\n", (unsigned long long)c->next_arrival);
    clack_sb_printf(&sb, "next_wages %llu\n", (unsigned long long)c->next_wages);
    clack_sb_printf(&sb, "answered %u\n", (unsigned)c->answered);
    clack_sb_printf(&sb, "wrong %u\n", (unsigned)c->wrong);
    clack_sb_printf(&sb, "rng %llu\n", (unsigned long long)c->rng.state);
    clack_sb_printf(&sb, "next_page %u\n", (unsigned)c->next_page_id);
    clack_sb_printf(&sb, "next_staff %u\n", (unsigned)c->next_staff_id);
    clack_sb_printf(&sb, "next_machine %u\n", (unsigned)c->next_machine_id);
    for (uint32_t i = 0; i < c->data->n_items; i++)
        if (c->owned[i])
            clack_sb_printf(&sb, "owned %s\n", c->data->items[i].id);
    for (uint32_t i = 0; i < c->data->n_grants; i++)
        if (c->grant_paid[i])
            clack_sb_printf(&sb, "grant %s\n", c->data->grants[i].id);
    /* machine ID NAME CHIP COST DONE [JOB SHEET MS_PER_JOB] */
    for (uint32_t i = 0; i < c->n_machines; i++) {
        const ClackMachine *m = &c->machines[i];
        clack_sb_printf(&sb, "machine %u %s %s %lld %u", (unsigned)m->id, m->name, m->chip,
                        (long long)m->cost, (unsigned)m->done);
        if (m->commissioned)
            clack_sb_printf(&sb, " %s %s %llu", c->data->jobs[m->job].id, m->sheet,
                            (unsigned long long)m->ms_per_job);
        clack_sb_append_char(&sb, '\n');
    }
    for (uint32_t i = 0; i < c->n_staff; i++) {
        clack_sb_printf(&sb, "staff %u %s %u", (unsigned)c->staff[i].id,
                        c->data->roles[c->staff[i].role].id, (unsigned)c->staff[i].done);
        if (c->staff[i].machine)
            clack_sb_printf(&sb, " %u", (unsigned)c->staff[i].machine);
        clack_sb_append_char(&sb, '\n');
    }
    /* Pages in staff hands are saved back on the stack. */
    for (uint32_t i = 0; i < c->n_stack; i++)
        write_page(&sb, c, &c->stack[i]);
    for (uint32_t i = 0; i < c->n_staff; i++)
        for (uint32_t k = 0; k < c->staff[i].n_pages; k++)
            write_page(&sb, c, &c->staff[i].pages[k]);
    return clack_sb_take(&sb);
}

static bool read_u64(const char *s, uint64_t *v)
{
    return clack_parse_uint(s, UINT64_MAX, v);
}

ClackCareer *clack_career_read(const ClackCareerData *data, const char *text,
                               ClackDataError *err)
{
    memset(err, 0, sizeof *err);
    snprintf(err->file, sizeof err->file, "career.clack");
    ClackCareer *c = calloc(1, sizeof *c);
    if (!c) {
        snprintf(err->message, sizeof err->message, "out of memory");
        return NULL;
    }
    c->data = data;
    c->owned = calloc((size_t)data->n_items + 1, 1);
    c->grant_paid = calloc((size_t)data->n_grants + 1, 1);
    bool ok = c->owned && c->grant_paid;
    if (!ok)
        snprintf(err->message, sizeof err->message, "out of memory");
    const char *header = "# clackworks career v1";
    if (ok && strncmp(text, header, strlen(header)) != 0) {
        err->line = 1;
        snprintf(err->message, sizeof err->message, "a career file starts with '%s'", header);
        ok = false;
    }
    uint32_t line_no = 0;
    for (const char *s = text; ok && *s;) {
        line_no++;
        const char *eol = strchr(s, '\n');
        size_t len = eol ? (size_t)(eol - s) : strlen(s);
        char line[256];
        if (len >= sizeof line)
            len = sizeof line - 1;
        memcpy(line, s, len);
        line[len] = '\0';
        if (len && line[len - 1] == '\r')
            line[len - 1] = '\0';
        s = eol ? eol + 1 : s + len;
        if (!line[0] || line[0] == '#')
            continue;
        char *tok[3 + CLACK_CAREER_MAX_OPERANDS];
        uint32_t n = 0;
        for (char *t = line; *t && n < 3 + CLACK_CAREER_MAX_OPERANDS;) {
            while (*t == ' ')
                *t++ = '\0';
            if (!*t)
                break;
            tok[n++] = t;
            while (*t && *t != ' ')
                t++;
        }
        uint64_t v = 0;
        const char *k = tok[0];
        bool good = n >= 2;
        if (good && strcmp(k, "era") == 0)
            good = read_u64(tok[1], &v) && v <= 6 && ((c->era = (uint32_t)v), true);
        else if (good && strcmp(k, "money") == 0) {
            bool neg = tok[1][0] == '-';
            good = read_u64(tok[1] + neg, &v) && v < (UINT64_C(1) << 62);
            c->money = neg ? -(int64_t)v : (int64_t)v;
        } else if (good && strcmp(k, "reputation") == 0) {
            /* saves from before reputation was removed */
        } else if (good && strcmp(k, "clock") == 0)
            good = read_u64(tok[1], &c->clock);
        else if (good && strcmp(k, "next_arrival") == 0)
            good = read_u64(tok[1], &c->next_arrival);
        else if (good && strcmp(k, "next_wages") == 0)
            good = read_u64(tok[1], &c->next_wages);
        else if (good && strcmp(k, "answered") == 0)
            good = read_u64(tok[1], &v) && ((c->answered = (uint32_t)v), true);
        else if (good && strcmp(k, "wrong") == 0)
            good = read_u64(tok[1], &v) && ((c->wrong = (uint32_t)v), true);
        else if (good && strcmp(k, "rng") == 0)
            good = read_u64(tok[1], &c->rng.state);
        else if (good && strcmp(k, "next_page") == 0)
            good = read_u64(tok[1], &v) && ((c->next_page_id = (uint32_t)v), true);
        else if (good && strcmp(k, "next_staff") == 0)
            good = read_u64(tok[1], &v) && ((c->next_staff_id = (uint32_t)v), true);
        else if (good && strcmp(k, "next_machine") == 0)
            good = read_u64(tok[1], &v) && ((c->next_machine_id = (uint32_t)v), true);
        else if ((n == 6 || n == 9) && strcmp(k, "machine") == 0) {
            uint64_t id = 0, cost = 0, done = 0, ms = 0;
            int32_t j = n == 9 ? clack_career_find_job(data, tok[6]) : 0;
            good = read_u64(tok[1], &id) && id && id <= UINT32_MAX && clack_is_name(tok[2]) &&
                   strlen(tok[2]) < sizeof c->machines->name && clack_is_name(tok[3]) &&
                   strlen(tok[3]) < sizeof c->machines->chip && read_u64(tok[4], &cost) &&
                   cost < (UINT64_C(1) << 62) && read_u64(tok[5], &done) && j >= 0 &&
                   (n == 6 || (clack_is_name(tok[7]) && strlen(tok[7]) < sizeof c->machines->sheet &&
                               read_u64(tok[8], &ms) && ms > 0));
            if (good && c->n_machines == c->cap_machines) {
                uint32_t cap = c->cap_machines ? c->cap_machines * 2 : 4;
                ClackMachine *m = realloc(c->machines, cap * sizeof *m);
                good = m != NULL;
                if (m) {
                    c->machines = m;
                    c->cap_machines = cap;
                }
            }
            if (good) {
                ClackMachine *m = &c->machines[c->n_machines++];
                memset(m, 0, sizeof *m);
                m->id = (uint32_t)id;
                strcpy(m->name, tok[2]);
                strcpy(m->chip, tok[3]);
                m->cost = (int64_t)cost;
                m->done = (uint32_t)done;
                if (n == 9) {
                    m->commissioned = true;
                    m->job = (uint16_t)j;
                    strcpy(m->sheet, tok[7]);
                    m->ms_per_job = ms;
                }
            }
        }
        else if (good && strcmp(k, "owned") == 0) {
            int32_t i = clack_career_find_item(data, tok[1]);
            good = i >= 0;
            if (good) {
                c->owned[i] = 1;
                if (data->items[i].gives == CLACK_GIVES_TYPEWRITER)
                    c->typewriter = true;
            }
        } else if (good && strcmp(k, "grant") == 0) {
            int32_t i = clack_career_find_grant(data, tok[1]);
            good = i >= 0 && ((c->grant_paid[i] = 1), true);
        } else if ((n == 4 || n == 5) && strcmp(k, "staff") == 0) {
            int32_t r = clack_career_find_role(data, tok[2]);
            uint64_t id = 0, done = 0, machine = 0;
            good = r >= 0 && read_u64(tok[1], &id) && read_u64(tok[3], &done) &&
                   (n == 4 || (read_u64(tok[4], &machine) && machine && machine <= UINT32_MAX));
            if (good && c->n_staff == c->cap_staff) {
                uint32_t cap = c->cap_staff ? c->cap_staff * 2 : 8;
                ClackStaff *st = realloc(c->staff, cap * sizeof *st);
                good = st != NULL;
                if (st) {
                    c->staff = st;
                    c->cap_staff = cap;
                }
            }
            if (good) {
                ClackStaff *st = &c->staff[c->n_staff++];
                memset(st, 0, sizeof *st);
                st->id = (uint32_t)id;
                st->role = (uint16_t)r;
                st->done = (uint32_t)done;
                st->machine = (uint32_t)machine;
                bool computer = strcmp(data->roles[r].id, "computer") == 0;
                st->state = computer || machine ? CLACK_STAFF_TO_STACK : CLACK_STAFF_IDLE;
                st->until = c->clock + data->walk_ms;
            }
        } else if (n >= 3 && strcmp(k, "page") == 0) {
            int32_t j = clack_career_find_job(data, tok[2]);
            uint64_t id = 0;
            good = j >= 0 && read_u64(tok[1], &id) && n - 3 == data->jobs[j].operands;
            good = good && stack_reserve(c, 1);
            if (good) {
                /* The text and answer come from the job type. */
                ClackPage *pg = &c->stack[c->n_stack];
                const ClackJobType *jt = &data->jobs[j];
                memset(pg, 0, sizeof *pg);
                pg->id = (uint32_t)id;
                pg->job = (uint16_t)j;
                pg->n = (uint8_t)jt->operands;
                for (uint32_t i = 0; good && i < jt->operands; i++) {
                    good = read_u64(tok[3 + i], &v);
                    pg->operands[i] = (int64_t)v;
                }
                if (good) {
                    finish_page(data, pg);
                    c->n_stack++;
                }
            }
        } else {
            good = false;
        }
        if (!good) {
            err->line = line_no;
            snprintf(err->message, sizeof err->message, "can't read this line");
            ok = false;
        }
    }
    if (!ok) {
        clack_career_free(c);
        return NULL;
    }
    /* Operators run machines that exist and are commissioned. */
    for (uint32_t i = 0; ok && i < c->n_staff; i++) {
        const ClackMachine *m = machine_by_id(c, c->staff[i].machine);
        if (c->staff[i].machine && (!m || !m->commissioned)) {
            err->line = 0;
            snprintf(err->message, sizeof err->message,
                     "staff %u runs machine %u, which isn't commissioned",
                     (unsigned)c->staff[i].id, (unsigned)c->staff[i].machine);
            ok = false;
        }
    }
    if (!ok) {
        clack_career_free(c);
        return NULL;
    }
    if (c->next_arrival <= c->clock)
        c->next_arrival = c->clock + arrival_interval(c);
    if (c->n_staff && c->next_wages <= c->clock)
        c->next_wages = c->clock + MINUTE_MS;
    return c;
}
