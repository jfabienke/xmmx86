---
name: xmm286-jit-fragments
description: "XMMx86 board emitters are now NASM fragment templates (pktdrv-style sentinel pipeline): frag/ + tools/mkfrag.py -> build/board_frags.h -> frag_synthesize; legacy EMIT_BYTE C deleted after 204/204 parity; engine-grain composition explicitly rejected"
metadata: 
  node_type: memory
  type: project
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

**2026-07-02: the pktdrv JIT study + adoption (docs/JIT_FRAGMENTS.md is the full record).**

Studied `$HOME/Development/3com-pktdrv` (sibling project; its docs cite
this repo's `*_smc.asm` as its fragment palette's ancestor). Its shipping composer:
build-time `tools/mkfrag.py` assembles NASM fragments flat, scans for a sentinel
immediate (exactly-one-or-build-fails), emits byte+patch tables; cold runtime picks
the highest `cpu_min <= detected` variant per datapath step, `rep movsb`s into a
256-B resident buffer, patches io_base over the sentinel; resident datapath =
51-114 B, everything else reclaimed. Static ISR/API call emitted leaves via g_off[].

**Adopted into XMMx86** (all gates green; legacy hand-encoded emitters DELETED —
user decision — after a 204/204 fragment-vs-legacy byte-parity run):
- `frag/{out1,out1c,king3,ast4}.asm` — 4 shapes serve 9 roles (out1 alone = consec
  map + highoff map + all single-OUT unmaps). Multi-slot sentinels (imm16 0xE3A7…,
  imm8 0xD1…). `tools/mkfrag.py` → `build/board_frags.h` (gitignored; ALL THREE
  entrypoints regenerate: build_loadhigh.sh, host_test.sh, Makefile).
- KEY DELTA vs pktdrv: their slot patches ONCE (io_base); ours per CALL (window,
  page) → fragments are TEMPLATES; `frag_synthesize` (board.c) memcpys + computes
  slot values via the VID_* switch (enum MUST stay in sync with mkfrag.py ROLES).
- `bd_page_repatch`: per-chunk walk re-bank = repatch only the page slots (xb_bank
  caches the synthesized primitive per (bd,window)). SMC INVARIANT: the indirect
  call per invocation IS the prefetch flush (286-486); never fall through into a
  repatched buffer.
- Goldens: test_frag_parity.c (captured vectors + repatch(A→B)≡fresh(B) + rejects);
  `boardmap <board> frags` = on-target hex twin (byte-matched host goldens live on
  86Box); `mkfrag.py --dump` = build-time twin.
- **Engine-grain composition REJECTED** (recorded in JIT_FRAGMENTS.md): XMS hot
  calls move KBs (dispatch amortizes; packet-per-event economics don't apply),
  Watcom C DGROUP resident can't be data-free fragments, board-UMA load-high
  already made conventional footprint a 158-B stub. Blobs ARE the C-compatible
  version of the idea.

Validation: host 28/28 suites (goldens 35), default byte-identical 21400 B/
a69c3c98d5f5b2b0, CACHE re-based 0x108c/4882/33684, EMS 33652; live 86Box:
ems5150+lotech+aboveboard bank-switch PASS, XMS e2e both profiles PASS (HIGH@D800),
**8088 glabios EMS-provider smoke PASS** (restored 86box_ems_card.cfg; [POST80]
E-stream incl. EB AA EC 55 read-back). AST = pre-existing XT-variant gap.
GOTCHA that cost one run: every build knob writes `xmmx86.sys` — after EMS=1,
rebuild CACHE=1 before staging a 286 floppy (recorded in COMPACTION_HANDOFF 6.1a).

**BOARD AXIS (2026-07-02, user-directed after the footprint review):** the CACHE
build's ~4 KB engine-side board seam (spill/dispatch/pool/seed woven into xms_emb —
NOT blob-separable, it's branches in hot functions + handle fields) used to ride
every tier-1/2 engine. Fixed by extending #77's composition to a second axis: CACHE
builds carry FIVE engines (t0, t1, t1x, t2, t2x; plain = byte-identical to default's;
file 50880, extra images INIT-reclaimed); the stub runs the blob's CACHE_OFF_DETECT
in-image BEFORE select_tier (same delta-reloc pre-pass as UMAPIN) and sets
board_flag → x-variant + blob + CACHE_PARA reservation + header pokes ALL gated on
it (a plain engine lacks the boot_cache header fields at 8..13 — poking them would
corrupt it). Boardless-CACHE resident: 15,840 → **11,776 measured** (~240 B over the
default build = the stub's decision machinery). Board rigs re-verified: 416 B HIGH +
full suite + migrate.
Synergy noted in EMS_BOARD_CATALOG: pktdrv's XMS-DMA ext needs a 286 XMS provider
= XMMX86.SYS on board machines. Related: [[xmm286-loadhigh-design]],
[[xmm286-phase4-xms-over-ems]], [[xmm286-native-watcom-toolchain]].
