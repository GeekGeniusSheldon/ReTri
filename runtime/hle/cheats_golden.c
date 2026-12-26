// 「金手指」 (Golden) tab (runtime/ui/golden.mm): Echoes of Wisdom 1.1.0 cheats, after the EOW-Assist mod's menu.
// The sites these run at are in runtime/gen/patches.cpp (GOLDEN_*, runtime/game_addresses/eow_v1_1_0.h); every
// helper reads the setting as it runs, so an option can be changed while a save is loaded, and nothing is kept.
// A setting at its default value (0) gives the game's own result.
#include <stdint.h>

#include "../settings.h"

// Rupees gained (golden_rupee: 0..4 = x1..x5). A negative or large amount is a plain sum, not a pickup: left alone.
uint32_t rt_golden_rupee(uint32_t add) {
    int m = g_settings.golden_rupee;
    if (m <= 0 || (int32_t)add < 0 || add >= 0x4000u) return add;
    return add * (uint32_t)(m + 1);
}

// Items gained: the extra copies of the pickup's count (the site adds them to the count it worked out).
uint32_t rt_golden_item_extra(uint32_t count) {
    int m = g_settings.golden_item;
    if (m <= 0 || (int32_t)count < 0) return 0;
    return count * (uint32_t)m;
}

// Move speed multiplier (golden_move: 0 1x, 1 1.3x, 2 2x).
float rt_golden_move_speed(void) {
    return g_settings.golden_move == 2 ? 2.0f : g_settings.golden_move == 1 ? 1.3f : 1.0f;
}

// Swim speed: the movement multiplier the swim code works out (x1.5).
float rt_golden_swim(float v) {
    return g_settings.golden_swim ? v * 1.5f : v;
}

// Sword beam: 1 skips the "health is full" test (the compare passes whatever the health is).
int rt_golden_sword_beam(void) {
    return g_settings.golden_sword_beam != 0;
}

// Bed rest: how much health a rest gives back (golden_bed: 0 1x, 1 2x, 2 4x).
uint32_t rt_golden_heal(uint32_t add) {
    int m = g_settings.golden_bed;
    return add * (m == 2 ? 4u : m == 1 ? 2u : 1u);
}

// Damage taken (golden_guard: 0 off, 1 half, 2 no hearts lost, 3 no damage and no knockback): what is subtracted.
uint32_t rt_golden_damage(uint32_t dmg) {
    int m = g_settings.golden_guard;
    if ((int32_t)dmg < 0 || m <= 0) return dmg;
    if (m == 1) return (dmg + 1u) >> 1;
    return 0;
}

// ---- Copy cost (golden_echo_cost: 0 off, 1 -1, 2 half, 3 none): the cost transform the mod's stub applies ----
uint32_t rt_golden_echo_cost(uint32_t v) {
    int m = g_settings.golden_echo_cost;
    if (m == 1) return (v >> 1) == 0 ? v : v - 1;  // (v < 2: unchanged)
    if (m == 2) return (v + 1u) >> 1;
    if (m >= 3) return 0;
    return v;
}

// ---- Copy limit (golden_echo_limit: 0 off, 1..3: +1..+3): the echoes the game registered (its list of 9 slots) ----
struct golden_echo_ent { uint64_t a, b, c; };
static struct golden_echo_ent g_echo_list[9];
static int g_echo_count;
void rt_golden_echo_reset(void) { g_echo_count = 0; }
void rt_golden_echo_add(uint64_t obj) {
    if (g_echo_count >= 9) return;
    struct golden_echo_ent *e = &g_echo_list[g_echo_count++];
    e->a = *(const uint64_t *)(uintptr_t)(obj + 0x20);
    e->b = *(const uint64_t *)(uintptr_t)(obj + 0x28);
    e->c = obj;
}
void rt_golden_echo_remove(uint64_t obj) {
    for (int i = 0; i < g_echo_count; i++)
        if (g_echo_list[i].c == obj) g_echo_list[i].a = g_echo_list[i].b = 0;  // (the mod zeroes the slot)
}
uint32_t rt_golden_echo_limit(uint64_t x26, uint64_t x19, uint32_t n) {
    int add = g_settings.golden_echo_limit;
    if (add <= 0) return n;
    for (int i = 0; i < g_echo_count; i++)
        if (g_echo_list[i].a == x26 && g_echo_list[i].b == x19) return n + (uint32_t)add;
    return n;
}

