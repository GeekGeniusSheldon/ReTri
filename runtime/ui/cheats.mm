// Cheats tab: toggles applied to the live save every frame while a save is loaded (layout: notes/save_format.md),
// plus one-shot buttons. Settings persist in larecomp.ini (g_settings.cheat_*).
#include "../game_addresses.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"
#include "i18n.h"
#include "option_rows.h"

extern "C" {
#include "../hle.h"
#include "../settings.h"
int game_in_play(void);
void hud_hearts_refresh(void);
}

// GA(LIVE_SAVE): main + 0x1CBB220
template <typename T> static T &F(uint32_t off) { return *(T *)(uintptr_t)(GA(LIVE_SAVE) + off); }

enum : uint32_t {
    RUPEES = 0x5540, HP = 0x5544, PIECES = 0x5550, CONTAINERS = 0x5558, UPGRADES = 0x555C, BOMBS = 0x555E,
    ARROWS = 0x555F, POWDER = 0x5560, ITEMS = 0x5568,
};

static int max_hp(void) {  // quarter-hearts, as GetMaxHealth() computes it
    return 12 + 4 * (__builtin_popcount(F<uint16_t>(CONTAINERS) & 0x1FF) + __builtin_popcountll(F<uint64_t>(PIECES)) / 4);
}

// Link's health and its maximum, in quarter-hearts (controller light: runtime/hle/input.c). Only while game_in_play().
extern "C" int cheats_link_health(int *max) {
    *max = max_hp();
    return F<int16_t>(HP);
}

static void fill_ammo(uint32_t count_off, int item_bit, int up_bit, int base_cap) {
    if (!((F<uint32_t>(ITEMS) >> item_bit) & 1)) return;  // only bags Link owns
    int cap = ((F<uint8_t>(UPGRADES) >> up_bit) & 1) ? base_cap * 2 : base_cap;
    if (F<uint8_t>(count_off) != cap) F<uint8_t>(count_off) = (uint8_t)cap;
}

// Once per presented frame (render thread), from save_editor_frame (LA's; Echoes of Wisdom's: cheats_other.c).
extern "C" void cheats_frame(void) {
    if (!game_in_play()) return;
    static int env = -1;  // LARECOMP_CHEATS=hearts,ammo,rupees: force on for tests (not saved)
    if (env < 0) {
        const char *e = getenv("LARECOMP_CHEATS");
        env = e != NULL;
        if (e) {
            g_settings.cheat_hearts |= strstr(e, "hearts") != NULL;
            g_settings.cheat_ammo |= strstr(e, "ammo") != NULL;
            g_settings.cheat_rupees |= strstr(e, "rupees") != NULL;
        }
    }
    if (g_settings.cheat_hearts) {
        int m = max_hp();
        if (F<int16_t>(HP) > 0 && F<int16_t>(HP) < m) F<int16_t>(HP) = (int16_t)m;  // (0 = dying/respawning: leave it)
    }
    if (g_settings.cheat_ammo) {
        fill_ammo(BOMBS, 2, 4, 30);
        fill_ammo(ARROWS, 3, 5, 30);
        fill_ammo(POWDER, 8, 3, 20);
    }
    if (g_settings.cheat_rupees && F<uint32_t>(RUPEES) != 9999) F<uint32_t>(RUPEES) = 9999;
}

extern "C" bool menu_page_head(const char *section, float scale);  // menu.mm

