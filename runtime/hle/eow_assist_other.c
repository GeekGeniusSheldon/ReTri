// EOW-Assist (the Switch "大气层" exefs mod for Echoes of Wisdom 1.1.0, subsdk2) ported to ReTri.
//
// The mod patches 62 instructions of main (table at subsdk2+0x60430: {main offset, original word, new word}, the
// new word a branch into its own code) and keeps its settings/state in the last 0x400 bytes of main's image
// (main+0x34d2c00): a u32 settings word at +0xc00, a second settings byte at +0xc0e and some state.
// Here the same 62 sites are ReTri code patches (runtime/gen/patches.cpp eowa_site): the generated code calls
// rt_eowa_site(c, n) for the hook's work, then executes the original instruction or dispatches to a recovered continuation.
//
// Settings: the EowAssist options in g_settings (Cheats page: runtime/ui/cheats.mm; larecomp.ini eowa_<name>), built
// into the mod's settings word / byte (ea_sync) whenever a site runs. Nothing is on by default.
#include "../cpu.h"
#include "../rt.h"
#include "../game_addresses.h"
#include "../settings.h"
#include "../input_bind.h"
#include "eow_assist_jump.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint64_t input_buttons_now(void);

static uint64_t eowa_moon_read64(uint64_t address, void *context) {
    (void)context;
    return LD64(address);
}
static bool eowa_moon_address_valid(uint64_t address, size_t size, void *context) {
    (void)context;
    if (size == 8 && (address & 7u)) return false;
    if (size == 4 && (address & 3u)) return false;
    if (address < MAIN_BASE || size > UINT64_MAX - address) return false;
    bool in_main = g_modules[0].size && address >= MAIN_BASE &&
                   address + size <= MAIN_BASE + g_modules[0].size;
    bool in_heap = address >= HEAP_BASE && address + size <= HEAP_BASE + HEAP_MAX;
    return in_main || in_heap;
}
static void eowa_moon_jump_apply(void) {
    // Atmosphere 80000002 is Switch B (bit 1). ReTri uses the same logical
    // button bit, so this follows the player's remapped B binding on PC.
    if (!g_settings.eowa.moon_jump || !(input_buttons_now() & (1ull << BIND_B))) return;
    uint64_t target = eowa_moon_jump_resolve(OTHER(EOWA_MOON_JUMP_ROOT),
                                              eowa_moon_read64, eowa_moon_address_valid, NULL);
    if (target) ST32(target, EOWA_MOON_JUMP_VALUE);
}

// ---- the mod's scratch block (offsets are the mod's own, relative to +0xc00)
static uint8_t ea[0x200] __attribute__((aligned(16)));  // (settings word / byte from g_settings.eowa; the rest: the mod's own state)
#define EA_W (*(uint32_t *)(void *)ea)         // settings word (mod +0xc00)
#define EA_B (ea[0x0e])                        // settings byte (mod +0xc0e)

// The options, into the mod's bit layout (the same bits its settings word holds)
static void ea_sync(void) {
    const EowAssist *s = &g_settings.eowa;
    uint32_t w = 0;
    w |= (uint32_t)(s->coin_use & 3);
    w |= (uint32_t)(s->damage_guard & 3) << 2;
    w |= (uint32_t)(s->move_speed & 3) << 4;
    w |= (uint32_t)(s->swim_speed & 1) << 8;
    w |= (uint32_t)(s->charge & 3) << 10;
    w |= (uint32_t)(s->energy_cost & 3) << 12;
    w |= (uint32_t)(s->summon & 3) << 14;
    w |= (uint32_t)(s->jump & 3) << 16;
    w |= (uint32_t)(s->bed_heal & 3) << 18;
    w |= (uint32_t)(s->ride_cooldown & 3) << 20;
    w |= (uint32_t)(s->rupee_mult & 7) << 22;
    w |= (uint32_t)(s->item_mult & 7) << 25;
    w |= (uint32_t)(s->grab_dist & 3) << 28;
    uint8_t b = 0;
    b |= (uint8_t)((s->underwater & 1) << 0);
    b |= (uint8_t)((s->accessory_slots & 1) << 1);
    b |= (uint8_t)((s->timer_pause & 1) << 2);
    b |= (uint8_t)((s->full_hp_beam & 1) << 4);
    b |= (uint8_t)((s->sword_bow & 1) << 5);
    b |= (uint8_t)((s->mechanism & 1) << 6);
    b |= (uint8_t)((s->ice_no_slip & 1) << 7);
    static bool env_init, has_w, has_b;  // (tests: EOWA_SET_W / EOWA_SET_B override the options)
    static uint32_t env_w;
    static uint8_t env_b;
    if (!env_init) {
        env_init = true;
        const char *e = getenv("EOWA_SET_W");
        if (e) has_w = true, env_w = (uint32_t)strtoul(e, NULL, 0);
        e = getenv("EOWA_SET_B");
        if (e) has_b = true, env_b = (uint8_t)strtoul(e, NULL, 0);
    }
    if (has_w) w = env_w;
    if (has_b) b = env_b;
    EA_W = w, EA_B = b;
}

