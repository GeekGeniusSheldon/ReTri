// 「金手指」 (Golden) tab: Echoes of Wisdom 1.1.0's cheats, the same options as the EOW-Assist mod's in-game menu.
// Settings live in runtime/settings.c (g_settings.golden_*); the ones with runtime code are applied by
// runtime/hle/cheats_golden.c at the sites runtime/gen/patches.cpp holds (GOLDEN_*, runtime/game_addresses/eow_v1_1_0.h).
#include "../game_addresses.h"
#include <stdint.h>
#include <string.h>

#include "imgui.h"
#include "i18n.h"
#include "option_rows.h"

extern "C" {
#include "../hle.h"
#include "../settings.h"
}

extern "C" bool menu_page_head(const char *section, float scale);  // menu.mm
extern "C" bool cheats_other_ready(void);  // runtime/hle/cheats_other.c (a save in play)

static void golden_reset(void) {
    g_settings.golden_echo_cost = 0, g_settings.golden_echo_limit = 0, g_settings.golden_accessory = 0;
    g_settings.golden_durability = 0, g_settings.golden_move = 0, g_settings.golden_jump = 0;
    g_settings.golden_swim = 0, g_settings.golden_ice = 0, g_settings.golden_oxygen = 0;
    g_settings.golden_bind = 0, g_settings.golden_horse = 0, g_settings.golden_sword_energy = 0;
    g_settings.golden_sword_attack = 0, g_settings.golden_sword_charge = 0, g_settings.golden_sword_beam = 0;
    g_settings.golden_bow3 = 0, g_settings.golden_rupee = 0, g_settings.golden_item = 0;
    g_settings.golden_guard = 0, g_settings.golden_bed = 0, g_settings.golden_timer = 0;
}

extern "C" void golden_draw(float scale) {
    static const char *const off_on[] = {LN("Off"), LN("On")};
    static const char *const off_on[] = {LN("Off"), LN("On")};
    static const char *const echo_cost[] = {LN("Off"), LN("-1"), LN("Half"), LN("None")};
    static const char *const echo_limit[] = {LN("Off"), LN("+1"), LN("+2"), LN("+3")};
    static const char *const move_speed[] = {LN("1x"), LN("1.3x"), LN("2x")};
    static const char *const jump[] = {LN("Off"), LN("Double jump"), LN("Infinite jump")};
    static const char *const swim_speed[] = {LN("1x"), LN("1.5x")};
    static const char *const oxygen[] = {LN("Off"), LN("Half"), LN("None")};
    static const char *const bind_dist[] = {LN("1x"), LN("2x"), LN("3x")};
    static const char *const sword_energy[] = {LN("Off"), LN("Half"), LN("None")};
    static const char *const sword_attack[] = {LN("1x"), LN("1.5x"), LN("2x")};
    static const char *const sword_charge[] = {LN("Normal"), LN("Half time"), LN("Instant")};
    static const char *const gain[] = {LN("1x"), LN("2x"), LN("3x"), LN("4x"), LN("5x")};
    static const char *const guard[] = {LN("Off"), LN("Half damage"), LN("No heart loss"), LN("No damage or knockback")};
    static const char *const bed[] = {LN("1x"), LN("2x"), LN("4x")};

    opt_begin("##golden", scale);
    bool head = menu_page_head("Golden", scale);
    if (!cheats_other_ready()) {  // (the bar hides this page for Link's Awakening; a save has to be loaded)
        ImGui::TextDisabled("%s", L("Load a save to use cheats."));
        if (head) opt_list_end();
        opt_end();
        return;
    }

    opt_section("Echoes & Equipment");
    if (opt_choice("Echo cost", &g_settings.golden_echo_cost, echo_cost, 4, 0,
                   "What summoning an echo costs: 1 less, half, or nothing. \"None\" also makes echoes endless.")) settings_save();
    if (opt_choice("Echo limit", &g_settings.golden_echo_limit, echo_limit, 4, 0,
                   "How many more echoes may be out at the same time.")) settings_save();
    if (opt_choice("Unlimited accessories", &g_settings.golden_accessory, off_on, 2, 0,
                   "Equip as many accessories as you like.")) settings_save();
    if (opt_choice("Endless mechanisms", &g_settings.golden_durability, off_on, 2, 0,
                   "Summoned mechanisms never wear out.")) settings_save();

    opt_section("Movement & Sync");
    if (opt_choice("Move speed", &g_settings.golden_move, move_speed, 3, 0, "How fast Zelda moves on foot.")) settings_save();
    if (opt_choice("Jump", &g_settings.golden_jump, jump, 3, 0,
                   "Double jump: press jump again in the air. Infinite: keep the button held to keep rising.")) settings_save();
    if (opt_choice("Swim speed", &g_settings.golden_swim, swim_speed, 2, 0, "How fast Zelda swims.")) settings_save();
    if (opt_choice("No slipping on ice", &g_settings.golden_ice, off_on, 2, 0, "Zelda keeps her footing on ice.")) settings_save();
    if (opt_choice("Underwater oxygen", &g_settings.golden_oxygen, oxygen, 3, 0,
                   "How quickly the air runs out underwater: half as fast, or not at all.")) settings_save();
    if (opt_choice("Sync reach", &g_settings.golden_bind, bind_dist, 3, 0, "How far the sync grab reaches.")) settings_save();
    if (opt_choice("No horse sprint cooldown", &g_settings.golden_horse, off_on, 2, 0,
                   "Horseback sprinting has no cooldown.")) settings_save();

    opt_section("Swordfighter");
    if (opt_choice("Swordfighter energy use", &g_settings.golden_sword_energy, sword_energy, 3, 0,
                   "How much energy Swordfighter Form uses: half, or none.")) settings_save();
    if (opt_choice("Swordfighter attack", &g_settings.golden_sword_attack, sword_attack, 3, 0,
                   "How hard Swordfighter Form hits.")) settings_save();
    if (opt_choice("Swordfighter charge", &g_settings.golden_sword_charge, sword_charge, 3, 0,
                   "How long the spin charge takes: half the time, or at once.")) settings_save();
    if (opt_choice("Sword beam at any health", &g_settings.golden_sword_beam, off_on, 2, 0,
                   "The sword beam no longer needs full health.")) settings_save();
    if (opt_choice("Three arrows", &g_settings.golden_bow3, off_on, 2, 0, "The bow shoots three arrows at once.")) settings_save();

    opt_section("Resources & Survival");
    if (opt_choice("Rupees gained", &g_settings.golden_rupee, gain, 5, 0, "How many rupees a pickup gives.")) settings_save();
    if (opt_choice("Items gained", &g_settings.golden_item, gain, 5, 0, "How many of an item a pickup gives.")) settings_save();
    if (opt_choice("Damage guard", &g_settings.golden_guard, guard, 4, 0,
                   "What a hit does to Zelda: half damage, no hearts lost, or nothing at all.")) settings_save();
    if (opt_choice("Bed rest healing", &g_settings.golden_bed, bed, 3, 0,
                   "How much health resting in bed gives back.")) settings_save();
    if (opt_choice("Pause timed challenges", &g_settings.golden_timer, off_on, 2, 0,
                   "Timed challenge timers stop counting down.")) settings_save();

    opt_section("Reset");
    if (opt_button("Restore defaults", "Puts every Golden option back to Off / 1x.")) {
        golden_reset();
        settings_save();
    }
    if (head) opt_list_end();
    opt_end();
}