// Per-instruction replacements applied by the generator (port of tools/patches.py): guest address -> function
// returning C code, plus hook sites (the instruction stays; runtime/hle/hooks.c decides at run time).
//
// Every patch checks the original instruction word, so a wrong address in a version table fails loudly.
// The sites come from the selected version's address table (runtime/game_addresses/patches_<key>.h).
#include "gen_internal.hpp"

#include <algorithm>
#include <cstdlib>

namespace lasgen {

thread_local const AddressTable *PATCH_ADDRESSES = nullptr;

namespace {

uint64_t A(const char *name) {
    if (!PATCH_ADDRESSES) throw GenError("patches: no address table selected");
    auto it = PATCH_ADDRESSES->find(name);
    if (it == PATCH_ADDRESSES->end()) throw GenError(std::string("AttributeError: ") + name);
    return it->second;
}

std::string at(const std::string &code) { return addr_text(*PATCH_ADDRESSES, code); }

// f'{v:#x}'
std::string ax(uint64_t v) { return "0x" + hexs(v); }

void check(bool ok, uint64_t a, uint32_t w) {
    if (!ok) throw GenError("AssertionError: patch " + ax(a) + ": " + ax(w));
}

// Per-site data tables, filled by build_patches (patches.py module-level dicts; later keys win, as in a dict)
struct Tables {
    std::map<uint64_t, int> aspect_sites;
    std::map<uint64_t, std::pair<uint32_t, int>> fovy_sites;
    struct Sky { uint32_t want; int off; const char *sign; };
    std::map<uint64_t, Sky> skysea_box_sites;
    std::map<uint64_t, int> warp_request_sites;
    std::vector<uint64_t> equip_y_read_sites;
    std::map<uint64_t, std::pair<int, int>> walk_speed_sites;
    struct NoHandler { uint32_t want; std::string code; const char *what; };
    std::map<uint64_t, NoHandler> no_handler_sites;
};
thread_local Tables T;

// Widescreen: the game's camera code loads a 16:9 aspect-ratio literal as the default projection aspect. These loads
// are redirected to rt_aspect_site(), which returns the aspect for the current output shape (or 16:9) per site, so
// only the 3D cameras widen.
std::string aspect_load(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xffc00000) == 0xbd400000 && ((w >> 10) & 0xfff) * 4 == 0xba4, a, w);
    int rt = w & 31;
    return cat("{ extern float rt_aspect_site(int); float f = rt_aspect_site(", T.aspect_sites.at(a), "); ",
               "c->v[", rt, "] = 0; memcpy(&c->v[", rt, "], &f, 4); }  /* ", ax(a), ": ldr s", rt, ", =16/9 */");
}

// Off-screen culling: the scene's visibility pass loads the camera's aspect into s9; we load the runtime aspect
// instead (site 6).
std::string cull_aspect(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xbd457369, a, w);  // ldr s9, [x27, #0x570]
    return cat("{ extern float rt_cull_aspect(float); float o; memcpy(&o, (const void *)(uintptr_t)(c->x[27] + 0x570), 4); ",
               "float f = rt_cull_aspect(o); c->v[9] = 0; memcpy(&c->v[9], &f, 4); }",
               "  /* ", ax(a), ": ldr s9, [x27, #0x570] (culling aspect) */");
}

// Vertical field of view (camera field +0x564): taller-than-16:9 outputs keep the designed horizontal view and widen
// the vertical one ("Vert+").
std::string fovy_load(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    auto [want, rn] = T.fovy_sites.at(a);
    check(w == want, a, w);
    int rt = w & 31;
    return cat("{ extern float rt_fovy(float); float o; ",
               "memcpy(&o, (const void *)(uintptr_t)(c->x[", rn, "] + 0x564), 4); float f = rt_fovy(o); ",
               "c->v[", rt, "] = 0; memcpy(&c->v[", rt, "], &f, 4); }  /* ", ax(a), ": ldr s", rt, ", [x", rn,
               ", #0x564] (fovy) */");
}

// Sky and sea beyond the overworld's north edge: each piece is drawn only while Link stands inside its box; with a
// wider view the next piece is needed sooner. The box's across bounds are widened by the extra view
// (runtime/hle/widescreen.c rt_skysea_margin).
std::string skysea_box(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    auto s = T.skysea_box_sites.at(a);
    check(w == s.want, a, w);  // ldr qN, [x23, #off]
    int rt = w & 31;
    return cat("{ extern float rt_skysea_margin(void); float b[4]; ",
               "memcpy(b, (const void *)(uintptr_t)(c->x[23] + ", ax(s.off), "), 16); b[0] += ", s.sign,
               "f * rt_skysea_margin(); ", "memcpy(&c->v[", rt, "], b, 16); }  /* ", ax(a), ": ldr q", rt, ", [x23, #",
               ax(s.off), "] (sky / sea piece box) */");
}

// Indoor detection: the `ldr s1, =16/9` in the indoor shadow setup keeps loading 16:9 and tells the runtime an
// interior is being rendered.
std::string indoor(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xffc00000) == 0xbd400000 && ((w >> 10) & 0xfff) * 4 == 0xba4, a, w);
    int rt = w & 31;
    return cat("{ extern float rt_indoor_aspect(void); float f = rt_indoor_aspect(); ", "c->v[", rt, "] = 0; memcpy(&c->v[",
               rt, "], &f, 4); }  /* ", ax(a), ": ldr s", rt, ", =16/9 (indoor shadow) */");
}

// Warp support: the level-jump request object registers itself in its parent while a level loads; record it so
// runtime/hle/warp.c can fill the request itself.
std::string warp_request(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    int rt = T.warp_request_sites.at(a);
    check(w == (0xf900e100u | (uint32_t)rt), a, w);  // str xRT, [x8, #0x1c0]
    return cat("{ extern void rt_warp_request_obj(uint64_t); ", "*(uint64_t *)(uintptr_t)(c->x[8] + 0x1c0) = c->x[", rt,
               "]; rt_warp_request_obj(c->x[", rt, "]); }", "  /* ", ax(a), ": str x", rt,
               ", [x8, #0x1c0] (warp: level-jump request) */");
}

// Difficulty (runtime/ui/difficulty.mm): Link's damage is `damage << hero` at these `lsl Wd, Wn, Wm` sites, then
// subtracted from health. Each is redirected to rt_damage(damage, shift) so the difficulty multiplier / one-hit KO
// applies.
std::string damage_lsl(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xffe0fc00) == 0x1ac02000, a, w);  // lslv (32-bit)
    int rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
    return cat("{ extern int32_t rt_damage(int32_t, int32_t); c->x[", rd, "] = (uint32_t)rt_damage((int32_t)c->x[", rn,
               "], ", "(int32_t)(c->x[", rm, "] & 31)); }  /* ", ax(a), ": lsl w", rd, ", w", rn, ", w", rm, " (damage) */");
}

// Fixed damage (-2 quarter hearts, -4 in Hero Mode: `csel w20, w10, w9, eq` with w10=-4, w9=-2).
std::string damage_fixed(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xffe00c00) == 0x1a800000 && (w & 31) == 20, a, w);  // csel w20, ...
    return cat("{ extern int32_t rt_damage(int32_t, int32_t); extern int rt_hero_mode(void); ",
               "c->x[20] = (uint32_t)(-rt_damage(2, rt_hero_mode())); }", "  /* ", ax(a), ": csel w20, -4, -2 (fixed damage) */");
}

// Inventory overlay: runs once per frame only while the pause menu's Items page is shown.
std::string items_page(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xd10243ff, a, w);  // sub sp, sp, #0x90
    return cat("{ extern void rt_items_page_tick(void); rt_items_page_tick(); c->sp -= 0x90; }", "  /* ", ax(a),
               ": sub sp, sp, #0x90 (items page shown) */");
}

// Touch controls: the pause menu's update, once per frame on every page.
std::string pause_menu(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xd10383ff, a, w);  // sub sp, sp, #0xe0
    return cat("{ extern void rt_pause_menu_tick(void); rt_pause_menu_tick(); c->sp -= 0xe0; }", "  /* ", ax(a),
               ": sub sp, sp, #0xe0 (pause menu shown) */");
}

// The Items page's cursor move: a tap on a cell asks for that cell, through the game's own move.
std::string items_nav(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xb9400116, a, w);  // ldr w22, [x8]
    return cat("{ extern uint32_t rt_items_nav_pick(uint32_t); c->x[22] = rt_items_nav_pick(LD32(c->x[8])); }", "  /* ",
               ax(a), ": ldr w22, [x8] (items page: the next cell) */");
}

// The file select's cursor: a tap on a file puts the cursor there right after the list helper.
std::string file_select_nav(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x370003c0, a, w);  // tbnz w0, #0, <moved>
    uint64_t t = a + ((w >> 5) & 0x3FFF) * 4;
    return cat("{ extern int rt_file_nav_pick(uint64_t cursor, int moved); ",
               "if (rt_file_nav_pick(c->x[19], (int)(c->x[0] & 1))) goto L_", hexs(t), "; }", "  /* ", ax(a),
               ": tbnz w0, #0 (file select: the cursor moved) */");
}

