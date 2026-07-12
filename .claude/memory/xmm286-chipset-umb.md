---
name: xmm286-chipset-umb
description: "XMMx86 chipset shadow-RAM UMB provisioning (SCAT/NEAT) + mm_arbitrate INIT config decision — what's built, the default-on policy, and the resident-wiring constraint (stub is pure asm → needs a blob thunk)"
metadata:
  node_type: memory
  type: project
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

New capability line started 2026-07-02 (sidequest from the UMB_DRVR/SCATsx datasheet):
**chipset shadow-RAM UMB provisioning** — create R/W UMBs by reprogramming the
motherboard chipset's shadow-RAM enable registers in REAL mode (no board, no 386
paging), the technique QEMM/386MAX use to backfill the UMA. Complements the existing
board-backed UMA ([[xmm286-loadhigh-design]] #73/#106) and passive uma_find.

**DONE + committed (tested, default .SYS byte-identical — this is INIT/host policy not
yet linked into the shipping engine):**
- **SCAT `scat_shadow_set`/`scat_shadow_get`** in `ck286.c` (commit 9670426). `ops_ct_scat`
  now has real shadow/UMB ops like NEAT. Register model (verified 3 ways: 82C836 datasheet
  ↔ 86Box `src/chipset/scat.c` ↔ our `SCATEMM.SYS` binary): 0x22/0x23 index/data;
  **0x48** ROM-enable (per-32K, bit SET=ROM asserted → CLEAR for a UMB, OPPOSITE polarity to
  NEAT RB1); **0x49** write-protect (per-32K [INFERRED]; 0=RW UMB, 1=RO); **0x4B/0x4C**
  shadow-enable (per-16K, C0000-DFFFF / E0000-FFFFF). Region 0=C0000, 16 regions C0000-FFFFF
  (0x4A=A0000-BFFFF video, excluded). `scat_shadow_set` pairs shadow-enable with ROM-off (no
  contention). Precondition: SCAT_DRAM_CONFIGURATION 0x4D low nibble ≥4 or scat.c force-disables
  shadow (mm_claim_umb's write/read-back VERIFY catches a block that fails to become RAM).
- **`mm_arbitrate`** (`mm_plan.c`/`.h`, commit 64297b7) — the INIT "decide best config of each"
  policy over the mm_provider registry: EMS→first bank-switch board; UMB→shadow chipset PREFERRED
  (free, no board page) else a UMB-capable board (board-backed-UMA fallback); extent→linear board.
  COMPOSE by region-exclusion: the EMS board's frame block(s) go in `plan.excl[]`, handed to
  `xms_umb_setup_from_uma()` so the chipset shadow pass skips the live frame — no UMA double-claim.
  `mm_reset()` added (host/test-guarded `#ifndef __WATCOMC__` so the resident stays byte-identical).
  Tests: test_ck286.c SCAT block, test_mm_plan.c 13/13.
- **USER POLICY DECISION (2026-07-02): default-ON, verify-gated** — auto-provision chipset UMBs at
  boot whenever a UMB-capable chipset is detected (matches the auto-detect philosophy of uma_find /
  #73). Interlocks: per-block write/read-back verify + #71 AA55 ROM-signature guard + arbiter frame-exclude.

**The provisioning pipeline it plugs into ALREADY EXISTS and is 86Box-proven for NEAT:**
`uma_scan` (umamap.c, honors excludes) → `uma_umb_candidates` → `mm_claim_umb` (→ chipset
`shadow_set(RW)`) → `uma_probe_writable` VERIFY → `xms_umb_setup_from_uma(excl,n)` seeds the pool.
`umafill.c` is the DOS capstone that runs the whole stack. SCAT just needed a real shadow_set.

**RESIDENT WIRING DONE + committed + SAFETY-validated (task #126, commits 4f72e78 + 7c2a51a):**
Built as a CHIP-gated blob following the EMS/CACHE blob-thunk pattern:
- `chipset_umb.c` — `chipset_umb_provision(excl_seg, excl_para)`: `ck286_detect` → if `shadow_regions>0`,
  `uma_scan` the empties (excl range reserves a live board frame) → `ops->shadow_set(region, SHADOW_RW)`
  each candidate. Direct ck286 ops, NO mm_provider (blob BSS unzeroed → a registry counter would be
  garbage). Host test 7/0 (test_chipset_umb.c via umasim + cksim).
- `chip_head.asm` — blob entry head (CHIP_OFF_PROVISION=0 thunk, private stack, Watcom AX/DX arg ABI).
- build_loadhigh.sh CHIP=1 → eng_chip.bin (chip_head + chipset_umb + ck286 + ck_io + umamap + uma_io) +
  reloc_chip.bin (diff-derived). `xmmx86.asm`: incbin blob_chip/reloc_chip in _ITEXT (reclaimed),
  `chip_reloc_words` (rebase-in-place), and a pre-pass BEFORE uma_find that reloc's + far-calls
  CHIP_OFF_PROVISION with excl 0/0 (uma_scan's empty-classifier auto-skips a board-pinned region, so no
  explicit exclude needed). INIT-only blob → **ZERO resident bytes** (chip blob = 3070 B, reclaimed).
- **Validated SAFE**: DEFAULT build (CHIP off) byte-IDENTICAL (21400 / 1db1a8fad48b3c9f); CHIP=1 build
  (24846 B) **boots under QEMU** (FreeDOS loads it, XMSPROBE runs) and emits the **SAME postcards as
  default** (`e180 e200 0301 e423 3b23 3bee`) → the pre-pass no-ops cleanly on a no-C&T-chipset machine.
  Harness: scratchpad/sys_harness.sh (QEMU i386 + FreeDOS + xmsprobe.com; QEMU has NO SCAT, so no-op path).
- **CHIP is still build-gated (opt-in), NOT default** — deliberately: flip to default (the user's
  default-on policy) only AFTER the positive SCAT validation below.

**POSITIVE SCAT VALIDATION on 86Box — chipset provisioning PROVEN, 3 real bugs fixed (2026-07-03, commit 470bb33):**
Machine: **`deskmaster286` (Samsung Deskmaster 286)** boots headless (profile /tmp/xmm286scat; ROM
`machines/deskmaster286/SAMSUNG-DESKMASTER-28612-ROM.BIN` via raw.githubusercontent, NOT the contents
API which mangles binaries; 1.44M FreeDOS floppy /tmp/144m/x86BOOT.img; 80s timeout — POST is slow at
≥4MB). Harness: scratchpad/scat_try.sh (LOADDRV=1 MEM=4096). **Must run ≥~4MB**: SCAT force-disables
shadow unless DRAM config **0x4D low-nibble ≥ 4** (deskmaster286: 640K→0x4D=02 shadow OFF; 4096K→0x4D=06 ON).
Live-chipset RE (ckdump.asm dumps 0x22/0x23) caught **3 bugs the cksim host sim had masked** — all fixed:
  1. **SCAT detect read the wrong reg**: probed 0x17==0x11, but 82C235 version is at **0x40** (=01/04 plain,
     13 SX; live 40=01). Now reads 0x40 + corroborates 0x48!=0xFF. [[xmm286-chipset-umb]] host sim answered
     any index so it "passed" — same trap neat_probe documents.
  2. **legacy_port_valid() gate rejected SCAT**: it probes index 0x00 (floats 0xFF on SCAT; scat_in has no
     `case 0x22`) → removed from ct_scat_probe.
  3. **uma_probe_writable() non-volatile `p`**: -os folded the read-back into the just-written probe → EVERY
     block (even open bus) reported writable → all empty UMA misclassified UMA_RAM → 0 candidates. Made `p`
     volatile. **Impacts the whole uma_scan UMB path, not just chipset.**
PROVEN: provisioner detects the 82C235 + shadow-enables 12 empty UMA blocks (0x4B=FF, 0x4C=0F); UMA reads
flip **open-bus 0xFF → shadow-RAM 0x00** (umapeek.asm). Tools added: umbprobe/ckdump/umapeek/shadon .asm.

**NEAT (CS8221) validated too — SAME framework, ZERO new driver code (2026-07-03):** machine **`px286`
(Kenitec/px286, ROM `machines/px286/KENITEC.BIN`) boots headless** (ami286 = AMI Setup wall, skip; px286 is
the NEAT deskmaster-equivalent). My ck286.c NEAT model was ALREADY correct vs live neat.c: `neat_probe`
matches (port 0x22 IS a readable index latch on NEAT — `neat.c:982 case 0x22: ret=indx` — UNLIKE SCAT, and
data window 0x60-0x6E); `neat_shadow_set(RW)` + `neat_shadow_bits` match neat.c's recipe exactly (RB1 0x65
per-64K: ROM-bit `3-(region>>2)` set=ROM off, shadow-write-bit `7-(region>>2)` clear=R/W; RB4 0x68 / RB5 0x69
per-16K enable; neat.c `write = write && read`). The shared **uma_probe_writable volatile fix** (found via
SCAT) is what made NEAT work. **PROVEN on px286 @4096K**: driver detects NEAT + shadow-enables 12 blocks
(live: 65=00→0E, 68=00→FF, 69=00→0F), UMA flips open-bus FF→RAM 00. NEAT reg dumper: ckdumpn.asm (indices
64/65/66/67/68/69/6A/6F); shadon_n.asm standalone enable. NEAT registers: 0x64 RB0 ver, 0x65 RB1 (ROM+shadow-
RW), 0x66/0x67 RB2/RB3 mem-enable, 0x68 RB4 (SHEN C-D), 0x69 RB5 (SHEN E-F), 0x6F RB12 (A20 bit1).

**✅ SCAT UMB>0 PROVEN — the 0x4E "relocation" theory was WRONG (2026-07-04, commit 50d4559):** the earlier
"shadow is READ-ONLY, needs 0x4E DRAM relocation" conclusion **over-generalized the NEAT/px286 finding to
SCAT** — it was never actually write-tested on SCAT (umapeek only tested READS: FF→00). Re-checked from
86Box `scat.c` `shadow_state_update`: an enabled shadow block is mapped **MEM_READ_INTERNAL|MEM_WRITE_INTERNAL
(full R/W)** whenever the shadow-enable bit is set AND **0x4D low nibble ≥ 4**; scat.c force-zeroes the shadow
only when the nibble < 4, and **never consults the write-protect reg 0x49 at all**. NO 0x4E relocation is
involved in shadow writability. **PROVEN end-to-end on `deskmaster286` @4MB** (new profile /tmp/xmm286dm,
deskmaster ROMs, machine=deskmaster286, mem_size=4096): BIOS sets 0x4D=0x06; raw probe D0000 write 0x55→0x55 /
0xAA→0xAA; **umafill reports 12/12 candidate blocks C0000-EFFFF (192 KB) → usable R/W UMBs**. Driver now guards
it: `scat_shadow_set` refuses RW/RO enable when 0x4D low nibble < 4 (`HAL_ERR_UNSUP`); DISABLED always allowed;
write/read-back VERIFY is the backstop. Tests updated (test_ck286/test_chipset_umb set 0x4D≥4 + low-DRAM→0
cases). Host suite 32/0; default resident byte-identical (ck286 is CHIP-blob-only). **CHIP can now be flipped
to default-on for SCAT machines — that's the remaining POLICY step (needs a wider "does it help/no-harm on
non-SCAT" pass, esp. that ck286_detect no-ops safely everywhere).**
**NEAT/px286 still RO** — that part stands: lines below (RB7/UMAREL deep-dive) concluded px286's NEAT DRAM
banking is UNMODELED by 86Box (RB6/7/8 all 0x00), a px286-specific 86Box limit, not a driver bug. A real NEAT
machine 86Box models with DRAM banking (or real HW) would be needed to prove NEAT UMB>0; SCAT is the proven path.

~~REMAINING — resident wiring (task #126), a real build/segment increment (NOT yet started):~~
The stub `xmmx86.asm` links **ONLY xmmx86.obj — it is PURE ASSEMBLY**; `uma_find` is asm; the base
XMS engine + EMS/CACHE are pre-linked BLOBS embedded as data. The board-backed-UMA and /EMSHIGH
pre-passes are C thunks compiled INTO the cache/ems blobs (`CACHE_OFF_UMAPIN`, `EMS_OFF_UMAPIN`),
far-called by the stub BEFORE `uma_find` (xmmx86.asm ~line 651). So the chipset-shadow provisioner
must follow the SAME pattern: a C entry (proposed `chipset_umb_provision(tier)`: `ck286_detect` +
`bd_detect` → mm_from_chipset/board → mm_register → `mm_arbitrate` → if plan.umb==chipset, uma_scan
→ mm_claim_umb the non-excluded empty blocks so they become writable) compiled into a blob at a
fixed offset (`*_OFF_PROVISION`), far-called by the stub before uma_find, which then claims the
newly-exposed UMBs and hands them to the engine via boot_umb_seg/para. Needs a blob HOME (chipset
shadow is a base capability — any tier, no board — so it doesn't fit the board-only EMS/CACHE blobs;
likely its own tiny INIT blob or a reclaimable base-engine tail), reclaim accounting, build
composition in build_loadhigh.sh, then **86Box validation on a headless SCAT machine** (poke like
Headland §8, then full driver). 86Box DOES emulate SCAT (scat.c) so it's end-to-end validatable —
find a headless-bootable SCAT profile (the Headland-style step-2 gate; see [[xmm286-86box-isolation]]).

**UMB_DRVR 5.22 disasm RE (2026-07-03, Downloads/umbdrvr → scratchpad/umbdrvr/RE_FINDINGS.md):** the
reference driver's NEAT(/C=01)+SCAT(/C=05) handlers CONFIRM our shadow/ROM/WP register model bit-for-bit
(NEAT writes RB1 0x65=0x0F, RB4 0x68=FF, RB5 0x69=FF; SCAT writes 0x48/0x49/0x4B/0x4C) via the 0x22/0x23
index/data helpers (== legacy_read/write_default, incl. the EB00 I/O-delay pad). **BUT it exposed a real
correctness GAP: our provisioner shadow-enables BLIND, while UMB_DRVR first SURVEYS the memory/bank-config
registers and programs them:** NEAT WRITES **RB7 0x6b (bank-enable), memory-size-gated via INT 15h AH=88h
(clears bit6 if ext≤0x180KB)** — we DON'T write RB7 at all → prime suspect for the RO shadow (bank-enable
likely routes writable DRAM behind the UMA). SCAT READS DRAM-cfg + **EXTENDED_BOUNDARY 0x4E (bit0x40)** +
low-nibble==3 (the exactly-1MB relocation case) for policy but only WRITES the shadow regs (matches us) →
SCAT RO is more likely a 86Box DRAM-population detail. **RB7 EXPERIMENT DONE (2026-07-03): RB7 0x6b bit6 = RB7_UMAREL "relocate 640-1024K to 1M" (neat.c:170).
Tested clearing it standalone on px286 → NO-OP: px286's RB7 is already 0x00 (UMAREL clear), and shadow
stays RO. Deeper cause found: neat.c shadow write = ram[addr-virt_base+phys_base], and shadow phys_base=
virt_base=0xC0000 (neat.c:1073, never relocated) → writes SHOULD hit ram[0xC0000] (in the 4MB array; reads
DO return its 00), yet writes drop. px286's NEAT DRAM-bank regs RB6/RB7/RB8 (6a/6b/6c) are ALL 0x00 =
unprogrammed → px286's NEAT DRAM banking isn't modeled, so the shadow region has no writable backing. This
is a px286-specific 86Box modeling limit, NOT a driver bug and NOT fixable by more register writes.**
CONCLUSION: shadow-register model is CONFIRMED correct 4 ways (86Box src + DOC + live + driver disasm). The
RB7/UMAREL clear IS correct reference behavior for the exactly-1MB relocation case (UMB_DRVR guards it with
INT15h ext<=384KB) and could be added guarded to neat_shadow_set, but is UNVALIDATABLE here (no-op on px286)
— so per the don't-ship-unvalidated-chipset-writes principle it was NOT baked in. A positive UMB>0 needs a
NEAT machine 86Box models with real DRAM banking, or real hardware. CHIP stays opt-in.

RE record for the register model: `docs/re/ct-scat-82c235.md` (SCAT) + the acquired UMB_DRVR 5.22
(Christopher Blum, ~20-chipset shadow-RAM UMB catalog: NEAT/SCAT/OPTi/VLSI/ETEQ/SiS/TI…) in
Downloads/umbdrvr — the UMB counterpart to the EMS drivers. Related: [[xmm286-emulator-board-model]].
