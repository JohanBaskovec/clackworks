#include "chipfile.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "strbuf.h"
#include "units.h"

/* ------------------------------------------------------------------------ */
/* Reading                                                                   */

typedef struct {
    ClackParseError *err;
    uint32_t line;
    bool failed;
    ClackChip *chip;     /* the chip being read, NULL outside `chip ... end` */
    bool geometry_seen;  /* a coordinate was read: `form` may no longer change */
    ClackChip **chips;   /* finished chips */
    uint32_t n_chips, cap_chips;
} Parser;

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static bool fail(Parser *ps, const char *fmt, ...)
{
    if (ps->failed)
        return false;
    ps->failed = true;
    ps->err->line = ps->line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ps->err->message, sizeof ps->err->message, fmt, ap);
    va_end(ap);
    return false;
}

static bool oom(Parser *ps)
{
    return fail(ps, "out of memory");
}

/* Splits s in place into whitespace-separated tokens. */
static uint32_t tokenize(char *s, char **tok, uint32_t max)
{
    uint32_t n = 0;
    while (*s) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s)
            break;
        if (n == max)
            return max + 1; /* too many */
        tok[n++] = s;
        while (*s && *s != ' ' && *s != '\t')
            s++;
        if (*s)
            *s++ = '\0';
    }
    return n;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
    return s;
}

static bool check_name(Parser *ps, const char *what, const char *s)
{
    if (!clack_is_name(s))
        return fail(ps, "%s '%s' is not a valid name (letters, digits and _, not starting "
                        "with a digit, at most %d characters)",
                    what, s, CLACK_NAME_MAX - 1);
    return true;
}

static bool parse_uint_arg(Parser *ps, const char *what, const char *s, uint64_t lo, uint64_t hi,
                           uint32_t *out)
{
    uint64_t v;
    if (!s)
        return fail(ps, "%s needs a value", what);
    if (!clack_parse_uint(s, hi, &v) || v < lo)
        return fail(ps, "%s must be a whole number from %llu to %llu, not '%s'", what,
                    (unsigned long long)lo, (unsigned long long)hi, s);
    *out = (uint32_t)v;
    return true;
}

static bool parse_point(Parser *ps, const char *s, ClackPoint *p)
{
    if (!s)
        return fail(ps, "expected a position x,y");
    const char *comma = strchr(s, ',');
    char x[64], y[64];
    size_t nx = comma ? (size_t)(comma - s) : 0;
    if (!comma || nx >= sizeof x || strlen(comma + 1) >= sizeof y || strchr(comma + 1, ','))
        return fail(ps, "expected a position x,y, not '%s'", s);
    memcpy(x, s, nx);
    x[nx] = '\0';
    strcpy(y, comma + 1);
    int64_t pitch = clack_form_pitch(ps->chip->form);
    if (!clack_parse_length(x, pitch, &p->x) || !clack_parse_length(y, pitch, &p->y))
        return fail(ps, "bad position '%s' (use grid steps like 4,2 or units like 12.7mm,5mm)",
                    s);
    ps->geometry_seen = true;
    return true;
}

/* Every name in a chip (pins, parts and nets) must be unique: they are all
 * reachable by instance path. */
static bool check_unique(Parser *ps, const char *name)
{
    const ClackChip *c = ps->chip;
    bool taken = clack_chip_find_pin(c, name) || clack_chip_find_part(c, name);
    for (uint32_t i = 0; !taken && i < c->n_nets; i++)
        taken = strcmp(c->nets[i].name, name) == 0;
    if (taken)
        return fail(ps, "the name '%s' is already used in chip %s", name, c->name);
    return true;
}

