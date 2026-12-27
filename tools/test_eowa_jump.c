#include "../runtime/hle/eow_assist_jump.h"
#include <assert.h>
#include <stdint.h>

int main(void) {
    // Normal comparison: value against the original threshold.
    assert(eowa_jump_flags(0.5f, 1.0f, 0) == 0x80000000u);
    assert(eowa_jump_flags(1.0f, 1.0f, 0) == 0x60000000u);
    assert(eowa_jump_flags(1.5f, 1.0f, 0) == 0x20000000u);

    // Double jump doubles the threshold (1.5 < 2.0). Doubling value instead
    // would incorrectly produce 3.0 > 1.0 and reject this case.
    assert(eowa_jump_flags(1.5f, 1.0f, 1) == 0x80000000u);
    assert(eowa_jump_flags(2.5f, 1.0f, 1) == 0x20000000u);

    // Infinite jump forces the equality result independent of both operands.
    assert(eowa_jump_flags(-100.0f, 0.0f, 2) == 0x60000000u);
    assert(eowa_jump_flags(100.0f, -1.0f, 2) == 0x60000000u);
    return 0;
}