// Check tracker: runs once per frame only while the pause menu's Map page is shown.
std::string map_page(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xd10203ff, a, w);  // sub sp, sp, #0x80
    return cat("{ extern void rt_map_page_tick(Cpu *); rt_map_page_tick(c); c->sp -= 0x80; }", "  /* ", ax(a),
               ": sub sp, sp, #0x80 (map page shown) */");
}

// HUD hearts refresh (runtime/hle/hud_hearts.c): reruns the HUD's own set-up when a menu changed Link's hearts.
std::string hud_hearts(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xd102c3ff, a, w);  // sub sp, sp, #0xb0
    return cat("{ extern void rt_hud_hearts_tick(Cpu *); rt_hud_hearts_tick(c); c->sp -= 0xb0; }", "  /* ", ax(a),
               ": sub sp, sp, #0xb0 (HUD update: hearts refresh) */");
}

// Chaos map letters: runs once per frame while the DUNGEON map page is shown.
std::string dgn_map(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xd10243ff, a, w);  // sub sp, sp, #0x90
    return cat("{ extern void rt_dgnmap_tick(Cpu *); rt_dgnmap_tick(c); c->sp -= 0x90; }", "  /* ", ax(a),
               ": sub sp, sp, #0x90 (dungeon map page shown) */");
}

// Debug (LARECOMP_LOG_RESNAME=1): logs resource names looked up by name.
std::string res_name(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xd10503ff, a, w);  // sub sp, sp, #0x140
    return cat("{ extern void rt_log_resname(uint64_t); rt_log_resname(c->x[2]); c->sp -= 0x140; }", "  /* ", ax(a),
               ": sub sp, sp, #0x140 (resource-by-name debug log) */");
}

// Frame pacing (runtime/hle/framepace.c): the frame timer gets the number of vsyncs that really passed.
std::string frame_steps(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xb8696908, a, w);  // ldr w8, [x8, x9]
    return cat("{ extern uint32_t rt_frame_steps(uint32_t interval); ",
               "c->x[8] = rt_frame_steps(LD32(c->x[8] + c->x[9])); }", "  /* ", ax(a),
               ": ldr w8, [x8, x9] (swap interval -> vsyncs elapsed: runtime/hle/framepace.c) */");
}

// The game's own dynamic resolution, off: resolution is ours to choose (runtime/nvn/output_scale.c).
std::string game_dynres(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x395922e8, a, w);  // ldrb w8, [x23, #0x648]
    return cat("{ extern int rt_game_dynres(void); ", "c->x[8] = rt_game_dynres() ? LD8(c->x[23] + 0x648) : 0; }", "  /* ",
               ax(a), ": ldrb w8, [x23, #0x648] (the game's dynamic resolution: off) */");
}

std::string game_dynres_init(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xb86d698c, a, w);  // ldr w12, [x12, x13] (x13 = 0x6e4c)
    return cat("{ extern int rt_game_dynres(void); ", "c->x[12] = rt_game_dynres() ? LD32(c->x[12] + c->x[13]) : 0; }",
               "  /* ", ax(a), ": ldr w12, [x12, x13] (the game's starting resolution level: full size) */");
}

// D-pad items (runtime/hle/dpad_items.c): the d-pad as a third set of item buttons, in the game's own "use it now?"
// checks. The Y test also passes for a newly pressed d-pad direction, and the read then answers the item itself.
std::string equip_y_test(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xFFF8001F) == 0x37180008, a, w);  // tbnz w8, #3, <read>
    int64_t disp = (int64_t)(((w >> 5) & 0x3FFF) ^ 0x2000) - 0x2000;
    uint64_t t = a + (uint64_t)(disp * 4);
    return cat("{ extern int rt_equip_y_test(uint32_t pressed); if (rt_equip_y_test((uint32_t)c->x[8])) goto L_", hexs(t),
               "; }", "  /* ", ax(a), ": tbnz w8, #3 (Y newly pressed, or a d-pad direction) */");
}

const uint32_t EQUIP_Y_READ_SLOTS[12] = {0xf, 0xe, 0xd, 0x6, 0x5, 0x4, 0x3, 0x2, 0x7, 0xc, 0x8, 0x9};  // (each check's item)

std::string equip_y_read(Module &m, uint64_t a) {
    uint64_t off = a - m.base;
    uint32_t w = m.image_word(a);
    check((w & 0xFFFFFFE0) == 0x39428900 && (w & 31) < 30, a, w);  // ldrb wN, [x8, #0xa2]
    size_t idx = 0;
    while (idx < T.equip_y_read_sites.size() && T.equip_y_read_sites[idx] != a) idx++;
    if (idx >= T.equip_y_read_sites.size() || idx >= 12) throw GenError("ValueError: equip_y_read site");
    uint32_t slot = EQUIP_Y_READ_SLOTS[idx];
    if (off + 8 <= m.nso.image.size()) {
        uint32_t n = m.nso.u32(off + 4);
        check(n == (0x7100001Fu | slot << 10 | (w & 31) << 5), a, n);  // cmp wN, #<slot>
    }
    return cat("{ extern uint32_t rt_equip_y_read(uint64_t ps, int slot); c->x[", (int)(w & 31),
               "] = rt_equip_y_read(c->x[8], ", slot, "); }", "  /* ", ax(a), ": ldrb w", (int)(w & 31),
               ", [x8, #0xa2] (item on Y; item ", ax(slot), " on a d-pad direction) */");
}

// No Guardian Acorns / Pieces of Power (runtime/hle/qol.c rt_actor_create_fn): the actor factory's create function
// lookup; a null fn is its "no such actor" path. (The site's name is from LA's randomizer, which held back bosses here.)
std::string boss_spawn(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xf9400118, a, w);  // ldr x24, [x8]
    if (a - 4 >= m.base) {  // (the address table test gives this one word only)
        w = m.image_word(a - 4);
        check(w == 0x9b086ee8, a, w);  // madd x8, x23, x8, x27
    }
    return cat("{ extern uint64_t rt_actor_create_fn(uint64_t fn, uint32_t type); ",
               "c->x[24] = rt_actor_create_fn(LD64(c->x[8]), (uint32_t)c->x[23]); }", "  /* ", ax(a),
               ": ldr x24, [x8] (actor create fn: no-buff-drops) */");
}

// Hookshot anything (runtime/hle/hookshot.c): the attribute word of the surface the hookshot's ray hit.
std::string hookshot_attr(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xb9403bf7, a, w);  // ldr w23, [sp, #0x38]
    return cat("{ extern uint32_t rt_hookshot_attr(Cpu *, uint32_t); ", "c->x[23] = rt_hookshot_attr(c, LD32(c->sp + 0x38)); }",
               "  /* ", ax(a), ": ldr w23, [sp, #0x38] (hookshot hit attribute) */");
}

// Hookshot 8-way aim (runtime/hle/hookshot.c): the runtime can round the firing direction to one of 8 first.
std::string hookshot_dir(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x3d80be60, a, w);  // str q0, [x19, #0x2f0]
    return cat("{ extern void rt_hookshot_dir(Cpu *); rt_hookshot_dir(c); memcpy((void *)(uintptr_t)(c->x[19] + 0x2f0), &c->v[0], 16); }",
               "  /* ", ax(a), ": str q0, [x19, #0x2f0] (hookshot firing direction) */");
}

// 360-degree movement (runtime/hle/qol.c): the runtime returns the stick's own angle instead of the 8-way snap.
std::string snap_dir(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xd10103ff, a, w);  // sub sp, sp, #0x40
    return cat("{ extern int rt_snap_dir(Cpu *); if (rt_snap_dir(c)) return; c->sp -= 0x40; }", "  /* ", ax(a),
               ": sub sp, sp, #0x40 (8-way stick snap: 360-degree movement) */");
}

// Walk speed (runtime/hle/qol.c): rt_walk_speed multiplies the walk speed multiplier in s0 by the setting. Jump
// distances stay the game's own.
std::string walk_speed(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    auto [rn, site] = T.walk_speed_sites.at(a);
    check(w == (0xf94ca408u | (uint32_t)rn << 5), a, w);  // ldr x8, [x19|x20, #0x1948]
    return cat("{ extern float rt_walk_speed(uint64_t, float, int); float m_; memcpy(&m_, &c->v[0], 4); ",
               "m_ = rt_walk_speed(c->x[", rn, "], m_, ", site, "); c->v[0] = 0; memcpy(&c->v[0], &m_, 4); ",
               "c->x[8] = LD64(c->x[", rn, "] + 0x1948); }", "  /* ", ax(a), ": ldr x8, [x", rn,
               ", #0x1948] (walk speed multiplier in s0) */");
}

// Wind push (runtime/nvn/weather.c rt_wind_push): a push added to Link's frame displacement is stopped by walls and
// ledges like his walking.
std::string wind_push(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x38686a68, a, w);  // ldrb w8, [x19, x8]
    return cat("{ extern void rt_wind_push(Cpu *); rt_wind_push(c); c->x[8] = LD8(c->x[19] + c->x[8]); }", "  /* ", ax(a),
               ": ldrb w8, [x19, x8] (Link move: the wind push) */");
}

