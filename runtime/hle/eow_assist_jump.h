// EOW-Assist jump comparison semantics, derived from the v1.1.0 settings table.
#pragma once
#include <stdint.h>

static inline uint32_t eowa_fcmp_flags(float a, float b) {
    if (a != a || b != b) return 0x30000000u;  // unordered
    return a == b ? 0x60000000u : a < b ? 0x80000000u : 0x20000000u;
}

// The mod's documented option is a doubled comparison threshold, not a doubled
// measured value. Infinite jump makes the comparison equal unconditionally.
static inline uint32_t eowa_jump_flags(float value, float threshold, uint32_t mode) {
    if (mode == 2) return 0x60000000u;
    if (mode == 1) threshold *= 2.0f;
    return eowa_fcmp_flags(value, threshold);
}
