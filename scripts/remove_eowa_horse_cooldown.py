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
    s2, n = re.subn(
        r"// Horse cooldown sites: opt-in one-shot trace.*?\n}\n\n(?=static inline uint32_t coin_use)",
        "", s2, count=1, flags=re.S)
    if n > 1:
        raise SystemExit("Found multiple obsolete horse cooldown diagnostic helpers")
    s2 = s2.replace("        eowa_trace_ride(n, base, a, b, adjusted, level);\n", "")
    a = s2.find("    // ---- 骑马冲刺冷却 (w bits 20-21) ----")
    b = s2.find("    case 52:", a)
    if a < 0 or b < 0:
        raise SystemExit("Could not locate complete horse dash hook block (sites 49-51)")
    s2 = s2[:a] + "    // Horse dash hook handlers 49-51 removed; native game instructions run without detours.\n" + s2[b:]
    if re.search(r"case\s+(?:49|50|51)\s*:", s2):
        raise SystemExit("Horse dash hook handlers 49-51 remain")
    return s2
edit("runtime/hle/eow_assist_other.c", eowa_runtime)

def addresses(s):
    for n in (49, 50, 51):
        pattern = rf'(OTHER_ADDR\(EOWA_SITE_{n},\s*)0x[0-9a-fA-F]+(\s*\))'
        s2, count = re.subn(pattern, rf'\g<1>0x0\g<2>', s)
        if count != 1:
            raise SystemExit(f"Expected exactly one EOWA_SITE_{n} address, found {count}")
        s = s2
    return s
edit("runtime/game_addresses/eow_v1_1_0.h", addresses)

for p in (root / "runtime/ui/lang").glob("*.inc"):
    old = p.read_text(encoding="utf-8")
    lines = [line for line in old.splitlines()
             if '"Ride dash cooldown"' not in line
             and "How much shorter the horse" not in line
             and "骑马冲刺冷却" not in line]
    if len(lines) != len(old.splitlines()):
        p.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        print(f"UPDATED {p.relative_to(root)} translations")

checks = ["runtime/settings.h", "runtime/settings.c", "runtime/hle/eow_assist_other.c",
          "runtime/ui/cheats.mm", "runtime/gen/patches.cpp", "runtime/game_addresses/eow_v1_1_0.h"]
for rel in checks:
    content = (root / rel).read_text(encoding="utf-8")
    if re.search(r"ride_cooldown|Ride dash cooldown|骑马冲刺冷却|How much shorter the horse's dash cooldown is|eowa_trace_ride", content, re.I):
        raise SystemExit(f"Obsolete horse cooldown implementation remains in {rel}")

runtime = (root / "runtime/hle/eow_assist_other.c").read_text(encoding="utf-8")
if re.search(r"case\s+(?:49|50|51)\s*:", runtime):
    raise SystemExit("Horse dash runtime handlers 49-51 still exist")

addr = (root / "runtime/game_addresses/eow_v1_1_0.h").read_text(encoding="utf-8")
for n in (49, 50, 51):
    if not re.search(rf"OTHER_ADDR\(EOWA_SITE_{n},\s*0x0\)", addr):
        raise SystemExit(f"EOWA_SITE_{n} was not disabled")

# Retain the separate horse speed cheat; it is not one of the dash cooldown hooks.
if "horse_fast" not in runtime or "case 4:" not in runtime:
    raise SystemExit("Independent Faster Horse modifier unexpectedly disappeared")

print("PASS: horse dash handlers 49-51 removed and addresses disabled; native dash code is not detoured; Faster Horse retained")