// Walk animation rate (walk state): the walk animation's play rate in s8.
std::string walk_anim(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xf94ab668, a, w);  // ldr x8, [x19, #0x1568]
    return cat("{ extern float rt_walk_speed(uint64_t, float, int); float m_; memcpy(&m_, &c->v[8], 4); ",
               "m_ = rt_walk_speed(c->x[19], m_, 100); c->v[8] = 0; memcpy(&c->v[8], &m_, 4); ",
               "c->x[8] = LD64(c->x[19] + 0x1568); }", "  /* ", ax(a), ": ldr x8, [x19, #0x1568] (walk animation rate in s8) */");
}

// The same for the shield walk.
std::string shield_anim(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xf94006c8, a, w);  // ldr x8, [x22, #8]
    return cat("{ extern float rt_walk_speed(uint64_t, float, int); float m_; memcpy(&m_, &c->v[0], 4); ",
               "m_ = rt_walk_speed(c->x[20], m_, 101); c->v[0] = 0; memcpy(&c->v[0], &m_, 4); ",
               "c->x[8] = LD64(c->x[22] + 8); }", "  /* ", ax(a), ": ldr x8, [x22, #8] (shield walk animation rate in s0) */");
}

// No Guardian Acorns / Pieces of Power (Gameplay tab, runtime/hle/qol.c): the drop roll reads its ItemDrop row's
// mAllowBuffReplace as false with the setting on.
std::string buff_replace(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x3940e308, a, w);  // ldrb w8, [x24, #0x38]
    return cat("{ extern int rt_buff_replace(int); c->x[8] = (uint32_t)rt_buff_replace(LD8(c->x[24] + 0x38)); }", "  /* ",
               ax(a), ": ldrb w8, [x24, #0x38] (mAllowBuffReplace: no-buff-drops) */");
}

// Blur removal (runtime/hle/qol.c): qol.c keeps the tilt-shift object and takes the parameter handle out / puts it
// back live.
std::string tilt_init(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xd10243ff, a, w);  // sub sp, sp, #0x90
    return cat("{ extern void rt_tilt_obj(uint64_t); rt_tilt_obj(c->x[0]); c->sp -= 0x90; }", "  /* ", ax(a),
               ": sub sp, sp, #0x90 (tilt-shift set-up: blur removal) */");
}

// Event parameters: a missing String parameter of an event action throws on the Switch (caught there); recompiled
// code can't unwind. A missing String reads as "" instead.
std::string missing_string(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x321c03e0, a, w);  // mov w0, #0x10 (__cxa_allocate_exception size)
    // "" (the terminator of ".ptcl" right before the message; callers strlen() the result, so not NULL)
    return at(cat("{ ST64(c->sp + 0x18, 0x@EMPTY_STRING@ull); ST32(c->sp + 0x20, 0); goto L_@MISSING_STRING_RETURN@; }",
                  "  /* ", ax(a), ": mov w0, #0x10 (missing String event parameter: return \"\", no throw) */"));
}

// The Float version: a missing Float reads as 0.0 instead (the reader treats time <= 0 as instant).
std::string missing_float(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x321c03e0, a, w);  // mov w0, #0x10 (__cxa_allocate_exception size)
    // s0 = 0.0 (q0 at Cpu+512), then the function's own epilogue
    return cat("{ __builtin_memset((char *)c + 512, 0, 16);", " c->x[29] = LD64(c->sp + 48); c->x[30] = LD64(c->sp + 56);",
               " c->x[20] = LD64(c->sp + 32); c->x[19] = LD64(c->sp + 40); c->sp += 0x40; return; }", "  /* ", ax(a),
               ": mov w0, #0x10 (missing Float event parameter: return 0.0, no throw) */");
}

// Event actions with no handler: recompiled code can't unwind, so the throw goes straight into the catch block,
// without the C++ runtime's begin / end catch (nothing was thrown).
std::string no_handler(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    auto &s = T.no_handler_sites.at(a);
    check(w == s.want, a, w);
    return cat("{ ", s.code, " }  /* ", ax(a), ": ", s.what, " */");
}

// Mirror mode: the in-world action prompt's x is mirrored for that pane (runtime/hle/mirror.c).
std::string prompt_pos(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x2d060102, a, w);  // stp s2, s0, [x8, #0x30]
    return cat("{ extern float rt_prompt_x(uint64_t pane, float x); float px_, py_; memcpy(&px_, &c->v[2], 4); ",
               "memcpy(&py_, &c->v[0], 4); px_ = rt_prompt_x(c->x[8], px_); ",
               "memcpy((void *)(uintptr_t)(c->x[8] + 0x30), &px_, 4); memcpy((void *)(uintptr_t)(c->x[8] + 0x34), &py_, 4); }",
               "  /* ", ax(a), ": stp s2, s0, [x8, #0x30] (action prompt spot: mirror mode) */");
}

// Issue #45: the font's missing-character box glyph is marked without checking for none; no glyph skips the
// marking as the second lookup's check does.
std::string font_box_glyph(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x3940e008, a, w);  // ldrb w8, [x0, #0x38]
    return at("if (c->x[0] == 0) goto L_@FONT_BOX_GLYPH_SKIP@; c->x[8] = LD8(c->x[0] + 0x38);") + "  /* " + ax(a) +
           ": ldrb w8, [x0, #0x38] (font box glyph: none skips the marking) */";
}

// Issue #452: a character the font has no glyph for is drawn and measured as the box glyph, read without checking
// for none. No box glyph reads as an empty one (no width, nothing drawn).
std::string font_fallback(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    const char *as = nullptr, *op = nullptr;
    switch (w) {
        case 0x79409800: as = "ldrh w0, [x0, #0x4c]", op = "c->x[0] = LD16(c->x[0] + 0x4c);"; break;
        case 0xaa0003e9: as = "mov x9, x0", op = "c->x[9] = c->x[0];"; break;
        case 0x79409816: as = "ldrh w22, [x0, #0x4c]", op = "c->x[22] = LD16(c->x[0] + 0x4c);"; break;
        case 0x79409c08: as = "ldrh w8, [x0, #0x4e]", op = "c->x[8] = LD16(c->x[0] + 0x4e);"; break;
    }
    check(as != nullptr, a, w);
    return cat("{ static uint8_t empty_glyph_[0x60] __attribute__((aligned(16))); ",
               "if (c->x[0] == 0) c->x[0] = (uint64_t)(uintptr_t)empty_glyph_; } ", op, "  /* ", ax(a), ": ", as,
               " (font fallback glyph: none reads as an empty one) */");
}

// Issue #19: two delegate forwarders read a missing delegate as "nothing to do" (runtime/hle/delegate_null.c).
std::string delegate_forwarder(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xaa0003e1, a, w);  // mov x1, x0
    int slot = a == A("DELEGATE_FORWARDER_SITES_0") ? 0x28 : 0x30;
    return cat("{ extern int rt_delegate_null(Cpu *, int); if (rt_delegate_null(c, ", ax((uint64_t)slot),
               ")) return; c->x[1] = c->x[0]; }", "  /* ", ax(a), ": mov x1, x0 (delegate forwarder: nothing to forward to) */");
}

// ---- Echoes of Wisdom (gen.py --game eow): main's own patches. None of LA's apply (they are LA addresses); the sites
// are the build's own (runtime/game_addresses/eow_<table>.h, set by build_other_patches), each checked by its word.
std::vector<uint64_t> eow_aspect_sites, eow_spot_sites;

// (warp, runtime/hle/warp_other.c) the level-jump request processor (WARP_REQUEST_PROC, x0 = its object, the request at
// +0x10): its `mov x20, x0` tells us where the request is
std::string eow_request(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0xaa0003f4, a, w);  // mov x20, x0
    return cat("{ extern void rt_other_request_holder(uint64_t); rt_other_request_holder(c->x[0]); c->x[20] = c->x[0]; }",
               "  /* ", ax(a), ": mov x20, x0 (level-jump request processor) */");
}

// (blur removal, runtime/hle/qol.c) the renderer's per-frame set-up makes the tilt-shift object (renderer +0x600) once,
// the first time it's reached, as LA's main+0x1071220 does: name copy at +0x58, uniform buffer at +0x50. Its
// `add x19, x23, #0x600` hands qol.c the object.
std::string eow_tilt(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x911802f3, a, w);  // add x19, x23, #0x600
    return cat("{ extern void rt_tilt_obj(uint64_t); c->x[19] = c->x[23] + 0x600; rt_tilt_obj(c->x[19]); }", "  /* ",
               ax(a), ": add x19, x23, #0x600 (tilt-shift set-up: blur removal) */");
}

