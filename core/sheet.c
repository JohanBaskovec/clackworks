/* Coding sheets: the parser (see sheet.h). */
#include "sheet.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model.h"
#include "units.h"

#define PRESS_DEFAULT_PS (UINT64_C(200) * 1000000000) /* 200 ms */

typedef struct {
    ClackParseError *err;
    uint32_t line;
} SP;

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static bool sfail(SP *p, const char *fmt, ...)
{
    p->err->line = p->line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->err->message, sizeof p->err->message, fmt, ap);
    va_end(ap);
    return false;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        s[--n] = '\0';
    return s;
}

/* Splits s at the next `sep` (outside nothing: the language has no quoting).
 * Returns the piece, trimmed, and advances *s past the separator. */
static char *next_piece(char **s, char sep)
{
    if (!*s)
        return NULL;
    char *start = *s, *at = strchr(start, sep);
    if (at) {
        *at = '\0';
        *s = at + 1;
    } else {
        *s = NULL;
    }
    return trim(start);
}

/* The next space-separated word of *s, or NULL. */
static char *next_word(char **s)
{
    char *t = *s;
    while (*t == ' ' || *t == '\t')
        t++;
    if (!*t)
        return NULL;
    char *w = t;
    while (*t && *t != ' ' && *t != '\t')
        t++;
    if (*t)
        *t++ = '\0';
    *s = t;
    return w;
}

static bool copy_name(SP *p, char *dst, const char *src, const char *what)
{
    if (!clack_is_name(src) || strlen(src) >= CLACK_SHEET_NAME)
        return sfail(p, "'%s' is not a valid %s name", src, what);
    strcpy(dst, src);
    return true;
}

/* NAME..NAME: the same prefix, then numbers. */
static bool add_range(SP *p, ClackSheetField *f, const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b), pa = la, pb = lb;
    while (pa && isdigit((unsigned char)a[pa - 1]))
        pa--;
    while (pb && isdigit((unsigned char)b[pb - 1]))
        pb--;
    if (pa == la || pb == lb || pa != pb || strncmp(a, b, pa) != 0 || la - pa > 6 || lb - pb > 6)
        return sfail(p, "a range is written like S0..S7: one prefix, two numbers");
    long from = strtol(a + pa, NULL, 10), to = strtol(b + pb, NULL, 10);
    long step = from <= to ? 1 : -1;
    for (long i = from;; i += step) {
        if (f->n_devices == CLACK_SHEET_MAX_DEVICES)
            return sfail(p, "a field has at most %d devices", CLACK_SHEET_MAX_DEVICES);
        char name[CLACK_SHEET_NAME + 16];
        snprintf(name, sizeof name, "%.*s%ld", (int)pa, a, i);
        if (!copy_name(p, f->devices[f->n_devices++], name, "device"))
            return false;
        if (i == to)
            break;
    }
    return true;
}

static bool parse_devices(SP *p, ClackSheetField *f, char *list)
{
    char *w;
    while ((w = next_word(&list)) != NULL) {
        char *dots = strstr(w, "..");
        if (dots) {
            *dots = '\0';
            if (!add_range(p, f, w, dots + 2))
                return false;
        } else {
            if (f->n_devices == CLACK_SHEET_MAX_DEVICES)
                return sfail(p, "a field has at most %d devices", CLACK_SHEET_MAX_DEVICES);
            if (!copy_name(p, f->devices[f->n_devices++], w, "device"))
                return false;
        }
    }
    if (!f->n_devices)
        return sfail(p, "name the devices, like S0..S3");
    return true;
}

/* "switches S0..S3, binary, lsb first" */
static bool parse_field(SP *p, ClackSheetField *f, char *spec, const char *kind)
{
    char *clause = next_piece(&spec, ',');
    char *rest = clause;
    char *w = next_word(&rest);
    if (!w || strcmp(w, kind) != 0)
        return sfail(p, "this field is read from %s: '%s ...'", kind, kind);
    if (!parse_devices(p, f, rest))
        return false;
    while ((clause = next_piece(&spec, ',')) != NULL) {
        if (strcmp(clause, "binary") == 0)
            continue;
        if (strcmp(clause, "lsb first") == 0)
            f->msb_first = false;
        else if (strcmp(clause, "msb first") == 0)
            f->msb_first = true;
        else if (strcmp(clause, "decimal") == 0)
            return sfail(p, "only binary is known so far");
        else
            return sfail(p, "unknown '%s' (expected binary, lsb first or msb first)", clause);
    }
    return true;
}

static bool parse_time(SP *p, const char *s, uint64_t *ps)
{
    if (!s || !clack_parse_time(s, ps) || *ps == 0 ||
        *ps > UINT64_C(60) * 1000000000000) /* a minute */
        return sfail(p, "'%s' is not a time (like 500ms or 2s, at most a minute)", s ? s : "");
    return true;
}