static bool parse_pin(Parser *ps, char **tok, uint32_t n)
{
    if (n < 3)
        return fail(ps, "expected: pin in|out|inout NAME [width N] [side S] [at x,y]");
    ClackPinDir dir;
    if (strcmp(tok[1], "in") == 0)
        dir = CLACK_DIR_IN;
    else if (strcmp(tok[1], "out") == 0)
        dir = CLACK_DIR_OUT;
    else if (strcmp(tok[1], "inout") == 0)
        dir = CLACK_DIR_INOUT;
    else
        return fail(ps, "pin direction must be in, out or inout, not '%s'", tok[1]);
    if (!check_name(ps, "pin name", tok[2]) || !check_unique(ps, tok[2]))
        return false;

    ClackPinDef def = {0};
    def.dir = dir;
    def.width = 1;
    def.side = dir == CLACK_DIR_OUT ? CLACK_SIDE_RIGHT : CLACK_SIDE_LEFT;
    def.line = ps->line;
    for (uint32_t i = 3; i < n; i += 2) { /* key value pairs */
        const char *key = tok[i], *val = i + 1 < n ? tok[i + 1] : NULL;
        if (strcmp(key, "width") == 0) {
            if (!parse_uint_arg(ps, "width", val, 1, CLACK_MAX_WIDTH, &def.width))
                return false;
        } else if (strcmp(key, "side") == 0) {
            static const char *const sides[] = {"left", "right", "top", "bottom"};
            int s = -1;
            for (int k = 0; val && k < 4; k++)
                if (strcmp(val, sides[k]) == 0)
                    s = k;
            if (s < 0)
                return fail(ps, "side must be left, right, top or bottom");
            def.side = (ClackSide)s;
        } else if (strcmp(key, "at") == 0) {
            if (!parse_point(ps, val, &def.at))
                return false;
            def.placed = true;
        } else {
            return fail(ps, "unknown pin option '%s' (width, side, at)", key);
        }
    }
    ClackPinDef *p = clack_chip_add_pin(ps->chip);
    if (!p || !(def.name = clack_strdup(tok[2]))) {
        free(def.name);
        if (p)
            ps->chip->n_pins--;
        return oom(ps);
    }
    *p = def;
    return true;
}

/* Which parameters each part kind takes. */
static bool kind_takes(ClackPartKind k, const char *key)
{
    if (strcmp(key, "w") == 0)
        return k == CLACK_PART_NMOS || k == CLACK_PART_PMOS;
    if (strcmp(key, "r") == 0)
        return k == CLACK_PART_RESISTOR || k == CLACK_PART_PULLUP || k == CLACK_PART_PULLDOWN;
    if (strcmp(key, "poles") == 0)
        return k == CLACK_PART_RELAY || k == CLACK_PART_SWITCH || k == CLACK_PART_BUTTON;
    if (strcmp(key, "width") == 0 || strcmp(key, "split") == 0)
        return k == CLACK_PART_SPLIT;
    if (strcmp(key, "tier") == 0)
        return k == CLACK_PART_CHIP;
    return true; /* at, rot, mirror: every kind */
}

static bool parse_split(Parser *ps, const char *val, ClackPart *part)
{
    if (!val)
        return fail(ps, "split needs a list of widths, like 4,4");
    uint32_t count = 1;
    for (const char *c = val; *c; c++)
        count += *c == ',';
    if (count > CLACK_MAX_WIDTH)
        return fail(ps, "split has too many pieces");
    uint32_t *w = malloc(count * sizeof *w);
    if (!w)
        return oom(ps);
    const char *s = val;
    for (uint32_t i = 0; i < count; i++) {
        const char *e = strchr(s, ',');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        char buf[16];
        uint64_t v;
        if (len == 0 || len >= sizeof buf) {
            free(w);
            return fail(ps, "bad split list '%s'", val);
        }
        memcpy(buf, s, len);
        buf[len] = '\0';
        if (!clack_parse_uint(buf, CLACK_MAX_WIDTH, &v) || v < 1) {
            free(w);
            return fail(ps, "bad split list '%s'", val);
        }
        w[i] = (uint32_t)v;
        s = e ? e + 1 : s + len;
    }
    free(part->split);
    part->split = w;
    part->n_split = count;
    return true;
}