// (resolution, runtime/nvn/output_scale.c) the game's own dynamic resolution, off - as LA's GAME_DYNRES_SITE. Its frame
// controller (1.0.2: main+0x346530) reads the scaler's enabled byte (+0x480 of its object); on, it turns the GPU timing
// counters into a load figure and steps its 3D a level (1080 - 36 x level lines) after 6 samples over 90% / under 70%
// (1.0.2: main+0x3468c0). It started at 1408x792 and climbed to 1920x1080 on a fast GPU: our scale (Match display maps 792
// lines to the window) then drew the 3D at up to 1.9x the window's pixels (6982x1964 for 5120x1440), new targets at
// each step, and frames over 16.7 ms once our own window step (SMAA, upscale) came on top. Read as 0: it stays at
// 1408x792. LARECOMP_GAME_DYNRES=1 (test): the game's own again.
// (1.0.x: `ldrb w8, [x26, #0x480]`; 1.1.0's object is smaller: `ldrb w8, [x25, #0x360]`)
std::string eow_dynres(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xFFC00000) == 0x39400000, a, w);  // ldrb wT, [xN, #off]
    int rt = (int)(w & 31), rn = (int)((w >> 5) & 31);
    uint32_t off = (w >> 10) & 0xFFF;
    return cat("{ extern int rt_game_dynres(void); c->x[", rt, "] = rt_game_dynres() ? LD8(c->x[", rn, "] + ", ax(off),
               ") : 0; }", "  /* ", ax(a), ": ldrb w", rt, ", [x", rn, ", #", ax(off),
               "] (the game's dynamic resolution: off) */");
}

// (font, as LA's FONT_BOX_GLYPH_SITE, LAS #45) setting up a font (1.0.2: main+0x8ac1c), the game looks up the glyph of
// "□" (U+25A1, its box for a missing character) and marks it (`ldrb w8, [x0, #0x38]` after the lookup) without
// checking for none; its second lookup in the same function does check. A font the game finds no such glyph in (issue
// #81: Windows 10's Yu Gothic, although its cmap lists it; or one set with LARECOMP_FONT) crashed reading 0x38. No
// glyph now skips to the function's end, where the second lookup's check goes.
uint64_t eow_font_box_skip;
std::string eow_font_box_glyph(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x3940e008, a, w);  // ldrb w8, [x0, #0x38]
    return cat("if (c->x[0] == 0) goto L_", hexs(eow_font_box_skip), "; c->x[8] = LD8(c->x[0] + 0x38);", "  /* ", ax(a),
               ": ldrb w8, [x0, #0x38] (font box glyph: none skips the marking) */");
}

// (font, as LA's FONT_FALLBACK_SITES, LAS #452) a character the font has no glyph for is measured and drawn as that same
// "□" (the font's [+0x34]): its width (1.0.2: main+0x8adac), its widths (main+0x8ae5c) and its glyph (main+0x8af2c)
// read the box's glyph without checking for none. With a font whose "□" the game can't use, the first missing
// character crashed there. No box glyph now reads as an empty one (no width, nothing drawn).
std::string eow_font_fallback(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    const char *as = nullptr, *op = nullptr;
    switch (w) {
        case 0x79409800: as = "ldrh w0, [x0, #0x4c]", op = "c->x[0] = LD16(c->x[0] + 0x4c);"; break;
        case 0x39413809: as = "ldrb w9, [x0, #0x4e]", op = "c->x[9] = LD8(c->x[0] + 0x4e);"; break;
        case 0x79409816: as = "ldrh w22, [x0, #0x4c]", op = "c->x[22] = LD16(c->x[0] + 0x4c);"; break;
        case 0x79409c08: as = "ldrh w8, [x0, #0x4e]", op = "c->x[8] = LD16(c->x[0] + 0x4e);"; break;
    }
    check(as != nullptr, a, w);
    return cat("{ static uint8_t empty_glyph_[0x60] __attribute__((aligned(16))); ",
               "if (c->x[0] == 0) c->x[0] = (uint64_t)(uintptr_t)empty_glyph_; } ", op, "  /* ", ax(a), ": ", as,
               " (font fallback glyph: none reads as an empty one) */");
}

// (frame pacing, runtime/nvn/pace.c rt_other_fps_limit) the frame controller's own 30 / 60 fps switch, off: the frame
// time it calls slow, 1/60 s (`movk wD, #0x3c88, lsl #16` after `mov wD, #0x8889`) - in its 30 fps branch (a 12-frame
// window with none slow goes back to 60), its 60 fps branch (slow frames there go to 30) and the flag of a slow frame
// that sends it to 30 the next frame - is the runtime's: 1 s, no frame slow, always 60 (0 with the FPS target at 30:
// every frame slow, its 30 fps mode)
std::string eow_fps_limit(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xFFFFFFE0) == 0x72A79100, a, w);  // movk wD, #0x3c88, lsl #16
    int d = (int)(w & 31);
    return cat("{ extern uint32_t rt_other_fps_limit(void); c->x[", d, "] = rt_other_fps_limit(); }", "  /* ", ax(a),
               ": movk w", d, ", #0x3c88, lsl #16 (1/60 s: a slow frame) */");
}

// (walk speed, runtime/hle/qol.c rt_walk_speed_other) Zelda's move code (1.0.2: main+0x21adf90) loads the top speed of
// her walk / run from its (acceleration, speed) table by how far the stick is pushed (`ldr s8, [x9]`, x19 her actor);
// the runtime scales it by the Gameplay tab's walk speed
std::string eow_walk_speed(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xFFFFFC00) == 0xBD400000, a, w);  // ldr sT, [xN]
    int t = (int)(w & 31), n = (int)((w >> 5) & 31);
    return cat("{ extern float rt_walk_speed_other(uint64_t, float); uint32_t w_ = LD32(c->x[", n, "]); float m_; ",
               "memcpy(&m_, &w_, 4); m_ = rt_walk_speed_other(c->x[19], m_); c->v[", t, "] = 0; memcpy(&c->v[", t, "], &m_, 4); }",
               "  /* ", ax(a), ": ldr s", t, ", [x", n, "] (Zelda's walk speed) */");
}

// (widescreen, runtime/hle/widescreen.c rt_aspect_other) the code builds 16:9 (0x3fe38e39) as
// `movz wD, #0x8e39; movk wD, #0x3fe3, lsl #16`: the movk gets the runtime's aspect instead
std::string eow_aspect(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xFFFFFFE0) == 0x72A7FC60, a, w);  // movk wD, #0x3fe3, lsl #16
    int d = (int)(w & 31), idx = 0;
    while (eow_aspect_sites[idx] != a) idx++;
    return cat("{ extern uint32_t rt_aspect_other(int); c->x[", d, "] = rt_aspect_other(", idx, "); }", "  /* ", ax(a),
               ": movk w", d, ", #0x3fe3, lsl #16 (16:9) */");
}

// (widescreen, runtime/hle/widescreen.c rt_screen_spot) layouts placed at a target's spot on screen (the lock-on
// reticle L_LockOn_00 and the others below): the code works the spot out with the widened camera and turns it into the
// 16:9 layout's units (x 960, y 540 from the centre), then stores it as the root pane's translation,
// `stp sA, sB, [xN, #0x30]` = x, y. The runtime rescales them to the window's shape.
std::string eow_spot(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xFFFF8000) == 0x2D060000, a, w);  // stp sA, sB, [xN, #0x30]
    int ra = (int)(w & 31), rn = (int)((w >> 5) & 31), rb = (int)((w >> 10) & 31), idx = 0;
    while (eow_spot_sites[idx] != a) idx++;
    return cat("{ extern void rt_screen_spot(int site, uint64_t pane, float *xy); float xy_[2]; ",
               "memcpy(&xy_[0], &c->v[", ra, "], 4); memcpy(&xy_[1], &c->v[", rb, "], 4); ",
               "rt_screen_spot(", idx, ", c->x[", rn, "], xy_); memcpy((void *)(uintptr_t)(c->x[", rn, "] + 0x30), xy_, 8); }",
               "  /* ", ax(a), ": stp s", ra, ", s", rb, ", [x", rn, ", #0x30] (a layout at a spot on screen: widescreen) */");
}

// (Text speed, runtime/hle/text_speed.c, as LA's TEXT_RATE_SITE / TEXT_SNAP_SITE) a message pane's update (1.0.2:
// main+0x2695064, every message layout's) works out the frame its text may reach and, while the text animation is
// short of it, plays on by its step (pane+0x100 x pane+0xfc, frames per character); otherwise it puts the frame there.
// Fast reads a larger step; Instant takes the "there" branch at once.
std::string eow_text_snap(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check((w & 0xFF00001F) == 0x5400000A, a, w);  // b.ge
    int64_t imm = (w >> 5) & 0x7FFFF;
    if (imm & (1 << 18)) imm -= 1 << 19;
    return cat("{ extern int rt_text_snap(void); if (rt_text_snap() || COND_GE(c)) goto L_", hexs(a + imm * 4), "; }",
               "  /* ", ax(a), ": b.ge (message text at its frame: Instant goes there at once) */");
}
std::string eow_text_step(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    check(w == 0x2d5f8662, a, w);  // ldp s2, s1, [x19, #0xfc]
    return cat("{ extern uint32_t rt_text_rate(uint32_t); c->v[2] = LD32(c->x[19] + 0xfc); ",
               "c->v[1] = rt_text_rate(LD32(c->x[19] + 0x100)); }", "  /* ", ax(a),
               ": ldp s2, s1, [x19, #0xfc] (a message pane's text step: Fast reads it larger) */");
}

