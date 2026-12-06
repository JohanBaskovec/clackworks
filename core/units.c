#include "units.h"

#include <string.h>

/*
 * Parses "[-]digits[.digits]" at the start of s. On success sets the digits
 * as an integer (mant), the number of fraction digits, the sign and where the
 * number ended (the unit suffix starts there).
 */
static bool parse_decimal(const char *s, bool allow_sign, uint64_t *mant, int *frac, bool *neg,
                          const char **end)
{
    *neg = false;
    if (allow_sign && *s == '-') {
        *neg = true;
        s++;
    }
    uint64_t m = 0;
    int digits = 0, f = -1;
    for (;; s++) {
        if (*s >= '0' && *s <= '9') {
            if (m > (UINT64_MAX - 9) / 10)
                return false;
            m = m * 10 + (uint64_t)(*s - '0');
            digits++;
            if (f >= 0)
                f++;
        } else if (*s == '.' && f < 0) {
            f = 0;
        } else {
            break;
        }
    }
    if (digits == 0 || f == 0 || f > 9)
        return false; /* "", ".", "5." and absurdly long fractions */
    *mant = m;
    *frac = f < 0 ? 0 : f;
    *end = s;
    return true;
}

/* mant / 10^frac * mult, if it is a whole number that fits. */
static bool scale_exact(uint64_t mant, int frac, uint64_t mult, uint64_t *out)
{
    uint64_t p10 = 1;
    for (int i = 0; i < frac; i++)
        p10 *= 10;
    if (mult != 0 && mant > UINT64_MAX / mult)
        return false;
    uint64_t v = mant * mult;
    if (v % p10 != 0)
        return false;
    *out = v / p10;
    return true;
}

bool clack_parse_uint(const char *s, uint64_t max, uint64_t *out)
{
    uint64_t m;
    int frac;
    bool neg;
    const char *end;
    if (!parse_decimal(s, false, &m, &frac, &neg, &end) || frac != 0 || *end || m > max)
        return false;
    *out = m;
    return true;
}

typedef struct {
    const char *suffix;
    uint64_t mult;
} Unit;

/* Looks the suffix up; returns false if it isn't one of the units. */
static bool find_unit(const Unit *units, const char *suffix, uint64_t *mult)
{
    for (const Unit *u = units; u->suffix; u++)
        if (strcmp(u->suffix, suffix) == 0) {
            *mult = u->mult;
            return true;
        }
    return false;
}

static const Unit length_units[] = {
    {"nm", 1}, {"um", 1000}, {"mm", 1000000}, {"cm", 10000000}, {"m", 1000000000}, {NULL, 0}};

bool clack_parse_length(const char *s, int64_t pitch, int64_t *out_nm)
{
    uint64_t m, mult, v;
    int frac;
    bool neg;
    const char *end;
    if (!parse_decimal(s, true, &m, &frac, &neg, &end))
        return false;
    if (*end == '\0') {
        if (pitch <= 0)
            return false;
        mult = (uint64_t)pitch;
    } else if (!find_unit(length_units, end, &mult)) {
        return false;
    }
    if (!scale_exact(m, frac, mult, &v) || v > (uint64_t)INT64_MAX)
        return false;
    *out_nm = neg ? -(int64_t)v : (int64_t)v;
    return true;
}

/* Writes v / unit with as many decimals as needed (none if exact). */
static void format_scaled(ClackStrBuf *sb, uint64_t v, uint64_t unit, const char *suffix)
{
    clack_sb_printf(sb, "%llu", (unsigned long long)(v / unit));
    uint64_t rest = v % unit;
    if (rest) {
        char digits[24];
        int n = 0;
        for (uint64_t u = unit / 10; u > 0; u /= 10) {
            digits[n++] = (char)('0' + rest / u);
            rest %= u;
        }
        while (n > 0 && digits[n - 1] == '0')
            n--;
        clack_sb_append_char(sb, '.');
        clack_sb_append_n(sb, digits, (size_t)n);
    }
    clack_sb_append(sb, suffix);
}

void clack_format_length(ClackStrBuf *sb, int64_t nm, int64_t pitch)
{
    if (pitch > 0 && nm % pitch == 0) {
        clack_sb_printf(sb, "%lld", (long long)(nm / pitch));
        return;
    }
    uint64_t v = nm < 0 ? (uint64_t)0 - (uint64_t)nm : (uint64_t)nm;
    if (nm < 0)
        clack_sb_append_char(sb, '-');
    if (v >= 1000000)
        format_scaled(sb, v, 1000000, "mm");
    else if (v >= 1000)
        format_scaled(sb, v, 1000, "um");
    else
        format_scaled(sb, v, 1, "nm");
}

static const struct {
    const char *name;
    ClackOhms value;
} named_r[] = {{"low", CLACK_R_LOW}, {"medium", CLACK_R_MEDIUM}, {"high", CLACK_R_HIGH}};

static const Unit r_units[] = {{"", 1000}, {"k", 1000000}, {"M", 1000000000}, {NULL, 0}};

bool clack_parse_resistance(const char *s, ClackOhms *out)
{
    for (size_t i = 0; i < sizeof named_r / sizeof named_r[0]; i++)
        if (strcmp(s, named_r[i].name) == 0) {
            *out = named_r[i].value;
            return true;
        }
    uint64_t m, mult, v;
    int frac;
    bool neg;
    const char *end;
    if (!parse_decimal(s, false, &m, &frac, &neg, &end) || !find_unit(r_units, end, &mult) ||
        !scale_exact(m, frac, mult, &v) || v == 0)
        return false;
    *out = v;
    return true;
}

void clack_format_resistance(ClackStrBuf *sb, ClackOhms r)
{
    for (size_t i = 0; i < sizeof named_r / sizeof named_r[0]; i++)
        if (r == named_r[i].value) {
            clack_sb_append(sb, named_r[i].name);
            return;
        }
    if (r >= 1000000000)
        format_scaled(sb, r, 1000000000, "M");
    else if (r >= 1000000)
        format_scaled(sb, r, 1000000, "k");
    else
        format_scaled(sb, r, 1000, "");
}

static const Unit time_units[] = {{"", 1},
                                  {"ps", 1},
                                  {"ns", 1000},
                                  {"us", 1000000},
                                  {"ms", 1000000000},
                                  {"s", 1000000000000},
                                  {NULL, 0}};

bool clack_parse_time(const char *s, uint64_t *out_ps)
{
    uint64_t m, mult;
    int frac;
    bool neg;
    const char *end;
    return parse_decimal(s, false, &m, &frac, &neg, &end) && find_unit(time_units, end, &mult) &&
           scale_exact(m, frac, mult, out_ps);
}

void clack_format_time(ClackStrBuf *sb, uint64_t ps)
{
    static const Unit order[] = {
        {"s", 1000000000000}, {"ms", 1000000000}, {"us", 1000000}, {"ns", 1000}, {NULL, 0}};
    for (const Unit *u = order; u->suffix; u++)
        if (ps >= u->mult && ps % u->mult == 0) {
            format_scaled(sb, ps, u->mult, u->suffix);
            return;
        }
    clack_sb_printf(sb, "%llu", (unsigned long long)ps);
}