// Echoes of Wisdom's page: the same rows, its own state (runtime/hle/cheats_other.c, applied on the game thread)
extern "C" bool cheats_other_ready(void);
extern "C" void cheats_other_once(int what);  // 1 hearts, 2 energy, 4 rupees
// EOW-Assist (runtime/hle/eow_assist_other.c): the Switch mod's options, applied by the generated code patches
static void cheats_draw_eowa(void) {
    EowAssist &e = g_settings.eowa;
    opt_section("Echoes & equipment");
    {
        static const char *const coin[] = {LN("Normal"), LN("-1"), LN("Half"), LN("None")};
        int v = e.coin_use > 3 ? 0 : e.coin_use;
        if (opt_choice("Echo energy cost", &v, coin, 4, 0, "How much energy each echo costs.")) {
            e.coin_use = (uint8_t)v;
            settings_save();
        }
        static const char *const summon[] = {LN("Normal"), LN("1.5x"), LN("2x")};
        v = e.summon > 2 ? 0 : e.summon;
        if (opt_choice("Echo limit", &v, summon, 3, 0, "How many echoes you can have out at once.")) {
            e.summon = (uint8_t)v;
            settings_save();
        }
        bool mech = e.mechanism != 0;
        if (opt_toggle("Mechanisms never break", &mech, false, "Machines and mechanisms never wear out.")) {
            e.mechanism = mech;
            settings_save();
        }
        bool slots = e.accessory_slots != 0;
        if (opt_toggle("More accessory slots", &slots, false,
                       "Enable the original mod's additional accessory-slot management.")) {
            e.accessory_slots = slots;
            settings_save();
        }
    }
    opt_section("Movement");
    {
        static const char *const speed[] = {LN("Normal"), LN("1.3x"), LN("2x")};
        int v = e.move_speed > 2 ? 0 : e.move_speed;
        if (opt_choice("Movement speed", &v, speed, 3, 0, "How fast you move.")) {
            e.move_speed = (uint8_t)v;
            settings_save();
        }
        static const char *const jump[] = {LN("Normal"), LN("Double jump"), LN("Infinite jump")};
        v = e.jump > 2 ? 0 : e.jump;
        if (opt_choice("Jump", &v, jump, 3, 0, "Double jump, or as many jumps as you like.")) {
            e.jump = (uint8_t)v;
            settings_save();
        }
        bool moon = e.moon_jump != 0;
        if (opt_toggle("Moon jump (press B)", &moon, false,
                       "While enabled, press the logical B button to apply the v1.1.0 moon-jump velocity.")) {
            e.moon_jump = moon;
            settings_save();
        }
        static const char *const swim[] = {LN("Normal"), LN("1.5x")};
        v = e.swim_speed > 1 ? 0 : e.swim_speed;
        if (opt_choice("Swim speed", &v, swim, 2, 0, "Swim 1.5 times as fast.")) {
            e.swim_speed = (uint8_t)v;
            settings_save();
        }
        bool ice = e.ice_no_slip != 0;
        if (opt_toggle("No slipping on ice", &ice, false, "Disables slippery-surface movement behavior.")) {
            e.ice_no_slip = ice;
            settings_save();
        }
        static const char *const grab[] = {LN("Normal"), LN("2x"), LN("3x")};
        v = e.grab_dist > 2 ? 0 : e.grab_dist;
        if (opt_choice("Grab distance", &v, grab, 3, 0, "How far Tri can grab objects from.")) {
            e.grab_dist = (uint8_t)v;
            settings_save();
        }
        static const char *const ride[] = {LN("Normal"), LN("-32"), LN("-64"), LN("-96")};
        v = e.ride_cooldown > 3 ? 0 : e.ride_cooldown;
        if (opt_choice("Ride dash cooldown", &v, ride, 4, 0, "How much shorter the horse's dash cooldown is.")) {
            e.ride_cooldown = (uint8_t)v;
            settings_save();
        }
    }
    opt_section("Swordfighter");
    {
        static const char *const energy[] = {LN("Normal"), LN("Half"), LN("None")};
        int v = e.energy_cost > 2 ? 0 : e.energy_cost;
        if (opt_choice("Energy cost", &v, energy, 3, 0, "How much Swordfighter Form energy attacks cost.")) {
            e.energy_cost = (uint8_t)v;
            settings_save();
        }
        static const char *const charge[] = {LN("Normal"), LN("Half time"), LN("Instant")};
        v = e.charge > 2 ? 0 : e.charge;
        if (opt_choice("Charge speed", &v, charge, 3, 0, "How long the sword's charged spin takes.")) {
            e.charge = (uint8_t)v;
            settings_save();
        }
        bool beam = e.full_hp_beam != 0;
        if (opt_toggle("Sword beam at any health", &beam, false,
                       "The sword beam fires even when your hearts aren't full.")) {
            e.full_hp_beam = beam;
            settings_save();
        }
        bool swordBow = e.sword_bow != 0;
        if (opt_toggle("Swordfighter attack & triple arrows", &swordBow, false,
                       "Restore the v1.1.0 Swordfighter attack and three-arrow callback chain.")) {
            e.sword_bow = swordBow;
            settings_save();
        }
    }
    opt_section("Resources & survival");
    {
        static const char *const mult[] = {LN("Normal"), LN("2x"), LN("3x"), LN("4x"), LN("5x")};
        int v = e.rupee_mult > 4 ? 0 : e.rupee_mult;
        if (opt_choice("Rupee multiplier", &v, mult, 5, 0, "How many more rupees you find.")) {
            e.rupee_mult = (uint8_t)v;
            settings_save();
        }
        v = e.item_mult > 4 ? 0 : e.item_mult;
        if (opt_choice("Item multiplier", &v, mult, 5, 0, "How many more items you find.")) {
            e.item_mult = (uint8_t)v;
            settings_save();
        }
        static const char *const guard[] = {LN("Normal"), LN("Half damage"), LN("No damage"), LN("No damage or knockback")};
        v = e.damage_guard > 3 ? 0 : e.damage_guard;
        if (opt_choice("Damage guard", &v, guard, 4, 0, "How much damage you take.")) {
            e.damage_guard = (uint8_t)v;
            settings_save();
        }
        static const char *const bed[] = {LN("Normal"), LN("2x"), LN("4x")};
        v = e.bed_heal > 2 ? 0 : e.bed_heal;
        if (opt_choice("Bed healing", &v, bed, 3, 0, "How much health a bed restores.")) {
            e.bed_heal = (uint8_t)v;
            settings_save();
        }
        bool tp = e.timer_pause != 0;
        if (opt_toggle("Pause timed challenges", &tp, false, "The clock in timed challenges stops.")) {
            e.timer_pause = tp;
            settings_save();
        }
        bool ox = e.underwater != 0;
        if (opt_toggle("No oxygen loss", &ox, false, "The underwater oxygen gauge never goes down.")) {
            e.underwater = ox;
            settings_save();
        }
    }
}