// ---- Sync grab reach (golden_bind): the grab distance written as {2.0, 3.0} and read back ----
void rt_golden_bind_store(uint64_t obj, uint64_t off, uint64_t val) {
    if (g_settings.golden_bind) {
        *(uint32_t *)(uintptr_t)(obj + off) = (uint32_t)val;
        *(uint32_t *)(uintptr_t)(obj + 0x1018) = 0;
    } else {
        *(uint64_t *)(uintptr_t)(obj + off) = val;
    }
}
float rt_golden_bind_load(uint64_t obj) {
    float v = *(const float *)(uintptr_t)(obj + 0x1018);
    return g_settings.golden_bind ? 0.0f : v;
}

// ---- Underwater oxygen (golden_oxygen: 0 off, 1 half, 2 none): returns the new total after one use ----
float rt_golden_oxygen(float use, float total) {
    int m = g_settings.golden_oxygen;
    if (m == 2) return total;
    if (m == 1) return total - use * 0.5f;
    return total - use;
}

// ---- Swordfighter energy (golden_sword_energy: 0 off, 1 half, 2 none): s1 - s8 * s0 ----
float rt_golden_sword_energy(float use, float rate, float now) {
    int m = g_settings.golden_sword_energy;
    if (m == 2) return now;
    if (m == 1) use *= 0.5f;
    return now - rate * use;
}

// ---- Swordfighter attack (golden_sword_attack: 0 1x, 1 1.5x, 2 2x): the 6.4 base the game loads ----
float rt_golden_sword_attack(void) {
    int m = g_settings.golden_sword_attack;
    if (m == 1) return 6.4f * 1.5f;
    if (m == 2) return 6.4f * 2.0f;
    return 6.4f;
}

// ---- Swordfighter charge (golden_sword_charge: 0 normal, 1 half time, 2 instant): the fcmp of charge vs needed ----
uint64_t rt_golden_fcmp(float a, float b) {
    uint64_t v = (a != a || b != b) ? 3 : (a == b ? 6 : (a < b ? 8 : 2));
    return v << 28;
}
uint64_t rt_golden_sword_charge(float charge, float need) {
    int m = g_settings.golden_sword_charge;
    float a = charge;
    if (m == 1) a = charge + charge;
    else if (m == 2) a = need;
    return rt_golden_fcmp(a, need);
}

// ---- Ice (golden_ice): the surface test cmp w8, #0x11 passes as "not ice" ----
int rt_golden_ice(void) { return g_settings.golden_ice != 0; }

// ---- Timed challenges (golden_timer): the pair {start, limit} the game loads ----
uint64_t rt_golden_timer(uint64_t a, uint64_t b) {
    int m = g_settings.golden_timer;
    if (m <= 0) return b;
    uint64_t v = b - (uint64_t)(m << 5);
    if ((int64_t)(v - a) < 0) v = a;
    return v;
}

// ---- Horse sprint cooldown (golden_horse) ----
static int g_horse_flag;
int rt_golden_horse(void) { return g_settings.golden_horse != 0; }
void rt_golden_horse_flag(int v) { g_horse_flag = v; }
int rt_golden_horse_peek(void) { return g_horse_flag; }
int rt_golden_horse_take(void) { int v = g_horse_flag; g_horse_flag = 0; return v; }

// ---- Damage guard: the last mode (3) also takes the hit without the knockback path ----
int rt_golden_guard(void) { return g_settings.golden_guard; }