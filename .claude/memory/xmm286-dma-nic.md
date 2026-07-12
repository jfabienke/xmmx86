---
name: xmm286-dma-nic
description: "DMA-safe extended-memory for ISA bus-master NICs (XDMABUF) — manager side built + host-green, opt-in DMANIC=1, NIC/device-side is the real-HW wall"
metadata: 
  node_type: memory
  type: project
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

**DMA-NIC / XDMABUF** (`docs/DMA_NIC_ARCHITECTURE.md`, dma.h frozen ABI): a private contract for a 286
network fast path — an ISA bus-master NIC (3C515 / PCnet-ISA, 24-bit, needs buffers <16MB) DMAs frames
directly into **extended-memory packet buffers**, CPU reaches them via **286 LOADALL** windows (the
xmem_*/xpkt_* primitives, riding the shared Phase-4 `g_xfer` mover). No pmode, no bounce buffers.

**MANAGER SIDE BUILT + host-green (commit f36d5d7, 2026-07-04)** — the doc's old "deferred" was stale:
- `dma_alloc.c` — `dma_pool_init`/`dma_alloc`/`dma_free`, constraint enforcement (min/max phys, pow2 align,
  boundary no-cross, contiguity, pinning), `dma_sync_*` (→ MM_CAP_NONCACHE/nc_set on cached chipsets). 19 host checks.
- `xmem.c` — LOADALL CPU-side accessors over g_xfer. 5 host checks.
- `dma_selftest.c` — the fast-path gate: `DMA_ST_OK/NO_POOL/A20/ROUNDTRIP/CONSTRAINT`. Proves ONLY the
  MM/CPU side (pool reserved, A20 held, LOADALL round-trip, alignment/boundary). 4 host checks.
- **XDMABUF reservation WIRED into INIT** (`xms_core.c`, before `xms_emb_init`): carves `DMA_NIC_RESERVE_KB`
  (default 128) off the TOP of the extended pool before publishing XMS free; EMB gets the remainder.

**Build: opt-in `DMANIC=1 [RESVKB=n] ./build_loadhigh.sh`** (composable with tiers 1/2, NOT with CACHE —
build errors if both). OFF by default → resident byte-identical 21400/1db1a8fad48b3c9f; DMANIC=1 links
dma_alloc/xmem/dma_selftest into tiers 1/2 → ~26198 B .SYS. `dma_selftest` is NOT auto-run at INIT (LOADALL
during CONFIG.SYS hangs boot — same reason the Move self-test defers to first use); the NIC path calls it later.

