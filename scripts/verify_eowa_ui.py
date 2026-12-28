from pathlib import Path
import re
import sys

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8")

root = Path(sys.argv[1])
cheats = (root / "runtime/ui/cheats.mm").read_text(encoding="utf-8")
i18n = (root / "runtime/ui/i18n.mm").read_text(encoding="utf-8")

required_categories = ["装备召唤", "方便赶路", "资源生存", "极客专属", "简单省事", "剑士战斗"]
missing = [name for name in required_categories if name not in cheats]
if missing:
    raise SystemExit("Missing EOWA menu categories: " + ", ".join(missing))

for token in ("opt_split();", "opt_split_end();", "cheats_draw_other(scale)", "game_other()"):
    if token not in cheats:
        raise SystemExit("Two-pane EOWA menu dispatch missing: " + token)

if "EOWA literal UI CJK glyphs" not in i18n:
    raise SystemExit("CJK glyph extension was not injected into i18n.mm")
start = i18n.find('R"CJK(')
end = i18n.find(')CJK");  // EOWA literal UI CJK glyphs', start)
if start < 0 or end < 0:
    raise SystemExit("Could not read the injected CJK glyph block")
glyphs = set(i18n[start + len('R"CJK('):end])
if len(glyphs) < 500:
    raise SystemExit(f"CJK glyph block unexpectedly small: {len(glyphs)}")
if "骑马冲刺冷却" in cheats or "ride_cooldown" in cheats:
    raise SystemExit("Obsolete horse cooldown option is still present")

print("PASS: six EOWA categories present:", " / ".join(required_categories))
print("PASS: two-pane layout and game_other() dispatch present")
print(f"PASS: CJK font atlas extension contains {len(glyphs)} distinct glyphs")
print("PASS: obsolete horse cooldown menu entry absent")
