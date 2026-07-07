# C&T SCAT (82C235 / 82C236 SCATsx) chipset EMS — RE record

_Last updated: 2026-07-02 19:56 CEST · Status: **ACQUIRED — RE pending** (provenance + first-look only; register map not yet disassembled)_

Motherboard-chipset EMS for the **Chips & Technologies SCAT** (82C235) and **SCATsx**
(82C236) — the single-chip-AT successors to the NEAT (82C631) already modeled in
[`ct-neat-82c631.md`](ct-neat-82c631.md). Acquired to evaluate as the next chipset-EMS
target (see [`../CAPABILITY_MATRIX.md`](../CAPABILITY_MATRIX.md), the "another RE round"
assessment).

## 1. Provenance & legality

- **Source:** `https://www.ibm-pc.se/drivers/memory/scatemm.arj` (mirror; also cataloged at The Retro Web driver #123).
- **Legal basis:** interoperability RE under EU Software Directive (2009/24/EC) Art. 6 — same basis as the KTCEMM/REMM/EMM work. Binary is **gitignored**; only these findings are tracked.
- **Acquisition date:** 2026-07-02.

## 2. Binary fingerprint (gitignored)

| | |
|---|---|
| Archive | `scatemm.arj` (13,703 B, ARJ v3, MS-DOS) → `artifacts/scat-82c235/` |
| Driver | `SCATEMM.SYS` — 25,318 B, dated 1990-12-19 |
| Doc | `SCATEMM.TXT` — 6,934 B, dated 1990-09-21 |
| SHA-256 (SYS) | `145df7f42c46da988a3d537bba4174903393064f110fdc630cabf1e63c092fb8` |
| Banner | "Chips and Technologies DS82C235 SCATEMM.SYS EMM Driver" · EMS 4.0 |
| Guard | refuses to run unless the system has a **Chips & Technologies BIOS** (vendor check — mirror or bypass at INIT for detection) |

## 3. First-look register model (from `SCATEMM.TXT` + immediate-port scan — **[INFERRED]**, pending disasm)

- **Config port:** heavy `OUT 0x22 / IN·OUT 0x23` (35× / 13× immediate-port refs) — the **same index/data config pair as the NEAT 82C631**.
- **EMS-mapper base I/O:** `IOADDR = 208 or 218` — "the base I/O address at which the SCAT/SCATsx chip is configured" → a **base-port runtime window**, exactly the NEAT/Kingston shape.
- **Frame:** `FRAME = D000 or E000` (single 64K frame, one of two fixed choices).
- **Handles:** 16–255 (default 64). Standard EXCLUDE/INCLUDE ROM-scan of D000–EFFF.

**Architectural read:** SCAT is a **third member of the C&T `chipset_enable` family** — 0x22/0x23
detect+program+enable at INIT, then runtime page-map through the 0x208/0x218 window. It reuses the
existing `EMIT_KINGSTON_C631` map path and the `bd_chipset_enable` capability; it does **NOT** newly
justify `EMIT_INDEX_DATA` (0x22/0x23 is config here, not a map primitive — same conclusion as NEAT).
Value is **coverage**: SCAT/SCATsx were among the most common 286/286sx chipsets, so a `board_ct_scat`
descriptor materially widens real-machine reach.

## 4. Emitter-family mapping (preliminary)

`chipset_enable` (SCAT-specific 0x22/0x23 detect/program/enable) + `EMIT_KINGSTON_C631` runtime map —
mirrors `board_ct_neat`. The open work is the SCAT-specific config-register indices (which 0x22-index
register selects EMS-enable / frame / base on the 82C235, vs the NEAT's 0x6D/0xB0).

## 5. Validation outlook (the decisive upside vs NEAT)

Our 86Box binary **emulates the SCAT chipset** ("C&T 82C235 SCAT", "82C236 SCATsx" in the machine list) —
unlike NEAT, which had no emulator path and stayed host-golden-only. **Open gate:** confirm whether
86Box's `scat.c` machine model wires the **EMS page-mapping registers** (the partial source tree here
lacks `src/chipset/`; needs the full source or an empirical boot: SCAT 286 machine + EMS-enabled CMOS +
load SCATEMM + look for a live page frame). If yes, SCAT would be the **first validatable chipset-EMS**.

## 6. Open gates (for the RE round, if pursued)

1. Disassemble the 0x22/0x23 config sequence → the SCAT enable/frame/base register indices (`[CONFIRMED]` with offsets).
2. Confirm runtime map is the 0x208/0x218 window (vs any index/data map) — settles the `EMIT_INDEX_DATA` question for SCAT.
3. Mirror the driver's chipset-detect (the C&T-BIOS guard + a SCAT-signature register read) for `bd_probe`.
4. Confirm 86Box SCAT EMS-mapper wiring → validatable vs host-golden (§5).
