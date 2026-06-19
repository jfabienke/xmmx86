# Lo-tech 2MB EMS Board — LTEMM driver analysis (source-confirmed)

_Last updated: 2026-06-19 15:05 CEST_
_Target: `ltemm/LTEMM.{ASM,INC,MAC,EXE}` — "EMS 4.0 Driver for Lo-tech 2MB EMS
Board, rev.01, Mar-14" (lo-tech.co.uk), TASM source, BSD-3-Clause, based on
original works © 1988 Alex Tsourikov._

## Why this is the strongest validation yet — triangulated three ways
Unlike REMM/Above Board (binary only), Lo-tech ships the **published assembly
source**, so the register interface is read directly, then cross-checked against
the binary and 86Box:
1. **Official source** `LTEMM.ASM`/`.INC` — definitive.
2. **Binary** `LTEMM.EXE` (matches).
3. **86Box** `isamem.c` `lotechems` → `consecutive_ems_*` (`vpage = port - base`).

All three agree: this **confirms the previously *inferred* `board_lotech_2mb`
descriptor — no changes needed.**

## Register interface (source-exact)
DOS char device `EMMXXXX0` (INT 67h). The map primitive (`set_pages_map`):
```asm
MOV  DI, OFFSET map_table
MOV  CX, PHYS_PAGES            ; = 4 (single 64 KB page frame)
set_pages_map2:
  MOV  DX, [DI].phys_page_port ; window's I/O port
  MOV  AL, [DI].log_page_data  ; raw physical page number
  OUT  DX, AL                  ; map
  ADD  DI, SIZE phys_page_struct
  LOOP set_pages_map2
```
Port table init (`ramchk`): `BX = ems_io (260h)`, per window `INC BX` —
> `; lo-tech cards registers are sequential from base address`

so **port = base + window** (base, base+1, base+2, base+3). Unmap writes
`DIS_EMS`.

| Property | Source | board_lotech_2mb | ✓ |
|---|---|---|---|
| Emitter | sequential (`INC BX`) | `EMIT_CONSECUTIVE` | ✓ |
| I/O base | `ems_io DW 260h` (`/i:`) | `0x0260` | ✓ |
| Page frame | `page_frame_seg DW 0E000h` (`/p:`) | `0xE000` | ✓ |
| Windows | `PHYS_PAGES EQU 4` | `4` | ✓ |
| Max page | `PAGE_MAX EQU 128` (0-127) | `127` | ✓ |
| Map value | raw page (`OR AL,80h` commented out) | bias 0, attr 0x00 | ✓ |
| Unmap | `DIS_EMS EQU 0FFH` | `0xFF` | ✓ |
| Commit | none (immediate) | `COMMIT_NONE` | ✓ |
| Bus | 8-bit XT card | `bus_width = 8` | ✓ |

## Historical insight (the "why")
LTEMM is based on **Alex Tsourikov's 1988 EMM**, whose original mapping used the
**high-offset** scheme — `ADD BX, 4000h` (port = base | W<<14), i.e. the *same
family as the Intel Above Board*. Lo-tech's hardware re-lays the page registers
**consecutively**, so the port-stride line was patched:
```asm
; JJP   ADD  BX,4000h          ; original (high-offset, Above-Board-style)
        INC  BX                ; lo-tech: sequential from base
```
Likewise the LIM enable bit was dropped — `; JJP OR AL,80h` is commented out, so
Lo-tech writes the **raw page number** (no `|0x80`), unlike the Above Board.
This neatly ties the families together: same 1988 ancestor, two register
layouts (high-offset vs consecutive) — both now modeled in `board.c`.

## Provenance / sources
- Driver+source: https://www.lo-tech.co.uk/downloads/2MB-EMS-Board/LTEMM-r01.zip
- Board: https://www.lo-tech.co.uk/wiki/Lo-tech_2MB_EMS_Board
- Open clones: github.com/hkzlab/ISA_EMS_2Mb, github.com/hightower70/ISA_EMS
