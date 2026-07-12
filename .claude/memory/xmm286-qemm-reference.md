---
name: xmm286-qemm-reference
description: "QEMM386 reverse-engineering (in the qemm386 repo) is the reference architecture for XMMx86's UMA classifier / load-high work (#72/#73)"
metadata: 
  node_type: memory
  type: reference
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

The QEMM386 RE notes in the **separate** `qemm386` repo are the authoritative
reference for XMMx86's UMA classification + load-high (#72 `/CLAIM=//EXCLUDE=`, #73
auto-detect). Files:
`$HOME/Development/qemm386/re/FINDINGS_classification.md` (synthesis),
`FINDINGS_classifier_qemm.md` (QEMM internals), `FINDINGS_manifest.md` (the reporter).

What transfers (architecture + standard interfaces only — reimplement ourselves;
these techniques are common to EMM386/386MAX, not QEMM-proprietary):
- **Confirms our shipped work:** QEMM skips the destructive RAM probe for `dx >= 0xE000`
  (= our #67 `UMA_HI=0E000h` BIOS exclusion) and detects ROMs by `55 AA` + `len = byte[2]<<5`
  (= our #71 `uma_find` check). We independently matched the authoritative manager.
- **#72 keyword semantics:** EXCLUDE = a MAP CODE (type 4), not a side list, so the
  priority rule stops later passes re-claiming it; INCLUDE/RAM = claimable; add an
  ADAPTERRAM/ADAPTERROM-style "a card owns this window, don't probe it" declaration.
- **#73 safe auto-detect = QEMM's classifier:** per-block TYPE MAP + a PRIORITY-PREDICATE
  lattice (dispatcher `0x6247`) so a strong class (probed RAM / scanned ROM) survives a
  weaker later pass — the principled version of our ad-hoc "skip ROM/skip E000", lets
  auto-scan + ROM hits + user overrides coexist. Emit gate = contiguous claimable (type-3)
  runs == our `xms_umb_init` seeding. Port the PATTERN (few type codes + strong-beats-weak),
  not QEMM's full dual-byte-array machinery — the INIT stub must stay tiny + 8086-safe.
- **Reporter/authority split:** Manifest never re-probes; it reads QEMM's map read-only via
  EMS fn 58h. Lesson: expose XMMx86's UMA map read-only (XMS-UMB query / custom INT 2Fh) for
  any future diagnostic instead of re-probing (avoids the INIT-vs-AUTOEXEC mismatch hazard).

Full design is folded into the #72/#73 task descriptions. See [[xmm286-loadhigh-design]].
