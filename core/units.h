/*
 * Physical quantities in files and commands: lengths, resistances and times,
 * written as decimal numbers with optional unit suffixes ("12.7mm", "4.7k",
 * "10ms"). Parsing is exact: values are integers in the base unit
 * (nanometres, milliohms, picosecond ticks), and a number that doesn't come
 * out as a whole number of base units is rejected rather than rounded.
 */
#ifndef CLACK_UNITS_H
#define CLACK_UNITS_H

#include <stdbool.h>
#include <stdint.h>

#include "netlist.h"
#include "strbuf.h"

/* A non-negative decimal integer with no sign or fraction, at most max. */
bool clack_parse_uint(const char *s, uint64_t max, uint64_t *out);

/*
 * A length: with a unit (nm, um, mm, cm, m) it is absolute; without one it
 * counts steps of `pitch` nanometres (the chip's snapping pitch), and may be
 * a fraction if that gives whole nanometres. May be negative.
 */
bool clack_parse_length(const char *s, int64_t pitch, int64_t *out_nm);

/* Writes a length: as plain steps when it is a whole number of steps, else
 * with the largest unit (mm, um, nm) it is at least one of. */
void clack_format_length(ClackStrBuf *sb, int64_t nm, int64_t pitch);

/* A resistance: "low", "medium", "high" (design.md §4.1), or ohms with an
 * optional k or M suffix ("470", "4.7k", "1M"). Must be above zero. */
bool clack_parse_resistance(const char *s, ClackOhms *out);
void clack_format_resistance(ClackStrBuf *sb, ClackOhms r);

/* A time: ticks (picoseconds) without a unit, or ps, ns, us, ms, s. */
bool clack_parse_time(const char *s, uint64_t *out_ps);
void clack_format_time(ClackStrBuf *sb, uint64_t ps);

#endif
