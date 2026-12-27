from pathlib import Path
import sys
root = Path(sys.argv[1])

def read(p): return (root/p).read_text(encoding="utf-8")
def write(p, s): (root/p).write_text(s, encoding="utf-8", newline="\n")

# Remove obsolete double/infinite-jump and underwater-oxygen settings.
p = "runtime/settings.h"
s = read(p)
s = s.replace("    uint8_t jump;           // 0 normal, 1 double jump, 2 infinite\n", "")
s = s.replace("    uint8_t underwater;     // 1: oxygen doesn't drop\n", "")
if "uint8_t jump;" in s or "uint8_t underwater;" in s:
    raise SystemExit("Obsolete EowAssist fields remain in settings.h")
write(p, s)

p = "runtime/settings.c"
s = read(p)
s = s.replace('    {"jump", offsetof(EowAssist, jump), 2},\n', "")
s = s.replace('    {"underwater", offsetof(EowAssist, underwater), 1},\n', "")
if "offsetof(EowAssist, jump)" in s or "offsetof(EowAssist, underwater)" in s:
    raise SystemExit("Obsolete EowAssist ini keys remain")
write(p, s)

# Remove the jump bit and underwater-oxygen handling from the EOW-Assist runtime.
p = "runtime/hle/eow_assist_other.c"
s = read(p)
s = s.replace("    w |= (uint32_t)(s->jump & 3) << 16;\n", "")
s = s.replace("    b |= (uint8_t)((s->underwater & 1) << 0);\n", "")
a = s.find("    // ---- 水下氧气 (c0e bit0):")
b = s.find("    // ---- 满血剑气", a)
if a >= 0 and b >= 0:
    s = s[:a] + s[b:]
elif a >= 0 or "case 100:  // str s0, [x20, #0x1014]" in s:
    raise SystemExit("Could not safely remove the complete oxygen handler block")
write(p, s)

# Remove generator patches for the deleted oxygen cheat; original game stores run normally.
p = "runtime/gen/patches.cpp"
s = read(p)
a = s.find("// (EOW-Assist, oxygen):")
if a >= 0:
    b = s.find("// (extra cheats:", a)
    if b < 0:
        raise SystemExit("Could not locate end of EOWA oxygen patch")
    s = s[:a] + s[b:]
s = s.replace('        if (T("EOWA_UNDER_1")) P[T("EOWA_UNDER_1")] = eowa_under;\n', "")
s = s.replace('        if (T("EOWA_UNDER_2")) P[T("EOWA_UNDER_2")] = eowa_under;\n', "")
if "eowa_under" in s or "EOWA_UNDER_" in s:
    raise SystemExit("Obsolete oxygen generator patch remains")
write(p, s)

# Drop obsolete address symbols from all EoW address tables.
for p in (root / "runtime/game_addresses").glob("eow_v*.h"):
    s = p.read_text(encoding="utf-8")
    s = "\n".join(line for line in s.splitlines()
                  if "EOWA_UNDER_1" not in line and "EOWA_UNDER_2" not in line) + "\n"
    p.write_text(s, encoding="utf-8", newline="\n")

# Remove the unused oxygen-only tooltip translations (water breathing remains).
for p in (root / "runtime/ui/lang").glob("*.inc"):
    s = p.read_text(encoding="utf-8")
    s = "\n".join(line for line in s.splitlines()
                  if "The underwater oxygen gauge never goes down." not in line) + "\n"
    p.write_text(s, encoding="utf-8", newline="\n")

# Replace the flat EoW cheats list with the native two-pane Settings-style category menu.
p = "runtime/ui/cheats.mm"
s = read(p)
if '#include "imgui_internal.h"' not in s:
    s = s.replace('#include "imgui.h"\n', '#include "imgui.h"\n#include "imgui_internal.h"\n')
if '#include "osk.h"' not in s:
    s = s.replace('#include "i18n.h"\n', '#include "i18n.h"\n#include "osk.h"\n')
