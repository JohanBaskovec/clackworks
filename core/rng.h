/*
 * A small seeded random number generator (SplitMix64).
 *
 * All randomness in the simulation (power-on values, later contact bounce and
 * jitter) comes from generators like this one, seeded from the project, so
 * the same seed always gives the same run (design.md §1, "Deterministic").
 */
#ifndef CLACK_RNG_H
#define CLACK_RNG_H

#include <stdint.h>

typedef struct {
    uint64_t state;
} ClackRng;

static inline void clack_rng_seed(ClackRng *r, uint64_t seed)
{
    r->state = seed;
}

static inline uint64_t clack_rng_next(ClackRng *r)
{
    uint64_t z = (r->state += 0x9E3779B97F4A7C15u);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBu;
    return z ^ (z >> 31);
}

/* A number in [0, n), n > 0. The tiny modulo bias doesn't matter here. */
static inline uint32_t clack_rng_below(ClackRng *r, uint32_t n)
{
    return (uint32_t)(clack_rng_next(r) % n);
}

#endif
