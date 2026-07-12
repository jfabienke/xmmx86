---
name: xmm286-phase4-xms-over-ems
description: "XMMx86 Phase 4 (§8) — serve XMS extended memory out of a bank-switched EMS board via windowed Move; increment status, blob decision, and the inc4/inc5 coupling"
metadata: 
  node_type: memory
  type: project
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

**Phase 4 = serve XMS out of a *bank-switched* board** (ISA_BOARD_MEMORY.md §8): a
board-backed EMB is an ordered list of 16 KB board pages with NO linear address; Move
(0Bh) windows each ≤16 KB page-bounded chunk through the UMA frame, Lock (0Ch) migrates
the block into motherboard-extended RAM. Tier-1/2, board-conditional. Distinct from #79
(linear-extent caching) — see [[xmm286-ramboard-caching]]. §10 flags it niche (~5% value).

**ALL FIVE INCREMENTS IMPLEMENTED + COMMITTED (branch `feat/ems-tier0`).**
- **inc 1** `c4735c9` — windowed Move core, board↔conv.
- **inc 2+3** `bdafd3b` — board↔ext (mover + A20 bracket; the mapped frame IS the buffer) +
  Lock-migrate (extent_alloc fast dest → walk board→ext → free pages → flip on_board=0;
  REQUIRED, fails 0xAD if no fast RAM) + fast-first spill (gate on `g_bfreen>0`, NOT
  g_board_bd — the host sim registers a NULL bd).
- **inc 4** `09a9c55` — target integration: `CACHE_OFF_MOVE` at blob offset 8 +
  `cache_move_entry` (stack-switch, mirrors cache_seed_entry); `cache_board_move()` +
  `xb_ext_copy` (ext side via cfg->copy/bench_* per chunk) in **cache_move.c**;
  `board_move_dispatch()` in xms_emb.c (host=walk, target=marshal cfg + far-call); the
  board bookkeeping moved host-only → `|| XMM_CACHE` (resident in the CACHE build).
  **Real bug the target build caught:** `far *bp, *op` left op NEAR → MK_FP truncated its
  segment; fixed to two `far` declarators. Host testing could never have found it.
- **inc 5** `4eb1072` — SEED registers a bank-switched board (no linear extent but a board
  answered) as an XMS pool: bd_count_pages + frame → cfg → xms_board_pool_init.

**Verification: host logic 95/95 (all 27 suites 0 failed); TARGET build-verified via the
native Watcom toolchain ([[xmm286-native-watcom-toolchain]]) — default byte-identical
(20706 B/tier2=0x2cda) every step, CACHE links (blob ~4.4 KB, resident engine +~2.7 KB).**

**86Box END-TO-END: PASSED 2026-07-01** on a real emulated 286 (ami286 + `ems5150` @0x208
frame D000, `box_ems5150.cfg`, mem_size=640 so the board is the SOLE XMS source). Binary
IS present: `/private/tmp/86box-src/build/src/86Box` (v6.0, offscreen). RESULT.TXT (client
stdout → FDAUTO redirect, read back via mtype):
`QueryFree total=1952 KB` (122 pages registered — bank-switched board pool, matches the #78
"128-page" EMS validation) · `AllocEMB 40 KB` board-backed · `Lock → 0xAD` (declines migrate,
no fast RAM) · **`PASS: 20 KB conv→board→conv round-trip (crosses a page)`** — windowed Move
drives the real D000 frame. Detection + registration + windowed Move + fail-loud Lock all
proven on hardware.