// (debug, GEN_TRACE_STORE_OFF) every `str xT, [xN, #off]` and `stp` whose either slot is at one of these offsets: the
// runtime hears of it (rt_trace_store: site, base, value) - finding where an object is registered
thread_local std::set<int64_t> trace_offs;
std::string trace_reg(int r) { return r == 31 ? "c->sp" : cat("c->x[", r, "]"); }
std::string trace_store(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    std::string base = trace_reg((int)((w >> 5) & 31));
    std::vector<std::pair<int64_t, int>> pairs;
    if ((w & 0xFFC00000) == 0xF9000000) {
        pairs.push_back({(int64_t)((w >> 10) & 0xFFF) * 8, (int)(w & 31)});
    } else {  // stp (signed offset)
        int64_t imm = (w >> 15) & 0x7F, off = (imm & 64 ? imm - 128 : imm) * 8;
        pairs.push_back({off, (int)(w & 31)});
        pairs.push_back({off + 8, (int)((w >> 10) & 31)});
    }
    auto val = [](int r) { return r == 31 ? std::string("0ull") : trace_reg(r); };
    std::string body, calls;
    for (auto &p : pairs) body += cat("*(uint64_t *)(uintptr_t)(", base, " + ", (long long)p.first, ") = ", val(p.second), "; ");
    body += "uint64_t b_ = " + base + "; ";
    for (auto &p : pairs)
        if (trace_offs.count(p.first))
            calls += cat("rt_trace_store(", ax(a), "ull, b_ + ", (long long)p.first, ", ", val(p.second), "); ");
    return "{ extern void rt_trace_store(uint64_t, uint64_t, uint64_t); " + body + calls + "}" + "  /* " + ax(a) +
           ": traced store */";
}

}  // namespace

PatchSet build_patches(const std::string &version_key) {
    PATCH_ADDRESSES = &address_table(version_key);
    T = Tables();
    PatchSet ps;
    auto &P = ps.patches;
    auto set = [&](uint64_t a, PatchFn f) { P[a] = f; };

    T.aspect_sites = {};
    for (int i = 0; i < 6; i++) T.aspect_sites[A(("ASPECT_SITES_" + std::to_string(i)).c_str())] = i;
    for (auto &e : T.aspect_sites) set(e.first, aspect_load);

    set(A("CULL_ASPECT"), cull_aspect);

    T.fovy_sites[A("FOVY_SITES_0")] = {0xbd4566e0, 23};
    T.fovy_sites[A("FOVY_SITES_1")] = {0xbd456768, 27};
    for (auto &e : T.fovy_sites) set(e.first, fovy_load);

    T.skysea_box_sites[A("SKYSEA_BOX_MAX_SITE")] = {0x3dc0bae1, 0x2e0, "1.0"};
    T.skysea_box_sites[A("SKYSEA_BOX_MIN_SITE")] = {0x3dc0b6e2, 0x2d0, "-1.0"};
    for (auto &e : T.skysea_box_sites) set(e.first, skysea_box);

    set(A("INDOOR_SITE"), indoor);

    T.warp_request_sites[A("WARP_REQUEST_SITES_0")] = 20;
    T.warp_request_sites[A("WARP_REQUEST_SITES_1")] = 19;
    for (auto &e : T.warp_request_sites) set(e.first, warp_request);


    for (const char *n : {"DAMAGE_LSL_SITES_0", "DAMAGE_LSL_SITES_1", "DAMAGE_LSL_SITES_2"}) set(A(n), damage_lsl);
    set(A("DAMAGE_FIXED_SITE"), damage_fixed);

    set(A("ITEMS_PAGE_SITE"), items_page);
    set(A("PAUSE_MENU_SITE"), pause_menu);
    set(A("ITEMS_NAV_SITE"), items_nav);
    set(A("FILE_SELECT_NAV_SITE"), file_select_nav);
    set(A("MAP_PAGE_SITE"), map_page);
    set(A("HUD_HEARTS_SITE"), hud_hearts);
    set(A("DGN_MAP_SITE"), dgn_map);
    set(A("RES_NAME_SITE"), res_name);
    set(A("FRAME_STEPS_SITE"), frame_steps);
    set(A("GAME_DYNRES_SITE"), game_dynres);
    set(A("GAME_DYNRES_INIT_SITE"), game_dynres_init);

    std::vector<uint64_t> y_test;
    for (int i = 0; i < 12; i++) y_test.push_back(A(("EQUIP_Y_TEST_SITES_" + std::to_string(i)).c_str()));
    for (int i = 0; i < 12; i++) T.equip_y_read_sites.push_back(A(("EQUIP_Y_READ_SITES_" + std::to_string(i)).c_str()));
    for (uint64_t a : y_test) set(a, equip_y_test);
    for (uint64_t a : T.equip_y_read_sites) set(a, equip_y_read);

    set(A("BOSS_SPAWN_SITE"), boss_spawn);
    set(A("HOOKSHOT_ATTR_SITE"), hookshot_attr);
    set(A("HOOKSHOT_DIR_SITE"), hookshot_dir);
    set(A("SNAP_DIR_SITE"), snap_dir);

    T.walk_speed_sites[A("WALK_SPEED_SITES_0")] = {19, 0};
    T.walk_speed_sites[A("WALK_SPEED_SITES_1")] = {19, 1};
    T.walk_speed_sites[A("WALK_SPEED_SITES_2")] = {20, 2};
    T.walk_speed_sites[A("WALK_SPEED_SITES_3")] = {20, 3};
    for (auto &e : T.walk_speed_sites) set(e.first, walk_speed);

    set(A("WIND_PUSH_SITE"), wind_push);
    set(A("WALK_ANIM_SITE_0"), walk_anim);
    set(A("WALK_ANIM_SITE_1"), shield_anim);
    set(A("BUFF_REPLACE_SITE"), buff_replace);
    set(A("TILT_INIT_SITE"), tilt_init);
    set(A("MISSING_STRING_SITE"), missing_string);
    set(A("MISSING_FLOAT_SITE"), missing_float);



    T.no_handler_sites[A("NO_HANDLER_SITES_0")] = {0x321d03e0, at("goto L_@NO_HANDLER_CATCH@;"),
                                                   "mov w0, #8 (bad_function_call: to the catch block)"};
    T.no_handler_sites[A("NO_HANDLER_SITES_1")] = {0x940e8868, "", "bl __cxa_begin_catch (skipped)"};
    T.no_handler_sites[A("NO_HANDLER_SITES_2")] = {0x940e887b, "", "bl __cxa_end_catch (skipped)"};
    for (auto &e : T.no_handler_sites) set(e.first, no_handler);

    set(A("PROMPT_POS_SITE"), prompt_pos);
    set(A("FONT_BOX_GLYPH_SITE"), font_box_glyph);
    for (const char *n : {"FONT_FALLBACK_SITES_0", "FONT_FALLBACK_SITES_1", "FONT_FALLBACK_SITES_2", "FONT_FALLBACK_SITES_3"})
        set(A(n), font_fallback);
    for (const char *n : {"DELEGATE_FORWARDER_SITES_0", "DELEGATE_FORWARDER_SITES_1"}) set(A(n), delegate_forwarder);

    // ---- hook sites: the instruction stays as it is; just before it the runtime's rt_hook (runtime/hle/hooks.c) is
    // asked what to do - 0 run it, 1 the hook did it all, 2.. jump to the site's first.. target (each a label in its
    // function). The game code they generate never changes when a hook's behaviour does: only a new site needs the
    // game code rebuilt. New game-code changes go here, as a hook, unless they can't.
    // Power-up music (powerup_music.c), issues #19, #41, #183, #314, #349, #681: see the address tables' names and the
    // runtime files for each.
    auto &H = ps.hooks;
    auto hook = [&](const char *site, uint32_t word, std::vector<const char *> targets) {
        Hook h;
        h.word = word;
        for (const char *t : targets) h.targets.push_back(A(t));
        H[A(site)] = h;
    };
    hook("BUFF_MUSIC_PICKUP_SITE", 0x97ccd77b, {});            // bl main+0xaf560: Guardian Acorn / Piece of Power music
    hook("BUFF_MUSIC_FLAGS_SITES_0", 0xb95b8d15, {});          // ldr w21, [x8, #0x1b8c]: music update, power-up sound flag
    hook("BUFF_MUSIC_FLAGS_SITES_1", 0xb95b8d14, {});          // ldr w20: zone music
    hook("BUFF_MUSIC_FLAGS_SITES_2", 0xb95b8d15, {});          // event music
    hook("BUFF_MUSIC_FLAGS_SITES_3", 0xb95b8d15, {});          // power-up presentation
    hook("EMPTY_HANDLER_SITE", 0x9400005e, {"EMPTY_HANDLER_CATCH"});  // an empty event handler, as its catch (#41)
    hook("CHOICE_COUNT_SITE", 0xb91cc668, {});                 // a question's answer count (#183)
    hook("FRAME_JOB_KICKOFF_SITES_0", 0x910782d3, {});         // frame job kick-off, previous finish first (#19)
    hook("FRAME_JOB_KICKOFF_SITES_1", 0x910782d3, {});
    hook("FRAME_JOB_KICKOFF_SITES_2", 0x910782d3, {});
    hook("FRAME_JOB_KICKOFF_SITES_3", 0x910782b3, {});
    hook("FRAME_JOB_FINISH_SITE", 0xf9400008, {});             // frame job finish (debug delay)
    hook("OWNER_CALL_NOTIFY_SITE", 0x9100e2a0, {});            // owner-thread call done, the caller is waiting first
    hook("SHAPE_SIM_SITES_0", 0xaa0003f4, {"SHAPE_SIM_SKIP_0"});  // PhysX shape change without its sim object (#314)
    hook("SHAPE_SIM_SITES_1", 0xaa0003e1, {"SHAPE_SIM_SKIP_1"});
    hook("EFFECT_BONE_SITE", 0xf9402ac0, {"EFFECT_BONE_SKIP"});  // a bone-following effect without its bone (#349)
    hook("TEXT_RATE_SITE", 0xb9028408, {});                    // a message pane's text step (#681)
    hook("TEXT_SNAP_SITE", 0x540002cb, {});                    // message text short of the page's end (#681)
    return ps;
}