static bool parse_part(Parser *ps, char **tok, uint32_t n)
{
    if (n < 3)
        return fail(ps, "expected: part KIND NAME [at x,y] [options]");
    ClackPart part = {0};
    part.w = 1;
    part.poles = 1;
    part.width = 1;
    part.line = ps->line;
    bool has_width = false, ok = true;

    if (strncmp(tok[1], "chip:", 5) == 0) {
        part.kind = CLACK_PART_CHIP;
        if (!check_name(ps, "chip name", tok[1] + 5))
            return false;
    } else {
        part.kind = clack_part_kind_from_name(tok[1]);
        if (part.kind == CLACK_PART_KIND_COUNT)
            return fail(ps, "unknown part kind '%s' (chip instances are written chip:NAME)",
                        tok[1]);
    }
    if (!check_name(ps, "part name", tok[2]) || !check_unique(ps, tok[2]))
        return false;
    if (part.kind == CLACK_PART_RESISTOR || part.kind == CLACK_PART_PULLUP ||
        part.kind == CLACK_PART_PULLDOWN)
        part.r = CLACK_R_MEDIUM;

    uint32_t i = 3;
    while (ok && i < n) {
        const char *key = tok[i], *val = i + 1 < n ? tok[i + 1] : NULL;
        if (!kind_takes(part.kind, key)) {
            ok = fail(ps, "a %s part has no option '%s'", tok[1], key);
            break;
        }
        if (strcmp(key, "mirror") == 0) { /* the only option without a value */
            part.mirror = true;
            i++;
            continue;
        }
        if (strcmp(key, "at") == 0) {
            ok = parse_point(ps, val, &part.at);
            part.placed = true;
        } else if (strcmp(key, "rot") == 0) {
            uint32_t r = 0;
            ok = parse_uint_arg(ps, "rot", val, 0, 3, &r);
            part.rot = (uint8_t)r;
        } else if (strcmp(key, "w") == 0) {
            ok = parse_uint_arg(ps, "w", val, 1, 1000, &part.w);
        } else if (strcmp(key, "r") == 0) {
            if (!val || !clack_parse_resistance(val, &part.r))
                ok = fail(ps, "bad resistance '%s' (low, medium, high, or ohms like 470, 4.7k, "
                              "1M)",
                          val ? val : "");
        } else if (strcmp(key, "poles") == 0) {
            ok = parse_uint_arg(ps, "poles", val, 1, 4, &part.poles);
        } else if (strcmp(key, "width") == 0) {
            ok = parse_uint_arg(ps, "width", val, 1, CLACK_MAX_WIDTH, &part.width);
            has_width = true;
        } else if (strcmp(key, "split") == 0) {
            ok = parse_split(ps, val, &part);
        } else if (strcmp(key, "tier") == 0) {
            ok = parse_uint_arg(ps, "tier", val, 0, 2, &part.tier);
        } else {
            ok = fail(ps, "unknown part option '%s'", key);
        }
        i += 2;
    }
    if (ok && part.kind == CLACK_PART_SPLIT) {
        if (!has_width)
            ok = fail(ps, "a SPLIT needs its bus width (width N)");
        uint32_t sum = 0;
        for (uint32_t k = 0; k < part.n_split; k++)
            sum += part.split[k];
        if (ok && part.n_split && sum != part.width)
            ok = fail(ps, "split widths add up to %u, not the bus width %u", (unsigned)sum,
                      (unsigned)part.width);
    }
    if (ok) {
        part.name = clack_strdup(tok[2]);
        part.chip = part.kind == CLACK_PART_CHIP ? clack_strdup(tok[1] + 5) : NULL;
        ClackPart *p = (part.name && (part.kind != CLACK_PART_CHIP || part.chip))
                           ? clack_chip_add_part(ps->chip)
                           : NULL;
        if (p) {
            *p = part;
            return true;
        }
        ok = oom(ps);
    }
    free(part.name);
    free(part.chip);
    free(part.split);
    return false;
}

