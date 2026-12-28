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

# Remove only the user-facing cooldown setting. Keep the three original
# EOWA detours and their register handling: the known-good build needs them.
s = edit("runtime/settings.h", lambda s: re.sub(
    r"^\s*uint8_t\s+ride_cooldown\s*;[^\n]*(?:\n|$)", "", s, flags=re.M
) if len(re.findall(r"^\s*uint8_t\s+ride_cooldown\s*;", s, re.M)) == 1
else (_ for _ in ()).throw(SystemExit("Expected exactly one ride_cooldown field")))
s = edit("runtime/settings.c", lambda s: re.sub(
    r'^\s*\{\s*"ride_cooldown"\s*,[^\n]*\n', "", s, flags=re.M
) if len(re.findall(r'^\s*\{\s*"ride_cooldown"\s*,', s, re.M)) == 1
else (_ for _ in ()).throw(SystemExit("Expected exactly one ride_cooldown INI key")))

def runtime(s):
    s2, n = re.subn(
        r"^\s*w\s*\|=\s*\(uint32_t\)\(s->ride_cooldown\s*&\s*3\)\s*<<\s*20;\s*\n",
        "", s, flags=re.M
    )
    if n != 1:
        raise SystemExit(f"Expected one packed cooldown setting write, found {n}")

    # Replace sites 49-51 with the exact register-preserving implementation
    # from the known-good Actions build. With the setting removed, adjustment=0.
    start = s2.find("    // ---- 骑马冲刺冷却")
    end = s2.find("    case 52:", start)
    if start < 0 or end < 0:
        raise SystemExit("Could not find complete site 49-51 block")
    known_good = """    // Horse dash sites 49-51: preserve the known-good original register flow.
    case 49: {
        uint64_t a = LD64(c->x[11] + 8), b = LD64(c->x[11] + 16);
        int64_t nb = (int64_t)b - ((int64_t)((EA_W >> 20) & 3) << 5);
        if (nb < (int64_t)a) nb = (int64_t)a;
        c->x[10] = a, c->x[11] = (uint64_t)nb;
        return 0;
    }
    case 50: {
        uint64_t a = LD64(c->x[9] + 8), b = LD64(c->x[9] + 16);
        int64_t nb = (int64_t)b - ((int64_t)((EA_W >> 20) & 3) << 5);
        if (nb < (int64_t)a) nb = (int64_t)a;
        c->x[8] = a, c->x[9] = (uint64_t)nb;
        return 0;
    }
    case 51: {
        uint64_t a = LD64(c->x[0] + 8), b = LD64(c->x[0] + 16);
        int64_t nb = (int64_t)b - ((int64_t)((EA_W >> 20) & 3) << 5);
        if (nb < (int64_t)a) nb = (int64_t)a;
        c->x[8] = a, c->x[9] = (uint64_t)nb;
        return 0;
    }
"""
    s2 = s2[:start] + known_good + s2[end:]

    # Strip any optional diagnostic trace code, not the gameplay hooks.
    s2, _ = re.subn(
        r"// Horse cooldown sites: opt-in one-shot trace.*?\n}\n\n(?=static inline uint32_t coin_use)",
        "", s2, count=1, flags=re.S
    )
    s2 = re.sub(r"^\s*eowa_trace_ride\([^\n]*\);\s*\n", "", s2, flags=re.M)
    if "ride_cooldown" in s2 or "eowa_trace_ride" in s2:
        raise SystemExit("Cooldown setting or trace instrumentation remains in runtime")
    for n in (49, 50, 51):
        if not re.search(rf"case\s+{n}\s*:", s2):
            raise SystemExit(f"Known-good hook handler case {n} missing")
    return s2
edit("runtime/hle/eow_assist_other.c", runtime)

# Keep the original non-zero hook addresses. Disabling these detours was the
# change that broke native A-button horse dash in the previous test build.
addr = (root / "runtime/game_addresses/eow_v1_1_0.h").read_text(encoding="utf-8")
for n in (49, 50, 51):
    if not re.search(rf"OTHER_ADDR\(EOWA_SITE_{n},\s*0x[1-9a-fA-F][0-9a-fA-F]*\)", addr):
        raise SystemExit(f"EOWA_SITE_{n} address missing or disabled")
print("VERIFIED: EOWA sites 49-51 remain enabled")

# The category menu does not expose the cooldown option; remove stale translations.
for p in (root / "runtime/ui/lang").glob("*.inc"):
    old = p.read_text(encoding="utf-8")
    lines = [line for line in old.splitlines()
             if '"Ride dash cooldown"' not in line
             and "How much shorter the horse" not in line
             and "骑马冲刺冷却" not in line]
    if len(lines) != len(old.splitlines()):
        p.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        print(f"UPDATED {p.relative_to(root)} translations")

for rel in ("runtime/settings.h", "runtime/settings.c", "runtime/hle/eow_assist_other.c",
            "runtime/ui/cheats.mm", "runtime/gen/patches.cpp"):
    data = (root / rel).read_text(encoding="utf-8")
    if re.search(r"ride_cooldown|Ride dash cooldown|骑马冲刺冷却|How much shorter the horse's dash cooldown is|eowa_trace_ride", data, re.I):
        raise SystemExit(f"Cooldown option/setting remains in {rel}")

runtime_text = (root / "runtime/hle/eow_assist_other.c").read_text(encoding="utf-8")
if "horse_fast" not in runtime_text or "case 4:" not in runtime_text:
    raise SystemExit("Independent Faster Horse modifier unexpectedly disappeared")
print("PASS: cooldown option and setting removed; original horse dash handlers 49-51 and addresses retained; Faster Horse retained")
