# Kingston KTM-16AT ("ATaboard!") / CHIPS P82C631 — Hardware Register Interface (RE'd from `KTCEMM.SYS`)

_Last updated: 2026-07-02 15:05 CEST · Status: GATES-CLOSED (host-model)_

> Back-filled into the tracked `docs/re/` home (2026-07-02). The full survey/marketing
> context and the extended discussion live in [`../EMS_BOARD_CATALOG.md`](../EMS_BOARD_CATALOG.md) §4.1;
> this file is the durable **engineering** record so the register map + gates are never
> lost to git (they previously lived only in the gitignored `artifacts/.../ANALYSIS.md`).

## 0. One-paragraph summary

16-bit ISA/AT RAM board (286/386SX), up to 16 MB, driven by a CHIPS & Technologies
**P82C631 EMS mapper**. `BUS16_ONLY` ⇒ tier-1/2 context (out of scope for the tier-0
8-bit provider). Its add-in-board map path is a **3-port `base+2/+3/+4` selector**, a
genuinely distinct family (`EMIT_KINGSTON_C631`) — **not** `EMIT_HIGH_OFFSET`, despite
sharing base-port options with high-offset boards. The driver ALSO carries a native
**C&T NEAT `OUT 22h,index / 23h,data` chipset path** — the RE source for the planned
`EMIT_INDEX_DATA` family (chipset EMS).

## 1. Provenance & legality

- **Source:** Ardent Tool of Capitalism / ex-Kingston website archive.
- **Legal basis:** interoperability RE (EU SW Directive 2009/24/EC Art. 5–6).
- **Files:** `KTCEMM.EXE` (42,851 B → `KTCEMM.SYS`, the RE target); `16AT.EXE` (135,514 B, setup/config v1.01). PKZIP self-extractors. Staged under gitignored `artifacts/kingston-ktm16at/`.

## 2. Binary fingerprint

| Field | Value |
|---|---|
| File | `KTCEMM.SYS` |
| SHA-256 | `e2cb0c294cd92ca3c94e23ccf814bd9887852701ffeaed5b7bfe9c0b7a30db0b` |
| DOS device | `EMMXXXX0` |
| Banners | `Kingston Expanded Memory Manager Version 1.00`; `82C631 EMS Mapper Installed`; `Kingston EMS Add-in Board Installed`; `Alternate register set(s) found`; C&T strings `Chips and Technologies Neat System`, `Chips 250 System`, `LeAP System`, `V 1.20` |
| CONFIG.SYS | `DEVICE=KTCEMM.SYS FRAME=C800 IOADDR=0208 HANDLES=64` (opts: HANDLES 16–255/def 64, EXCLUDE/INCLUDE, FRAME, IOADDR, SCAVENGE) |

## 3. I/O port map (add-in-board path)  **[CONFIRMED]**

| Port | Meaning |
|---|---|
| `base+0` | status / current register set (low 3 bits) |
| `base+1` | alternate register-set select |
| `base+2` | logical map-register select (`0..0x3F`) |
| `base+3` | physical page low byte |
| `base+4` | physical page high/control (`(page>>8)&0x83`; readback masked `0x3FF`) |
| `base+5` | board control/enable (`|= 0xC0` to arm) |

- **Valid IOADDR** (validated by the driver): `0208`(def), `0218`, `0258`, `0268`, `02A8`, `02B8`, `02E8`.
- **Valid FRAME:** `C000 C400 C800 D000 D400 D800 DC00 E000` (+ `CC00 E400 E800 EC00` troubleshooting). Frame is configured, not runtime bank-programmed.

## 4. Register encoding

- **Window numbering:** direct logical register `AL & 0x3F`; the 64 KB 4-window frame = logical regs `0..3` (identity). Selector → `base+2`. **[CONFIRMED @0x1744]**
- **Page encoding:** 10-bit page; low byte → `base+3`, high `(page>>8)&0x83` → `base+4` (bit7 = passthrough control, 0 for valid `0..1023`). `max_page = 1023`. **[CONFIRMED @0x1773]**
- **Unmap value:** physical page `0x3FF` — select window, `base+3 ← 0xFF`, `base+4 ← 0x03`. **[CONFIRMED @0x1759]**
- **Commit model:** `COMMIT_NONE` (each map is a self-contained 3-OUT sequence).
- **Readback:** `base+3` reads back the selected register's page low — the basis of the probe.

## 5. The map / unmap primitive (verbatim)

```asm
; map one page  @0x1744
out base+2, logical_map_register & 3Fh
out base+3, physical_page_low
out base+4, physical_page_high_control      ; (page>>8) & 83h
```
```asm
; unmap / disable  @0x1759   (physical page 0x3FF)
out base+2, window & 3Fh
out base+3, 0FFh
out base+4, 003h
```

## 6. Probe protocol

Mirrors the driver's own register test (`@0x62F6`): arm the mapper (`base+5 |= 0xC0`,
`@0x1602`), select register 0 via `base+2`, round-trip `0x55`/`0xAA` through `base+3`
under a control value at `base+4`, verify both readbacks, leave the register unmapped.
Non-destructive at INIT (nothing is mapped yet). Implemented as `bd_probe_kingston`.

## 7. Emitter-family mapping

**`EMIT_KINGSTON_C631`** — a 3-port selector the single-OUT families can't express
(hence no `bd_map_io` fast path; it goes through `bd_synthesize_map` / the `king3`
fragment template). Distinct from `EMIT_HIGH_OFFSET` despite the shared base ports.

## 8. Validation

- **Tier:** host-model only. No 86Box card emulates the 82C631; the golden byte-vectors
  in `test_ems_board.c` (`test_kingston_emitter`, 18-byte map/unmap literals) are the gate.
- **Real-iron:** gated (no hardware).

## 9. RE gates — CLOSED vs open

**Closed:** window numbering (`@0x1744`), unmap value `0x3FF` (`@0x1759`), page width /
max_page 1023 (`@0x1773`), probe + `base+5` arm (`@0x62F6`/`@0x1602`). In `board.c`
(`board_kingston_ktm16at`) + `board_detect.c` (`bd_probe_kingston`, in the detect table, 286+).

**Open follow-ups (not gates):** EMS-4.0 `>4`-window large-frame banking (the board exposes
64 logical registers / "alternate register sets"); the default `frame_seg`; and the
**native C&T NEAT index/data path** (`OUT 22h/23h`) — the RE source for `EMIT_INDEX_DATA`
(chipset EMS), pursued as its own record `docs/re/ct-neat-82c631.md`.

## 10. Codebase footprint

`board.c` (`board_kingston_ktm16at`, `VID_KSEL/KWIN/KPAGE_LO/KPAGE_HI`, `frag_synthesize`
Kingston cases), `board.h` extern + `EMIT_KINGSTON_C631`, `board_detect.c` (`bd_probe_kingston`
+ table entry), `frag/king3.asm`, `tools/mkfrag.py` (R_MAP/UNMAP_KINGSTON), goldens in
`test_ems_board.c` + `test_frag_parity.c`, `boardmap.c` argv. Default build byte-identical.
