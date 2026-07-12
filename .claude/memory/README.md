# Engineering memory notes

_Snapshot committed 2026-07-08 · scrubbed of local paths_

Working notes accumulated while building XMMx86 — the kind of hard-won context that
doesn't belong in the code but is expensive to rediscover: emulator harness recipes,
which theories were **refuted** and why, validation status per capability, register
models, and the walls we hit (86Box models neither chipset non-cacheable registers
nor autonomous bus-master DMA, so the DMA-coherency paths stay real-iron-gated).

`MEMORY.md` is the index; each other file is one topic.

## Caveats — read before trusting these

- **They are notes, not documentation.** Terse, informal, written for a future self.
  The authoritative, maintained material is [`../../README.md`](../../README.md),
  [`../../CLAUDE.md`](../../CLAUDE.md), and `rampage-jit/docs/` (especially
  `docs/re/` for register models and `docs/CAPABILITY_MATRIX.md` for validation).
- **They are a snapshot and will drift.** The live copies live in the Claude Code
  memory store outside this repo; this directory is a point-in-time copy, so
  anything here can fall behind the code. **Where a note and the code disagree,
  the code wins.**
- **File slugs say `xmm286`.** The project was renamed XMM286 → XMMx86 (one binary
  now spans 8088/286/386+). Read `xmm286-*` as XMMx86.
- **Reverse-engineering provenance.** Some notes name vendor drivers/BIOSes studied
  for interoperability, and record file hashes. Those are *references*, not
  redistribution — no vendor binaries are in this repo. See
  [`../../NOTICE.md`](../../NOTICE.md) for the legal basis.
