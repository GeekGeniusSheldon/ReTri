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

# Remove the user-facing cooldown option, but preserve the original three
# hook sites and the exact ARM64 arithmetic used by the last working build.
def remove_field(s):
    s2, n = re.subn(r"^\s*uint8_t\s+ride_cooldown\s*;[^\n]*(?:\n|$)", "", s, flags=re.M)
    if n != 1:
        raise SystemExit(f"Expected one ride_cooldown field, found {n}")
    return s2
edit("runtime/settings.h", remove_field)

def remove_key(s):
    s2, n = re.subn(r'^\s*\{\s*"ride_cooldown"\s*,[^\n]*\n', "", s, flags=re.M)
    if n != 1:
        raise SystemExit(f"Expected one ride_cooldown INI key, found {n}")
    return s2
edit("runtime/settings.c", remove_key)

def runtime(s):
    s2, n = re.subn(
        r"^\s*w\s*\|=\s*\(uint32_t\)\(s->ride_cooldown\s*&\s*3\)\s*<<\s*20;\s*\n",
        "", s, flags=re.M
    )
    if n != 1:
        raise SystemExit(f"Expected one packed cooldown setting write, found {n}")

    # Match the known-good build's storage layout: aligned settings word is
    # separate from the byte-addressed EOWA state block.
    old_storage = """static uint8_t ea[0x200];  // (settings word / byte from g_settings.eowa; the rest: the mod's own state)
#define EA_W (*(uint32_t *)(void *)ea)         // settings word (mod +0xc00)
#define EA_B (ea[0x0e])                        // settings byte (mod +0xc0e)"""
    new_storage = """static uint32_t ea_word;               // aligned settings word (mod +0xc00)
static uint8_t ea[0x200];                   // the mod's remaining scratch/state bytes
#define EA_W (ea_word)
#define EA_B (ea[0x0e])"""
    if old_storage not in s2:
        raise SystemExit("Could not find expected V5 EOWA settings storage declaration")
    s2 = s2.replace(old_storage, new_storage, 1)

    # Optional one-shot diagnostics from the last working branch. Disabled
    # unless EOWA_TRACE_SITES=1 is set in the process environment.
    trace_helper = r'''
// One-shot horse-hook trace. No logging unless EOWA_TRACE_SITES is enabled.
static void eowa_trace_ride(int n, uint64_t base, uint64_t a, uint64_t b,
                            uint64_t adjusted, uint32_t level) {
    static bool env_init, enabled;
    if (!env_init) {
        env_init = true;
        const char *trace = getenv("EOWA_TRACE_SITES");
        enabled = trace && *trace && strcmp(trace, "0");
    }
    if (!enabled) return;
    static uint8_t seen[3];
    uint8_t mask = (uint8_t)(1u << (level & 3u));
    if (__atomic_fetch_or(&seen[n - 49], mask, __ATOMIC_RELAXED) & mask) return;
    fprintf(stderr,
            "[EOWA-RIDE] site=%d level=%u base=%llx a=%llx b=%llx out=%llx\\n",
            n, level, (unsigned long long)base, (unsigned long long)a,
            (unsigned long long)b, (unsigned long long)adjusted);
}

'''
    marker = "// ---- helpers"
    if "static void eowa_trace_ride(" not in s2:
        if marker not in s2:
            raise SystemExit("Could not find EOWA helper insertion point")
        s2 = s2.replace(marker, trace_helper + marker, 1)

    # Replace the whole horse handler block with the same wrapping SUB/TBZ
    # semantics as the actual working feature/eowa-assist-package-win build.
    start = s2.find("    // ---- 骑马冲刺冷却")
    if start < 0:
        start = s2.find("    // Horse dash sites 49-51")
    end = s2.find("    case 52:", start)
    if start < 0 or end < 0:
        raise SystemExit("Could not find complete EOWA site 49-51 block")
    horse_block = """    // Horse dash sites 49-51: exact ARM64 SUB/TBZ semantics from the working build.
    // The cooldown setting is removed, so level is always zero; native dash timing is preserved.
    case 49: {
        uint64_t base = c->x[11];
        uint64_t a = LD64(base + 8), b = LD64(base + 16);
        uint32_t level = (EA_W >> 20) & 3u;
        uint64_t adjusted = b - ((uint64_t)level << 5);
        if ((adjusted - a) & (UINT64_C(1) << 63)) adjusted = a;
        eowa_trace_ride(n, base, a, b, adjusted, level);
        c->x[10] = a, c->x[11] = adjusted;
        return 0;
    }
    case 50: {
        uint64_t base = c->x[9];
        uint64_t a = LD64(base + 8), b = LD64(base + 16);
        uint32_t level = (EA_W >> 20) & 3u;
        uint64_t adjusted = b - ((uint64_t)level << 5);
        if ((adjusted - a) & (UINT64_C(1) << 63)) adjusted = a;
        eowa_trace_ride(n, base, a, b, adjusted, level);
        c->x[8] = a, c->x[9] = adjusted;
        return 0;
    }
    case 51: {
        uint64_t base = c->x[0];
        uint64_t a = LD64(base + 8), b = LD64(base + 16);
        uint32_t level = (EA_W >> 20) & 3u;
        uint64_t adjusted = b - ((uint64_t)level << 5);
        if ((adjusted - a) & (UINT64_C(1) << 63)) adjusted = a;
        eowa_trace_ride(n, base, a, b, adjusted, level);
        c->x[8] = a, c->x[9] = adjusted;
        return 0;
    }
"""
    s2 = s2[:start] + horse_block + s2[end:]

    if "int64_t nb" in s2:
        raise SystemExit("Old signed-comparison horse handler unexpectedly remains")
    if "ride_cooldown" in s2:
        raise SystemExit("ride_cooldown setting remains in runtime")
    for n in (49, 50, 51):
        if not re.search(rf"case\s+{n}\s*:", s2):
            raise SystemExit(f"EOWA site {n} handler missing")
    return s2

