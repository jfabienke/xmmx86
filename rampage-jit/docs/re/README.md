# `docs/re/` — per-board reverse-engineering records

_Last updated: 2026-07-02 19:56 CEST · Status: REFERENCE_

This directory is the **canonical, git-tracked home for deep per-board RE findings** —
the register maps, probe protocols, and closed/open gates lifted from vendor DOS
drivers. It complements, and is indexed by, [`../EMS_BOARD_CATALOG.md`](../EMS_BOARD_CATALOG.md)
(the survey/narrative across all boards) and the step-by-step methodology in
[`../COMPACTION_HANDOFF.md`](../COMPACTION_HANDOFF.md) §7.

## The capture rule (why this dir exists)

**Findings are tracked; copyrighted binaries are not.** The vendor `.SYS`/`.ZIP`
lives under a gitignored `artifacts/<board>/` (or the older `<vendor>-analysis/`
working dirs); the durable engineering record — this file, the `r2` seeding scripts,
and the `FUNCS.txt`/`CALLGRAPH.txt` dumps — is committed. Every register fact is
tagged **[CONFIRMED]** (cited offset / published source / emulator source) or
**[INFERRED]** (gated to host-golden until proven). See [`TEMPLATE.md`](TEMPLATE.md).

To add a board to the *driver*, follow [`../ADD_A_BOARD.md`](../ADD_A_BOARD.md).

## Index of per-board records

| Board / chipset | Emitter | Record | Validation |
|---|---|---|---|
| AST RAMpage! 286 (REMM.SYS v4.31) | `EMIT_AST_RAMPAGE` | [`../../../remm-analysis/v431/REMM_HARDWARE_INTERFACE.md`](../../../remm-analysis/v431/REMM_HARDWARE_INTERFACE.md) | golden-vector; 86Box models the XT variant |
| Intel Above Board Plus / Plus 8 (EMM.SYS) | `EMIT_HIGH_OFFSET` | [`../../../aboveboard-analysis/HARDWARE_INTERFACE_NOTES.md`](../../../aboveboard-analysis/HARDWARE_INTERFACE_NOTES.md) | 86Box `iab` ✅ |
| Lo-tech 2MB EMS (LTEMM.ASM, BSD source) | `EMIT_CONSECUTIVE` | [`../../../lotech-analysis/LOTECH_ANALYSIS.md`](../../../lotech-analysis/LOTECH_ANALYSIS.md) | 86Box `lotechems` ✅ + source |
| Kingston KTM-16AT / CHIPS 82C631 (KTCEMM.SYS) | `EMIT_KINGSTON_C631` | [`kingston-ktm16at.md`](kingston-ktm16at.md) | host-model; no emulator |
| Everex Maxi Magic EV-165A (86Box model) | `EMIT_HIGH_OFFSET` | [`everex-ev165a.md`](everex-ev165a.md) | 86Box `ev165a` ✅ |
| Everex EV-159 RAM 3000 (86Box model) | `EMIT_HIGH_OFFSET` + `prog_frame` | [`everex-ev159.md`](everex-ev159.md) | 86Box `ev159` ✅ (single-frame) |
| C&T 82C631 chipset EMS (KTCEMM.SYS) | `chipset_enable` + `EMIT_KINGSTON_C631` | [`ct-neat-82c631.md`](ct-neat-82c631.md) | host-golden; no 82C631 emulator model |
| AST RAMpage/XT (86Box model) | `EMIT_HIGH_OFFSET` | [`ast-rampagext.md`](ast-rampagext.md) | 86Box `rampage` ✅ (closes the AST gap) |
| BocaRAM/XT (86Box model) | `EMIT_HIGH_OFFSET` | [`boca-ramxt.md`](boca-ramxt.md) | 86Box `brxt` ✅ (was mis-doc'd consecutive) |
| C&T SCAT 82C235 / SCATsx (SCATEMM.SYS) | `chipset_enable` + map (prelim) | [`ct-scat-82c235.md`](ct-scat-82c235.md) | **ACQUIRED — RE pending** (86Box emulates SCAT; EMS-mapper wiring TBD) |
| Headland HT12 / HT18 (HT12MM.SYS) | **`EMIT_INDEX_DATA`** (0x1EC–0x1EF MAR/data) | [`headland-ht12.md`](headland-ht12.md) | **RE'd + IMPLEMENTED** — emitter family + `bd_probe_headland`; **86Box `quadt286` ✅** map primitive proven (§8); full driver e2e HT18-machine-gated |

New records land here as `docs/re/<vendor>-<board>.md`. Older per-driver working
dirs (`remm-analysis/`, `aboveboard-analysis/`, `lotech-analysis/`) keep their
existing `*_ANALYSIS.md` + `*_HARDWARE_INTERFACE*.md` in place and are linked above —
they are not moved, only indexed.
