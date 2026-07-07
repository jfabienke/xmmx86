# BocaRAM/XT — Hardware Register Interface (modeled from 86Box `isamem.c`)

_Last updated: 2026-07-02 17:47 CEST · Status: VALIDATED (86Box `brxt`, glabios 8088) — resolves a doc discrepancy_

## 0. One-paragraph summary

8-bit ISA EMS card. **Resolves a standing doc discrepancy:** `docs/86BOX_EMS_CARDS.md` classed
BocaRAM/XT as *consecutive*, but `isamem.c` gates the consecutive handler **solely** on Lo-tech —
every other EMS card (BocaRAM/XT included) uses the high-offset per-window I/O port. So it is
**`EMIT_HIGH_OFFSET`**, and it validated end-to-end on 86Box's always-compiled `brxt` card.

## 1. Provenance & legality

- **Model source:** 86Box `isamem.c` (`ISAMEM_BRXT_CARD`, always-compiled — registered at the
  `isamem_devices[]` table with no `#ifdef` guard). Register-accurate emulator model.
- **Legal basis:** interoperability against an open-source emulator model.

## 2. The doc discrepancy — resolved  **[CONFIRMED — isamem.c @842/873]**

`isamem_init` sets up the EMS page-register I/O handlers thus:
```c
if (dev->board != ISAMEM_LOTECH_EMS_CARD)                 /* @842: EVERY non-Lotech card */
    io_sethandler(dev->base_addr[0] + (EMS_PGSIZE * i), 2, /* per-window port = base+(i*0x4000) */
                  ems_in, NULL, NULL, ems_out, NULL, NULL, &(dev->ems[i]));
...
if (dev->board == ISAMEM_LOTECH_EMS_CARD)                 /* @873: ONLY Lotech */
    io_sethandler(dev->base_addr[0], 4, consecutive_ems_in, ..., consecutive_ems_out, ...);
```
`EMS_PGSIZE = 16<<10 = 0x4000`, so window `i`'s register is at `base | (i<<14)` — the **high-offset**
decode. Consecutive (`base+0..3`) is **Lotech-only**. → BocaRAM/XT is `EMIT_HIGH_OFFSET`, NOT
`EMIT_CONSECUTIVE`. (docs/86BOX_EMS_CARDS.md corrected accordingly.)

## 3. Register model  **[CONFIRMED — isamem.c `ems_out`]**

| Field | Value |
|---|---|
| decode | high-offset: window W reg at `base \| (W<<14)`, even sub-port |
| page reg | `val & 0x7F` = page, `val & 0x80` = enable (`ems_out` case 0x0000) |
| max_page | 127 (7-bit page field) |
| unmap | write bit7 clear (0x00) — disables the window |
| base | default **0x268**, options {208,218,258,268} |
| frame | config-selectable **D000** (default) / E000 |
| bus | 8-bit ISA (`DEVICE_ISA`) → `BUS8` |

Identical primitive to the EMS-5150T / EV-165A / Above Board high-offset family; the `brxt` map
golden reuses the high-offset template with the base byte swapped (`test_frag_parity.c`).

## 4. Emitter-family mapping

**`EMIT_HIGH_OFFSET`** (`board_boca_ramxt`, base 0x268, frame D000). Shares base 0x268 with the
consecutive PicoMEM but self-selects: on high-offset hardware the consecutive PicoMEM probe writes
bit7-clear and reads back mismatched, and its E000 frame isn't backed at D000 (frame-backing probe).

## 5. Validation — 86Box `brxt`, glabios 8088 (2026-07-02)

`box_bocaxt.cfg` (isamem `brxt`, base 0268, frame D0000, size 2048), EMS auto-detect smoke:
```
E1 80  (128 pages)   E3 40  (EMS 4.0)   E5 D0  (fn 41h frame = D000)
DD D0  (frame D000)  E6 80  (128-page pool)   EB AA  EC 55  (bank-switch read-back OK)
```
Auto-detect correctly selected BocaRAM/XT as **high-offset at D000** (not the consecutive PicoMEM,
not the E000 boards), `bd_count_pages` read 128 pages at D000, and the map/read-back round-trip
passed. Boot needs ~60s emulated on the glabios profile.

## 6. RE gates — CLOSED vs open

**Closed:** the decode style (high-offset, doc discrepancy resolved), base/frame, page encoding,
end-to-end 86Box validation. **Open:** the E000 frame option + 16-bit/width variants (not exercised;
validated the 8-bit D000 default).

## 7. Codebase footprint

`board.c` (`board_boca_ramxt`), `board.h` (extern), `board_detect.c` (table entry), `test_frag_parity.c`
(bocaxt goldens), `test_board_detect.c` (probe/detect/count + PicoMEM-rejection), `boardmap.c` (`bocaxt`),
`box_bocaxt.cfg`. Default build byte-identical (21400 B / 1db1a8fad48b3c9f).
