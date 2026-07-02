# Everex EV-159 RAM 3000 Deluxe — Hardware Register Interface (modeled from 86Box `isamem.c`)

_Last updated: 2026-07-02 15:57 CEST · Status: VALIDATED (86Box `ev159`, glabios) — single-frame model_

## 0. One-paragraph summary

8/16-bit EMS card. High-offset page registers like the EV-165A, but its distinguishing
feature — and the reason it's in the RE campaign — is a **PROGRAMMABLE page frame**: the
frame location is set by software at INIT, not hardwired. This is the capability
`EMIT_HIGH_OFFSET` + `prog_frame` + `bd_program_frame()` adds. We model the primary 64 KB
frame (bank 0); the second bank and the >128-page capacity are open follow-ups.

## 1. Provenance & legality

- **Model source:** 86Box `isamem.c` (`ISAMEM_EV159_CARD`, always-compiled) — the register-
  accurate emulator model, incl. the frame-address table the 86Box authors reverse-engineered.
- **Vendor docs:** Everex EV-125/EV-158 material (theretroweb.com, web.archive.org/everex.com), cited in the isamem TODO.
- **Legal basis:** interoperability against an open-source emulator model.

## 2. Binary fingerprint

N/A — modeled from the emulator, not a driver binary.

## 3. I/O port map  **[CONFIRMED — isamem.c]**

| Port | Meaning |
|---|---|
| `base|(W<<14)`, even | window W page register (`OUT page|0x80`; 7-bit page; bit7 = enable) |
| `base|(W<<14)`, odd  | **frame-config register** (bit7 = one bit of the 3-bit frame_val) — **WRITE-ONLY** (`ems_in` returns 0xFF) |

- **Base:** default **0x258**, options `{208,218,258,268,2A8,2B8,2E8}`; **base2 0x268** = a second bank.
- **Frame:** **PROGRAMMABLE** — see §4. Power-on: bank 0 at D000, bank 1 at E000.

## 4. Register encoding — the programmable frame  **[CONFIRMED — isamem.c @~404-425]**

The frame lives at `0xC4000 + (frame_val << 14)`, where `frame_val` is a 3-bit value assembled
from bit 7 of the writes to the odd ports of windows 0,1,2:

| frame_val | window odd-port bit7 (w2,w1,w0) | frame_addr | frame_seg |
|---|---|---|---|
| 0 | 0 0 0 | C4000 | C400 |
| 1 | 0 0 1 | C8000 | C800 |
| 2 | 0 1 0 | CC000 | CC00 |
| 3 | 0 1 1 | D0000 | **D000** |
| 4 | 1 0 0 | D4000 | D400 |
| 5 | 1 0 1 | D8000 | D800 |
| 6 | 1 1 0 | DC000 | DC00 |
| 7 | 1 1 1 | E0000 | **E000** |

`bd_program_frame()` derives `frame_val = (frame_seg - 0xC400) >> 10` and drives bit 7 of
windows 0..2 accordingly. The page map primitive (even ports) is unchanged `EMIT_HIGH_OFFSET`:
7-bit page, `0x80` enable, unmap `0x00`, `max_page 127`, `COMMIT_NONE`.

## 5. The map / unmap primitive

Byte-identical to the EV-165A / Above Board at base 0x258 (the `ev159` goldens in
`test_frag_parity.c` reuse `g_aboveboard_*`). Frame programming is a separate INIT-only step,
NOT part of the per-map primitive — so it needs no JIT fragment (it fires once).

## 6. Probe protocol

The frame-config regs are write-only (can't be read-probed). The board is disambiguated from
the same-base EV-165A (fixed E000) / Above Board (fixed C000) purely by **frame-backing**
(`bd_frame_backed`): `bd_program_frame` places EV-159's frame at D000 during its probe, so only
the D000 frame-check backs — the fixed-C000/E000 descriptors miss. INIT-safe, idempotent.

## 7. Emitter-family mapping

**`EMIT_HIGH_OFFSET`** for the map hot-path + the new **`prog_frame`** descriptor flag +
`bd_program_frame()` for the INIT frame-set. No new emitter family.

## 8. Validation — 86Box `ev159`, glabios 8088 (2026-07-02)

`box_ev159.cfg` (isamem `ev159`, base 0258, base2 0268, `ems=1`), EMS build auto-detect smoke:
```
shipping (target D000):     E5 D0  DD D0  E6 80  EB AA EC 55   -- detected EV-159, EMS at D000
experiment (target DC00):   E5 DC  DD DC  E6 80  EB AA EC 55   -- frame MOVED D000 -> DC00 on hardware
```
- EV-159 auto-detected (NOT misdetected as its same-base twins) — frame-aware detection + programming.
- The frame-programming write sequence runs on hardware without breaking EMS; the read-back is clean.
- **Real movement proven on 86Box**: a one-off build targeting DC00 (frame_val 6, off the D000
  power-on default) reported `E5 DC` — the frame followed the programming. Host sim proves the
  same movement (C400 → D000). Shipping descriptor targets the conventional D000.

## 9. RE gates — CLOSED vs open

**Closed:** high-offset map model, base, the programmable-frame protocol (frame_val ↔ odd-port
bits ↔ frame_seg), the INIT frame-set (`bd_program_frame`), probe-by-frame-backing. In `board.c`
(`board_everex_ev159`, `prog_frame`), `board_detect.c` (`bd_program_frame` + probe/count hooks + table).

**Open follow-ups (not gates):**
- **Dual bank** — the second 64 KB frame (base2 0x268, power-on E000) is not modeled; we serve one frame.
- **>128-page capacity** — the 7-bit page register caps one frame at 128 pages (2 MB); the board's
  3072 KB needs the second bank. `bd_count_pages` measures the actual installed pages, so we never
  over-advertise.
- **`width`/`speed` config** — 16-bit path + 0WS not exercised (validated on the 8-bit glabios).

## 10. Codebase footprint

`board.c` (`board_everex_ev159`), `board.h` (extern + `prog_frame` field + `bd_program_frame` decl),
`board_detect.c` (`bd_program_frame` + probe/count hooks + table entry), `ck_io.c`/`ck_hal.h`
(programmable-frame sim model), `test_board_detect.c` (frame-programming checks), `test_frag_parity.c`
(ev159 goldens), `boardmap.c` (`ev159` argv + `bd_program_frame`), `box_ev159.cfg`. Default build
byte-identical (21400 B / a69c3c98d5f5b2b0).