// 「金手指」 (Golden) tab (runtime/ui/golden.mm, runtime/hle/cheats_golden.c): Echoes of Wisdom 1.1.0's sites, the
// ones the EOW-Assist mod hooks. Each replaces the game instruction with the runtime call and then goes on at the
// instruction after it, as the game would.
std::string eow_golden_rupee_add(Module &m, uint64_t a) {  // add wD, wD, wM: rupees picked up × 2..5
    uint32_t w = m.image_word(a);
    check((w & 0xFFE0FC00u) == 0x0B000000u && (w & 31) == ((w >> 5) & 31), a, w);
    int d = (int)(w & 31), rm = (int)((w >> 16) & 31);
    return cat("{ extern uint32_t rt_golden_rupee(uint32_t); c->x[", d, "] = (uint32_t)c->x[", d, "] + rt_golden_rupee(",
               "(uint32_t)c->x[", rm, "]); }  /* ", ax(a), ": add w", d, ", w", d, ", w", rm, " (rupee gained) */");
}
std::string eow_golden_rupee_madd(Module &m, uint64_t a) {  // madd wD, wN, wM, wA: rupees gained × count × 2..5
    uint32_t w = m.image_word(a);
    check((w & 0xFFE08000u) == 0x1B000000u, a, w);
    int d = (int)(w & 31), rn = (int)((w >> 5) & 31), ra = (int)((w >> 10) & 31), rm = (int)((w >> 16) & 31);
    return cat("{ extern uint32_t rt_golden_rupee(uint32_t); c->x[", d, "] = rt_golden_rupee((uint32_t)c->x[", rn,
               "] * (uint32_t)c->x[", rm, "]) + (uint32_t)c->x[", ra, "]; }  /* ", ax(a), ": madd (rupees gained) */");
}
std::string eow_golden_item_add(Module &m, uint64_t a) {  // and w10, w10, #0xff: item count picked up × 2..5
    uint32_t w = m.image_word(a);
    check(w == 0x12001D4Au, a, w);
    return cat("{ extern uint32_t rt_golden_item_extra(uint32_t); c->x[10] = ((uint32_t)c->x[10] + ",
               "rt_golden_item_extra((uint32_t)c->x[21])) & 0xff; }  /* ", ax(a), ": and w10, w10, #0xff (item count) */");
}
std::string eow_golden_move(Module &m, uint64_t a) {  // fmov s9, #1.0: move speed multiplier
    uint32_t w = m.image_word(a);
    check(w == 0x1E2E1009u, a, w);
    return cat("{ extern float rt_golden_move_speed(void); float f_ = rt_golden_move_speed(); c->v[9] = 0; ",
               "memcpy(&c->v[9], &f_, 4); }  /* ", ax(a), ": fmov s9, #1.0 (move speed) */");
}
std::string eow_golden_swim(Module &m, uint64_t a) {  // fmul s10, s2, s3: swim speed × 1.5
    uint32_t w = m.image_word(a);
    check(w == 0x1E23084Au, a, w);
    return cat("{ extern float rt_golden_swim(float); float a_, b_; memcpy(&a_, &c->v[2], 4); memcpy(&b_, &c->v[3], 4); ",
               "float r_ = rt_golden_swim(a_ * b_); c->v[10] = 0; memcpy(&c->v[10], &r_, 4); }  /* ", ax(a),
               ": fmul s10, s2, s3 (swim speed) */");
}
std::string eow_golden_sword_beam(Module &m, uint64_t a) {  // cmp w9, w10: the sword beam's full-health test
    uint32_t w = m.image_word(a);
    check(w == 0x6B0A013Fu, a, w);
    return cat("{ extern int rt_golden_sword_beam(void); if (rt_golden_sword_beam()) c->nzcv = 0; ",
               "else (void)subs32(c, (uint32_t)c->x[9], (uint32_t)c->x[10]); }  /* ", ax(a),
               ": cmp w9, w10 (sword beam needs full health) */");
}
std::string eow_golden_heal(Module &m, uint64_t a) {  // add w9, w9, wM: bed rest's healing × 2 / × 4
    uint32_t w = m.image_word(a);
    check((w & 0xFFE0FC00u) == 0x0B000000u && (w & 31) == 9 && ((w >> 5) & 31) == 9, a, w);
    int rm = (int)((w >> 16) & 31);
    return cat("{ extern uint32_t rt_golden_heal(uint32_t); c->x[9] = (uint32_t)c->x[9] + rt_golden_heal(",
               "(uint32_t)c->x[", rm, "]); }  /* ", ax(a), ": add w9, w9, w", rm, " (bed rest healing) */");
}
std::string eow_golden_damage(Module &m, uint64_t a) {  // sub w8, w8, w22: damage taken
    uint32_t w = m.image_word(a);
    check(w == 0x4B160108u, a, w);
    return cat("{ extern uint32_t rt_golden_damage(uint32_t); c->x[8] = (uint32_t)c->x[8] - rt_golden_damage(",
               "(uint32_t)c->x[22]); }  /* ", ax(a), ": sub w8, w8, w22 (damage taken) */");
}


