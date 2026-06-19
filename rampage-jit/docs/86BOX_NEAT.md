# Validating on a register-accurate NEAT-286 (86Box)

The Watcom-built 16-bit binaries were run on **86Box**'s cycle/register-accurate
C&T CS8221 (NEAT) machine (`ami286`), booting FreeDOS 1.3 fully headless. Unlike
the QEMU run (a Pentium-class i440FX, no 286 chipset — see
[`QEMU_RUN.md`](QEMU_RUN.md)), this exercises the **actual NEAT chipset model**:
ports `0x22/0x23`, the RB0–RB12 config registers, shadow RAM, and the UMA memory
map.

_Run: 2026-06-19 13:41 CEST · 86Box v6.0 (source build, `DEV_BRANCH=ON`, Qt6) ·
FreeDOS 1.3 · machine `ami286` (NEAT CS8221), `gfxcard=cga`, headless
(`QT_QPA_PLATFORM=offscreen`)_

## Results (read back from the floppy's `RESULT.TXT`)

```
[ckdetect]  Detected : C&T CS8221 (NEAT)   Tier: B   Mode: controllable
[mmprobe]   Provider : C&T CS8221 (NEAT) (chipset)
            Caps     : UMB=1 SHADOW=1 NONCACHE=0 READBACK=1   Shadow: 16 region(s)
[umascan]   A000-BFFF video | C000-EFFF ram | F000-FFFF sysROM  -> 0 UMB candidates
[test]      JIT golden vectors        7 passed, 0 failed
[provtest]  provider/board seam      17 passed, 0 failed
```

### What this confirms
- **JIT engine and provider seam are correct on a real 286 instruction set** —
  identical to the host clang runs and the QEMU run (7/7, 17/17).
- **Chipset detection works against a genuine NEAT** (see the fix below).
- **`umascan` reads the real NEAT UMA map** and conservatively claims nothing
  because every C/D/E block reads back as writable RAM (see the model note).

## The detection bug the accurate model exposed (now fixed)

The lifted `ck286.c` NEAT code (from cache-kit `CK_LEGAC.C`) used **wrong-lore
register indices** that only ever "passed" against the host register-file sim,
which answers *any* index. Ground-truthed against 86Box `src/chipset/neat.c`:

| Function | Was (cache-kit lore) | Correct (CS8221 / `neat.c`) |
|----------|----------------------|------------------------------|
| Detection | read ctrl `0x1D` + shadow `0x19` | index latch round-trip on `0x22` **+** data-port window `0x60-0x6F` (in-range answers, out-of-range floats `0xFF`) |
| A20 gate  | reg `0x1D` bit1, non-inverted | **RB12 `0x6F`** GA20 bit1, **inverted** (`mem_a20_alt = !(val & GA20)` → clear = A20 on) |
| Shadow    | comment "`0x19-0x1B`" | RB1 `0x65` (ROM/WP) + RB4 `0x68` / RB5 `0x69` (per-16K enable) — already correct |

`legacy_port_valid()` is *also* wrong for NEAT: it probes index `0x00`, outside
the `0x60-0x6F` window, so the data port floats `0xFF` → "no chip". The corrected
`neat_probe()` does not use it. Host suite after the fix: **92/92**.

## NEAT-model note: why a live "open UMA → shadow-fill" can't be shown on 86Box

`umascan` finds **0 UMB candidates** and a deliberate carve-out test
(`shadtest.exe`) could not make any UMA block non-writable, despite driving every
relevant register. This is an **86Box modeling characteristic, not a code or
hardware-spec defect** — `neat_shadow_set`'s register writes are verified correct
(right indices/bits/polarity; confirmed by read-back on hardware and by 86Box's
own `shadow_recalc` bit math).

Live register dump at the DOS prompt (post-BIOS):

```
NEAT regs: 64=40 65=0E 66=80 67=00 68=00 69=00 6A=E0 6B=AB 6C=00 6D=40 6E=00 6F=06
            RB0  RB1  RB2  RB3  RB4  RB5  RB6  RB7  RB8  RB9  RB10 RB12
```
- `RB4=RB5=00` → shadow **off** for all of C0000-FFFFF.
- `RB7=0xAB` → `UMAREL=0` (640-1024K DRAM **not** relocated), `EMSEN=0` (EMS off).
- `RB1=0x0E` → C/D/E ROM-disabled & writable; F = system BIOS ROM.

So C000-EFFF is plain **system-board DRAM mapped in place**. The catch, traced
through `neat.c`:

1. **Priority chain** in `neat_mem_update_state`: `ROMCS > REMAP > EMS > shadow
   read/write`. The shadow-enable bits are the *lowest* priority.
2. **Shadow RAM is drawn from the same `ram[]` array, indexed by physical
   address**, that backs the base UMA DRAM. So any address with shadow backing is
   *also* covered by the base RAM mapping — and the base mapping wins.

Consequence: a UMA block is **either** RAM-backed (hence writable regardless of
the shadow bit) **or** unbacked (and then shadow has nothing to map). The two
states required for an observable "open → fill" transition cannot coexist from
guest register pokes. Confirmed empirically — none of these opened a block:
- `UMAREL=1` (relocate the 384K to ≥1M; write confirmed `RB7 0xAB→0xEB`, `remap_update` fired);
- `EMSEN=0`;
- shadow `RO` (RB1 write-protect + RB4 enable — should force `MEM_WRITE_EXTERNAL`).

In every case D0000/D4000 stayed writable RAM. `mem_remap_top_ex_nomid()` re-presents
the relocated DRAM, and the base mapping continues to service accesses.

**Bottom line:** the shadow *register driver* is provably correct; the visible
memory transition is not demonstrable on 86Box's `ami286` because its memory
model can't present a UMA block that is simultaneously open and shadow-backable.
Proving the visible transition would require **real NEAT hardware** (or an
emulator that models the shadow overlay independently of base RAM) — not more
guest-side register work.

## Headless harness notes (for reproducing)
- The prebuilt macOS cask (Qt5, cocoa-only) has **no `offscreen` plugin** and
  won't emulate headless. Build from source against brew **Qt6** (ships
  `libqoffscreen.dylib`). v6.0 needs a 1-line Qt6 port (`QString::remove`→`.mid`).
- Five frontend patches were needed for unattended headless boot: Qt6 `.mid`
  fix; auto-resolve the first-boot UUID dialog; auto-dismiss init warning
  msgboxes; **`gfxcard=cga`** (a missing video-ROM fallback to a mono card hangs
  POST); inject `Enter` to dismiss the AMI "EXIT FOR BOOT" menu.
- ROM path: `rom_fopen` strips a leading `roms/`, so point `-R` at
  `<romroot>/roms` (i.e. `-R /tmp/86boxroms/roms`).
- DOS writes to `COM1` fault on the file-backed serial device — capture results
  via `RESULT.TXT` on the floppy + clean `fdapm poweroff` (write-through flush).