static void cheats_draw_other(float scale) {
    if (!cheats_other_ready()) {
        ImGui::TextDisabled("%s", L("Load a save to use cheats."));
        return;
    }
    opt_begin("##cheats", scale);
    bool head = menu_page_head("Cheats", scale);  // (touch: the page's name on the X's line, menu.mm)
    opt_section("Always on");
    if (opt_toggle("Infinite hearts", &g_settings.cheat_hearts, false, "Health refills to full whenever Zelda is hurt."))
        settings_save();
    if (opt_toggle("Infinite energy", &g_settings.cheat_energy, false,
                   "The energy gauge stays full, so Swordfighter Form never runs out."))
        settings_save();
    if (opt_toggle("Infinite rupees", &g_settings.cheat_rupees, false, "Rupees stay at 9999.")) settings_save();

    opt_section("One time");
    if (opt_button("Refill hearts", "Refills health to full.")) cheats_other_once(1);
    if (opt_button("Refill energy", "Fills the energy gauge.")) cheats_other_once(2);
    if (opt_button("Max rupees", "Sets rupees to 9999.")) cheats_other_once(4);

    cheats_draw_eowa();
    if (head) opt_list_end();
    opt_end();
}

extern "C" void cheats_draw(float scale) {
    if (game_other()) {
        cheats_draw_other(scale);
        return;
    }
    if (!game_in_play()) {
        ImGui::TextDisabled("%s", L("Load a save to use cheats."));
        return;
    }
    opt_begin("##cheats", scale);
    bool head = menu_page_head("Cheats", scale);  // (touch: the page's name on the X's line, menu.mm)
    opt_section("Always on");
    if (opt_toggle("Infinite hearts", &g_settings.cheat_hearts, false, "Health refills to full whenever Link is hurt."))
        settings_save();
    if (opt_toggle("Infinite ammo", &g_settings.cheat_ammo, false,
                   "Bombs, arrows and Magic Powder never run out, for any bag you already have."))
        settings_save();
    if (opt_toggle("Infinite rupees", &g_settings.cheat_rupees, false, "Rupees stay at 9999.")) settings_save();

    opt_section("One time");
    if (opt_button("Max hearts", "Gives you all 20 hearts and fills them.")) {
        F<uint16_t>(CONTAINERS) = 0x1FF;
        F<uint64_t>(PIECES) = 0xFFFFFFFFull;
        F<int16_t>(HP) = (int16_t)max_hp();
        hud_hearts_refresh();
    }
    if (opt_button("Refill hearts", "Refills health to full.")) F<int16_t>(HP) = (int16_t)max_hp();
    if (opt_button("Max ammo capacity", "Upgrades bombs and arrows to 60 and Magic Powder to 40, then fills them. "
                                        "Only for bags you already have.")) {
        F<uint8_t>(UPGRADES) |= 0x38;  // bits 3-5: powder 40, bombs 60, arrows 60
        fill_ammo(BOMBS, 2, 4, 30);
        fill_ammo(ARROWS, 3, 5, 30);
        fill_ammo(POWDER, 8, 3, 20);
    }

    opt_section("Companion");
    {  // save+0x555D: the follower (verified: setting it spawns that companion at the next screen / room load)
        static const char *const names[] = {LN("None"), LN("BowWow"), LN("Marin"), LN("Ghost"),
                                             LN("Flying Rooster")};
        int cur = F<uint8_t>(0x555D);
        if (cur < 0 || cur > 4) cur = 0;
        if (opt_choice("Companion", &cur, names, 5, 0,
                       "Pick who follows Link. They show up after the next screen change. Some story events expect a "
                       "certain companion."))
            F<uint8_t>(0x555D) = (uint8_t)cur;
    }
    if (head) opt_list_end();
    opt_end();
}
