from pathlib import Path
import re
import sys

root = Path(sys.argv[1])

def edit(rel, fn):
    p = root / rel
    if not p.exists():
        raise SystemExit(f"Required file missing: {rel}")
    old = p.read_text(encoding="utf-8")
    new = fn(old)
    if new == old:
        raise SystemExit(f"No change made to required target: {rel}")
    p.write_text(new, encoding="utf-8", newline="\\n")
    print(f"UPDATED {rel}")
    return new

def settings_h(s):
    s2, n = re.subn(r"^\\s*uint8_t\\s+ride_cooldown\\s*;[^\\n]*(?:\\n|$)", "", s, flags=re.M)
    if n != 1:
        raise SystemExit(f"Expected one EowAssist ride_cooldown field, found {n}")
    return s2
edit("runtime/settings.h", settings_h)

def settings_c(s):
    s2, n = re.subn(r'^\\s*\\{\\s*"ride_cooldown"\\s*,[^\\n]*\\n', "", s, flags=re.M)
    if n != 1:
        raise SystemExit(f"Expected one ride_cooldown INI key, found {n}")
    return s2
edit("runtime/settings.c", settings_c)

def eowa_runtime(s):
    s2, n = re.subn(r"^\\s*w\\s*\\|=\\s*\\(uint32_t\\)\\(s->ride_cooldown\\s*&\\s*3\\)\\s*<<\\s*20;\\s*\\n", "", s, flags=re.M)
    if n != 1:
        raise SystemExit(f"Expected one ride_cooldown packed-bit write, found {n}")
    a = s2.find("    // ---- 骑马冲刺冷却 (w bits 20-21) ----")
    b = s2.find("    case 52:  // add w9, w9, w22", a)
    if a < 0 or b < 0:
        raise SystemExit("Could not locate complete horse cooldown handler block (sites 49-51)")
    passthrough = """    // ---- 原版马匹冲刺指令：保留 Hook，仅执行原始 LDP，不再修改冷却 ----
    case 49:  // ldp x10, x11, [x11, #8]
        c->x[10] = LD64(c->x[11] + 8);
        c->x[11] = LD64(c->x[11] + 16);
        return 0;
    case 50:  // ldp x8, x9, [x9, #8]
        c->x[8] = LD64(c->x[9] + 8);
        c->x[9] = LD64(c->x[9] + 16);
        return 0;
    case 51:  // ldp x8, x9, [x0, #8]
        c->x[8] = LD64(c->x[0] + 8);
        c->x[9] = LD64(c->x[0] + 16);
        return 0;
"""
    return s2[:a] + passthrough + s2[b:]
edit("runtime/hle/eow_assist_other.c", eowa_runtime)

# Remove translated labels and tooltips from every language table.
for p in (root / "runtime/ui/lang").glob("*.inc"):
    old = p.read_text(encoding="utf-8")
    lines = [line for line in old.splitlines()
             if '"Ride dash cooldown"' not in line
             and '"How much shorter the horse\\'s dash cooldown is."' not in line]
    if len(lines) != len(old.splitlines()):
        p.write_text("\\n".join(lines) + "\\n", encoding="utf-8", newline="\\n")
        print(f"UPDATED {p.relative_to(root)}")

# The v5 categorized menu must not reintroduce the removed option.
ui = (root / "runtime/ui/cheats.mm").read_text(encoding="utf-8")
if "ride_cooldown" in ui or "Ride dash cooldown" in ui or "骑马冲刺冷却" in ui:
    raise SystemExit("Horse cooldown UI still present after the v5 menu patch")

# Validate setting removal while preserving the original game hook sites and instructions.
checks = ["runtime/settings.h", "runtime/settings.c", "runtime/hle/eow_assist_other.c",
          "runtime/ui/cheats.mm"]
for rel in checks:
    text = (root / rel).read_text(encoding="utf-8")
    if re.search(r"ride_cooldown|Ride dash cooldown|骑马冲刺冷却|How much shorter the horse's dash cooldown is", text, re.I):
        raise SystemExit(f"Horse cooldown reference remains in {rel}")

addr = (root / "runtime/game_addresses/eow_v1_1_0.h").read_text(encoding="utf-8")
for n, expected in ((49, "0x70020bd830"), (50, "0x70020beef4"), (51, "0x70021d4f7c")):
    if not re.search(rf"OTHER_ADDR\\(EOWA_SITE_{n},\\s*{expected}\\)", addr, re.I):
        raise SystemExit(f"EOWA_SITE_{n} original hook address was not preserved")

gen = (root / "runtime/gen/patches.cpp").read_text(encoding="utf-8")
m = re.search(r"static const uint32_t eowa_words\\[62\\]\\s*=\\s*\\{(.*?)\\};", gen, re.S)
if not m:
    raise SystemExit("Could not locate original EOWA instruction table")
words = re.findall(r"0x[0-9a-fA-F]+", m.group(1))
expected_words = {49: "0xa940ad6a", 50: "0xa940a528", 51: "0xa940a408"}
if len(words) != 62:
    raise SystemExit(f"Expected 62 EOWA words, found {len(words)}")
for n, expected in expected_words.items():
    if words[n].lower() != expected:
        raise SystemExit(f"EOWA_SITE_{n} original instruction word was changed: {words[n]}")

print("PASS: cooldown option removed; original horse dash hooks, addresses and LDP behavior preserved")
