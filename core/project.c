#include "project.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chipfile.h"
#include "fsutil.h"
#include "strbuf.h"
#include "units.h"

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 4, 5)))
#endif
static bool fail(ClackProjectError *err, const char *file, uint32_t line, const char *fmt, ...)
{
    snprintf(err->file, sizeof err->file, "%s", file ? file : "");
    err->line = line;
    err->io = false;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err->message, sizeof err->message, fmt, ap);
    va_end(ap);
    return false;
}

/* A failure of the file system rather than of a file's contents. */
#define io_fail(err, ...) (fail(err, __VA_ARGS__), (err)->io = true, false)

ClackProject *clack_project_new(void)
{
    ClackProject *p = calloc(1, sizeof *p);
    if (!p)
        return NULL;
    p->timing = CLACK_TIMING_PHYSICAL;
    p->seed = 1;
    p->hardware_seed = 1;
    p->design = clack_design_new();
    if (!p->design) {
        free(p);
        return NULL;
    }
    return p;
}

void clack_project_free(ClackProject *p)
{
    if (!p)
        return;
    free(p->top);
    clack_design_free(p->design);
    clack_textset_clear(&p->tests);
    clack_textset_clear(&p->sheets);
    clack_textset_clear(&p->machines);
    clack_career_free(p->career);
    free(p->career_text);
    free(p);
}

/* ------------------------------------------------------------------------ */
/* Named texts                                                               */

static uint32_t text_index(const ClackTextSet *s, const char *name, bool *found)
{
    uint32_t lo = 0, hi = s->n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int c = strcmp(s->items[mid].name, name);
        if (c == 0) {
            *found = true;
            return mid;
        }
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    *found = false;
    return lo;
}

const ClackTestText *clack_textset_find(const ClackTextSet *s, const char *name)
{
    bool found;
    uint32_t i = text_index(s, name, &found);
    return found ? &s->items[i] : NULL;
}

bool clack_textset_set(ClackTextSet *s, const char *name, const char *text)
{
    char *t = clack_strdup(text);
    if (!t)
        return false;
    bool found;
    uint32_t i = text_index(s, name, &found);
    if (found) {
        free(s->items[i].text);
        s->items[i].text = t;
        return true;
    }
    char *n = clack_strdup(name);
    if (!n) {
        free(t);
        return false;
    }
    if (s->n == s->cap) {
        uint32_t cap = s->cap ? s->cap * 2 : 8;
        ClackTestText *q = realloc(s->items, cap * sizeof *q);
        if (!q) {
            free(t);
            free(n);
            return false;
        }
        s->items = q;
        s->cap = cap;
    }
    memmove(&s->items[i + 1], &s->items[i], (s->n - i) * sizeof *s->items);
    s->items[i] = (ClackTestText){n, t};
    s->n++;
    return true;
}

bool clack_textset_remove(ClackTextSet *s, const char *name)
{
    bool found;
    uint32_t i = text_index(s, name, &found);
    if (!found)
        return false;
    free(s->items[i].name);
    free(s->items[i].text);
    memmove(&s->items[i], &s->items[i + 1], (s->n - i - 1) * sizeof *s->items);
    s->n--;
    return true;
}

void clack_textset_clear(ClackTextSet *s)
{
    for (uint32_t i = 0; i < s->n; i++) {
        free(s->items[i].name);
        free(s->items[i].text);
    }
    free(s->items);
    memset(s, 0, sizeof *s);
}

const ClackTestText *clack_project_find_test(const ClackProject *p, const char *name)
{
    return clack_textset_find(&p->tests, name);
}

bool clack_project_set_test(ClackProject *p, const char *name, const char *text)
{
    return clack_textset_set(&p->tests, name, text);
}

bool clack_project_remove_test(ClackProject *p, const char *name)
{
    return clack_textset_remove(&p->tests, name);
}

/* ------------------------------------------------------------------------ */
/* project.clack                                                             */

#define SETTINGS_FILE "project.clack"

char *clack_project_settings_write(const ClackProject *p)
{
    ClackStrBuf sb;
    clack_sb_init(&sb);
    clack_sb_printf(&sb, "# clackworks project v%d\n", CLACK_PROJECT_VERSION);
    if (p->top)
        clack_sb_printf(&sb, "top %s\n", p->top);
    clack_sb_printf(&sb, "timing %s\n", p->timing == CLACK_TIMING_UNIT ? "unit" : "physical");
    clack_sb_printf(&sb, "seed %llu\n", (unsigned long long)p->seed);
    clack_sb_printf(&sb, "hardware_seed %llu\n", (unsigned long long)p->hardware_seed);
    return clack_sb_take(&sb);
}

