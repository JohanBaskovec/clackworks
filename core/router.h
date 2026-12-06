/*
 * Auto-routing (design.md §4.3): finding a wire path between two points of
 * a chip, on its snapping grid.
 *
 * The router runs A* over grid cells, with a cost for every bend so routes
 * come out with few corners. It keeps clear of part bodies and other pins.
 * It may cross existing wires at right angles (crossings don't connect),
 * but never runs along one, turns on one, or touches the end of one, since
 * those would join the new wire to it.
 */
#ifndef CLACK_ROUTER_H
#define CLACK_ROUTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "model.h"

/*
 * Where an endpoint ("part.pin", or a chip pin name, as in nets) is, and
 * its width. False if it doesn't exist or isn't placed.
 */
bool clack_endpoint_position(const ClackDesign *d, const ClackChip *c, const char *endpoint,
                             ClackPoint *pos, uint32_t *width);

/*
 * Routes from a to b (both on the chip's grid). On success returns true and
 * a malloc'd polyline (a, the corners, b). On failure returns false and
 * writes a reason into `why`.
 */
bool clack_route(const ClackDesign *d, const ClackChip *c, ClackPoint a, ClackPoint b,
                 ClackPoint **pts, uint32_t *n_pts, char *why, size_t why_size);

#endif
