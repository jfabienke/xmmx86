---
name: xmm286-emulator-board-model
description: "What 86Box and QEMU actually emulate for XMMx86 validation — which memory boards, their register models, what each can/can't validate, and the bank-switched-vs-linear gap"
metadata:
  node_type: memory
  type: reference
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

How the two emulators in the XMMx86 testbed work, as a capability map (last
updated 2026-07-02 22:20 CEST). Authoritative register-level detail lives in the
repo: `docs/86BOX_EMS_CARDS.md` (maps pulled from 86Box `src/device/isamem.c`),
`docs/BOARD_VALIDATION.md` (live results), `docs/ISA_BOARD_MEMORY.md` (the
board-class taxonomy). This note is the orientation + the non-obvious gotchas —
don't duplicate the register tables, point to those docs.

**86Box** (installed; v6.0 source build, `-DUSE_ISAMEM_RAMPAGE -DUSE_ISAMEM_IAB`)
emulates **4 ISA EMS memory boards** through the unified `isamem.c` device, in
**two I/O register styles**:
- **high-offset** (`EMIT_HIGH_OFFSET`): port = `base | (window<<14)`, write `page|0x80` (bit7=enable), read-back returns `page|enable`. → **Micro Mainframe EMS-5150T** (always built, fixed D000 frame, base {208,20A,20C,20E}), **AST RAMpage/XT** (flag, fixed E000), **Intel Above Board** (flag, frame cfg).
- **consecutive** (`EMIT_CONSECUTIVE`): ports `base..base+3`, raw page byte (page ≥ count disables). → **Lo-tech EMS** (always built, base 0x260, frame E000 default).

**THE KEY GOTCHA (I got this wrong once):** all four are **bank-switched EMS
cards** — a 16 KB page frame in the UMA, *not* linearly addressable. So they
validate the **#78 EMS provider / board JIT** (the `bd_detect` + emit-and-drive
path), but they **CANNOT** exercise **#79 RAM-board caching**, whose XMS slow-tier
extent needs an **extended-configurable LINEAR** board that adds RAM *above the
motherboard top* (ISA_BOARD_MEMORY.md taxonomy). 86Box's `isamem` cards don't
expose linear RAM, and forcing the `rampage` card's linear `start` backfill
clobbers the F0000 BIOS → no POST. So the #79 caching/calibration path has been
validated only synthetically (forced `CACHE_FORCE_BOARD` flag + a residual-RAM
sliver + host software models in `test_cache_detect.c`) — **never against a real
emulated board.** A real linear board (or real hardware) is the open gap.

