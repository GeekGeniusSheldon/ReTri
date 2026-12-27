#include "../runtime/hle/eow_assist_jump.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>

int main(void) {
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
    return 0;
}