**DEVICE-SIDE MEMORY CONTRACT PROVEN on 86Box (2026-07-04, commit 3f50bdb, `flopdma.c`)** — the crack in
the wall I'd said needed real HW. The software-requested 8237 probe ([[xmm286-dma-probe]]) can't validate on
86Box (device-driven DMA), so use the floppy — the one DMA engine 86Box drives for real. `flopdma.c` manually
programs **8237 ch2 (24-bit via the page register 0x81) + the 765 FDC** to read a sector into physical
**0x100000**, reads back via a real-mode **FFFF: window** (A20 enabled+verified first so a DMA can't wrap
low). deskmaster286 @4MB: sentinel C3→sector data, full 512B memcmp vs INT13 golden = MATCH, 0x55AA present.
→ **86Box honors the page register, lands device DMA ≥1MB, CPU reads it back** = the XDMABUF memory contract,
e2e. Generalizes to any <16MB page (8237 doesn't care about address); only CPU-side readback is address-
dependent (HMA=FFFF: window; higher needs LOADALL/unreal).
**STILL real-HW-gated:** (a) the co-designed **NIC driver** (3C515/PCnet-ISA) is unwritten; (b) a **true
card-arbitrated bus master** (not the 8237 path, w/ constraint#3 CLI hazard) — 86Box has no ISA bus-master
NIC (NE2000=PIO). `dma_selftest` still doesn't claim gate #4 in-driver.
**286 LOADALL CHASED + RESOLVED (2026-07-05, `loadtest.c`)** — my "LOADALL broken" side-finding was WRONG.
Root cause of flopdma's 0x200000 readback fails was the ADDRESS (SCAT deskmaster @4MB doesn't back/map
0x200000 flat), NOT LOADALL. Proven by driving the resident's own `loadall_xfer` at 0x100000 (known RAM via
flopdma's FFFF: oracle):
- **86Box DOES implement 286 LOADALL** — empirically (writes work) AND in source (`opLOADALL`,
  `x86_ops_misc.h:891`, loads 24-bit DS/ES bases; wired in 286 optable `386_ops.h`).
- **WRITE (conv→ext, ES.base≥1MB): WORKS**, repeatedly, oracle-confirmed (W1✅ W2✅ = not a 2nd-call issue).
- **READ (ext→conv, DS.base≥1MB): genuinely FREEZES the 286** — RE-VERIFIED FROM SCRATCH 2026-07-05 with a
  clean minimal probe `ldrd.c` (not the old multi-call loadtest.c). Re-verification is DEFINITIVE, see below.
**UPSTREAM #7389 CLOSED (2026-07-05): my MECHANISM was wrong, but the PHENOMENON is REAL.** Maintainer
**OBattler**: *"That DS and SS stuff is only relevant to the recompiler, which is not used on a 286 at all."* —
correct: the 286 interpreter `loadall_load_segment` (`x86_ops_misc.h:904`) sets `s->base = segdat2 & 0x00ffffff`
identically for ES/CS/SS/DS, and NOTFLATDS/SS are recompiler-only. So my "no NOTFLATES → asymmetry" theory was
WRONG. **BUT the hang is NOT a test artifact** — `ldrd.c` re-verification (seed 0x100000 via trusted FFFF:
window, then make the ext-DS read the FIRST-AND-ONLY LOADALL call) reproduces it, ISOLATED:
  - `L0 post` prints → **LOADALL instr with DS.base=0x100000 completes FINE** (not the instruction).
  - `READ pre` prints, `READ post` NEVER → the **`rep movsw` that READS through DS.base≥1MB is what freezes.**
  - Exactly ONE `=== BOOT ===` marker → a TRUE FREEZE, not a fault→reset loop.
  - Same physical 0x100000 reads fine via a real-mode FFFF: window; the identical movsw WRITES fine when ES
    carries the ≥1MB base. So it's specifically **READ + cached-segment-base≥1MB**.
  - **Machine-INDEPENDENT: reproduced on `deskmaster286` (SCAT) AND `px286` (non-SCAT), both 86Box v6.0.**
So there IS a real 86Box 286-core defect in the memory-READ path for a segment whose cached base ≥1MB (writes
to such a base work; the LOADALL instruction is fine). OBattler only rejected my *explanation*, not the repro
(the original issue led with the wrong mechanism). **A clean re-file/re-open is justified — but lead with the
minimal `ldrd.c` repro and ZERO mechanism claims** (do NOT cite NOTFLAT*). Get user sign-off before posting.
Probe: `rampage-jit/ldrd.c` (+ xms_loadall.c + loadall.obj; exe gitignored). Old scratchpad draft
`86box-issue-loadall-read.md` is superseded (wrong mechanism).
**⚠️ `rampage-jit/prasm.asm`+`prtest.c` (a from-scratch standalone LOADALL probe, built to rule out our
mover) is UNRELIABLE — DO NOT TRUST IT.** It gave layout-sensitive results (single `mov [0]` read COMPLETED
in one build, FROZE in a trivially-rebuilt one; deterministic within a build, contradictory across builds) →
a latent bug in the hand-rolled LOADALL (no verified-write baseline like loadall.asm has). So it can NOT
independently isolate mov-vs-rep or exonerate our mover. Reliable evidence remains **ldrd.c only** (built on
loadall.asm, whose LOADALL machinery is proven correct by ldrd's working ext-WRITES + FFFF: oracle match).
The mover is exonerated by CONSTRUCTION SYMMETRY instead: loadall_build_move builds DS and ES descriptors
identically (both base+0x93+0xFFFF); ext-writes (ES.base>=1MB) work; only ext-reads (DS.base>=1MB) freeze —
same code path, only the numeric base differs, so it is not our code. Whether a plain `mov` ext-read (vs
`rep movsw`) also freezes is UNKNOWN (the flaky probe can't answer). To settle independently: give prasm a
verified-write self-test first, or use real 286 HW / an 86Box debug build with CPU logging.
**CONSEQUENCE:** tier-1 (286) `xmem_*`/`xpkt_*` READS + any 286 XMS-Move FETCH remain **unvalidatable on 86Box**
(freeze). The WRITE half + the whole 386+ unreal mover are fine. Real-286 HW or a fixed 86Box 286 read path is
the gate. If we ever need a 286 ext-read that runs on 86Box, VLSI's pmode/INT-15h-87h approach ([[xmm286-dma-nic]]
below) is the proven alternative to the LOADALL-unreal read.
**QEMU CROSS-CHECK (`movtest.c`): 386+ read path is CLEAN on QEMU** — g_xfer_self_test (conv→ext→conv incl. ext
read-back) PASS + explicit 0x100000 read matches FFFF: sentinel + 0x400000 round-trip OK. (QEMU has no 286, so it
never exercised LOADALL.) Tier-2 reads proven on BOTH emulators; tier-1 286-LOADALL read status is now OPEN. **KEY harness lesson: g_xfer_copy_lin is a
no-op until `g_xfer_self_test(scratch_lin)` enables g_fast** (backend_copy gates on g_fast; init alone doesn't
set it) — the self-test itself IS the ext round-trip proof. (AH=87h is separately just unsupported/quirky on that BIOS —
didn't chase; irrelevant since we don't use it.) `loadtest.c` committed as the probe (exe gitignored). Harness
gotchas learned: 86Box drops in-VM floppy writes on -s KILL UNLESS it boots+runs (then flushes live, so
per-line fopen/append/fclose persists through a hang); boot floppy mounts on `fdd_01_fn` (=drive A:), which
was MISSING from the deskmaster cfg. No DMANIC boot smoke run (reservation is pure arithmetic + host-tested).

**#7389 RE-TEST on OBattler's fix + LAYOUT-SENSITIVITY RE-CONFIRMED (2026-07-06).** Built 86Box master
with **OBattler's commit `9324e7a`** (`set_segment_limit`/`loadall_load_segment`, x86_ops_misc.h) AND a
pre-fix build; A/B on deskmaster286 @4MB, dynarec off. **The fix does NOT resolve the freeze** — expected,
since it only touches recompiler-only NOTFLATDS/SS (a 286 interpreter never uses them). Re-confirmed the
solid facts (LOADALL instr fine via 0-word `L0`; ext-WRITES fine; only `rep movsw` READ through DS.base≥1MB
freezes; one true freeze). **BUT the big correction: the pass/freeze is PROGRAM/LAYOUT-SENSITIVE, so the
"cold-start / a 0-word warm-up primes the read path" model I briefly formed is REFUTED.** Two separately-
compiled DOS programs with the **byte-identical** LOADALL sequence (seed 0x100000 via FFFF: window → 0-word
high-DS LOADALL → `rep movsw` read 512B) give **deterministic-but-OPPOSITE** results: `warmup.c` PASSES
(×3), `ldrd.c` FREEZES (×2); `wtr2.c` (has cbuf + warm + interleaved write) PASSES, `wrthenrd.c` (cold read)
FREEZES — but `ldrd`(cbuf,warm)=FREEZE vs `wtr2`(cbuf,warm)=PASS kills every clean predictor (size,
direction, warm-vs-cold, has-cbuf). **VERSION-INDEPENDENT: warmup=PASS and ldrd=FREEZE reproduce IDENTICALLY
on BOTH the pre-fix build AND the 9324e7a build** → the fix provably changed nothing here (as expected for
recompiler-only code). (Old build had drifted into a headless BIOS hang after many new-build
runs rewrote the deskmaster nvr; refreshing `nvr/deskmaster286.nvr` from the session's original copy
unstuck it — exact CMOS byte not pinned, just restore a known-good nvr if the old build hangs at F000.) They differ only in buffer layout / an A20 self-check / a few printfs =
**memory layout + surrounding code**, exactly the `prasm.asm` layout-sensitivity this note already flags.
**So `ldrd.c` is NOT the uniquely-reliable probe the 2026-07-05 text claims — its freeze is real but its
pass/freeze is as layout-dependent as prasm's.** A layout-flippable freeze ⇒ the 286 read path likely
dereferences **uninitialized / host-pointer state** valid for writes but not for certain reads — a real bug,
just not a clean one-line repro. **Practical consequence UNCHANGED & reinforced:** 286 ext-DS reads via
LOADALL are UNRELIABLE on 86Box (freeze on some layouts, regardless of warm-up); real-286 HW or a fixed
86Box read path (localize via CPU-logging build on a FREEZE binary) remains the gate; VLSI pmode/INT-15h-87h
is the proven 86Box-safe alternative (below). Honest follow-up drafted at scratchpad
`issue7389_followup.md` (leads with the layout-sensitivity + offers OBattler a PASS+FREEZE binary pair with
identical read sequence for a direct diff; ZERO mechanism claims). Probes: warmup.c/ldrd.c/wrthenrd.c/
sizesweep.c/wtr2.c (over loadall.asm+xms_loadall.c; exes gitignored). Harness gotcha: repeated new-binary
runs rewrite the deskmaster nvr under a short name (`deskmaster286.nvr`) vs the old build's long-name nvr →
old build then hangs at BIOS headless; not a test result.

**#7389 CORROBORATION (2026-07-05, from VLSI's own VEMM.ASM ©1989 source, artifacts/vendor-tsr/vlsi/):**
VLSI's production 286 EMS mover does **NOT use LOADALL at all** — it enters real protected mode (LMSW +
INT 15h/AH=87h-style GDT block move: `MOV DS,<selector≥1MB>` + `REP MOVSB` for BOTH read and write) and A20s
via the **8042** (the port-0x92 fast path is present but COMMENTED OUT). No comments about 286 ext-read being
unreliable. Reading = the pmode `DS≥1MB` selector, which is exactly the path 86Box's opLOADALL botches
(NOTFLATDS, no NOTFLATES). Reinforces: the 86Box hang is LOADALL-*technique*-specific; VLSI shipped the
pmode+shutdown-reset path on real 286 silicon and it reads ext fine. If we ever need a 286 ext-read path that
runs on 86Box, the VLSI pmode/INT-15h-87h approach is the proven alternative to loadall.asm's unreal-mode read.