**86Box board-validation status** (`boardmap.exe` bank-switch test, BOARD_VALIDATION.md):
Lo-tech ✅ PASS · Above Board ✅ PASS · EMS-5150T ✅ PASS · **AST RAMpage 286 ⚠️ BLOCKED** — 86Box models the RAMpage/**XT** (fixed E000, relative windows 0-3) but we RE'd the RAMpage **286** (EMS 4.0 map-anywhere, `window=seg>>10`), so our emitter writes window 56 the XT model won't decode. Coverage gap, *not* a code defect; `EMIT_AST_RAMPAGE` stays golden-vector-verified; the live cross-check needs real RAMpage-286 hardware. Configs: `box_lotech.cfg`, `box_aboveboard.cfg`, `box_ems5150.cfg`, `box_ast.cfg`, `box_xms.cfg`.

**2026-06-30 boardmap re-run (all 4 boards, current `board.c` incl. EMIT_KINGSTON_C631):** lotech/aboveboard/ems5150 → **PASS** (`page0=AA11 page1=5522 page0_again=AA11`); ast NOT runnable. **GOTCHA — the `ami286` BIOS ROM is MISSING from this system** (copyrighted, never present): every `box_*.cfg` uses `machine=ami286`, so they **can't POST** (`biosROM[FE000]=FF`, basemem=0KB). The **only bootable machine here is `glabios` (8088)** — its ROM is at `/tmp/xmm286xt/roms/machines/glabios`. The 8-bit boards run fine on the 8088, so I ran them on glabios (added `ems5150` to boardmap.c + `box_ems5150.cfg`). **AST can't run at all** (needs a 16-bit AT slot ⇒ ami286; and separately the XT-variant gap). **ami286 ROM update (2026-06-30):** downloaded `AMIC206.BIN` (64 KB) from the **86Box/roms** repo (`raw.githubusercontent.com/86Box/roms/master/machines/ami286/AMIC206.BIN`) → `/tmp/xmm286xt/roms/machines/ami286/`; ami286 now **POSTs** (`basemem=640KB`, `biosROM[FE000]=EA`). BUT headless ami286 is **still blocked**: the AMIBIOS shows an `EXIT FOR BOOT / RUN CMOS SETUP / RUN XCMOS SETUP` menu that needs the **Enter-injection** frontend patch — and the current Jun-21 `/tmp/86box-src/build/src/86Box` build has ONLY the screen-dump patch, not the Enter-injection (source tree is partial: cpu/device/include/qt/unix, no full src/), so the menu loops forever (1M+ ticks at `F000:A0DE`) and the floppy never boots. Seeding a valid `ami286.nvr` (recipe in [[xmm286-86box-isolation]]) + `keyboard_type = internal` did NOT help — the blocker is the missing injection, not CMOS. So ami286 headless is blocked without that patch. **The cheap way to run boards on a real 286 headless: use `machine=ibmat` (IBM AT 5170), NOT ami286** — the IBM AT BIOS has no "EXIT FOR BOOT" menu, so it boots unattended with the existing binary (no injection). Recipe (scratchpad `boardmap_ibmat.sh`): download the split AT BIOS from 86Box/roms `machines/ibmat` (U27+U47 pair, into `/tmp/xmm286xt/roms/machines/ibmat`); IBM AT BIOS has **no 1.44M support → use the 720K `basesys.img` (35_2dd)**, like glabios; seed a valid `ibmat.nvr` (same AT-standard CMOS as the ami286 recipe — else "161" + F1 halt); machine=ibmat, cpu_family=286, keyboard_type=internal, fdd_host_buffering=0. **2026-06-30 result, all 4 on ibmat (286): lotech ✅ · aboveboard ✅ · ems5150 ✅ · ast ❌ FAIL** — `window 56 -> E000:0000, page0/1=FFFF`. So the **AST XT-variant gap is now EMPIRICALLY CONFIRMED on a real 286** (not just documented): 86Box's `rampage` models the RAMpage/XT and doesn't decode the absolute window-56 our RAMpage-286 emitter writes → open bus. Not a code defect; `EMIT_AST_RAMPAGE` stays golden-vector-verified. The full from-scratch 86Box rebuild (no source on the system; reconstruct 5 patches) was NOT pursued — ibmat achieves the goal and ast's FFFF is independent of the machine anyway. Working harness in this session's scratchpad `boardmap_86box.sh`: graft `boardmap.exe` + an AUTOEXEC (`BOARDMAP.EXE <b> > RESULT.TXT`) onto a copy of the glabios 720K `basesys.img` (35_2dd), generate a glabios config with the board's isamem section + `fdd_host_buffering = 0` (write-through, so RESULT.TXT survives the SIGKILL), boot `QT_QPA_PLATFORM=offscreen … 86Box -P /tmp/xmm286xt -R /tmp/xmm286xt/roms -N` under `timeout -s KILL 60`, reap `pkill -9 -f '86Box -P /tmp/xmm286xt'`. Capture via RESULT.TXT (reliable) — the screen-dump path is Vulkan-noisy.

**UPDATE 2026-07-02 (board-RE campaign complete — corrects two claims above).**
(1) The "4 ISA EMS boards / AST is consecutive-vs / BocaRAM is consecutive" framing is
stale. `isamem.c` gates the **consecutive** handler **SOLELY on Lo-tech** (@842/873);
EVERY other card is **high-offset** — including **BocaRAM/XT** (`brxt`), which
`docs/86BOX_EMS_CARDS.md` wrongly called consecutive (now corrected). Modeled +
validated on 86Box now: `ems5150`, `ev165a`, `ev159` (prog frame), `lotechems` (the one
consecutive), `iab`, **`rampage`**, **`brxt`** — 7 end-to-end. (2) **The "AST RAMpage
⚠️ BLOCKED" gap is CLOSED** — not by changing `board_ast_rampage286` (that absolute-window
EEMS descriptor stays golden-only / real-286-hardware), but by adding a SEPARATE
**`board_ast_rampagext`** (`EMIT_HIGH_OFFSET`, 0x218/E000) that matches the plain
high-offset card 86Box's `rampage` ACTUALLY emulates. It validated e2e (`E5 E0 / EB AA
EC 55`) — so there is now a validatable AST board. Config: `start=0` (EMS-only; nonzero
backfill bricks the 640K glabios ROM — see [[xmm286-86box-isolation]]). RE records:
`docs/re/ast-rampagext.md`, `docs/re/boca-ramxt.md`; the maintained per-model view is
`docs/CAPABILITY_MATRIX.md`. Still open: a real LINEAR board for #79 (no emulated one).

**UPDATE 2026-07-02 22:20 (Headland HT12/HT18 chipset EMS — the FIRST `EMIT_INDEX_DATA`
board, and the first *emulated* chipset EMS).** Added `board_headland_ht18` (`EMIT_INDEX_DATA`,
data base `0x1EC`, frame D000, max_page 63, `BUS16_FALLBACK`) — the map primitive the
`EMIT_INDEX_DATA` family was declared for but never had a user (the C&T 82C631/NEAT turned out
to be `chipset_enable`+Kingston-window, NOT index/data). Register model (RE'd from 86Box
`src/chipset/headland.c` + `HT12MM.SYS`): **map = `OUT 0x1EE,slot`** (MAR page-register select,
0..63) **+ `OUT 0x1EC,mr`** (map-register word, bit9 = per-page enable; byte write ORs `0xFF00`,
word write is clean); **enable at INIT via the CRI** — `OUT 0x1ED,0` selects cr0, `OUT 0x1EF,0x02`
sets its global-EMS bit1 (cr0 inits `0x04`=off). Window-0 slot = `((frame_lin≥0xC0000 ?
frame_lin−0x20000 : frame_lin)>>14)−16` (D000→28). Shipped: `frag/idx2.asm` template + emitter
family (6a9fa62), `bd_probe_headland` auto-detection + `cksim_headland` host-sim + boardmap
(7d0437e). Byte-identical default build **preserved** (still `1db1a8fad48b3c9f`/21400 B — board
work is descriptor-driven). **KEY: unlike NEAT/82C631, 86Box DOES emulate this** (`headland.c`
wires the mapper at 0x1EC–0x1EF on GC103/GC113/HT18/HT21). **Validation: map primitive PROVEN on
`quadt286`** (GC103, machine **boots HEADLESS** — Quadtel BIOS 3.04 resumes on CMOS-bad after
timeout, no keyboard injection needed) — both a hand byte-poke (`tools/headland_emspoke.asm`, §8)
and the *shipping emitter's* word-write encoding (`tools/headland_emit_validate.asm`, §9) map a
page: `B=FF A5>A5 5A>5A OFF>FF : PASS`. **Full resident-driver e2e is HT18-machine-gated**: HT12MM
targets the HT18/CRI class (rejects GC103 as "Invalid hardware"), and the native HT18 profiles
(`ama932j`, AMI BIOS) hit the **same AMI Setup-menu headless wall as `ami286`** (mandatory
keypress our 86Box build's injection-less frontend can't send). Profile `/tmp/xmm286ht`, machine
`quadt286`, ROMs from 86Box/roms `machines/quadt286`. RE record: `docs/re/headland-ht12.md`
(§8 poke, §9 impl status). Coverage now **13 boards / 6 emitter descriptors** (added BocaRAM/AT `brat` 2026-07-07: the 16-bit AT sibling of BocaRAM/XT — isamem routes `brat` through the AboveBoard case so map bytes ≡ `brxt`; host-golden + transitively-validated via the byte-identical brxt e2e; auto-detect yields the XT since they're indistinguishable by probe, `bocaat`-selected; 286 e2e possible — built 86Box HAS brat under DEV_BRANCH — but pending a 16-bit AT harness; box_bocaat.cfg + docs/re/boca-ramat.md).

**Real boards (NOT emulated) — Kingston KTM-16AT / CHIPS 82C631 (2026-06-30 RE):**
no emulator models it; the RE is from the `KTCEMM.SYS` disassembly (artifacts under
`artifacts/kingston-ktm16at/`). Its EMS add-in register model is now **RE'd and is
NOT high-offset**: a Kingston/C&T contiguous base-port mapper — `OUT base+2,window` /
`base+3,page_lo` / `base+4,page_hi` (KTCEMM @`1744h`) — captured as the new
**`EMIT_KINGSTON_C631`** family (`max_page 1023` **confirmed** by the driver's `03FFh`
page mask = 10-bit = 16 MB). **RE gates now CLOSED** (2026-06-30, from the KTCEMM.SYS
disassembly): window W → logical register W (0..3 for the 64KB frame; map @0x1744 takes
a direct 0..63 reg); **unmap = physical page 0x3FF** (@0x1759 → `synth_kingston_unmap`,
base+3←0xFF base+4←0x03); **probe** = enable `base+5 |= 0xC0` (@0x1602) then round-trip
0x55/0xAA through base+3 under control at base+4 (driver register test @0x62f6 →
`bd_probe_kingston`); high byte is `&0x83` (bit7 = control). Now **WIRED INTO bd_detect**
(BUS16_ONLY → slot gate: 286+ only), host-tested (test_ems_board.c map+unmap byte-exact;
test_board_detect.c probe present/absent + bd_detect(1) finds it). Host-model only — no
86Box card, no hardware, so not live-validated. Two modes matter to us: **EMS mode** → #78 / future hardware-EMS-on-286
(this is the EMIT_KINGSTON_C631 path); **linear EXTENDED mode** → #79 RAM-board
caching, which needs **no descriptor** (`cache_probe_extent` finds it generically) —
the real-linear-board the emulators can't provide. Authoritative detail:
`docs/EMS_BOARD_CATALOG.md` §4.1.

**QEMU** (`qemu-system-i386`, TCG, /opt/homebrew): emulates **386+ always** (so it
is the **tier-2** path) and emulates **no extended-configurable RAM board at all**.
Used for headless XMS `.SYS` install/GetVersion/QueryFree validation via port-0xE9
postcards (see the harness in [[xmm286-ramboard-caching]]). **TCG timing gotcha:**
the PIT advances in host wall-clock while the CPU runs sub-µs, so a fine-grained
latency benchmark cannot resolve a per-byte slope — the #79 SEED-time calibration
correctly returns **SPEED_UNKNOWN** there (honest fail-safe, not a bug); the ratio
math is proven by the host test instead.

**Tier → emulator/profile:** 8088/tier-0 → 86Box `glabios` profile (`/tmp/xmm286xt`);
286/tier-1 → 86Box `ami286` (`/tmp/xmm286vm`); 386+/tier-2 → QEMU, or 86Box
386/Pentium (`/tmp/xmm286p5`). Profile isolation + the headless-86Box SIGKILL
disposal rule are in [[xmm286-86box-isolation]].