static bool parse_wire(Parser *ps, char **tok, uint32_t n)
{
    uint32_t i = 1, width = 1;
    if (i < n && strcmp(tok[i], "width") == 0) {
        if (!parse_uint_arg(ps, "width", i + 1 < n ? tok[i + 1] : NULL, 1, CLACK_MAX_WIDTH,
                            &width))
            return false;
        i += 2;
    }
    if (i < n && strcmp(tok[i], ":") == 0)
        i++;
    if (n - i < 2)
        return fail(ps, "a wire needs at least two points: wire [width N :] x,y x,y ...");
    ClackPoint *pts = malloc((n - i) * sizeof *pts);
    if (!pts)
        return oom(ps);
    uint32_t np = 0;
    for (; i < n; i++) {
        if (!parse_point(ps, tok[i], &pts[np])) {
            free(pts);
            return false;
        }
        if (np > 0 && pts[np].x == pts[np - 1].x && pts[np].y == pts[np - 1].y)
            continue; /* repeated point: harmless, dropped */
        if (np > 0 && pts[np].x != pts[np - 1].x && pts[np].y != pts[np - 1].y) {
            free(pts);
            return fail(ps, "wires run across or down the grid, never diagonally: '%s' after '%s'",
                        tok[i], tok[i - 1]);
        }
        np++;
    }
    if (np < 2) {
        free(pts);
        return fail(ps, "a wire needs two different points");
    }
    ClackWire *w = clack_chip_add_wire(ps->chip);
    if (!w) {
        free(pts);
        return oom(ps);
    }
    w->width = width;
    w->pts = pts;
    w->n_pts = np;
    w->line = ps->line;
    return true;
}

static bool parse_endpoint(Parser *ps, char *s, ClackEndpoint *ep)
{
    char *dot = strchr(s, '.');
    if (dot) {
        *dot = '\0';
        if (!check_name(ps, "part name", s) || !check_name(ps, "pin name", dot + 1))
            return false;
        ep->part = clack_strdup(s);
        ep->pin = clack_strdup(dot + 1);
        if (!ep->part || !ep->pin)
            return oom(ps);
    } else {
        if (!check_name(ps, "pin name", s))
            return false;
        ep->pin = clack_strdup(s);
        if (!ep->pin)
            return oom(ps);
    }
    return true;
}

