// EOW-Assist jump comparison semantics, recovered from the v1.1.0 subsdk2 helper.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static inline uint32_t eowa_fcmp_flags(float a, float b) {
    if (a != a || b != b) return 0x30000000u;  // unordered
    return a == b ? 0x60000000u : a < b ? 0x80000000u : 0x20000000u;
}


typedef uint64_t (*EowaJumpRead64)(uint64_t address, void *context);
typedef bool (*EowaJumpAddressValid)(uint64_t address, size_t size, void *context);

// Atmosphere [月跳] pointer chain:
// *(main+0x34a4668) -> +30 -> +48 -> +228 -> +b0 -> +50 -> +40 -> +114.
// Return the final 32-bit write address, or zero if any link is null/invalid.
static inline uint64_t eowa_moon_jump_resolve(uint64_t root, EowaJumpRead64 read64,
                                               EowaJumpAddressValid valid, void *context) {
    static const uint16_t offsets[] = {0x30, 0x48, 0x228, 0xb0, 0x50, 0x40};
    if (!read64 || !valid || !valid(root, 8, context)) return 0;
    uint64_t p = read64(root, context);
    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
        if (!p || p > UINT64_MAX - offsets[i]) return 0;
        uint64_t address = p + offsets[i];
        if (!valid(address, 8, context)) return 0;
        p = read64(address, context);
    }
    if (!p || p > UINT64_MAX - 0x114) return 0;
    uint64_t target = p + 0x114;
    return valid(target, 4, context) ? target : 0;
}

#define EOWA_MOON_JUMP_VALUE 0x41095551u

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