edit("runtime/hle/eow_assist_other.c", runtime)

# Keep the original non-zero hook addresses: disabling these detours breaks
# the original horse-dash path in this port.
addr = (root / "runtime/game_addresses/eow_v1_1_0.h").read_text(encoding="utf-8")
for n in (49, 50, 51):
    if not re.search(rf"OTHER_ADDR\(EOWA_SITE_{n},\s*0x[1-9a-fA-F][0-9a-fA-F]*\)", addr):
        raise SystemExit(f"EOWA_SITE_{n} address missing or disabled")
print("VERIFIED: EOWA sites 49-51 remain enabled")

# Remove the now-obsolete cooldown selector from the V5 categorized menu.
def remove_ui_cooldown(s):
    lines = s.splitlines()
    arrays = [line for line in lines if "static const char *const ride[]" in line]
    rows = [line for line in lines if 'eowa_choice("骑马冲刺冷却"' in line]
    if len(arrays) != 1 or len(rows) != 1:
        raise SystemExit(f"Expected one cooldown menu array and row, found array={len(arrays)}, row={len(rows)}")
    lines = [line for line in lines
             if "static const char *const ride[]" not in line
             and 'eowa_choice("骑马冲刺冷却"' not in line]
    return "\n".join(lines) + "\n"
edit("runtime/ui/cheats.mm", remove_ui_cooldown)

# Remove stale translations for the removed cooldown option.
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
    if re.search(r"ride_cooldown|Ride dash cooldown|骑马冲刺冷却|How much shorter the horse's dash cooldown is", data, re.I):
        raise SystemExit(f"Cooldown option/setting remains in {rel}")

runtime_text = (root / "runtime/hle/eow_assist_other.c").read_text(encoding="utf-8")
if "horse_fast" not in runtime_text or "case 4:" not in runtime_text:
    raise SystemExit("Independent Faster Horse modifier unexpectedly disappeared")
print("PASS: removed cooldown option; restored exact wrapping SUB/TBZ horse hooks 49-51; aligned settings word; preserved Faster Horse")