/* net NAME = EP, EP, ... [length L] */
static bool parse_net(Parser *ps, char *rest)
{
    char *eq = strchr(rest, '=');
    if (!eq)
        return fail(ps, "expected: net NAME = part.pin, part.pin, ... [length L]");
    *eq = '\0';
    char *name = trim(rest), *list = trim(eq + 1);
    if (!check_name(ps, "net name", name) || !check_unique(ps, name))
        return false;

    ClackNet net = {0};
    net.line = ps->line;
    uint32_t count = 1;
    for (const char *c = list; *c; c++)
        count += *c == ',';
    net.eps = calloc(count, sizeof *net.eps);
    if (!net.eps)
        return oom(ps);

    bool ok = true;
    char *item = list;
    for (uint32_t i = 0; ok && i < count; i++) {
        char *comma = strchr(item, ',');
        if (comma)
            *comma = '\0';
        char *tok[4];
        uint32_t nt = tokenize(item, tok, 3);
        if (nt == 0) {
            ok = fail(ps, "empty endpoint in net %s", name);
        } else if (nt == 3 && i == count - 1 && strcmp(tok[1], "length") == 0) {
            int64_t len;
            if (!clack_parse_length(tok[2], clack_form_pitch(ps->chip->form), &len) || len < 0)
                ok = fail(ps, "bad length '%s'", tok[2]);
            net.has_length = true;
            net.length = len;
            ps->geometry_seen = true;
        } else if (nt != 1) {
            ok = fail(ps, "expected part.pin or a pin name in net %s, not '%s %s'", name, tok[0],
                      tok[1]);
        }
        if (ok) {
            ok = parse_endpoint(ps, tok[0], &net.eps[net.n_eps]);
            net.n_eps++;
        }
        for (uint32_t j = 0; ok && j + 1 < net.n_eps; j++) {
            const ClackEndpoint *a = &net.eps[j], *b = &net.eps[net.n_eps - 1];
            if (!a->part == !b->part && (!a->part || strcmp(a->part, b->part) == 0) &&
                strcmp(a->pin, b->pin) == 0)
                ok = fail(ps, "net %s lists %s%s%s twice", name, b->part ? b->part : "",
                          b->part ? "." : "", b->pin);
        }
        item = comma ? comma + 1 : item + strlen(item);
    }
    if (ok) {
        net.name = clack_strdup(name);
        ClackNet *p = net.name ? clack_chip_add_net(ps->chip) : NULL;
        if (p) {
            *p = net;
            return true;
        }
        ok = oom(ps);
    }
    free(net.name);
    for (uint32_t i = 0; i < net.n_eps; i++) {
        free(net.eps[i].part);
        free(net.eps[i].pin);
    }
    free(net.eps);
    return false;
}

static bool finish_chip(Parser *ps)
{
    if (ps->n_chips == ps->cap_chips) {
        uint32_t nc = ps->cap_chips ? ps->cap_chips * 2 : 4;
        ClackChip **p = realloc(ps->chips, nc * sizeof *p);
        if (!p)
            return oom(ps);
        ps->chips = p;
        ps->cap_chips = nc;
    }
    for (uint32_t i = 0; i < ps->n_chips; i++)
        if (strcmp(ps->chips[i]->name, ps->chip->name) == 0)
            return fail(ps, "chip %s is defined twice", ps->chip->name);
    ps->chips[ps->n_chips++] = ps->chip;
    ps->chip = NULL;
    return true;
}

static bool parse_line(Parser *ps, char *line)
{
    /* The version header is a comment, so old readers would skip it; we
     * check it so a newer file isn't misread. */
    static const char header[] = "# clackworks chip v";
    char *h = trim(line);
    if (strncmp(h, header, sizeof header - 1) == 0) {
        uint64_t v;
        if (!clack_parse_uint(trim(h + sizeof header - 1), 1000000, &v))
            return fail(ps, "bad version header");
        if (v != CLACK_CHIPFILE_VERSION)
            return fail(ps, "this is a version %llu chip file; this game reads version %d",
                        (unsigned long long)v, CLACK_CHIPFILE_VERSION);
        return true;
    }
    char *hash = strchr(line, '#');
    if (hash)
        *hash = '\0';
    char *text = trim(line);
    if (!*text)
        return true;

    if (strncmp(text, "net", 3) == 0 && (text[3] == ' ' || text[3] == '\t')) {
        if (!ps->chip)
            return fail(ps, "'net' outside a chip");
        return parse_net(ps, text + 4);
    }

    char *tok[256];
    uint32_t n = tokenize(text, tok, 255);
    if (n > 255)
        return fail(ps, "line too long (too many words)");
    const char *kw = tok[0];

    if (!ps->chip) {
        if (strcmp(kw, "chip") != 0)
            return fail(ps, "expected 'chip NAME', not '%s'", kw);
        if (n != 2)
            return fail(ps, "expected: chip NAME");
        if (!check_name(ps, "chip name", tok[1]))
            return false;
        ps->chip = clack_chip_new(tok[1]);
        ps->geometry_seen = false;
        return ps->chip ? true : oom(ps);
    }
    if (strcmp(kw, "end") == 0)
        return n == 1 ? finish_chip(ps) : fail(ps, "unexpected words after 'end'");
    if (strcmp(kw, "pin") == 0)
        return parse_pin(ps, tok, n);
    if (strcmp(kw, "part") == 0)
        return parse_part(ps, tok, n);
    if (strcmp(kw, "wire") == 0)
        return parse_wire(ps, tok, n);
    if (strcmp(kw, "form") == 0) {
        if (n != 2)
            return fail(ps, "expected: form panel|chassis|board|die");
        if (ps->geometry_seen)
            return fail(ps, "'form' must come before any position or length (it sets the grid)");
        for (int f = CLACK_FORM_PANEL; f <= CLACK_FORM_DIE; f++)
            if (strcmp(tok[1], clack_form_name((ClackForm)f)) == 0) {
                ps->chip->form = (ClackForm)f;
                return true;
            }
        return fail(ps, "form must be panel, chassis, board or die, not '%s'", tok[1]);
    }
    if (strcmp(kw, "integrated") == 0) {
        if (n != 2 || (strcmp(tok[1], "yes") != 0 && strcmp(tok[1], "no") != 0))
            return fail(ps, "expected: integrated yes|no");
        ps->chip->integrated = strcmp(tok[1], "yes") == 0;
        return true;
    }
    if (strcmp(kw, "chip") == 0)
        return fail(ps, "chip %s is missing its 'end'", ps->chip->name);
    return fail(ps, "unknown keyword '%s' (pin, part, wire, net, form, integrated, end)", kw);
}

