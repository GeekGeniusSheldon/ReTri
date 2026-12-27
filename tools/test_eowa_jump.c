#include "../runtime/hle/eow_assist_jump.h"
#include "../runtime/input_bind.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>


typedef struct { uint64_t address[7], value[7]; size_t count; } MoonMap;
static uint64_t moon_read64(uint64_t address, void *context) {
    MoonMap *m = context;
    for (size_t i = 0; i < m->count; i++) if (m->address[i] == address) return m->value[i];
    return 0;
}
static bool moon_valid(uint64_t address, size_t size, void *context) {
    (void)context;
    return address >= 0x1000 && address <= 0xffff && size <= 0x10000 - address;
}
static void test_moon_jump_chain(void) {
    MoonMap m = {
        .address = {0x1000, 0x2030, 0x3048, 0x4228, 0x50b0, 0x6050, 0x7040},
        .value   = {0x2000, 0x3000, 0x4000, 0x5000, 0x6000, 0x7000, 0x8000},
        .count = 7
    };
    assert(eowa_moon_jump_resolve(0x1000, moon_read64, moon_valid, &m) == 0x8114);
    m.value[3] = 0;  // null at the +0x228 link: no write target
    assert(eowa_moon_jump_resolve(0x1000, moon_read64, moon_valid, &m) == 0);
}

int main(void) {
    // Atmosphere 80000002 tests newly pressed Switch B (bit 1); ReTri's BIND_B uses that bit.
    assert(BIND_B == 1);
    assert((1u << BIND_B) == 0x2u);
    assert(EOWA_MOON_JUMP_VALUE == 0x41095551u);

    // Normal: compare s0 with s1.
    assert(eowa_jump_flags(0.25f, 0.5f, 0) == 0x80000000u);
    assert(eowa_jump_flags(0.5f, 0.5f, 0) == 0x60000000u);
    assert(eowa_jump_flags(0.75f, 0.5f, 0) == 0x20000000u);
    assert(eowa_jump_take_lt(0.25f, 0.5f, 0) == 1);
    assert(eowa_jump_take_lt(0.75f, 0.5f, 0) == 0);

    // Double: the original subsdk2 executes fadd s31, s0, s0 before FCMP.
    assert(eowa_jump_flags(0.25f, 0.5f, 1) == 0x60000000u);
    assert(eowa_jump_flags(0.1f, 0.5f, 1) == 0x80000000u);
    assert(eowa_jump_flags(0.4f, 0.5f, 1) == 0x20000000u);
    assert(eowa_jump_take_lt(0.25f, 0.5f, 1) == 0);
    assert(eowa_jump_take_lt(0.1f, 0.5f, 1) == 1);

    // Infinite: the original helper moves s1 into s31, so B.LT is never taken.
    assert(eowa_jump_flags(-100.0f, 0.0f, 2) == 0x60000000u);
    assert(eowa_jump_flags(100.0f, -1.0f, 2) == 0x60000000u);
    // If both bits are set, the original helper gives infinite mode priority.
    assert(eowa_jump_flags(-100.0f, 0.0f, 3) == 0x60000000u);
    assert(eowa_jump_take_lt(-100.0f, 0.0f, 2) == 0);
    assert(eowa_jump_take_lt(100.0f, -1.0f, 2) == 0);

    // FCMP unordered is NZCV=0011; ARM B.LT tests N != V, so it is taken.
    assert(eowa_jump_flags(NAN, 0.5f, 0) == 0x30000000u);
    assert(eowa_jump_take_lt(NAN, 0.5f, 0) == 1);
    test_moon_jump_chain();
    return 0;
}