start = s.find("// EOW-Assist (runtime/hle/eow_assist_other.c): the Switch mod's options, applied by the generated code patches")
end = s.find('extern "C" void cheats_draw(float scale)', start)
if start < 0 or end < 0:
    raise SystemExit("Could not find original EoW cheats UI section in v5 source")

new = r'''// EOW-Assist: category layout follows Save Editor's native two-pane Settings pattern.
extern "C" bool cheats_other_ready(void);
extern "C" void cheats_other_once(int what);  // 1 hearts, 2 energy, 4 rupees

static void eowa_choice(const char *label, uint8_t &field, const char *const *values, int count, const char *help) {
    int v = field < count ? field : 0;
    if (opt_choice(label, &v, values, count, 0, help)) {
        field = (uint8_t)v;
        settings_save();
    }
}
static void eowa_toggle(const char *label, uint8_t &field, const char *help) {
    bool on = field != 0;
    if (opt_toggle(label, &on, false, help)) {
        field = (uint8_t)on;
        settings_save();
    }
}

static void cheats_eowa_rows(int category) {
    EowAssist &e = g_settings.eowa;
    static const char *const normal_minus_half_none[] = {"正常", "减少1点", "减半", "不消耗"};
    static const char *const normal_half_none[] = {"正常", "减半", "不消耗"};
    static const char *const normal_15_2[] = {"正常", "1.5倍", "2倍"};
    static const char *const normal_13_2[] = {"正常", "1.3倍", "2倍"};
    static const char *const normal_15[] = {"正常", "1.5倍"};
    static const char *const normal_2_3[] = {"正常", "2倍", "3倍"};
    static const char *const normal_2_3_4_5[] = {"正常", "2倍", "3倍", "4倍", "5倍"};
    static const char *const guard[] = {"正常", "受到一半伤害", "不受伤害", "不受伤害和击退"};
    static const char *const bed[] = {"正常", "2倍", "4倍"};
    static const char *const ride[] = {"正常", "减少32", "减少64", "减少96"};
    static const char *const charge[] = {"正常", "蓄力时间减半", "瞬间蓄力"};
    static const char *const arrows[] = {"正常", "双发", "三连发"};
    switch (category) {
    case 0: // 装备召唤
        eowa_choice("复制品消耗", e.coin_use, normal_minus_half_none, 4, "调整召唤复制品时的能量消耗。");
        eowa_choice("复制品召唤数量", e.summon, normal_15_2, 3, "增加同时存在的复制品数量。");
        eowa_toggle("机关耐久", e.mechanism, "机关和装置不会损耗耐久。");
        eowa_toggle("饰品装备数量", e.accessory, "允许同时装备更多饰品。");
        eowa_choice("同步抓取距离", e.grab_dist, normal_2_3, 3, "增加同步抓取物品的距离。");
        break;
    case 1: // 方便赶路
        eowa_choice("移动速度", e.move_speed, normal_13_2, 3, "提高角色移动速度。");
        eowa_toggle("高跳", e.high_jump, "提高普通跳跃高度。");
        eowa_toggle("月跳", e.moon_jump, "按住手柄B键持续向上弹射。");
        eowa_toggle("水之呼吸", e.water_breath, "水下呼吸时间保持最大值。");
        eowa_choice("游泳速度", e.swim_speed, normal_15, 2, "提高基础游泳速度。");
        eowa_toggle("更快游泳", e.swim_fast, "游泳速度提高到1.75倍。");
        eowa_toggle("更快携带", e.carry_fast, "搬运物品速度提高到10倍。");
        eowa_choice("骑马冲刺冷却", e.ride_cooldown, ride, 4, "缩短马匹冲刺冷却时间。");
        eowa_toggle("马匹加速", e.horse_fast, "提高马匹奔跑速度。");
        eowa_toggle("冰面不打滑", e.ice_no_slip, "在冰面上移动时不会打滑。");
        break;
    case 2: // 资源生存
        eowa_choice("卢比获取倍率", e.rupee_mult, normal_2_3_4_5, 5, "提高获得卢比的数量。");
        eowa_choice("受伤保护", e.damage_guard, guard, 4, "调整受到的伤害和击退效果。");
        eowa_choice("床上回复", e.bed_heal, bed, 3, "提高床铺恢复的生命值。");
        eowa_choice("道具获取倍率", e.item_mult, normal_2_3_4_5, 5, "提高获得道具的数量。");
        eowa_toggle("限时挑战计时", e.timer_pause, "暂停限时挑战的倒计时。");
        eowa_toggle("购物免费", e.shop_free, "商店购买物品不消耗卢比。");
        eowa_toggle("冰沙免费", e.smoothie_free, "制作冰沙不消耗卢比。");
        eowa_toggle("物品数量99", e.item_99, "获得或使用物品时数量保持为99。");
        eowa_toggle("物品不减少", e.item_keep, "使用物品时数量不会减少。");
        break;
    case 3: // 极客专属
        eowa_toggle("力量水晶增加", e.crystal_add, "力量水晶拾取时增加数量，不再扣除。");
        eowa_toggle("伙伴初始三级", e.triforce_lv3, "伙伴的剑初始等级设为三级。");
        eowa_toggle("地图全显示", e.map_show_all, "地图显示所有可解锁内容。");
        eowa_toggle("解锁所有回响", e.unlock_echoes, "解锁全部回响。");
        eowa_toggle("无限回响", e.infinite_echoes, "使用回响不会消耗数量。");
        eowa_toggle("解除AMIIBO次数限制", e.amiibo_free, "解除每日AMIIBO使用次数限制。");
        break;
    case 4: // 简单省事
        if (opt_toggle("无限心", &g_settings.cheat_hearts, false, "生命值受损后自动恢复至最大值。")) settings_save();
        if (opt_toggle("无限能量", &g_settings.cheat_energy, false, "剑士形态能量始终保持满值。")) settings_save();
        if (opt_toggle("无限卢比", &g_settings.cheat_rupees, false, "卢比始终保持最大值。")) settings_save();
        if (opt_button("回满体力", "立即恢复全部生命值。")) cheats_other_once(1);
        if (opt_button("回满能量", "立即恢复全部剑士能量。")) cheats_other_once(2);
        eowa_toggle("卢比最大", e.max_rupees, "获得卢比时直接达到最大值。");
        if (opt_button("卢比直接拉满", "立即将卢比设置为9999。")) cheats_other_once(4);
        eowa_toggle("全部服装", e.all_outfits, "解锁全部服装。");
        eowa_toggle("全部配件", e.all_accessories, "解锁全部配件。");
        break;
    case 5: // 剑士战斗
        eowa_choice("剑士能量消耗", e.energy_cost, normal_half_none, 3, "调整剑士形态攻击的能量消耗。");
        eowa_choice("剑士蓄力", e.charge, charge, 3, "调整剑士蓄力攻击所需时间。");
        eowa_choice("箭矢数量", e.arrow, arrows, 3, "调整每次射出的箭矢数量。");
        eowa_toggle("满血剑气", e.full_hp_beam, "不再要求满血才能发射剑气。");
        eowa_toggle("剑士攻击力", e.sword_attack, "提高剑士形态的攻击伤害。");
        break;
    }
}

static int g_eowa_sec;
static bool g_eowa_in_right;
static int g_eowa_last_frame = -10;
enum { EOWA_FOCUS_NONE, EOWA_FOCUS_LEFT, EOWA_FOCUS_RIGHT };
static int g_eowa_focus;

static void cheats_draw_other(float scale) {
    if (!cheats_other_ready()) {
        ImGui::TextDisabled("%s", L("Load a save to use cheats."));
        return;
    }
    static const char *const sections[] = {"装备召唤", "方便赶路", "资源生存", "极客专属", "简单省事", "剑士战斗"};
    const int n_sections = (int)(sizeof sections / sizeof sections[0]);
    int frame = ImGui::GetFrameCount();
    if (frame - g_eowa_last_frame > 1) g_eowa_focus = EOWA_FOCUS_NONE, g_eowa_in_right = false;
    g_eowa_last_frame = frame;
    if (g_eowa_sec < 0 || g_eowa_sec >= n_sections) g_eowa_sec = 0;

    if (g_eowa_in_right && !ui_text_busy() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
        (opt_pressed_back() || (opt_pressed_left() && !opt_focused_lr())))
        g_eowa_focus = EOWA_FOCUS_LEFT;

    if (!ui_text_busy() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        int step = ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || ImGui::IsKeyPressed(ImGuiKey_E, false) ? 1 :
                   ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_Q, false) ? -1 : 0;
        int next = g_eowa_sec + step;
        if (step && next >= 0 && next < n_sections) g_eowa_sec = next, g_eowa_focus = EOWA_FOCUS_RIGHT;
    }

    opt_begin("##cheats", scale, true);
    bool head = menu_page_head("Cheats", scale);
    for (int c = 0; c < n_sections; c++) {
        if (g_eowa_in_right && c == g_eowa_sec) opt_mark_next();
        bool open = opt_link(sections[c], NULL, NULL);
        bool clicked = ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
        if (c == g_eowa_sec && g_eowa_focus == EOWA_FOCUS_LEFT)
            g_eowa_focus = EOWA_FOCUS_NONE, opt_focus_item();
        if ((opt_item_nav_focused() && g_eowa_sec != c) || open) g_eowa_sec = c;
        if (open && !clicked) g_eowa_focus = EOWA_FOCUS_RIGHT;
    }
    if (head) opt_list_end();
    opt_split();
    opt_section(sections[g_eowa_sec]);
    opt_list_begin();
    if (g_eowa_focus == EOWA_FOCUS_RIGHT) g_eowa_focus = EOWA_FOCUS_NONE, opt_focus_next_row();
    cheats_eowa_rows(g_eowa_sec);
    opt_list_end();
    g_eowa_in_right = opt_in_right();
    opt_desc_text();
    // opt_split_end closes the right child and the opt_begin ID scope; do not call opt_end here.
    opt_split_end();
}

'''
s = s[:start] + new + s[end:]
write(p, s)