// ---- 「金手指」 part 2: the sites the EOW-Assist mod hooks for the remaining options ----
std::string eow_golden_echo_cost(Module &m, uint64_t a) {  // summoning an echo: the cost the game worked out
    uint32_t w = m.image_word(a);
    if (a == A("GOLDEN_ECHO_COST_0")) {  // ldr x11, [x23, #8]
        check(w == 0xF94006EBu, a, w);
        return "{ extern uint32_t rt_golden_echo_cost(uint32_t); c->x[8] = (uint32_t)rt_golden_echo_cost((uint32_t)c->x[8]); "
               "c->x[11] = LD64(c->x[23] + 8); }  /* echo cost site 0 */";
    }
    if (a == A("GOLDEN_ECHO_COST_1")) {  // ldr x9, [x23, #8]
        check(w == 0xF94006E9u, a, w);
        return "{ extern uint32_t rt_golden_echo_cost(uint32_t); c->x[24] = (uint32_t)rt_golden_echo_cost((uint32_t)c->x[24]); "
               "c->x[9] = LD64(c->x[23] + 8); }  /* echo cost site 1 */";
    }
    if (a == A("GOLDEN_ECHO_COST_2")) {  // ldr x22, [x21, #8]
        check(w == 0xF94006B6u, a, w);
        return "{ extern uint32_t rt_golden_echo_cost(uint32_t); c->x[23] = (uint32_t)rt_golden_echo_cost((uint32_t)c->x[23]); "
               "c->x[22] = LD64(c->x[21] + 8); }  /* echo cost site 2 */";
    }
    check(w == 0x91004269u, a, w);  // add x9, x19, #0x10
    return "{ extern uint32_t rt_golden_echo_cost(uint32_t); ST32(c->x[20], rt_golden_echo_cost(LD32(c->x[20]))); "
           "c->x[9] = c->x[19] + 0x10; }  /* 0x26a8d30: add x9, x19, #0x10 (echo cost) */";
}
std::string eow_golden_echo_limit_reset(Module &m, uint64_t a) {  // strb w8, [x29, #0x1c]
    uint32_t w = m.image_word(a);
    check(w == 0x390073A8u, a, w);
    return "{ extern void rt_golden_echo_reset(void); ST8(c->x[29] + 0x1c, (uint8_t)c->x[8]); rt_golden_echo_reset(); }";
}
std::string eow_golden_echo_limit_reg(Module &m, uint64_t a) {  // ldrb w9, [x23, #0x45]
    uint32_t w = m.image_word(a);
    check(w == 0x394116E9u, a, w);
    return "{ extern void rt_golden_echo_add(uint64_t); rt_golden_echo_add(c->x[23]); c->x[9] = LD8(c->x[23] + 0x45); }";
}
std::string eow_golden_echo_limit_unreg(Module &m, uint64_t a) {  // ldr x0, [x0, #0x3e0]
    uint32_t w = m.image_word(a);
    check(w == 0xF941F000u, a, w);
    return "{ extern void rt_golden_echo_remove(uint64_t); rt_golden_echo_remove(c->x[19]); c->x[0] = LD64(c->x[0] + 0x3e0); }";
}
std::string eow_golden_echo_limit_site(Module &m, uint64_t a) {  // ldrb w28, [x26, #0x3a]
    uint32_t w = m.image_word(a);
    check(w == 0x3940EB5Cu, a, w);
    return "{ extern uint32_t rt_golden_echo_limit(uint64_t, uint64_t, uint32_t); "
           "c->x[28] = rt_golden_echo_limit(c->x[26], c->x[19], LD8(c->x[26] + 0x3a)); }";
}
std::string eow_golden_bind_store(Module &m, uint64_t a) {  // str x9, [x19, x8]
    uint32_t w = m.image_word(a);
    check(w == 0xF8286A69u, a, w);
    return "{ extern void rt_golden_bind_store(uint64_t, uint64_t, uint64_t); "
           "rt_golden_bind_store(c->x[19], c->x[8], c->x[9]); }";
}
std::string eow_golden_bind_load(Module &m, uint64_t a) {  // ldr s0, [x20, #0x1018]
    uint32_t w = m.image_word(a);
    check(w == 0xBD501A80u, a, w);
    return "{ extern float rt_golden_bind_load(uint64_t); float f_ = rt_golden_bind_load(c->x[20]); "
           "c->v[0] = 0; memcpy(&c->v[0], &f_, 4); }";
}
std::string eow_golden_oxygen(Module &m, uint64_t a) {  // fsub s1, s2, s1
    uint32_t w = m.image_word(a);
    check(w == 0x1E213841u, a, w);
    return "{ extern float rt_golden_oxygen(float, float); float u_, t_, r_; memcpy(&u_, &c->v[1], 4); "
           "memcpy(&t_, &c->v[2], 4); r_ = rt_golden_oxygen(u_, t_); c->v[1] = 0; memcpy(&c->v[1], &r_, 4); }";
}
std::string eow_golden_sword_energy(Module &m, uint64_t a) {  // fmsub s0, s8, s0, s1
    uint32_t w = m.image_word(a);
    check(w == 0x1F008500u, a, w);
    return "{ extern float rt_golden_sword_energy(float, float, float); float u_, r_, n_, o_; "
           "memcpy(&u_, &c->v[0], 4); memcpy(&r_, &c->v[8], 4); memcpy(&n_, &c->v[1], 4); "
           "o_ = rt_golden_sword_energy(u_, r_, n_); c->v[0] = 0; memcpy(&c->v[0], &o_, 4); }";
}
std::string eow_golden_sword_attack(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    int rt = a == A("GOLDEN_SWORD_ATTACK_0") ? 3 : 0;
    check(w == (0x1E270000u | (uint32_t)(rt == 3 ? 10 : 8) << 5 | (uint32_t)rt), a, w);
    return cat("{ extern float rt_golden_sword_attack(void); float f_ = rt_golden_sword_attack(); c->v[", rt,
               "] = 0; memcpy(&c->v[", rt, "], &f_, 4); }");
}
std::string eow_golden_sword_charge(Module &m, uint64_t a) {  // fcmp s0, s1
    uint32_t w = m.image_word(a);
    check(w == 0x1E212000u, a, w);
    return "{ extern uint64_t rt_golden_sword_charge(float, float); float a_, b_; memcpy(&a_, &c->v[0], 4); "
           "memcpy(&b_, &c->v[1], 4); c->nzcv = rt_golden_sword_charge(a_, b_); }";
}
std::string eow_golden_ice(Module &m, uint64_t a) {  // cmp w8, #0x11
    uint32_t w = m.image_word(a);
    check(w == 0x7100451Fu, a, w);
    return "{ extern int rt_golden_ice(void); if (rt_golden_ice()) c->nzcv = 0; "
           "else (void)subs32(c, (uint32_t)c->x[8], 0x11); }";
}
std::string eow_golden_timer(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    if (a == A("GOLDEN_TIMER_0")) {  // ldp x10, x11, [x11, #8]
        check(w == 0xA940AD6Au, a, w);
        return "{ extern uint64_t rt_golden_timer(uint64_t, uint64_t); uint64_t p_ = c->x[11]; c->x[10] = LD64(p_ + 8); "
               "c->x[11] = rt_golden_timer(c->x[10], LD64(p_ + 16)); }";
    }
    if (a == A("GOLDEN_TIMER_1")) {  // ldp x8, x9, [x9, #8]
        check(w == 0xA940A528u, a, w);
        return "{ extern uint64_t rt_golden_timer(uint64_t, uint64_t); uint64_t p_ = c->x[9]; c->x[8] = LD64(p_ + 8); "
               "c->x[9] = rt_golden_timer(c->x[8], LD64(p_ + 16)); }";
    }
    check(w == 0xA940A408u, a, w);  // ldp x8, x9, [x0, #8]
    return "{ extern uint64_t rt_golden_timer(uint64_t, uint64_t); uint64_t p_ = c->x[0]; c->x[8] = LD64(p_ + 8); "
           "c->x[9] = rt_golden_timer(c->x[8], LD64(p_ + 16)); }";
}
std::string eow_golden_horse(Module &m, uint64_t a) {
    uint32_t w = m.image_word(a);
    if (a == A("GOLDEN_HORSE_0")) {  // ldr w8, [x8, #0x604]
        check(w == 0xB9460508u, a, w);
        return "{ extern int rt_golden_horse(void); extern void rt_golden_horse_flag(int); uint64_t o_ = c->x[8]; "
               "if (rt_golden_horse()) { uint32_t s_ = LD8(o_ + 0x588); if (s_ >= 2 && s_ <= 4) rt_golden_horse_flag(1); } "
               "c->x[8] = LD32(o_ + 0x604); }";
    }
    if (a == A("GOLDEN_HORSE_1")) {  // strb w22, [x8, #0x58a]
        check(w == 0x39162916u, a, w);
        return "{ extern int rt_golden_horse(void); extern void rt_golden_horse_flag(int); "
               "if (rt_golden_horse()) rt_golden_horse_flag(1); ST8(c->x[8] + 0x58a, (uint8_t)c->x[22]); }";
    }
    if (a == A("GOLDEN_HORSE_2")) {  // strb w8, [x19, #0x4ba]
        check(w == 0x3912EA68u, a, w);
        return "{ extern int rt_golden_horse(void); extern int rt_golden_horse_peek(void); int skip_ = 0; "
               "if (rt_golden_horse() && rt_golden_horse_peek()) skip_ = 1; "
               "if (!skip_) ST8(c->x[19] + 0x4ba, (uint8_t)c->x[8]); }";
    }
    if (a == A("GOLDEN_HORSE_3")) {  // fadd s0, s0, s1
        check(w == 0x1E212800u, a, w);
        return "{ extern int rt_golden_horse(void); extern int rt_golden_horse_take(void); int add_ = 1; "
               "if (rt_golden_horse()) { int old_ = rt_golden_horse_take(); if (old_ && LD8(c->x[19] + 8) == 1) add_ = 0; } "
               "if (add_) { float a_, b_; memcpy(&a_, &c->v[0], 4); memcpy(&b_, &c->v[1], 4); a_ += b_; c->v[0] = 0; "
               "memcpy(&c->v[0], &a_, 4); } }";
    }
    check(w == 0x1F018800u, a, w);  // fmsub s0, s0, s1, s2
    return "{ extern int rt_golden_horse(void); if (rt_golden_horse()) { c->v[0] = c->v[2]; } else { float a_, b_, c_, r_; "
           "memcpy(&a_, &c->v[0], 4); memcpy(&b_, &c->v[1], 4); memcpy(&c_, &c->v[2], 4); r_ = c_ - a_ * b_; "
           "c->v[0] = 0; memcpy(&c->v[0], &r_, 4); } }";
}
std::string eow_golden_guard_knock(Module &m, uint64_t a) {  // cmp w8, #1
    uint32_t w = m.image_word(a);
    check(w == 0x7100051Fu, a, w);
    return "{ extern int rt_golden_guard(void); if (rt_golden_guard() == 3) c->nzcv = 0; "
           "else (void)subs32(c, (uint32_t)c->x[8], 1); }";
}

