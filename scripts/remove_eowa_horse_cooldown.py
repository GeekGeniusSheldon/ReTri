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
    s2, n = re.subn(r"^\\s*w\\s*\\|=\\s*\\(uint32_t\\)\\(s->ride_cooldown\\s*&\\s*3\\)\\s*<<\\s*20;\\s*\\n", "", s, flags=re.M)
    if n != 1:
        raise SystemExit(f"Expected one ride_cooldown packed-bit write, found {n}")
    s2, n = re.subn(
        r"// Horse cooldown sites: opt-in one-shot trace.*?\\n}\\n\\n(?=static inline uint32_t coin_use)",
        "", s2, count=1, flags=re.S)
    if n > 1:
        raise SystemExit("Found multiple obsolete horse cooldown diagnostic helpers")
    s2 = s2.replace("        eowa_trace_ride(n, base, a, b, adjusted, level);\\n", "")
    a = s2.find("    // ---- 骑马冲刺冷却 (w bits 20-21) ----")
    b = s2.find("    case 52:  // add w9, w9, w22", a)
    if a < 0 or b < 0:
        raise SystemExit("Could not locate complete horse hook block (sites 49-51)")
    passthrough = """    // ---- Horse dash: original LDP pass-through; no cooldown modification ----
    case 49: {
        uint64_t base = c->x[11];
        c->x[10] = LD64(base + 8);
        c->x[11] = LD64(base + 16);
        return 0;
    }
    case 50: {
        uint64_t base = c->x[9];
        c->x[8] = LD64(base + 8);
        c->x[9] = LD64(base + 16);
        return 0;
    }
    case 51: {
        uint64_t base = c->x[0];
        c->x[8] = LD64(base + 8);
        c->x[9] = LD64(base + 16);
        return 0;
    }
"""
    return s2[:a] + passthrough + s2[b:]
edit("runtime/hle/eow_assist_other.c", eowa_runtime)

# Keep the original 62-word instruction table and all three original hook addresses.
# The sites are now pass-through handlers, not disabled sites.

for p in (root / "runtime/ui/lang").glob("*.inc"):
    old = p.read_text(encoding="utf-8")
    lines = [line for line in old.splitlines()
             if '"Ride dash cooldown"' not in line
             and "How much shorter the horse" not in line]
    if len(lines) != len(old.splitlines()):
        p.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        print(f"UPDATED {p.relative_to(root)} translations")

ui = (root / "runtime/ui/cheats.mm").read_text(encoding="utf-8")
if "ride_cooldown" in ui or "Ride dash cooldown" in ui or "骑马冲刺冷却" in ui:
    raise SystemExit("Horse cooldown UI still present after the v5 menu patch")

checks = ["runtime/settings.h", "runtime/settings.c", "runtime/hle/eow_assist_other.c",
          "runtime/ui/cheats.mm", "runtime/gen/patches.cpp", "runtime/game_addresses/eow_v1_1_0.h"]
for rel in checks:
    content = (root / rel).read_text(encoding="utf-8")
    if re.search(r"ride_cooldown|Ride dash cooldown|骑马冲刺冷却|How much shorter the horse's dash cooldown is|eowa_trace_ride", content, re.I):
        raise SystemExit(f"Obsolete horse cooldown implementation remains in {rel}")

runtime = (root / "runtime/hle/eow_assist_other.c").read_text(encoding="utf-8")
for n in (49, 50, 51):
    if not re.search(rf"case {n}:\s*\{{", runtime):
        raise SystemExit(f"Horse pass-through handler case {n} missing")
    if not re.search(rf"case {n}:\s*\{{.*?LD64\(base \+ 8\).*?LD64\(base \+ 16\).*?return 0;", runtime, re.S):
        raise SystemExit(f"Horse pass-through handler case {n} is incomplete")
runtime = (root / "runtime/hle/eow_assist_other.c").read_text(encoding="utf-8")
for n in (49, 50, 51):
    if not re.search(rf"case {n}:\\s*\\{{.*?LD64\\(base \\+ 8\\).*?LD64\\(base \\+ 16\\).*?return 0;", runtime, re.S):
        raise SystemExit(f"Horse pass-through handler case {n} is missing or incomplete")
addr = (root / "runtime/game_addresses/eow_v1_1_0.h").read_text(encoding="utf-8")
for n in (49, 50, 51):
    if not re.search(rf"OTHER_ADDR\\(EOWA_SITE_{n},\\s*0x(?!0\\b)[0-9a-fA-F]+\\)", addr):
        raise SystemExit(f"Original EOWA_SITE_{n} hook address was disabled")
gen = (root / "runtime/gen/patches.cpp").read_text(encoding="utf-8")
m = re.search(r"static const uint32_t eowa_words\\[62\\]\\s*=\\s*\\{(.*?)\\};", gen, re.S)
if not m or len(re.findall(r"0x[0-9a-fA-F]+", m.group(1))) != 62:
    raise SystemExit("Original 62-word EOWA instruction table is missing or malformed")
print("PASS: cooldown option removed; horse dash hooks, original addresses and instruction table preserved")