// ---- helpers
static inline float vf(Cpu *c, int i) {
    float f;
    memcpy(&f, &c->v[i], 4);
    return f;
}
static inline void svf(Cpu *c, int i, float f) {
    c->v[i] = 0;
    memcpy(&c->v[i], &f, 4);
}

// One-shot diagnostics for the six hooks under investigation. Set
// EOWA_TRACE_SITES=1 before launch; no logging or overhead beyond a branch otherwise.
static void eowa_trace_site(Cpu *c, int n) {
    if (n != 11 && n != 12 && (n < 42 || n > 45)) return;
    const char *trace = getenv("EOWA_TRACE_SITES");
    if (!trace || !*trace || !strcmp(trace, "0")) return;
    // Log once for each jump/oxygen setting combination, so toggling options
    // after the game starts produces a second diagnostic line.
    static uint8_t seen[62];
    uint32_t key = ((EA_W >> 16) & 3u) | ((uint32_t)(EA_B & 1u) << 2);
    uint8_t bit = (uint8_t)(1u << key);
    if (__atomic_fetch_or(&seen[n], bit, __ATOMIC_RELAXED) & bit) return;
    fprintf(stderr,
            "[EOWA-SITE] site=%d jump=%u underwater=%u s0=%.9g s1=%.9g x19=%llx x20=%llx x8=%llx x9=%llx\n",
            n, (EA_W >> 16) & 3u, EA_B & 1u, (double)vf(c, 0), (double)vf(c, 1),
            (unsigned long long)c->x[19], (unsigned long long)c->x[20],
            (unsigned long long)c->x[8], (unsigned long long)c->x[9]);
}

static inline uint32_t coin_use(uint32_t v) {
    uint32_t m = EA_W & 3;
    if (m == 0) return v;
    if (m & 2) return (m & 1) ? 0 : (v + 1) >> 1;
    return (v >> 1) ? v - 1 : v;
}
static inline uint32_t rupee_mult(uint32_t v) {
    // Match the original subsdk2 helper: negative values pass through unchanged.
    if ((int32_t)v < 0) return v;
    uint32_t n = (EA_W >> 22) & 7;
    if (!n) return v;
    // The original caps large positive deltas before applying the multiplier.
    if (v >= 0x4000) v = 9999;
    return v * (n + 1);
}
// the mod's state block addresses
static inline uint64_t st64(int off) { uint64_t v; memcpy(&v, ea + off, 8); return v; }
static inline void st64_set(int off, uint64_t v) { memcpy(ea + off, &v, 8); }
static inline uint32_t st32(int off) { uint32_t v; memcpy(&v, ea + off, 4); return v; }
static inline void st32_set(int off, uint32_t v) { memcpy(ea + off, &v, 4); }

// main+0x3353050: a vtable the mod compares against (the "mechanism"/device class)
#define EA_VT0 (OTHER(EOWA_VT0))

