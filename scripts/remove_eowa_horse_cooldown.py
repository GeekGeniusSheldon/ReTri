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
    p.write_text(new, encoding="utf-8", newline="\n")
    print(f"UPDATED {rel}")
    return new

def settings_h(s):
    s2, n = re.subn(r"^\s*uint8_t\s+ride_cooldown\s*;[^\n]*(?:\n|$)", "", s, flags=re.M)
    if n != 1:
        raise SystemExit(f"Expected one EowAssist ride_cooldown field, found {n}")
    return s2
edit("runtime/settings.h", settings_h)

def settings_c(s):
    s2, n = re.subn(r'^\s*\{\s*"ride_cooldown"\s*,[^\n]*\n', "", s, flags=re.M)
    if n != 1:
        raise SystemExit(f"Expected one ride_cooldown INI key, found {n}")
    return s2
edit("runtime/settings.c", settings_c)

def eowa_runtime(s):
    s2, n = re.subn(r"^\s*w\s*\|=\s*\(uint32_t\)\(s->ride_cooldown\s*&\s*3\)\s*<<\s*20;\s*\n", "", s, flags=re.M)
    if n != 1:
        raise SystemExit(f"Expected one ride_cooldown packed-bit write, found {n}")
    a = s2.find("    // ---- 骑马冲刺冷却 (w bits 20-21) ----")
    b = s2.find("    case 52:  // add w9, w9, w22", a)
    if a < 0 or b < 0:
        raise SystemExit("Could not locate complete horse cooldown handler block (sites 49-51)")
    return s2[:a] + s2[b:]
edit("runtime/hle/eow_assist_other.c", eowa_runtime)

def gen(s):
    m = re.search(r"(static const uint32_t eowa_words\[62\]\s*=\s*\{)(.*?)(\};)", s, re.S)
    if not m:
        raise SystemExit("Could not locate 62-word EOWA instruction table")
    words = re.findall(r"0x[0-9a-fA-F]+", m.group(2))
    if len(words) != 62:
        raise SystemExit(f"Expected 62 EOWA words, found {len(words)}")
    for i in (49, 50, 51):
        words[i] = "0x00000000"
    return s[:m.start(2)] + " " + ", ".join(words) + " " + s[m.end(2):]
edit("runtime/gen/patches.cpp", gen)

def addresses(s):
    for n in (49, 50, 51):
        pat = rf"^(\s*OTHER_ADDR\(EOWA_SITE_{n},\s*)0x[0-9a-fA-F]+(\s*\)\s*)$"
        s2, count = re.subn(pat, rf"\g<1>0x0\g<2>", s, flags=re.M)
        if count != 1:
            raise SystemExit(f"Expected one EOWA_SITE_{n} address, found {count}")
        s = s2
    return s
edit("runtime/game_addresses/eow_v1_1_0.h", addresses)

# Remove translated labels and tooltips from every language table.
for p in (root / "runtime/ui/lang").glob("*.inc"):
    old = p.read_text(encoding="utf-8")
    lines = [line for line in old.splitlines()
             if '"Ride dash cooldown"' not in line
             and '"How much shorter the horse\'s dash cooldown is."' not in line]
    if len(lines) != len(old.splitlines()):
        p.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        print(f"UPDATED {p.relative_to(root)} translations")

# The build's UI patch script must no longer add this option back.
ui = (root / "runtime/ui/cheats.mm").read_text(encoding="utf-8")
if "ride_cooldown" in ui or "Ride dash cooldown" in ui or "骑马冲刺冷却" in ui:
    raise SystemExit("Horse cooldown UI still present after the v5 menu patch")

# Validate all affected implementation files and ensure the three generated hook sites are disabled.
checks = ["runtime/settings.h", "runtime/settings.c", "runtime/hle/eow_assist_other.c",
          "runtime/ui/cheats.mm", "runtime/gen/patches.cpp", "runtime/game_addresses/eow_v1_1_0.h"]
for rel in checks:
    text = (root / rel).read_text(encoding="utf-8")
    if re.search(r"ride_cooldown|Ride dash cooldown|骑马冲刺冷却|How much shorter the horse's dash cooldown is", text, re.I):
        raise SystemExit(f"Horse cooldown reference remains in {rel}")
addr = (root / "runtime/game_addresses/eow_v1_1_0.h").read_text(encoding="utf-8")
for n in (49, 50, 51):
    if not re.search(rf"OTHER_ADDR\(EOWA_SITE_{n},\s*0x0\)", addr):
        raise SystemExit(f"EOWA_SITE_{n} is not disabled")
print("PASS: horse dash cooldown setting, menu, runtime handlers and generated hook sites removed")
