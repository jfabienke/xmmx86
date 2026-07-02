# Headland HT12 / HT18 chipset EMS — RE record

_Last updated: 2026-07-02 19:56 CEST · Status: **ACQUIRED — RE pending** (provenance + first-look only; register map not yet disassembled)_

Motherboard-chipset EMS for the **Headland Technologies HT12/A** (and register-compatible
**HT18**) 286 chipsets. Acquired as the strongest remaining candidate to finally justify the
declared-but-unimplemented **`EMIT_INDEX_DATA`** family — its register model is architecturally
distinct from the C&T 0x22/0x23 chipsets ([`ct-neat-82c631.md`](ct-neat-82c631.md),
[`ct-scat-82c235.md`](ct-scat-82c235.md)).

## 1. Provenance & legality

- **Source:** `https://www.dosdays.co.uk/media/headland/ht12/ht12.zip` (DOS Days). Alt driver `EMM286`/`LIMULATR.ZIP` also archived alongside.
- **Legal basis:** interoperability RE under EU Software Directive (2009/24/EC) Art. 6. Binary **gitignored**; findings tracked.
- **Acquisition date:** 2026-07-02.

## 2. Binary fingerprint (gitignored)

| | |
|---|---|
| Archive | `ht12.zip` (11,086 B, ZIP) → `artifacts/headland-ht12/` (+ `LIMULATR.ZIP`, 6,409 B, the EMM286 alt) |
| Driver | `HT12MM.SYS` — 11,761 B, dated 1991-02-13 |
| Doc | `HT12MM.TXT` — 8,618 B, dated 1991-03-08 |
| SHA-256 (SYS) | `e855a170a0bb72ae0f4b40f94981808cb577c0bd7e0799bc90660233dc4709cd` |
| Device name | `EMMXXXX0` |
| Banner | "HEADLAND HT12 Memory Manager Version 04.05.04 / Quadtel Expanded Memory Manager Version 4.00 (HT12 05.04)" · © 1989–1990 Quadtel |

## 3. First-look register model (from `HT12MM.TXT` + port scan — **[INFERRED]**, pending disasm)

- **Config ports:** dominant **`MOV DX,0x1ED` / `MOV DX,0x1EF`** (23× / 23×) — a distinctive I/O pair in the Headland `0x1Ex` range, **NOT** the 0x22/0x23 of the C&T chipsets. This is the novel model in the batch.
- **EMS 4.0 full:** contexts (map save/restore, ≤255), depth (≤32), Noshadow (converts 640K–1024K shadow RAM to EMS), `Extended=nnnn` (splits extended vs EMS), configurable Frame on a 16K boundary.
- **The open question that decides everything:** is the page **map** primitive `OUT 0x1ED,index / OUT 0x1EF,page` (a genuine **index/data map** → implements `EMIT_INDEX_DATA` at last), or is 0x1ED/0x1EF config/enable with the map through a separate window (→ another `chipset_enable` variant)? The doc doesn't say; only the disasm settles it. **This is the whole reason to RE HT12.**

## 4. Emitter-family mapping (preliminary — the fork)

- **If index/data map:** first real `EMIT_INDEX_DATA` implementation — new `frag/idx2.asm` sentinel (`OUT idx,reg / OUT data,val`, IF-preserving), `mkfrag` FRAGS+ROLES, `VID_*`, the six-switch dispatch (full new-family touch list, ADD_A_BOARD.md §"New family").
- **If config + window:** a `chipset_enable`-style Headland variant reusing an existing map emitter — much cheaper, like SCAT/NEAT.

## 5. Validation outlook

Our 86Box binary **emulates Headland chipsets** ("Headland GC100A", "GC101/102/103") — and the
PCem/86Box projects have a history of Headland chipset work. **Open gate:** confirm whether the emulated
Headland machine wires the **HT12 EMS page-mapping registers** at 0x1ED/0x1EF (partial source tree lacks
`src/chipset/`; needs full source or an empirical boot: Headland 286 machine + EMS CMOS + load HT12MM →
live page frame). If yes → validatable; else host-golden + real-iron-gated (recorded honestly, like NEAT).

## 6. Open gates (for the RE round, if pursued)

1. Disassemble the 0x1ED/0x1EF sequence → **settle map-vs-config** (the `EMIT_INDEX_DATA` decision).
2. Page encoding: width, enable bit, unmap value, per-window register numbering.
3. Mirror the driver's Headland-detect for `bd_probe` (the 0x1ED/0x1EF signature read).
4. Confirm 86Box Headland EMS-mapper wiring → validatable vs host-golden (§5).