void build_other_patches(const std::string &game, const AddressTable *t, Module &m, PatchSet &ps,
                         std::map<uint64_t, uint32_t> &optnone) {
    if (m.name != "main" || !t) return;
    auto &P = ps.patches;
    auto T = [&](const char *name) {
        auto it = t->find(name);
        if (it == t->end()) throw GenError(std::string("KeyError: ") + name);
        return it->second;
    };
    if (game == "eow") {
        // (optnone) a 25 500-line function behind a data table (1.0.2: main+0x3d85e90), never entered in 4 200 frames
        // of start, file load and play (LARECOMP_FNPROF); at -O1 it took 30+ minutes to compile
        optnone[T("OPTNONE_TABLE_FN")] = 0xa9ba7bfd;  // stp x29, x30, [sp, #-0x60]!
        // a 27 300-line function called once while the game starts (LARECOMP_FNPROF: once in boot to the overworld);
        // at -O2 it took 8 minutes on a Mac and 30+ on a Snapdragon 865 (Android builds it on the phone)
        optnone[T("OPTNONE_SLOW_FN")] = 0xa9ba7bfd;  // stp x29, x30, [sp, #-0x60]!
        for (auto &e : optnone) {
            uint32_t got = m.image_word(e.first);
            if (got != e.second)
                throw GenError("AssertionError: OPTNONE " + ax(e.first) + ": " + ax(got) + ", not " + ax(e.second));
        }
        P[T("REQUEST_SITE")] = eow_request;
        P[T("TILT_SITE")] = eow_tilt;
        P[T("DYNRES_SITE")] = eow_dynres;
        P[T("FPS_LIMIT_30_SITE")] = eow_fps_limit;
        P[T("FPS_LIMIT_60_SITE")] = eow_fps_limit;
        P[T("FPS_LIMIT_FLAG_SITE")] = eow_fps_limit;
        P[T("WALK_SPEED_SITE")] = eow_walk_speed;
        eow_font_box_skip = T("FONT_BOX_GLYPH_SKIP");
        P[T("FONT_BOX_GLYPH_SITE")] = eow_font_box_glyph;
        P[T("TEXT_SNAP_SITE")] = eow_text_snap;
        P[T("TEXT_STEP_SITE")] = eow_text_step;
        for (const char *n : {"FONT_FALLBACK_SITE_0", "FONT_FALLBACK_SITE_1", "FONT_FALLBACK_SITE_2", "FONT_FALLBACK_SITE_3"})
            P[T(n)] = eow_font_fallback;
        // (in name order, as gen.py: the index is the site's number for the runtime)
        eow_aspect_sites.clear(), eow_spot_sites.clear();
        for (auto &e : *t) {
            if (!e.first.compare(0, 12, "ASPECT_SITE_")) eow_aspect_sites.push_back(e.second);
            if (!e.first.compare(0, 10, "SPOT_SITE_")) eow_spot_sites.push_back(e.second);
        }
        for (uint64_t a : eow_aspect_sites)  // (0x0: not in this build; the others keep their number)
            if (a) P[a] = eow_aspect;
        for (uint64_t a : eow_spot_sites)
            if (a) P[a] = eow_spot;
        // (right-to-left text, runtime/arabic.cpp) hooks in the font code: the text reader's `mov w0, w8`, and calls,
        // each checked to be a `bl` of the function the runtime takes it for. This game's only hooks: rt_hook
        // (runtime/hle/hooks.c) hands every site to arabic.cpp.
        ps.hooks[T("ARABIC_READ_SITE")] = {0x2a0803e0, {}};
        auto call = [&](const char *site, const char *fn) {
            uint64_t a = T(site);
            ps.hooks[a] = {0x94000000u | (uint32_t)((int64_t)(T(fn) - a) >> 2 & 0x3FFFFFF), {}};
        };
        call("ARABIC_GLYPH_SITE", "ARABIC_CHAR_PRINT");
        call("ARABIC_PRINT_SITE", "ARABIC_PRINT_IMPL");
        call("ARABIC_PRINT_LINES_SITE", "ARABIC_PRINT_IMPL");
        call("ARABIC_BEGIN_SITE", "ARABIC_START_PRINT");
        call("ARABIC_END_SITE", "ARABIC_END_PRINT");
        call("ARABIC_REGISTER_SITE", "ARABIC_REGISTER_CHAR");
        call("ARABIC_REGISTER_UTF8_SITE", "ARABIC_REGISTER_CHAR");
        call("ARABIC_BULK_SITE", "ARABIC_REGISTER_BULK");
        // 「金手指」 (runtime/ui/golden.mm, runtime/hle/cheats_golden.c): Echoes of Wisdom 1.1.0 only; the other
        // builds' tables hold 0x0 for these names
        struct GoldenPatch { const char *name; std::string (*fn)(Module &, uint64_t); };
        static const GoldenPatch golden_patches[] = {
            {"GOLDEN_RUPEE_ADD_0", eow_golden_rupee_add}, {"GOLDEN_RUPEE_ADD_1", eow_golden_rupee_add},
            {"GOLDEN_RUPEE_ADD_2", eow_golden_rupee_add}, {"GOLDEN_RUPEE_MADD", eow_golden_rupee_madd},
            {"GOLDEN_ITEM_ADD_0", eow_golden_item_add},  {"GOLDEN_ITEM_ADD_1", eow_golden_item_add},
            {"GOLDEN_MOVE_SPEED", eow_golden_move},      {"GOLDEN_SWIM_SPEED", eow_golden_swim},
            {"GOLDEN_SWORD_BEAM", eow_golden_sword_beam}, {"GOLDEN_HEAL", eow_golden_heal},
            {"GOLDEN_DAMAGE", eow_golden_damage},
            {"GOLDEN_ECHO_COST_0", eow_golden_echo_cost}, {"GOLDEN_ECHO_COST_1", eow_golden_echo_cost},
            {"GOLDEN_ECHO_COST_2", eow_golden_echo_cost}, {"GOLDEN_ECHO_COST_3", eow_golden_echo_cost},
            {"GOLDEN_ECHO_LIMIT_RESET", eow_golden_echo_limit_reset},
            {"GOLDEN_ECHO_LIMIT_REG", eow_golden_echo_limit_reg},
            {"GOLDEN_ECHO_LIMIT_UNREG", eow_golden_echo_limit_unreg},
            {"GOLDEN_ECHO_LIMIT_SITE", eow_golden_echo_limit_site},
            {"GOLDEN_BIND_STORE", eow_golden_bind_store}, {"GOLDEN_BIND_LOAD", eow_golden_bind_load},
            {"GOLDEN_OXYGEN", eow_golden_oxygen}, {"GOLDEN_SWORD_ENERGY", eow_golden_sword_energy},
            {"GOLDEN_SWORD_ATTACK_0", eow_golden_sword_attack}, {"GOLDEN_SWORD_ATTACK_1", eow_golden_sword_attack},
            {"GOLDEN_SWORD_CHARGE_0", eow_golden_sword_charge}, {"GOLDEN_SWORD_CHARGE_1", eow_golden_sword_charge},
            {"GOLDEN_SWORD_CHARGE_2", eow_golden_sword_charge}, {"GOLDEN_SWORD_CHARGE_3", eow_golden_sword_charge},
            {"GOLDEN_ICE", eow_golden_ice},
            {"GOLDEN_TIMER_0", eow_golden_timer}, {"GOLDEN_TIMER_1", eow_golden_timer}, {"GOLDEN_TIMER_2", eow_golden_timer},
            {"GOLDEN_HORSE_0", eow_golden_horse}, {"GOLDEN_HORSE_1", eow_golden_horse},
            {"GOLDEN_HORSE_2", eow_golden_horse}, {"GOLDEN_HORSE_3", eow_golden_horse},
            {"GOLDEN_HORSE_4", eow_golden_horse}, {"GOLDEN_HORSE_5", eow_golden_horse},
            {"GOLDEN_HORSE_6", eow_golden_horse}, {"GOLDEN_GUARD_KNOCK", eow_golden_guard_knock},
        };
        for (const GoldenPatch &g : golden_patches)
            if (T(g.name) != 0) P[T(g.name)] = g.fn;
    }
}

int add_trace_store_patches(Module &m, PatchSet &ps, const char *list) {
    trace_offs.clear();
    for (const char *p = list; *p;) {
        char *e;
        trace_offs.insert(strtoll(p, &e, 0));
        if (e == p) throw GenError(std::string("GEN_TRACE_STORE_OFF: bad offset list ") + list);
        p = *e == ',' ? e + 1 : e;
    }
    int n = 0;
    for (size_t i = 0; i < m.words.size(); i++) {
        uint32_t w = m.words[i];
        uint32_t rn = (w >> 5) & 31;
        if ((w & 0xFFC00000) == 0xF9000000 && trace_offs.count((int64_t)((w >> 10) & 0xFFF) * 8) && rn != (w & 31)) {
            ps.patches[m.lo + i * 4] = trace_store;
            n++;
        } else if ((w & 0xFFC00000) == 0xA9000000) {
            int64_t imm = (w >> 15) & 0x7F, off = (imm & 64 ? imm - 128 : imm) * 8;
            if ((trace_offs.count(off) || trace_offs.count(off + 8)) && rn != (w & 31) && rn != ((w >> 10) & 31)) {
                ps.patches[m.lo + i * 4] = trace_store;
                n++;
            }
        }
    }
    return n;
}

std::string trace_store_offsets_text() {
    std::vector<std::string> v;
    for (int64_t o : trace_offs) v.push_back(o < 0 ? "-0x" + hexs((uint64_t)-o) : "0x" + hexs((uint64_t)o));
    std::sort(v.begin(), v.end());
    std::string s = "[";
    for (size_t i = 0; i < v.size(); i++) s += (i ? ", '" : "'") + v[i] + "'";
    return s + "]";
}

}  // namespace lasgen