**THE REAL BUGS the e2e caught (record CORRECTED 2026-07-02** — the first "LOADALL
self-alias" diagnosis was WRONG; the mover never ran at all). All in `||XMM_CACHE` /
`XMM_CACHE` regions, default stays 20706 B byte-identical:
1. **A20 not bracketed around the seed probe** (real, kept): with A20 off, >1 MB probe
   addresses wrap into conventional RAM → large phantom. FIX: bracket seed() like Move.
2. **ORDERING: the seed borrowed an UNPROVEN mover.** `g_fast` is established lazily by
   `fast_path_ensure` on the first **Move** (xms_core.c), but `cache_drive_seed` runs on the
   first **XMS call** (any fn) — so `backend_copy` refused every copy (rc −1, `!g_fast`).
   FIX: cache_drive_seed proves the mover pre-seed (throwaway 1 KB EMB + `g_xfer_self_test`,
   inside the A20 bracket; on a 0-ext machine alloc fails ⇒ honestly unproven).
3. **FAIL-LOUD GAP: the seam swallowed the mover's rc.** `cache_peek_c/poke_c` bounce
   through a scratch word; with rc ignored, a refused poke+peek ECHOES the scratch → the
   probe sees exactly ONE phantom block anywhere (this was the "64 KB self-alias"; also why
   the A20 fix changed nothing). FIX: peek returns 0xFFFF (open bus) on rc≠0.
4. **rc plumbing for real data:** `cfg->copy_rc`/`mv_rc` in cache_abi.h; `cache_copy_c`
   records g_xfer rc; `xb_ext_copy` aborts the walk + flags; `board_move_dispatch` → int;
   Move → 0x8E on failure, Lock-migrate → **clean rollback** (extent_free, stay on_board,
   0xAD — board data intact since migrate only reads it).
   The single-block-reject mask in cache_seed was REMOVED (phantom now structurally
   impossible). HMA clamp (≥1088) + add_slow(cfg->base_kb) kept — correct regardless.

**FULL-FAT e2e PASSED 2026-07-02** (`box_ems5150_ext.cfg`: ami286 mem_size=2048 → 640 conv
+ 1024K ext + 2 MB ems5150; CMOS nvr ext=0x0400 both at 0x17/18 and 0x30/31): QueryFree
2979 KB (fast+board), `PASS conv->fast->conv (mover live)` — **first proof LOADALL works in
86Box ami286** — greedy 11×256K exhausts fast → spill, `PASS spilled-handle round-trip`,
`Lock-migrate lin=0x121400` into the freed fast hole, `PASS migrate preserved data`.
0-ext profile re-run also green (regression). xmstst.c v2 is dual-profile-adaptive
(Lock-probe on the first alloc discriminates the machine). The "122 vs 128 pages" puzzle
is CLOSED (2026-07-02): NOT a bug — bd_count_pages returns 128 in every context (proven
via board-RAM stash: blob wrote 128, engine read 128, g_bfree[0]={0,128}); the 96 KB delta
is **FreeCOM's XMS shell-swap allocation** spilling to the board on a 0-ext machine
(QueryFree reports FREE, not capacity) — which is incidental real-workload proof of the
windowed Move. Telemetry lesson: [POST80] stderr capture works on glabios/XT only, NOT on
ami286 (postcard_enabled=1 tested); on 286 profiles use the **board-RAM stash + `boardmap
<board> dump`** channel (recipe in COMPACTION_HANDOFF §6.2a; knobs: LHTRACE=1 /
CACHE_XCFLAGS=-dCACHE_TRACE).

Detection needed a READABLE board: our `board_lotech_2mb` is `readable=0` (write-only card)
so `bd_probe` skips it; `board_ems5150t` is `readable=1` → detected. ami286 boot needs the
CMOS-repair from [[xmm286-86box-isolation]] (ext=0 to match mem_size=640). E000/D000 frame
NOT handed out as a UMB (no DOS=UMB + #67 skip), so no /EXCLUDE needed for this test.
Harness: `rampage-jit/xmstst.c` (INT 2Fh XMS client, #pragma-aux far-calls; note fn 08h
QueryFree returns BL=error so the total-ptr can't ride BX — pack DX:AX).

Docs: docs/COMPACTION_HANDOFF.md §3/§4/§4a; plan `~/.claude/plans/majestic-growing-comet.md`.
