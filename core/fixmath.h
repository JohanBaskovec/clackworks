/*
 * Integer arithmetic helpers. The simulation never uses floating point, so
 * every platform and compiler gives bit-identical results (design.md §1).
 */
#ifndef CLACK_FIXMATH_H
#define CLACK_FIXMATH_H

#include <stdint.h>

/*
 * floor(a * b / d) with a 128-bit intermediate product, saturating at
 * UINT64_MAX. Portable C17: no compiler-specific 128-bit type.
 */
static inline uint64_t clack_mul_div(uint64_t a, uint64_t b, uint32_t d)
{
    /* The product as four 32-bit limbs, most significant first. */
    uint64_t a_lo = (uint32_t)a, a_hi = a >> 32;
    uint64_t b_lo = (uint32_t)b, b_hi = b >> 32;
    uint64_t p0 = a_lo * b_lo, p1 = a_lo * b_hi, p2 = a_hi * b_lo, p3 = a_hi * b_hi;
    uint64_t mid = (p0 >> 32) + (uint32_t)p1 + (uint32_t)p2;
    uint64_t hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);
    uint32_t limb[4] = {(uint32_t)(hi >> 32), (uint32_t)hi, (uint32_t)mid, (uint32_t)p0};

    /* Schoolbook division by a 32-bit divisor, one limb at a time. */
    uint32_t q[4];
    uint64_t rem = 0;
    for (int i = 0; i < 4; i++) {
        uint64_t cur = (rem << 32) | limb[i];
        q[i] = (uint32_t)(cur / d);
        rem = cur % d;
    }
    if (q[0] || q[1])
        return UINT64_MAX;
    return ((uint64_t)q[2] << 32) | q[3];
}

/* a * milli / 1000, for applying a ratio given in thousandths. */
static inline uint64_t clack_scale_milli(uint64_t a, uint32_t milli)
{
    return clack_mul_div(a, milli, 1000);
}

/* a + b, saturating at UINT64_MAX. */
static inline uint64_t clack_add_sat(uint64_t a, uint64_t b)
{
    return a > UINT64_MAX - b ? UINT64_MAX : a + b;
}

#endif