bool clack_chipfile_parse(const char *text, ClackChip ***chips, uint32_t *n_chips,
                          ClackParseError *err)
{
    Parser ps = {0};
    ps.err = err;
    err->line = 0;
    err->message[0] = '\0';
    *chips = NULL;
    *n_chips = 0;

    const char *p = text;
    char *buf = NULL;
    size_t buf_cap = 0;
    while (*p && !ps.failed) {
        ps.line++;
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len > 0 && p[len - 1] == '\r')
            len--;
        if (len + 1 > buf_cap) {
            size_t nc = len + 1 < 256 ? 256 : len + 1;
            char *nb = realloc(buf, nc);
            if (!nb) {
                oom(&ps);
                break;
            }
            buf = nb;
            buf_cap = nc;
        }
        memcpy(buf, p, len);
        buf[len] = '\0';
        parse_line(&ps, buf);
        p = eol ? eol + 1 : p + strlen(p);
    }
    free(buf);
    if (!ps.failed && ps.chip) {
        ps.line++;
        fail(&ps, "chip %s is missing its 'end'", ps.chip->name);
    }
    if (!ps.failed && ps.n_chips == 0)
        fail(&ps, "no chip found (a chip starts with 'chip NAME')");
    if (ps.failed) {
        clack_chip_free(ps.chip);
        for (uint32_t i = 0; i < ps.n_chips; i++)
            clack_chip_free(ps.chips[i]);
        free(ps.chips);
        return false;
    }
    *chips = ps.chips;
    *n_chips = ps.n_chips;
    return true;
}

/* ------------------------------------------------------------------------ */
/* Writing                                                                   */

static void write_point(ClackStrBuf *sb, ClackPoint p, int64_t pitch)
{
    clack_format_length(sb, p.x, pitch);
    clack_sb_append_char(sb, ',');
    clack_format_length(sb, p.y, pitch);
}