// ---- the sites. Returns 0: the generated code runs the site's own instruction next (the hook already did what
// it wanted); positive values select a recovered continuation in runtime/gen/patches.cpp.
int rt_eowa_site(Cpu *c, int n) {
    ea_sync();
    eowa_trace_site(c, n);
    switch (n) {
    // ---- 机关耐久 (c0e bit6) ----
    case 0:  // cbz w8, #0x1653134
        if ((uint32_t)c->x[8] == 0) return 1;
        return (EA_B & 0x40) ? 1 : 0;
    case 1: {  // ldr w8, [x8, #0x604]
        if (EA_B & 0x40) {
            if (LD64(c->x[8]) == EA_VT0) {
                uint8_t t = LD8(c->x[8] + 0x588);
                if (t == 2 || t == 3 || t == 4) ea[0x18d] = 1;
            }
        }
        c->x[8] = LD32(c->x[8] + 0x604);
        return 0;
    }
    case 2:  // strb w22, [x8, #0x58a]
        ST8(c->x[8] + 0x58a, (uint32_t)c->x[22]);
        if ((EA_B & 0x40) && LD64(c->x[8]) == EA_VT0) ea[0x18d] = 1;
        return 0;
    case 3:  // strb w8, [x19, #0x4ba]
        if (!(EA_B & 0x40) || !ea[0x18d]) ST8(c->x[19] + 0x4ba, (uint32_t)c->x[8]);
        return 0;
    case 4: {  // fadd s0, s0, s1
        bool skip = false;
        if (EA_B & 0x40) {
            uint8_t f = ea[0x18d];
            ea[0x18d] = 0;
            if (f && LD8(c->x[19] + 8) == 1) skip = true;
        }
        if (!skip) svf(c, 0, vf(c, 0) + vf(c, 1));
        return 0;
    }
    case 5:  // fmsub s0, s0, s1, s2 (x23)
    case 6:  // (x8)
    case 7: {  // (x20)
        uint64_t o = n == 5 ? c->x[23] : n == 6 ? c->x[8] : c->x[20];
        if ((EA_B & 0x40) && LD64(o) == EA_VT0) svf(c, 0, vf(c, 2));
        else svf(c, 0, vf(c, 2) - vf(c, 0) * vf(c, 1));
        return 0;
    }
    // ---- state bookkeeping ----
    case 8: {  // ldp w9, w8, [x0]; w24 = [x26 + 0x1c] | w9; state 0xd88 = w24
        uint32_t w9 = LD32(c->x[0]), w8 = LD32(c->x[0] + 4);
        c->x[9] = w9, c->x[8] = w8;
        uint32_t w24 = LD32(c->x[26] + 0x1c) | w9;
        c->x[24] = w24;
        st32_set(0x188, w24);
        return 0;
    }
    case 9: {  // tst w20, w10 (state 0xd88 -> 0xd8c)
        uint32_t v = st32(0x188);
        st32_set(0x188, 0);
        ea[0x18c] = (uint32_t)(((uint32_t)c->x[20] & v) != 0);
        logic32(c, (uint32_t)c->x[20] & (uint32_t)c->x[10]);
        return 0;
    }
    case 10:  // ldr x0, [x19, #0x16c0] (the mod's own epilogue hook: plain load here)
        c->x[0] = LD64(c->x[19] + 0x16c0);
        return 0;
    // ---- 水下氧气 (c0e bit0) ----
    case 11:  // str x9, [x19, x8]
        if (EA_B & 1) {
            ST32(c->x[19] + c->x[8], (uint32_t)c->x[9]);
            ST32(c->x[19] + 0x1018, 0);
        } else {
            ST64(c->x[19] + c->x[8], c->x[9]);
        }
        return 0;
    case 12:  // ldr s0, [x20, #0x1018]
        svf(c, 0, (EA_B & 1) ? 0.0f : *(const float *)(uintptr_t)(c->x[20] + 0x1018));
        return 0;
    // ---- 满血剑气 (c0e bit4): cmp w9, w10; the mod sets Z when the switch is on ----
    case 13:
        if (EA_B & 0x10) c->nzcv = 0x60000000u;
        else subs32(c, (uint32_t)c->x[9], (uint32_t)c->x[10]);
        return 0;
    case 14:  // bl main+0x2104490: Swordfighter / triple-arrow resource callback
    case 15: {
        if (!(EA_B & 0x20)) return 0;  // leave the original BL intact when disabled
        uint64_t resource = c->x[0];
        c->x[30] = n == 14 ? OTHER(EOWA_SITE_14) + 4 : OTHER(EOWA_SITE_15) + 4;
        guest_call(c, OTHER(EOWA_FN_RESOURCE_CALLBACK));
        c->x[10] = resource;  // the original hook restores X10 from its saved X0
        st64_set(0x170, 0);
        if ((uint32_t)c->x[0] & 1u) {
            st64_set(0x170, resource);
            st32_set(0x178, 2);
            st32_set(0x17c, 3);
        }
        return 1;  // the guest callback above replaces the original BL
    }
    case 16: {  // resource completion / repeated Swordfighter callback
        if (st64(0x170) != c->x[19]) return 0;
        if (!(EA_B & 0x20) || LD8(c->x[19] + 0x48) != 3) {
            st64_set(0x170, 0);
            return 0;
        }
        uint32_t count = st32(0x17c) - 1u;
        st32_set(0x17c, count);
        if ((int32_t)count > 0) return 0;
        if ((int32_t)count <= -4) {
            st64_set(0x170, 0);
            return 0;
        }
        uint64_t owner = LD64(c->x[19] + 8);
        uint64_t resource = owner ? LD64(owner + 0x50) : 0;
        if (!resource) {
            st64_set(0x170, 0);
            return 0;
        }
        uint32_t mode = st32(0x178);
        c->x[0] = c->x[19];
        c->x[1] = resource;
        c->x[2] = mode;
        guest_call(c, OTHER(EOWA_FN_RESOURCE_CALLBACK));
        c->x[2] = mode;  // the original hook restores W2 after the helper call
        if (!((uint32_t)c->x[0] & 1u) || (mode & 4u)) {
            st64_set(0x170, 0);
            return 0;
        }
        st32_set(0x178, 4);
        st32_set(0x17c, 3);
        return 0;
    }
    case 17:  // clear the resource being tracked by #14/#15
        st64_set(0x170, 0);
        return 0;
    case 18: {  // select the arrow/resource entry from the original object
        uint64_t offset = 0xb8;
        if (c->x[20] & 2u) offset = 0xd0;
        if (c->x[20] & 4u) offset = 0xe8;
        c->x[8] = LD64(c->x[21] + offset);
        return 1;  // skip the original fixed-offset LDR
    }
    case 19: {  // matching base address for the selected arrow/resource entry
        uint64_t offset = 0xb8;
        if (c->x[20] & 2u) offset = 0xd0;
        if (c->x[20] & 4u) offset = 0xe8;
        c->x[11] = c->x[21] + offset;
        return 1;  // skip the original fixed-offset ADD
    }
    // ---- 限时挑战计时 (c0e bit2) ----
    case 20: {  // sub w9, w9, w23
        uint32_t v = (uint32_t)c->x[23];
        if ((EA_B & 4) && (int32_t)v >= 0) {
            uint64_t o = LD64(c->x[20] + 8);
            if (o) {
                uint16_t id = LD16(o + 0xb0);
                if (id == 0x4a0 || id == 0x355 || id == 0x45a || id == 0xef || id == 0x33a || id == 0xa0) v = 0;
            }
        }
        c->x[9] = (uint32_t)c->x[9] - v;
        return 0;
    }
    case 21:  // sub w9, w9, #4
        c->x[9] = (uint32_t)c->x[9] - ((EA_B & 4) ? 0u : 4u);
        return 0;
    case 22:  // accessory object change: reset the remembered slot mask when the owner changes
        ST64(c->x[24] + 0x1850, c->x[24]);
        if (st64(0x20) == c->x[24]) {
            st32_set(0x180, 0);
            st64_set(0x20, 0);
        }
        return 1;  // original STR and companion-state reset are complete
    case 23: {  // accessory-slot scan: consume the selected slot when its bit is active
        if ((EA_B & 2u) && (st32(0x180) & (uint32_t)c->x[14])) {
            uint64_t address = c->x[15] + 0x1f;
            ST8(address, 0);
            c->x[15] = address;
            return 1;  // branch to the accessory-slot continuation
        }
        return 0;  // original pre-indexed STRB and fall-through
    }
    case 24:  // accessory slots: bypass the one-slot path while enabled
        return (EA_B & 2u) ? 1 : 0;
    case 25: {  // build the active accessory mask for the current item
        uint32_t mask = 0;
        if ((EA_B & 2u) && st64(0x20) == c->x[19])
            mask = st32(0x180) & LD32(c->x[19] + 0x2c) & 0x0fffffffu;
        c->x[15] = mask;
        return 0;  // original LDR W8 still supplies the item field
    }
    case 26: {  // consume the lowest set accessory bit and loop back to #25
        uint32_t mask = (uint32_t)c->x[15];
        if (!mask) return 0;  // original LDR X8 handles the empty-mask path
        uint32_t lowest = (0u - mask) & mask;
        c->x[15] = mask ^ lowest;
        return 1;  // loop back to the slot-mask continuation
    }
    case 27: {  // accessory object lifecycle / slot-mask synchronization
        c->x[21] = LD64(c->x[8] + 0x1600);
        uint64_t saved16 = c->x[16], saved17 = c->x[17];
        uint64_t object = c->x[21];
        bool enabled = (EA_B & 2u) != 0;
        bool has_previous = st64(0x20) != 0;
        if (enabled || has_previous) {
            if (!object || LD64(object + 0x1850) != object) {
                c->x[16] = saved16;
                c->x[17] = saved17;
                return 1;
            }
            bool rebuild = false;
            if (enabled) {
                uint64_t previous = st64(0x20);
                uint32_t current_mask = LD32(object + 0x187c);
                if (previous != object) {
                    st32_set(0x180, 0);
                    rebuild = true;
                } else if (st32(0x28) != current_mask) {
                    rebuild = true;
                }
                if (rebuild) {
                    st64_set(0x20, object);
                    st32_set(0x28, current_mask);
                    st32_set(0x180, st32(0x180) & current_mask);
                }
            } else {
                uint64_t previous = st64(0x20);
                st32_set(0x180, 0);
                st64_set(0x20, 0);
                rebuild = previous == object;
            }
            if (rebuild) {
                uint64_t saved8 = c->x[8];
                c->x[0] = object + 0x1850;
                guest_call(c, OTHER(EOWA_FN_ACCESSORY_REFRESH));
                c->x[8] = saved8;
            }
        }
        c->x[16] = saved16;
        c->x[17] = saved17;
        return 1;  // the hook loaded X21 and continues at the next main instruction
    }
    // ---- 卢比获取倍率 (w bits 22-24) ----
    case 28:  // add w9, w9, w23
        c->x[9] = (uint32_t)c->x[9] + rupee_mult((uint32_t)c->x[23]);
        return 0;
    case 29:  // add w9, w9, w20
        c->x[9] = (uint32_t)c->x[9] + rupee_mult((uint32_t)c->x[20]);
        return 0;
    // ---- 道具获取倍率 (w bits 25-27) ----
    case 30:  // and w10, w10, #0xff
    case 31: {
        uint32_t n = (EA_W >> 25) & 7, w10 = (uint32_t)c->x[10];
        if (n) c->x[10] = w10 + n * (uint32_t)c->x[21];
        else c->x[10] = w10 & 0xff;
        return 0;
    }
    // ---- 同步抓取距离 (w bits 28-29): 6.4 -> 12.8 / 19.2 ----
    case 32: {  // fmov s3, w10
        float f = (EA_W >> 28) & 1 ? 12.8f : (EA_W >> 29) & 1 ? 19.2f : 6.4f;
        (void)c->x[10];
        svf(c, 3, f);
        return 0;
    }
    case 33: {  // fmov s0, w8
        float f = (EA_W >> 28) & 1 ? 12.8f : (EA_W >> 29) & 1 ? 19.2f : 6.4f;
        svf(c, 0, f);
        return 0;
    }
    case 34:  // strb w8, [x29, #0x1c]; reset the nine-entry echo-object counter
        ST8(c->x[29] + 0x1c, (uint32_t)c->x[8]);
        st32_set(0x60, 0);
        return 1;  // original STRB and counter reset are both complete
    // ---- 复制品 list (mod state, used by 复制品召唤数量) ----
    // Use a fixed-capacity slot scan rather than a monotonic count. This keeps
    // the nine entries reusable even though the original #34 lifecycle hook is
    // not yet ported.
    case 35: {  // ldrb w9, [x23, #0x45]
        const uint32_t capacity = 9;
        const uint64_t a = LD64(c->x[23] + 0x20);
        const uint64_t b = LD64(c->x[23] + 0x28);
        int free_slot = -1;
        for (uint32_t i = 0; i < capacity; i++) {
            int o = (int)(0x68 + i * 0x18);
            uint64_t object = st64(o + 0x10);
            if (object == c->x[23]) {
                free_slot = (int)i;
                break;
            }
            if (!object && free_slot < 0) free_slot = (int)i;
        }
        if (free_slot >= 0) {
            int o = 0x68 + free_slot * 0x18;
            st64_set(o, a);
            st64_set(o + 8, b);
            st64_set(o + 0x10, c->x[23]);
        }
        c->x[9] = LD8(c->x[23] + 0x45);
        return 0;
    }
    case 36: {  // ldr x0, [x0, #0x3e0]
        for (uint32_t i = 0; i < 9; i++) {
            int o = (int)(0x68 + i * 0x18);
            if (st64(o + 0x10) == c->x[19]) {
                st64_set(o, 0);
                st64_set(o + 8, 0);
                st64_set(o + 0x10, 0);
            }
        }
        c->x[0] = LD64(c->x[0] + 0x3e0);
        return 0;
    }
    case 37: {  // ldrb w28, [x26, #0x3a]
        uint32_t w28 = LD8(c->x[26] + 0x3a);
        uint32_t m = (EA_W >> 14) & 3;
        if (m) {
            for (uint32_t i = 0; i < 9; i++) {
                int o = (int)(0x68 + i * 0x18);
                if (st64(o + 0x10) && st64(o) == c->x[26] && st64(o + 8) == c->x[19]) {
                    if (m & 2) w28 *= 2;
                    else w28 += (w28 + 1) >> 1;
                    break;
                }
            }
        }
        c->x[28] = w28;
        return 0;
    }
    // ---- 游泳速度 (w bit8) ----
    case 38: {
        float f = vf(c, 2) * vf(c, 3);
        if (EA_W & (1u << 8)) f *= 1.5f;
        svf(c, 10, f);
        return 0;
    }
    // ---- 剑士蓄力 (w bits 10-11) ----
    case 39: {
        float s1 = vf(c, 1), s2 = vf(c, 2);
        if (EA_W & (1u << 11)) s1 = s2;
        else {
            if (EA_W & (1u << 10)) s1 *= 0.5f;
            s1 = s2 - s1;
        }
        svf(c, 1, s1);
        return 0;
    }
    // ---- 剑士能量消耗 (w bits 12-13) ----
    case 40: {
        float s0 = vf(c, 0), s1 = vf(c, 1), s8 = vf(c, 8);
        if (EA_W & (1u << 13)) s0 = s1;
        else {
            if (EA_W & (1u << 12)) s0 *= 0.5f;
            s0 = s1 - s8 * s0;
        }
        svf(c, 0, s0);
        return 0;
    }
    // ---- 床上回复 (w bits 18-19) ----
    case 41: {
        uint32_t w20 = (uint32_t)c->x[20], mult = 1;
        if (EA_W & (1u << 18)) mult = 2;
        else if (EA_W & (1u << 19)) mult = 4;
        c->x[9] = (uint32_t)c->x[9] + w20 * mult;
        return 0;
    }
    // ---- 跳跃强化 (w bits 16-17): replace FCMP s0, s1 with the option-aware comparison.
    case 42:
    case 43:
    case 44:
    case 45:
        eowa_moon_jump_apply();
        // The subsdk2 helper compares its selected value in S31, restores Q31,
        // and returns NZCV; the hook then skips the original FCMP instruction.
        c->nzcv = eowa_jump_flags(vf(c, 0), vf(c, 1), (EA_W >> 16) & 3);
        return 1;
    case 46: {  // capture the object and coordinate used by the shared grab/object filter
        float coordinate = vf(c, 8);
        uint32_t bits;
        memcpy(&bits, &coordinate, sizeof bits);
        ST32(c->x[8] + 0x2f4, bits);
        st64_set(0x50, c->x[19]);
        memcpy(ea + 0x58, &coordinate, sizeof coordinate);
        st64_set(0x140, 0);
        ea[0x5c] = 0;
        return 1;  // original STR S8 and the state capture are complete
    }
    case 47: {  // capture the candidate object and its mechanism/ice classification
        ST64(c->x[9] + 0x1460, c->x[8]);
        ea[0x5d] = (uint8_t)((uint32_t)c->x[19] & 1u);
        st64_set(0x140, c->x[9]);
        return 1;  // original STR X8 and the state capture are complete
    }
    case 48: {  // filter the selected object and run the mechanism/ice callback path
        c->x[8] = LD64(c->sp + 0xb0);
        uint64_t object = c->x[8];
        if (st64(0x140) == object) st64_set(0x140, 0);
        if (st64(0x50) != object) return 0;
        uint16_t stage = (uint16_t)(LD16(object + 0x14aa) - 1u);
        if (stage != 0) return 0;
        if (!(EA_B & 0xc0u)) return 0;
        if (!LD64(object + 0x3b8)) return 0;
        uint32_t surface = LD32(object + 0x17cc);
        if (!surface || (int32_t)surface < 0) return 0;
        float coordinate;
        memcpy(&coordinate, ea + 0x58, sizeof coordinate);
        if (!ea[0x5d]) {
            if (!(EA_B & 0x80u) && ea[0x5c]) return 0;
            uint64_t saved0 = c->x[0], saved8 = c->x[8];
            uint64_t saved16 = c->x[16], saved17 = c->x[17];
            c->x[0] = object;
            svf(c, 0, coordinate);
            guest_call(c, OTHER(EOWA_FN_MECHANISM_CALLBACK));
            c->x[0] = saved0;
            c->x[8] = saved8;
            c->x[16] = saved16;
            c->x[17] = saved17;
            ea[0x5c] = 1;
            return 0;
        }
        if (!(EA_B & 0x80u) || !ea[0x18c]) return 0;

        // Recreate the original subsdk2 stack frame before tail-entering the
        // main+0x21fa110 continuation (the mod does not call the function
        // entry at +0x21fa0e0 on this ice-specific path).
        c->sp -= 0x10;
        ST64(c->sp, c->x[16]);
        ST64(c->sp + 8, c->x[17]);
        c->x[16] = (uint64_t)(uintptr_t)ea;
        c->sp -= 0x50;
        ST64(c->sp, c->x[29]);
        ST64(c->sp + 8, c->x[30]);
        c->x[29] = c->sp;
        ST64(c->sp + 0x10, c->x[19]);
        ST64(c->sp + 0x18, c->x[20]);
        ST64(c->sp + 0x20, c->x[21]);
        ST64(c->sp + 0x28, c->x[22]);
        ST64(c->sp + 0x30, (uint64_t)c->v[8]);
        ST64(c->sp + 0x38, c->x[0]);
        ST64(c->sp + 0x40, c->x[8]);
        ST64(c->sp + 0x48, c->x[16]);
        c->x[19] = object;
        c->x[17] = ea[0x18c];
        svf(c, 8, coordinate);
        return 1;  // tail-enter the recovered main+0x21fa110 continuation
    }
    // ---- 骑马冲刺冷却 (w bits 20-21) ----
    case 49: {  // ldp x10, x11, [x11, #8]
        uint64_t a = LD64(c->x[11] + 8), b = LD64(c->x[11] + 16);
        int64_t nb = (int64_t)b - ((int64_t)((EA_W >> 20) & 3) << 5);
        if (nb < (int64_t)a) nb = (int64_t)a;
        c->x[10] = a, c->x[11] = (uint64_t)nb;
        return 0;
    }
    case 50: {  // ldp x8, x9, [x9, #8]
        uint64_t a = LD64(c->x[9] + 8), b = LD64(c->x[9] + 16);
        int64_t nb = (int64_t)b - ((int64_t)((EA_W >> 20) & 3) << 5);
        if (nb < (int64_t)a) nb = (int64_t)a;
        c->x[8] = a, c->x[9] = (uint64_t)nb;
        return 0;
    }
    case 51: {  // ldp x8, x9, [x0, #8]
        uint64_t a = LD64(c->x[0] + 8), b = LD64(c->x[0] + 16);
        int64_t nb = (int64_t)b - ((int64_t)((EA_W >> 20) & 3) << 5);
        if (nb < (int64_t)a) nb = (int64_t)a;
        c->x[8] = a, c->x[9] = (uint64_t)nb;
        return 0;
    }
    case 52:  // add w9, w9, w22
        c->x[9] = (uint32_t)c->x[9] + rupee_mult((uint32_t)c->x[22]);
        return 0;
    case 53: {  // madd w10, w10, w21, w11
        uint32_t v = rupee_mult((uint32_t)c->x[10] * (uint32_t)c->x[21]);
        c->x[10] = (uint32_t)c->x[11] + v;
        return 0;
    }
    // ---- 复制品消耗 (w bits 0-1) ----
    case 54:  // ldr x11, [x23, #8]; w8 = coin_use(w8)
        c->x[8] = coin_use((uint32_t)c->x[8]);
        c->x[11] = LD64(c->x[23] + 8);
        return 0;
    case 55:  // ldr x9, [x23, #8]; w24 = coin_use(w24)
        c->x[24] = coin_use((uint32_t)c->x[24]);
        c->x[9] = LD64(c->x[23] + 8);
        return 0;
    case 56:  // ldr x22, [x21, #8]; w23 = coin_use(w23)
        c->x[23] = coin_use((uint32_t)c->x[23]);
        c->x[22] = LD64(c->x[21] + 8);
        return 0;
    case 57: {  // add x9, x19, #0x10; [x20] = coin_use([x20])
        uint32_t v = LD32(c->x[20]);
        ST32(c->x[20], coin_use(v));
        c->x[9] = c->x[19] + 0x10;
        return 0;
    }
    // ---- 受伤保护 (w bits 2-3) ----
    case 58: {  // sub w8, w8, w22
        uint32_t w8 = (uint32_t)c->x[8], w22 = (uint32_t)c->x[22];
        if ((int32_t)w22 < 0) c->x[8] = w8 - w22;
        else if (EA_W & (1u << 3)) { /* no damage */ }
        else if (!(EA_W & (1u << 2))) c->x[8] = w8 - w22;
        else c->x[8] = w8 - ((w22 + 1) >> 1);
        return 0;
    }
    case 59:  // cmp w8, #1
        if (((EA_W >> 2) & 3) != 3) subs32(c, (uint32_t)c->x[8], 1);
        else c->nzcv = 0;
        return 0;
    // ---- 移动速度 (w bits 4-5) ----
    case 60:  // fmov s9, #1.0
        svf(c, 9, (EA_W & (1u << 5)) ? 2.0f : (EA_W & (1u << 4)) ? 1.3f : 1.0f);
        return 0;
    case 61:  // cmp w8, #0x11 (ice no-slip; c0e bit7 bypasses the special surface branch)
        if (EA_B & 0x80) c->nzcv = 0;
        else subs32(c, (uint32_t)c->x[8], 0x11);
        return 0;
    }
    return 0;
}