bool clack_project_settings_parse(ClackProject *p, const char *text, ClackProjectError *err)
{
    char header[64];
    snprintf(header, sizeof header, "# clackworks project v%d", CLACK_PROJECT_VERSION);
    uint32_t line_no = 0;
    bool seen_header = false;
    const char *s = text;
    while (*s) {
        line_no++;
        const char *eol = strchr(s, '\n');
        size_t len = eol ? (size_t)(eol - s) : strlen(s);
        char line[512];
        if (len >= sizeof line)
            return fail(err, SETTINGS_FILE, line_no, "line too long");
        memcpy(line, s, len);
        line[len] = '\0';
        while (len && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t'))
            line[--len] = '\0';
        s = eol ? eol + 1 : s + len;

        if (!seen_header) {
            if (strncmp(line, "# clackworks project v", 22) == 0) {
                if (strcmp(line, header) != 0)
                    return fail(err, SETTINGS_FILE, line_no,
                                "unsupported project version (this game reads v%d)",
                                CLACK_PROJECT_VERSION);
                seen_header = true;
                continue;
            }
        }
        char *hash = strchr(line, '#');
        if (hash)
            *hash = '\0';
        char *tok[3];
        uint32_t n = 0;
        for (char *c = line; *c;) {
            while (*c == ' ' || *c == '\t')
                *c++ = '\0';
            if (!*c)
                break;
            if (n < 3)
                tok[n] = c;
            n++;
            while (*c && *c != ' ' && *c != '\t')
                c++;
        }
        if (n == 0)
            continue;
        if (!seen_header)
            return fail(err, SETTINGS_FILE, line_no,
                        "a project file starts with '%s'", header);
        if (n != 2)
            return fail(err, SETTINGS_FILE, line_no, "expected: KEY VALUE");
        if (strcmp(tok[0], "top") == 0) {
            if (!clack_is_name(tok[1]))
                return fail(err, SETTINGS_FILE, line_no, "'%s' is not a chip name", tok[1]);
            char *t = clack_strdup(tok[1]);
            if (!t)
                return fail(err, SETTINGS_FILE, line_no, "out of memory");
            free(p->top);
            p->top = t;
        } else if (strcmp(tok[0], "timing") == 0) {
            if (strcmp(tok[1], "physical") == 0)
                p->timing = CLACK_TIMING_PHYSICAL;
            else if (strcmp(tok[1], "unit") == 0)
                p->timing = CLACK_TIMING_UNIT;
            else
                return fail(err, SETTINGS_FILE, line_no, "timing is physical or unit");
        } else if (strcmp(tok[0], "seed") == 0 || strcmp(tok[0], "hardware_seed") == 0) {
            uint64_t v;
            if (!clack_parse_uint(tok[1], UINT64_MAX, &v))
                return fail(err, SETTINGS_FILE, line_no, "%s must be a whole number", tok[0]);
            if (tok[0][0] == 's')
                p->seed = v;
            else
                p->hardware_seed = v;
        } else {
            return fail(err, SETTINGS_FILE, line_no, "unknown setting '%s'", tok[0]);
        }
    }
    if (!seen_header)
        return fail(err, SETTINGS_FILE, 0, "a project file starts with '%s'", header);
    return true;
}

/* ------------------------------------------------------------------------ */
/* Loading and saving                                                        */

static char *path_of(const char *dir, const char *sub, const char *name, const char *suffix)
{
    ClackStrBuf sb;
    clack_sb_init(&sb);
    clack_fs_join(&sb, dir, sub);
    if (name) {
        clack_sb_append_char(&sb, '/');
        clack_sb_append(&sb, name);
        clack_sb_append(&sb, suffix);
    }
    return clack_sb_take(&sb);
}

static bool load_chips(ClackProject *p, const char *dir, ClackProjectError *err)
{
    char *chips_dir = path_of(dir, "chips", NULL, NULL);
    char **names = NULL;
    uint32_t n = 0;
    bool ok = chips_dir && clack_fs_list(chips_dir, ".chip", &names, &n);
    free(chips_dir);
    if (!ok)
        return io_fail(err, "chips", 0, "can't list the chips folder");
    for (uint32_t i = 0; i < n && ok; i++) {
        char file[256];
        snprintf(file, sizeof file, "chips/%s.chip", names[i]);
        char *path = path_of(dir, "chips", names[i], ".chip");
        char *text = NULL;
        if (!path || !clack_fs_read(path, &text)) {
            ok = io_fail(err, file, 0, "can't read the file");
            free(path);
            break;
        }
        free(path);
        ClackChip **chips;
        uint32_t nc;
        ClackParseError pe;
        if (!clack_chipfile_parse(text, &chips, &nc, &pe)) {
            ok = fail(err, file, pe.line, "%s", pe.message);
        } else {
            if (nc != 1)
                ok = fail(err, file, 0, "a chip file holds exactly one chip (this one has %u)",
                          (unsigned)nc);
            else if (strcmp(chips[0]->name, names[i]) != 0)
                ok = fail(err, file, 0, "the file holds chip %s; it should be named %s.chip",
                          chips[0]->name, chips[0]->name);
            else if (clack_design_find(p->design, chips[0]->name))
                ok = fail(err, file, 0, "chip %s is defined twice", chips[0]->name);
            for (uint32_t k = 0; k < nc; k++) {
                if (ok) {
                    if (!clack_design_put(p->design, chips[k]))
                        ok = fail(err, file, 0, "out of memory");
                } else {
                    clack_chip_free(chips[k]);
                }
            }
            free(chips);
        }
        free(text);
    }
    clack_fs_free_list(names, n);
    return ok;
}

/* Reads every dir/sub/NAME.suffix into `set`. A missing folder is empty. */
static bool load_texts(ClackTextSet *set, const char *dir, const char *sub, const char *suffix,
                       ClackProjectError *err)
{
    char *sub_dir = path_of(dir, sub, NULL, NULL);
    char **names = NULL;
    uint32_t n = 0;
    bool ok = sub_dir && clack_fs_list(sub_dir, suffix, &names, &n);
    free(sub_dir);
    if (!ok)
        return io_fail(err, sub, 0, "can't list the %s folder", sub);
    for (uint32_t i = 0; i < n && ok; i++) {
        char file[256];
        snprintf(file, sizeof file, "%s/%s%s", sub, names[i], suffix);
        if (!clack_is_name(names[i])) {
            ok = fail(err, file, 0, "'%s' is not a valid name", names[i]);
            break;
        }
        char *path = path_of(dir, sub, names[i], suffix);
        char *text = NULL;
        if (!path || !clack_fs_read(path, &text))
            ok = io_fail(err, file, 0, "can't read the file");
        else if (!clack_textset_set(set, names[i], text))
            ok = fail(err, file, 0, "out of memory");
        free(path);
        free(text);
    }
    clack_fs_free_list(names, n);
    return ok;
}

bool clack_project_load(const char *dir, ClackProject **out, ClackProjectError *err)
{
    *out = NULL;
    memset(err, 0, sizeof *err);
    if (!clack_fs_is_dir(dir))
        return io_fail(err, "", 0, "there is no folder at %s", dir);
    char *settings_path = path_of(dir, SETTINGS_FILE, NULL, NULL);
    char *text = NULL;
    if (!settings_path || !clack_fs_read(settings_path, &text)) {
        free(settings_path);
        return io_fail(err, SETTINGS_FILE, 0, "can't read %s (is this a project folder?)",
                    SETTINGS_FILE);
    }
    free(settings_path);
    ClackProject *p = clack_project_new();
    bool ok = p != NULL;
    if (!ok)
        fail(err, "", 0, "out of memory");
    ok = ok && clack_project_settings_parse(p, text, err);
    free(text);
    ok = ok && load_chips(p, dir, err) && load_texts(&p->tests, dir, "tests", ".test", err) &&
         load_texts(&p->sheets, dir, "sheets", ".sheet", err) &&
         load_texts(&p->machines, dir, "machines", ".machine", err);
    if (ok) {
        /* Career mode: keep the text for the session to read. */
        char *career_path = path_of(dir, "career.clack", NULL, NULL);
        if (!career_path || !clack_fs_read(career_path, &p->career_text))
            p->career_text = NULL;
        free(career_path);
    }
    if (!ok) {
        clack_project_free(p);
        return false;
    }
    *out = p;
    return true;
}

static bool write_file(const char *dir, const char *sub, const char *name, const char *suffix,
                       const char *text, ClackProjectError *err)
{
    char file[256];
    if (name)
        snprintf(file, sizeof file, "%s/%s%s", sub, name, suffix);
    else
        snprintf(file, sizeof file, "%s", sub);
    char *path = path_of(dir, sub, name, suffix);
    bool ok = path && clack_fs_write(path, text, strlen(text));
    free(path);
    return ok ? true : io_fail(err, file, 0, "can't write the file");
}

/* Removes NAME.suffix files in dir/sub that `keep` says are gone. */
static bool remove_stale(const char *dir, const char *sub, const char *suffix,
                         bool (*keep)(const ClackProject *, const char *), const ClackProject *p,
                         ClackProjectError *err)
{
    char *sub_dir = path_of(dir, sub, NULL, NULL);
    char **names = NULL;
    uint32_t n = 0;
    bool ok = sub_dir && clack_fs_list(sub_dir, suffix, &names, &n);
    free(sub_dir);
    if (!ok)
        return io_fail(err, sub, 0, "can't list the folder");
    for (uint32_t i = 0; i < n && ok; i++) {
        if (keep(p, names[i]))
            continue;
        char *path = path_of(dir, sub, names[i], suffix);
        if (!path || !clack_fs_remove(path))
            ok = io_fail(err, sub, 0, "can't remove %s%s", names[i], suffix);
        free(path);
    }
    clack_fs_free_list(names, n);
    return ok;
}

static bool has_chip(const ClackProject *p, const char *name)
{
    return clack_design_find(p->design, name) != NULL;
}

static bool has_test(const ClackProject *p, const char *name)
{
    return clack_textset_find(&p->tests, name) != NULL;
}

static bool has_sheet(const ClackProject *p, const char *name)
{
    return clack_textset_find(&p->sheets, name) != NULL;
}

static bool has_machine(const ClackProject *p, const char *name)
{
    return clack_textset_find(&p->machines, name) != NULL;
}

/* Writes every text of `set` as dir/sub/NAME.suffix (creating the folder if
 * there is anything to write), then removes files no longer in the set. */
static bool save_texts(const ClackProject *p, const ClackTextSet *set, const char *dir,
                       const char *sub, const char *suffix,
                       bool (*keep)(const ClackProject *, const char *), ClackProjectError *err)
{
    char *sub_dir = path_of(dir, sub, NULL, NULL);
    if (!sub_dir)
        return fail(err, "", 0, "out of memory");
    bool exists = clack_fs_is_dir(sub_dir);
    bool ok = exists || set->n == 0 || clack_fs_mkdir(sub_dir);
    free(sub_dir);
    if (!ok)
        return io_fail(err, sub, 0, "can't create the %s folder", sub);
    for (uint32_t i = 0; ok && i < set->n; i++)
        ok = write_file(dir, sub, set->items[i].name, suffix, set->items[i].text, err);
    if (ok && (exists || set->n))
        ok = remove_stale(dir, sub, suffix, keep, p, err);
    return ok;
}

bool clack_project_save(const ClackProject *p, const char *dir, ClackProjectError *err)
{
    memset(err, 0, sizeof *err);
    char *chips_dir = path_of(dir, "chips", NULL, NULL);
    char *tests_dir = path_of(dir, "tests", NULL, NULL);
    bool ok = chips_dir && tests_dir;
    if (!ok)
        fail(err, "", 0, "out of memory");
    else if (!clack_fs_mkdir(dir))
        ok = io_fail(err, "", 0, "can't create the folder %s", dir);
    else if (!clack_fs_mkdir(chips_dir) || !clack_fs_mkdir(tests_dir))
        ok = io_fail(err, "", 0, "can't create the chips and tests folders");
    free(chips_dir);
    free(tests_dir);

    for (uint32_t i = 0; ok && i < p->design->n_chips; i++) {
        const ClackChip *c = p->design->chips[i];
        char *text = clack_chipfile_write(c);
        ok = text ? write_file(dir, "chips", c->name, ".chip", text, err)
                  : fail(err, "", 0, "out of memory");
        free(text);
    }
    ok = ok && remove_stale(dir, "chips", ".chip", has_chip, p, err);
    ok = ok && save_texts(p, &p->tests, dir, "tests", ".test", has_test, err);
    ok = ok && save_texts(p, &p->sheets, dir, "sheets", ".sheet", has_sheet, err);
    ok = ok && save_texts(p, &p->machines, dir, "machines", ".machine", has_machine, err);
    if (ok) {
        char *career = p->career ? clack_career_write(p->career) : NULL;
        const char *text = p->career ? career : p->career_text;
        if (p->career && !career) {
            ok = fail(err, "", 0, "out of memory");
        } else if (text) {
            ok = write_file(dir, "career.clack", NULL, NULL, text, err);
        } else {
            char *path = path_of(dir, "career.clack", NULL, NULL);
            if (path)
                clack_fs_remove(path); /* not a career (any more) */
            free(path);
        }
        free(career);
    }
    /* The settings file last: a folder with a project.clack is a project. */
    if (ok) {
        char *text = clack_project_settings_write(p);
        ok = text ? write_file(dir, SETTINGS_FILE, NULL, NULL, text, err)
                  : fail(err, "", 0, "out of memory");
        free(text);
    }
    return ok;
}