char *clack_chipfile_write(const ClackChip *chip)
{
    ClackChip *c = clack_chip_clone(chip);
    if (!c)
        return NULL;
    clack_chip_sort(c);
    int64_t pitch = clack_form_pitch(c->form);
    static const char *const dirs[] = {"in", "out", "inout"};
    static const char *const sides[] = {"left", "right", "top", "bottom"};

    ClackStrBuf sb;
    clack_sb_init(&sb);
    clack_sb_printf(&sb, "# clackworks chip v%d\nchip %s\n", CLACK_CHIPFILE_VERSION, c->name);
    clack_sb_printf(&sb, "  form %s\n", clack_form_name(c->form));
    if (c->integrated)
        clack_sb_append(&sb, "  integrated yes\n");

    for (uint32_t i = 0; i < c->n_pins; i++) {
        const ClackPinDef *p = &c->pins[i];
        clack_sb_printf(&sb, "  pin %s %s width %u side %s", dirs[p->dir], p->name,
                        (unsigned)p->width, sides[p->side]);
        if (p->placed) {
            clack_sb_append(&sb, " at ");
            write_point(&sb, p->at, pitch);
        }
        clack_sb_append_char(&sb, '\n');
    }

    for (uint32_t i = 0; i < c->n_parts; i++) {
        const ClackPart *p = &c->parts[i];
        if (p->kind == CLACK_PART_CHIP)
            clack_sb_printf(&sb, "  part chip:%s %s", p->chip, p->name);
        else
            clack_sb_printf(&sb, "  part %s %s", clack_part_kind_name(p->kind), p->name);
        if (p->placed) {
            clack_sb_append(&sb, " at ");
            write_point(&sb, p->at, pitch);
        }
        if (p->rot)
            clack_sb_printf(&sb, " rot %u", (unsigned)p->rot);
        if (p->mirror)
            clack_sb_append(&sb, " mirror");
        switch (p->kind) {
        case CLACK_PART_NMOS:
        case CLACK_PART_PMOS:
            clack_sb_printf(&sb, " w %u", (unsigned)p->w);
            break;
        case CLACK_PART_RESISTOR:
        case CLACK_PART_PULLUP:
        case CLACK_PART_PULLDOWN:
            clack_sb_append(&sb, " r ");
            clack_format_resistance(&sb, p->r);
            break;
        case CLACK_PART_RELAY:
        case CLACK_PART_SWITCH:
        case CLACK_PART_BUTTON:
            clack_sb_printf(&sb, " poles %u", (unsigned)p->poles);
            break;
        case CLACK_PART_SPLIT:
            clack_sb_printf(&sb, " width %u", (unsigned)p->width);
            for (uint32_t k = 0; k < p->n_split; k++)
                clack_sb_printf(&sb, "%s%u", k ? "," : " split ", (unsigned)p->split[k]);
            break;
        case CLACK_PART_CHIP:
            if (p->tier)
                clack_sb_printf(&sb, " tier %u", (unsigned)p->tier);
            break;
        default:
            break;
        }
        clack_sb_append_char(&sb, '\n');
    }

    for (uint32_t i = 0; i < c->n_wires; i++) {
        const ClackWire *w = &c->wires[i];
        clack_sb_append(&sb, "  wire");
        if (w->width != 1)
            clack_sb_printf(&sb, " width %u :", (unsigned)w->width);
        for (uint32_t k = 0; k < w->n_pts; k++) {
            clack_sb_append_char(&sb, ' ');
            write_point(&sb, w->pts[k], pitch);
        }
        clack_sb_append_char(&sb, '\n');
    }

    for (uint32_t i = 0; i < c->n_nets; i++) {
        const ClackNet *n = &c->nets[i];
        clack_sb_printf(&sb, "  net %s =", n->name);
        for (uint32_t k = 0; k < n->n_eps; k++) {
            const ClackEndpoint *e = &n->eps[k];
            clack_sb_printf(&sb, "%s %s%s%s", k ? "," : "", e->part ? e->part : "",
                            e->part ? "." : "", e->pin);
        }
        if (n->has_length) {
            clack_sb_append(&sb, " length ");
            clack_format_length(&sb, n->length, pitch);
        }
        clack_sb_append_char(&sb, '\n');
    }
    clack_sb_append(&sb, "end\n");
    clack_chip_free(c);
    return clack_sb_take(&sb);
}
