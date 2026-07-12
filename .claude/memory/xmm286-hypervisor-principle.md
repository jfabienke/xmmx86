---
name: xmm286-hypervisor-principle
description: Guiding principle — XMM286 is the "hypervisor", DOS is a guest OS; we control the machine, so make things work correctly from wherever the engine lives rather than defaulting to timid fallbacks
metadata:
  node_type: memory
  type: feedback
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

Guiding principle for XMM286 (user, 2026-06-22): treat **DOS as a guest OS and
XMM286 as the "hypervisor".** We are in control of the machine — A20, CPU mode,
descriptor caches, the HMA/UMB, and what DOS sees of the HMA. Things must work
correctly and safely, but do NOT default to timid conservative fallbacks when we
could instead take proper control of the CPU state and make it work.

**Why:** I had inhibited the LOADALL/unreal fast movers whenever running high
(`running_high()` → INT 15h/87h slow path) purely out of caution about CS=0xFFFF
+ A20. The hypervisor mindset says: if we own A20 and the descriptor caches, make
the movers HMA-aware (e.g. set the LOADALL buffer's CS-cache base to 0xFFFF0 so
execution resumes in the HMA; keep A20 pinned on) and validate them — rather than
surrendering the fast path. The whole product is "bypass the driver, talk to
hardware directly," so being in control of machine state is the point.

**How to apply:** when tempted to add a "can't safely do X while high/relocated"
fallback, first ask whether XMM (as the machine's controller) can set up the CPU
state so X works correctly, then validate it on hardware/86Box. Reserve fallbacks
for things genuinely outside our control. See [[xmm286-loadhigh-design]],
[[xmm286-hma-budget]].

**VALIDATED 2026-06-22:** both fast movers run correctly FROM the HMA (CS=0xFFFF)
with A20 pinned — 386 unreal PASS on the Pentium, 286 LOADALL PASS on the ami286
(self-contained .COM tests: copy mover to FFFF:<same offset>, far-call it, copy
low->ext, verify). Both movers already derive their CS/SS/GDT bases from the live
CS, so 0xFFFF -> base 0xFFFF0 resumes in the HMA. ACTED ON (2026-06-22): removed
the `running_high()` gate in `fast_path_ensure` (xms_core.c) AND deleted the
INT 15h/87h BIOS mover from gxfer.c entirely — the CPU-native fast path is now
used wherever the engine lives; if the self-test can't prove it, EMB MOVE returns
an error (no BIOS fallback). Saved 256 B (engine 12788 -> 12532 B). (Keep the
A20-stays-on guard in a20_apply; that's what makes it work.) Test sources:
/tmp/xmm286vm/hmaunrl.asm, hmaldal.asm.