# Include CJK characters used literally in UI source files (including the new menu)
# in every language font atlas. The v5 archive may differ in whitespace/signature.
import re
glyphs = set()
for ui_file in (root / "runtime/ui").rglob("*"):
    if ui_file.is_file() and ui_file.suffix in {".mm", ".h", ".cpp", ".inc"}:
        glyphs.update(re.findall(r"[\u3400-\u4dbf\u4e00-\u9fff\uf900-\ufaff]", ui_file.read_text(encoding="utf-8")))
glyph_text = "".join(sorted(glyphs))
p = "runtime/ui/i18n.mm"
s = read(p)
if "EOWA literal UI CJK glyphs" not in s:
    # Some v5 snapshots build the ranges from an immutable base_set(lang)
    # rather than declaring a fresh vector<bool>. Make a mutable copy in-place.
    mutable = re.search(r"(?m)^\\s*std::vector<bool>\\s+set\\s*\\(\\s*0x10000(?:\\s*,\\s*false)?\\s*\\)\\s*;", s)
    if mutable:
        pos = mutable.end()
        s = s[:pos] + '\\n    add_text(set, R"CJK(' + glyph_text + ')CJK");  // EOWA literal UI CJK glyphs' + s[pos:]
    else:
        base = re.search(r"(?m)^(\\s*)const\\s+std::vector<bool>\\s*&\\s*set\\s*=\\s*([^;]+);", s)
        if not base:
            raise SystemExit("Could not locate mutable glyph set or base_set(lang) in i18n_glyph_ranges()")
        indent, source = base.group(1), base.group(2)
        injected = indent + "std::vector<bool> set = " + source + ";\\n" + indent + 'add_text(set, R"CJK(' + glyph_text + ')CJK");  // EOWA literal UI CJK glyphs'
        s = s[:base.start()] + injected + s[base.end():]
write(p, s)

print("Patched V5 source:", root)
