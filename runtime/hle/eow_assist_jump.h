// EOW-Assist jump comparison semantics, recovered from the v1.1.0 subsdk2 helper.
#pragma once
#include <stdint.h>

static inline uint32_t eowa_fcmp_flags(float a, float b) {
    if (a != a || b != b) return 0x30000000u;  // unordered
    return a == b ? 0x60000000u : a < b ? 0x80000000u : 0x20000000u;
}

// The original helper selects s1 for infinite jump, s0+s0 for double jump,
// or s0 for normal jump, then executes FCMP against s1.
static inline float eowa_jump_value(float value, float threshold, uint32_t mode) {
    if (mode & 2u) return threshold;
    if (mode & 1u) return value + value;
    return value;
}

static inline uint32_t eowa_jump_flags(float value, float threshold, uint32_t mode) {
    return eowa_fcmp_flags(eowa_jump_value(value, threshold, mode), threshold);
}

// The original code executes B.LT after FCMP. Evaluate its ARM condition
// (N != V) from the packed NZCV flags; this also preserves FCMP's unordered case.
static inline int eowa_jump_take_lt(float value, float threshold, uint32_t mode) {
    uint32_t flags = eowa_jump_flags(value, threshold, mode);
    return ((flags >> 31) & 1u) != ((flags >> 28) & 1u);
}
