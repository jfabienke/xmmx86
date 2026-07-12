---
name: xmm286-dma-probe
description: "DMA-reachability UMB-acceptance probe + the 86Box \"no autonomous software DMA\" validation wall"
metadata: 
  node_type: memory
  type: project
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

**DMA-reachability probe** (commit eac2245, feat/board-re): UMB_DRVR won't accept a 16K block as a UMB
unless it survives a real DMA cycle (its 8237 channel-3 probe @0x7B6) — guards against shadow RAM the CPU
can write but ISA DMA can't reach (would silently corrupt disk/net DMA buffers). Our verify was CPU-only.
`rampage-jit/dma_probe.c` closes it: 8237 mem-to-mem writes a signature into a candidate block, CPU read-back
proves DMA reached it. **Self-calibrating + fail-open**: a positive control on known-good conventional RAM
runs first; if it fails the gate DISABLES (falls back to CPU verify — never a false reject). Host path = an
8237 sim; test_dma_probe.c = 13 host checks (reachable / DMA-dark-rejected / no-mem2mem fail-open / dead-
control fail-open / auto-calibrate) all green. Target (real 8237) compiles under Watcom. Extends
[[xmm286-chipset-umb]] / [[xmm286-umbdrvr-catalog]] (the DMA safety the lifted shadow UMBs were missing).

**KEY 86Box FINDING (reusable, like the UMA-DRAM-backing wall):** 86Box models DMA as **device-driven**
(a transfer only runs when an emulated FDC/HDC/sound card asserts DREQ → 86Box calls its channel read/write),
**NOT as an autonomous software-requestable 8237 engine**. A CPU software request (`out 0x09`) to a device-
less channel does nothing — CONFIRMED on px286: **both mem-to-mem AND single-channel block-write return tc=0,
memory unchanged**. So the DMA probe CANNOT be positively validated on 86Box (corrects my earlier claim it
was "the one 86Box-validatable piece"). The self-calibration correctly detects this → fail-opens → inert but
safe on 86Box. Real 8237s DO run software-requested transfers autonomously (the reference relies on it), so
the probe works on real 286-era hardware — that's the remaining validation gap. **Same real-HW-only wall as
the shadow-writability.** Any future DMA/8237 validation attempt on 86Box will hit this — don't re-derive it.

STATUS: **ALL 3 STEPS DONE + committed** (eac2245, 4383a1f, 341a3b9), user chose "wire in, opt-in like CHIP".
- Step 1: probe + host tests (13 checks).
- Step 2: gate wired into `chipset_umb_provision` under `DMA_GATE`; a DMA-dark shadowed block is
  shadow-REVERTED (SHADOW_DISABLED) so uma_find drops it. Build knob `CHIP=1 DMAGATE=1` adds -dDMA_GATE +
  links dma_probe.chip.obj (CHIP blob 6560→7278 B). test_dma_gate.c (10 checks) via the 8237 host sim.
- Step 3a: `uma_verify_block` (uma_io.c, DMA_GATE-guarded) = UMB_DRVR's 0x1036 full-16K address-pattern
  fill+verify → rejects aliased/partial-decode shadow; wired into the same acceptance loop.
- Step 3b: TOPCAT (VL82C32x /C=13) — our C/D-only window is STRICTER than the reference's non-'A'-rev
  DMA restriction (disasm ~0x281b/0x2a19) on every revision → enforced by construction, documented in ck_shadow.c.
**Invariants held**: default resident 21400/1db1a8fad48b3c9f byte-identical; CHIP blob gate-off 68d0d371
byte-identical; host suite 32 groups/0 fail; target compiles under Watcom. Everything is opt-in (DMAGATE=1),
off by default. REMAINING: real-286-hardware validation (86Box can't; fail-opens there). No 86Box boot smoke
run — the INIT 8237 OUTs are bounded + state-restoring so wedge risk is nil by construction, and fail-open
makes the provisioning outcome identical to CHIP-alone (already booted on deskmaster in #126).
