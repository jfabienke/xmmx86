# Everex Maxi Magic EV-165A — Hardware Register Interface (modeled from 86Box `isamem.c`)

_Last updated: 2026-07-02 15:38 CEST · Status: VALIDATED (86Box `ev165a`, glabios)_

## 0. One-paragraph summary

8-bit PC/XT EMS card. Generic **high-offset** page-register model, IDENTICAL to the
EMS-5150T and Intel Above Board (`OUT base|(W<<14), page|0x80`), differing ONLY in the
**fixed E000 frame** and the base default 0x258. Fits `EMIT_HIGH_OFFSET` with no new
emitter. Its one wrinkle is detection: it shares base 0x258 + the exact register model
with the Above Board Plus 8, so the two are register-indistinguishable — resolved by the
frame-backing probe (§6), which each board self-selects by where its RAM actually appears.

## 1. Provenance & legality

- **Model source:** 86Box `isamem.c` (VARCem/86Box, v6.0), `ISAMEM_EV165A_CARD` — the
  emulator's register-accurate model is the primary reference (no vendor driver RE'd).
- **Vendor docs:** Everex EV-125/EV-158 material (theretroweb.com, web.archive.org/everex.com)
  cited in the isamem TODO block — consulted, not disassembled.
- **Legal basis:** interoperability against an open-source emulator model.

## 2. Binary fingerprint

N/A — modeled from the emulator, not a driver binary. (If an EV-165A EMM driver is later
obtained, RE it into this record to lift any `[INFERRED]` items to `[CONFIRMED]`.)

## 3. I/O port map  **[CONFIRMED — isamem.c]**

| Port | Meaning |
|---|---|
| `base | (W<<14)`, even | window W page register (`OUT page|0x80`; bit7 = enable; 7-bit page) |
| `base | (W<<14)`, odd  | frame-config (unused by EV-165A; the EV-159 uses it — see everex-ev159.md) |

- **Base options:** `{208,218,258,268,2A8,2B8,2E8}`, default **0x258** (`ev165a_config`).
- **Frame:** **E000, FIXED** (`isamem.c` sets `frame_addr[0]=0xe0000` unconditionally).
- **Bus:** 8-bit (no `width` config knob → 86Box never sets `FLAG_WIDE`).

## 4. Register encoding

- **Window numbering:** window W decodes at `base|(W<<14)` — the standard high-offset scheme. **[CONFIRMED]**
- **Page encoding:** 7-bit page in the low bits, `0x80` = enable → `max_page = 127`. **[CONFIRMED]**
- **Unmap value:** `0x00` (bit7 clear disables the window). **[CONFIRMED]**
- **Commit model:** `COMMIT_NONE`. **Readback:** page register returns `page|0x80`. **[CONFIRMED]**

## 5. The map / unmap primitive

Byte-identical to the Above Board Plus 8 at the same base (proven by the `test_frag_parity.c`
`ev165a` goldens, which reuse the `g_aboveboard_*` vectors). Map(w1,p63) / unmap(w1) at base 0x258:
```
map   w1,p63 : 9C FA BA 58 42 B0 BF EE 9D C3   ; PUSHF;CLI; MOV DX,4258; MOV AL,BF; OUT DX,AL; POPF;RET
unmap w1     : 9C FA BA 58 42 B0 00 EE 9D C3   ; ... MOV AL,00 ...
```

## 6. Probe protocol (frame-backing disambiguation)

The generic readable round-trip (`bd_probe`) identifies the high-offset model + base, but
the Above Board Plus 8 is register-identical at 0x258. So after the round-trip, `bd_frame_backed`
(board_detect.c) maps page 0 to window 0 and round-trips a signature through **frame_seg:0** —
EV-165A backs E000, the Above Board backs C000, so each descriptor matches ONLY when its own
frame reads back. INIT-safe (board RAM, window left unmapped). **[CONFIRMED — 86Box, see §8]**

## 7. Emitter-family mapping

**`EMIT_HIGH_OFFSET`** — a pure single-OUT primitive (also gets the `bd_map_io` fast path).
No new family. Frame E000 is the only descriptor delta from the Above Board.

## 8. Validation — 86Box `ev165a`, glabios 8088 (2026-07-02)

`box_ev165a.cfg` (isamem `ev165a`, base 0258, `ems=1`), EMS build auto-detect smoke:
```
E1 80  (128 pages)   E3 40  (EMS 4.0)   E5 E0  (fn 41h frame = E000)
DD E0  (frame E000)  E6 80  (128-page pool)   EB AA  EC 55  (bank-switch read-back OK)
```
Auto-detect correctly selected EV-165A (**E000**, not the register-twin Above Board's C000),
`bd_count_pages` read 128 pages back at E000, and the map/read-back round-trip passed at E000.
ems5150 re-run unregressed (`E5 D0`, `EB AA EC 55`). (EMSPROBE was made frame-agnostic — it now
uses the fn-41h frame instead of a hardcoded D000, so it validates any board's frame.)

## 9. RE gates — CLOSED vs open

**Closed:** register model, base/frame, page width, unmap value, probe (incl. frame-backing
disambiguation vs the Above Board). All in `board.c` (`board_everex_ev165a`) + `board_detect.c`
(table + `bd_frame_backed`).

**Open follow-ups (not gates):** none for EV-165A itself. The frame-backing probe now generalizes
to every future same-base pair (e.g. BocaRAM/XT vs PicoMEM at 0x268).

## 10. Codebase footprint

`board.c` (`board_everex_ev165a`), `board.h` (extern), `board_detect.c` (table entry +
`bd_frame_backed` + `bd_map_window0` fwd-decl), `ck_io.c`/`ck_hal.h` (`cksim_board_set_frame`,
frame-seg-aware `bd_mem_*`), `test_frag_parity.c` (ev165a goldens), `test_board_detect.c`
(6 disambiguation checks), `boardmap.c` (`ev165a` argv), `emsprobe.asm` (frame-agnostic),
`box_ev165a.cfg`. Default build byte-identical (21400 B / a69c3c98d5f5b2b0).
