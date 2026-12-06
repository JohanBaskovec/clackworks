/*
 * .chip files (design.md §10.1): reading and canonical writing.
 *
 * The format is line-based text, made to be written by hand (or by an agent)
 * as much as by the editor:
 *
 *   # clackworks chip v1
 *   chip RELAY_AND
 *     form panel
 *     pin in  A width 1 side left at 0,2
 *     part RELAY ka at 4,2 poles 1
 *     wire 0,2 4,2
 *     net out = kb.NO1, Y
 *   end
 *
 * Coordinates without a unit count steps of the chip's snapping pitch (set
 * by `form`); with a unit (12.7mm, 3.5um) they are absolute. Parts and pins
 * may leave out `at`: they are then connected by abstract nets only.
 *
 * The writer always produces the canonical form: fixed keyword order, parts
 * and nets sorted by name, comments dropped. Reading a canonical file and
 * writing it again gives the same bytes.
 */
#ifndef CLACK_CHIPFILE_H
#define CLACK_CHIPFILE_H

#include <stdint.h>

#include "model.h"

#define CLACK_CHIPFILE_VERSION 1

typedef struct {
    uint32_t line; /* 1-based; 0 if not about a particular line */
    char message[256];
} ClackParseError;

/*
 * Parses text holding one or more chips. On success returns true and an
 * array of new chips (the caller frees each chip and the array). On failure
 * returns false, sets err and returns nothing.
 *
 * Only syntax and local consistency are checked here (duplicate names,
 * parameters that don't belong to a part kind, malformed values); whether
 * referenced chips and pins exist is checked by elaboration, since chips can
 * refer to chips defined later or elsewhere.
 */
bool clack_chipfile_parse(const char *text, ClackChip ***chips, uint32_t *n_chips,
                          ClackParseError *err);

/* The canonical text of a chip, with the version header. The caller frees
 * it. NULL when out of memory. */
char *clack_chipfile_write(const ClackChip *chip);

#endif
