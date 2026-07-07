# Above Board Plus (16-bit) vs Plus 8 (8-bit) — RE comparison

_Last updated: 2026-06-19 14:25 CEST_
_16-bit: `plus16/Intel-AB/EMM.SYS` (82,022 B, 75 fns) · 8-bit: `plus8/ABOVEBP8/EMM.SYS`
(87,186 B, 87 fns). Both LIM EMS 4.0; same r2 method._

## Verdict: same driver architecture, same register model
The 16-bit Above Board Plus and the 8-bit Plus 8 are the **same `EMM.SYS`
design** — confirmed structurally, not assumed:

| Spine element | Plus 8 (8-bit) | Plus (16-bit) |
|---|---|---|
| Device name `EMMXXXX0` | `0xA472` | `0x9DFA` |
| INT 67h **direct** vector hook (write `0x19C`) | `0x6EEB` | `0x6CF6` |
| Byte-code interpreter (`jmp word [bx+imm]`) | `0x7DC2` | `0x77FA`, `0x79D6` |
| NMI-guard (hooks INT 2 @ `0000:0008`) | `0x975D` | `0x7EC6`, `0x9238` |
| Page-map encoding `and dx,0x36F0; add base; out dx,al` | `0x8AB9` | `0x8451`+ (7 sites) |
| `cli … rep movsw` 16 KB context copy | `0x8AD1` | `0x837C`, `0x859B`, `0x85EE` |

**Register interface is identical** (the deliverable that feeds `board.c`):
`port = (descriptor & 0x36F0) + base`, `out dx, al` with `al = page#(0x7F) | enable(0x80)`,
16 KB pages. ⇒ **one `board_descriptor_t` / emitter family covers the entire
Above Board Plus family** (Plus, Plus 8, Plus I/O, Plus 8 I/O).

## Differences (peripheral — none affect the register model)
- **Base source:** Plus 8 adds a single base var `[0x4F2A]`; the 16-bit Plus adds
  a per-page base from an SI-indexed table (`[si+0x4673]`, stride `si += 4`).
  Same final port arithmetic; the 16-bit build just supports a richer/multi-base
  layout.
- **Function count** 75 vs 87 — the Plus 8 carries extra variant code.
- **Piggyback option:** Plus 8 pairs with the **6 MB** Piggyback; the 16-bit
  Plus rejects the 2 MB Piggyback as Plus-8-only (per diagnostic strings).
- **Bus data width:** the only hardware difference is the EMS-window data path
  (16-bit on the Plus, 8-bit on the Plus 8) — exactly 86Box's `FLAG_WIDE`
  toggle on the *same* card model. The page-mapping registers are 8-bit I/O on
  both.

## Implication for rampage-jit
Add **one** Above Board descriptor (new computed-port / `val=page|enable`
emitter family). Validate in 86Box with `width=0` (Plus 8 / 8088) and `width=1`
(Plus / 286) on the same `ISAMEM_ABOVEBOARD_CARD` — and it also covers BocaRAM/AT
(shared `isamem.c` code path).
