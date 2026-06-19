# RAMpage! 286 — register cheat-sheet (project-local)

Condensed, implementation-facing summary for `rampage-jit`. The full
derivation, disassembly evidence, and `[CONFIRMED]`/`[INFERRED]` tagging live
in the canonical spec: [`../../remm-analysis/v431/REMM_HARDWARE_INTERFACE.md`](../../remm-analysis/v431/REMM_HARDWARE_INTERFACE.md).

_Last updated: 2026-06-18 14:54 CEST_

## Port map  `[CONFIRMED]`

Base ∈ {`0208 0218 0258 0268 02A8 02B8 02E8`} (DIP SW1-5..8). The high I/O
nibble selects the bank:

| Port           | Role                                            |
|----------------|-------------------------------------------------|
| `BASE`         | Page (DRAM bank) register; status on read       |
| `BASE+1`       | Mode value                                      |
| `BASE\|0x4001` | Global map enable / commit (write `1`)          |
| `BASE\|0x8000` | Control / reset (init `0x80`,count); unmap `0x40`|
| `BASE\|0xC000` | Mapping (window-select) data                    |
| `BASE\|0xC001` | Mapping attribute                               |

## Encoding  `[CONFIRMED]`

```
window_idx = linear_addr / 16384          ; e.g. 0xD0000 -> 52
BASE|0xC000 <- window_idx << 2            ; = seg_hi (0xD0 for window 52)
BASE|0xC001 <- attribute
BASE        <- (P << 2) | 2               ; P = phys 16KB DRAM page (0..511); bit1 active
BASE|0x4001 <- 1                          ; commit
```

Worked example (window 52 ⇐ page 12, base 0x0218): `0xC218<-0xD0`,
`0xC219<-attr`, `0x0218<-0x0032` (16-bit), `0x4219<-1`. This is the golden
vector verified by `main.c` test [1].

## Status read-back  `[CONFIRMED behaviour]`

After selecting a window (`OUT BASE|0xC001,attr; OUT BASE|0xC000,win<<2`),
`IN AL,BASE`:
- bit `0x02` set ⇒ window mapped/active (newer "type-0x20" boards),
- bit `0x80` on older boards.

No polled parity/contention bit — RAM faults surface via the system parity
**NMI**, not this port.

## §10 Synchronization rules (mirror of canonical spec)

### 10.1 Per-window commit
**Behaviour `[CONFIRMED]`:** `ems50_map_multiple` [0x735] → `map_page_list_*`
[0x75E/0x792] calls `map_one_page` [0x15F2] per page, and `map_one_page`
issues `board_commit` [0x16AB] on *every* iteration. REMM never stages writes
behind one trailing commit.

**Consequence `[INFERRED — not bench-proven]`:** withholding the commit until
after a batch of window writes *may* leave only the final window latched (if
`BASE|0x4001` is a per-write latch) — or *may* be harmless (if writes take
effect immediately and the commit is a refresh). The binary does not
distinguish. **Rule (safe either way): commit per window.** Integration
harness item 2 settles which it is on hardware.

### 10.2 Interrupt-state preservation `[CONFIRMED]`
All mapping primitives use `PUSHF; CLI … POPF` (REMM: `map_one_page` opens
`9C FA`, `restore_page_map` ends `9D C3` @0x178A). Never bare `CLI … STI` — it
would re-enable interrupts when invoked from an already-masked context.

### 10.3 Batch-loop displacement `[CONFIRMED]`
The string-blaster loop body is 19 bytes; with the 2-byte `LOOP` (`E2 rel8`)
the backward displacement is **−21 = `0xEB`** (not −19/`0xED`: the count must
include the `LOOP` instruction itself). Verified by `main.c` test [2].