static bool parse_steps(SP *p, ClackSheet *sh, char *spec)
{
    char *clause;
    while ((clause = next_piece(&spec, ',')) != NULL) {
        if (sh->n_steps == CLACK_SHEET_MAX_STEPS)
            return sfail(p, "at most %d steps", CLACK_SHEET_MAX_STEPS);
        ClackSheetStep *st = &sh->steps[sh->n_steps];
        memset(st, 0, sizeof *st);
        st->line = p->line;
        char *rest = clause;
        char *w = next_word(&rest);
        if (w && strcmp(w, "press") == 0) {
            st->kind = CLACK_STEP_PRESS;
            char *dev = next_word(&rest);
            if (!dev)
                return sfail(p, "press which button?");
            if (!copy_name(p, st->device, dev, "button"))
                return false;
            st->ps = PRESS_DEFAULT_PS;
            char *f = next_word(&rest);
            if (f) {
                if (strcmp(f, "for") != 0 || !parse_time(p, next_word(&rest), &st->ps))
                    return sfail(p, "a press is 'press NAME' or 'press NAME for 500ms'");
            }
        } else if (w && strcmp(w, "wait") == 0) {
            st->kind = CLACK_STEP_WAIT;
            if (!parse_time(p, next_word(&rest), &st->ps))
                return false;
        } else {
            return sfail(p, "a step is 'press NAME' or 'wait TIME'");
        }
        if (next_word(&rest))
            return sfail(p, "unexpected text after '%s'", clause);
        sh->n_steps++;
    }
    return true;
}

bool clack_sheet_parse(const char *text, ClackSheet *sh, ClackParseError *err)
{
    memset(sh, 0, sizeof *sh);
    memset(err, 0, sizeof *err);
    SP p = {err, 0};
    int state = 0; /* 0 before `sheet`, 1 inside, 2 after `end` */
    bool have_output = false, have_start = false;
    char line[512];
    for (const char *s = text; *s;) {
        p.line++;
        const char *eol = strchr(s, '\n');
        size_t len = eol ? (size_t)(eol - s) : strlen(s);
        if (len >= sizeof line)
            return sfail(&p, "line too long");
        memcpy(line, s, len);
        line[len] = '\0';
        s = eol ? eol + 1 : s + len;
        char *hash = strchr(line, '#');
        if (hash)
            *hash = '\0';
        char *l = trim(line);
        if (!*l)
            continue;
        if (state == 2)
            return sfail(&p, "a file holds one sheet: nothing may follow 'end'");
        char *rest = l;
        char *kw = next_word(&rest);
        if (state == 0) {
            char *name = next_word(&rest);
            if (strcmp(kw, "sheet") != 0 || !name || next_word(&rest))
                return sfail(&p, "a sheet starts with 'sheet NAME'");
            if (!copy_name(&p, sh->name, name, "sheet"))
                return false;
            state = 1;
            continue;
        }
        if (strcmp(kw, "end") == 0) {
            if (*trim(rest))
                return sfail(&p, "unexpected text after 'end'");
            state = 2;
            continue;
        }
        char *colon = strchr(rest, ':');
        if (!colon)
            return sfail(&p, "expected ':' (like 'input a : switches S0..S3')");
        *colon = '\0';
        char *head = trim(rest), *spec = trim(colon + 1);
        if (strcmp(kw, "input") == 0 || strcmp(kw, "output") == 0) {
            bool input = kw[0] == 'i';
            ClackSheetField *f;
            if (input) {
                if (sh->n_inputs == CLACK_SHEET_MAX_INPUTS)
                    return sfail(&p, "at most %d inputs", CLACK_SHEET_MAX_INPUTS);
                f = &sh->inputs[sh->n_inputs++];
            } else {
                if (have_output)
                    return sfail(&p, "a sheet has one output: the answer");
                have_output = true;
                f = &sh->output;
            }
            f->line = p.line;
            if (!*head || strchr(head, ' '))
                return sfail(&p, "name the %s, like '%s a : ...'", kw, kw);
            if (!copy_name(&p, f->name, head, kw))
                return false;
            if (!parse_field(&p, f, spec, input ? "switches" : "lamps"))
                return false;
        } else if (strcmp(kw, "start") == 0) {
            if (*head)
                return sfail(&p, "write 'start : press GO, wait 1s'");
            if (have_start)
                return sfail(&p, "only one 'start' line");
            have_start = true;
            if (!parse_steps(&p, sh, spec))
                return false;
        } else {
            return sfail(&p, "unknown line '%s' (expected input, output, start or end)", kw);
        }
    }
    p.line = 0;
    if (state == 0)
        return sfail(&p, "the text holds no sheet");
    if (state == 1)
        return sfail(&p, "the sheet has no 'end'");
    if (!sh->n_inputs)
        return sfail(&p, "the sheet has no input");
    if (!have_output)
        return sfail(&p, "the sheet has no output");
    return true;
}
