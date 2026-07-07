# AST RAMpage! 286 — Hardware Register Interface (lifted from REMM.SYS v4.31)

**Purpose:** exact I/O register map and access sequences for a custom real-mode driver that bypasses REMM/REX and drives the board directly.
**Evidence base:** REMM431.SYS disassembly (radare2) + scanned *Rampage 286 User Manual* (1986) OCR. Every claim below is tagged **[CONFIRMED]** (observed in the binary and/or stated in the manual) or **[INFERRED]** (consistent interpretation, not bit-level proven — verify on hardware before relying on it).
**Date/time:** 2026-06-18 13:55:54 CEST (rev 2 — encoding formula, dual-set verdict, and status bits resolved; see §9)

---

## 0. The one-paragraph correction

The board is **not** a single `BASE`/`BASE+1` pair with a "write window-index then physical-index" protocol (that's the LIM 3.2 page-frame model). A single configured base (e.g. `0x0218`) makes the ASIC decode **eight** I/O ports — `BASE`, `BASE|0x4000`, `BASE|0x8000`, `BASE|0xC000`, each plus 1 — where the **high address nibble selects a register bank**. Mapping a page means writing an *encoded* value to that window's register in the `0xC000` bank, programming the physical DRAM page via the `BASE` "Page register," and committing through the `0x4001` enable register. All of this is per-board, and the driver supports several boards at once.

---

## 1. I/O port map  **[CONFIRMED]**

For a board whose DIP-switch base is `BASE` (one of `0x0208, 0x0218, 0x0258, 0x0268, 0x02A8, 0x02B8, 0x02E8` — REMM's probe table at file `0x2E01`; manual Table 2-3):

| Port | Bank | Role | Evidence |
|------|------|------|----------|
| `BASE` | — | **Page register** (physical DRAM page select) + status read-back | `map_one_page` 0x1684–0x1690; `save_page_map` `in al,dx` 0x170D |
| `BASE+1` | — | **Mode Value register** | INIT 0x3801–0x3805 (`[0x15EC]`), string "Mode Value Set" @0x3810 |
| `BASE\|0x4000`, `+1` | 0x4 | **Map Enable / commit** (write `1`) | detection store `port\|0x4001` 0x1CAA → `board_commit` 0x1CD1 `out dx,1` |
| `BASE\|0x8000`, `+1` | 0x8 | **Control / reset / unmap** | board init 0x30ED (`0x80`, then count `0x1F`); `unmap_all` 0x1873 (`0x40`, then `0`) |
| `BASE\|0xC000`, `+1` | 0xC | **Mapping register DATA** (bank value, attribute) | `map_one_page` 0x163C–0x164C |

Manual corroboration (§A.2): *"base I/O address 0208h causes the Rampage 286 board to use I/O addresses 0208h, 4208h, 8208h, C208h, 0209h, 4209h, 8209h, C209h."* Architecture (§E): *"64 Mapping registers, the Map Control register and the Page registers."*

> **Note on `OR dx,0xC000`:** because `BASE ≤ 0x02E8`, `BASE | 0xC000` never overflows the low 14 bits — the high nibble is a clean bank selector. This is 16-bit ISA I/O (AT bus), so all four aliases are independently decoded.

---

## 2. Memory windows  **[CONFIRMED]**

- Logical windows are **16 KB** each; window index *W* ⇒ linear `W × 0x4000`. Your example **W=52 ⇒ 0xD0000 is correct.**
- The page frame must sit in **segments 0xC000–0xE000** (manual: `/F` "must be within the 0C000-0E000h range"). Below that, the board *backfills* conventional RAM (manual §E: "automatically maps any of the 16-KB pages that fill out the 640 KB").
- The 64 mapping registers span the full 1 MB address space (EEMS-style), but only segments not occupied by motherboard RAM/ROM are usable — REMM probes each candidate (`0x2FB1`, `0x3037`) before adding it.

---

## 3. Driver data model (so the primitives make sense)  **[CONFIRMED]**

REMM keeps a **board/region descriptor table** at `0x157A`, 14 (`0x0E`) bytes per entry, count `[0x15EA]` = number of boards. Per entry:

| Off | Field |
|-----|-------|
| `+0` (word) | **Board base I/O port** ("Adapter Address") |
| `+2` (byte) | First logical window index this board backs |
| `+3` (byte) | Window count |
| `+0xC` (byte) | Type flags: **bit 0x20** = mapping-register generation, **bit 0x10** = alternate variant |

Globals: `[0x15EC]` = Mode Value (written to `BASE+1`); `[0x15ED]` = mapping-register attribute byte (written to `BASE|0xC001`); `[0xBE]` = physical-page descriptor table; `[0xBA]` = number of mappable physical pages; `[0x1BFC]` = `primary_base | 0x4001` (commit port).

Map call convention (`ems44_map_page` 0x48D → `map_one_page` 0x15F2): **`AL` = physical window slot** (0..`[0xBA]`-1), **`BX` = physical DRAM page** number.

---

## 4. Observed hardware sequences (verbatim from the binary)

### 4a. Board init / reset  **[CONFIRMED]** (`0x30DF`, type-0x20 board)
```asm
MOV  DX, BASE
OR   DX, 0x8000      ; control bank
MOV  AL, 0x80        ; reset/select
OUT  DX, AL
INC  DX              ; BASE|0x8001
MOV  AL, 0x1F        ; window/bank count config  (from [0x2E11] = 31)
OUT  DX, AL
DEC  DX
XOR  AL, AL
OUT  DX, AL          ; latch
```

### 4b. Map one page  **[CONFIRMED port/seq; INFERRED bit fields]** (`0x166F`, target window, type-0x20)
```asm
; AL = physical window slot, BX = physical DRAM page
MOV  DX, BASE
OR   DX, 0xC000      ; mapping-register DATA bank
MOV  AL, bankval     ; bankval = (physdescr.hi >> 2) | (ModeValue & 0xC0)
SHL  AL, 1
SHL  AL, 1           ; bankval << 2
OUT  DX, AL
INC  DX              ; BASE|0xC001
MOV  AL, [attr]      ; mapping attribute ([0x15ED])
OUT  DX, AL
MOV  DX, BASE        ; Page register (physical DRAM bank)
MOV  AX, BX
SHL  AX, 1
SHL  AX, 1           ; page << 2
OR   AL, 2           ; "active" flag
AND  AH, 7           ; high 3 bits of page
OUT  DX, AX          ; 16-bit write
; ... then commit (4d)
```
Non-target windows in the same board get the bank write but `OUT BASE, 0` (no page select). REMM rewrites the whole region per map; for a single-board fast path you only need the target sequence.

### 4c. Unmap all windows  **[CONFIRMED]** (`0x185E`)
```asm
MOV  DX, BASE
OR   DX, 0x8000
MOV  AL, 0x40        ; disable/clear
OUT  DX, AL
INC  DX
XOR  AL, AL
OUT  DX, AL
; repeat per board, then commit (4d)
```

### 4d. Commit / global enable  **[CONFIRMED]** (`board_commit` 0x1CB7)
```asm
MOV  DX, BASE
OR   DX, 0x4001      ; = [0x1BFC]
MOV  AL, 1
OUT  DX, AL
```
(If another EMM owns the board, REMM instead far-calls the chained handler at `[0x1BF8]` — irrelevant once you own the hardware. The bypass flag `[0x1C2C]` disables all board I/O when running under a higher manager; your driver would clear it.)

---

## 5. Corrected primitives for your driver

```asm
RAMPAGE_BASE   EQU 0218h          ; from your DIP switches (SW1-5..SW1-8)

;----------------------------------------------------------------
; MAP_PAGE: back logical window index BL with physical DRAM page BX
;   (window_index = linear_addr / 16KB; e.g. 0xD0000 -> 52)
;   Exact encoding per §9.1. CLI: interrupts may also remap.
;----------------------------------------------------------------
HW_MAP_PAGE:
    pushf
    cli
    mov   dx, RAMPAGE_BASE
    or    dx, 0C000h              ; mapping (window-select) bank
    mov   al, bl
    shl   al, 1
    shl   al, 1                   ; AL = window_index << 2  (= addr>>12)
    out   dx, al
    inc   dx                      ; BASE|0C001h
    mov   al, [map_attr]          ; attribute byte (REMM's [15EDh])
    out   dx, al
    mov   dx, RAMPAGE_BASE        ; Page (DRAM-bank) register
    mov   ax, bx                  ; BX = physical 16KB DRAM page (0..511)
    shl   ax, 1
    shl   ax, 1                   ; AX = P << 2
    or    al, 2                   ; bit1 = active flag
    and   ah, 7                   ; P is 9-bit
    out   dx, ax                  ; 16-bit OUT  = (P<<2)|2
    mov   dx, RAMPAGE_BASE
    or    dx, 4001h               ; commit / enable
    mov   al, 1
    out   dx, al
    popf
    ret
; JIT shortcut (immediates known at compile time):
;   OUT BASE|0xC000, (win*4) ; OUT BASE|0xC001, attr
;   OUT BASE,        (P*4)|2 ; OUT BASE|0x4001, 1

;----------------------------------------------------------------
; UNMAP_WINDOW: clear one window (region base in DX semantics)
;----------------------------------------------------------------
HW_UNMAP:
    pushf
    cli
    mov   dx, RAMPAGE_BASE
    or    dx, 8000h
    mov   al, 40h
    out   dx, al
    inc   dx
    xor   al, al
    out   dx, al
    popf
    ret
```

> **Do not** use the message's `OUT 0218h, 52` / `OUT 0218h, 12` pair — it writes a physical-page value to the low bank with no window selection and no commit; on real hardware it will not map page 12 into window 52, and may corrupt whatever the low-bank register currently means.

---

## 6. Dual Page Mode / atomic context switch — **status: REAL capability, swap opcode UNCONFIRMED**

- **[CONFIRMED]** Two mapping-register sets exist (manual §A.3, SW1-9 "Dual Page mode"; *"allows expanded memory to maintain two sets of mapping registers… DESQview requires Dual Page mode enabled"*). The `/CONTEXTS` parameter sizes how many register-set snapshots REMM tracks.
- **[NOT CONFIRMED]** The message's claim that **bit 0 of `BASE+1`** flips the active set in one I/O cycle. I did not find that in the binary: `BASE+1` carries the **Mode Value** byte (frame-select in bits 6–7, plus `0x80`), and REMM's EMS-5Bh "alternate map register set" handler does **software** save/restore rather than a single-`OUT` hardware swap. The user manual documents no register bits.
- **Recommendation:** the dual-set design is viable, but treat the swap mechanism as an open hardware question. Confirm with an AST *technical reference* or a logic-analyzer capture before building the atomic-switch hot path on it. Safe fallback that *is* proven: pre-compute both window sets and re-issue the §4b mapping writes (fast, not single-cycle).

---

## 7. Conceptual guardrails (unchanged from review, restated with evidence)

1. **EMS ≠ XMS.** Everything above is *expanded* (bank-switched, <1 MB windows). The board's *linear/extended* memory is a separate SW2 configuration (manual §A.4 "Conventional/Extended (linear) memory already installed") and is **not** reached through these mapping registers. Choose per region; you can't page-map and flat-XMS the same DRAM simultaneously.
2. **No EMS→HMA path.** HMA is >1 MB (A20). The "shift the window into HMA on completion" step has no hardware path here.
3. **Bus-master into a mapped window** is workable only if the window is enabled+committed (§4d), your peripheral is a true 16-bit ISA bus master (`MASTER#`, not the 8237), and the AST card wins the memory cycle for that UMA address. Prototype this intersection first.

---

## 8. Open items (need hardware / tech-ref confirmation)
- Whether `0x1F` written at init (§4a) is a fixed window count or a board-capacity readback (it equals `[0x2E11]`, a static config byte — likely a window-count mask).
- The high 2 bits of the Mode Value (`(ModeValue & 0xC0)`) — frame-select in REMM, but vestigial in the map path (shifted out, see §9.1). Confirm role on multi-frame boards.

---

## 9. RESOLVED (rev 2): exact encoding, dual-set verdict, status bits

### 9.1 Page/bank encoding formula  **[CONFIRMED]**

`[0xBE]` is a table of `[0xBA]` words, indexed by **physical window slot**; each word = the window's **16 KB-aligned segment** (e.g. `0xD000` for the window at linear `0xD0000`). Proof: AST-private fn 0x60 (`0x191A`) walks `[0xBE]`, takes `(word >> 2).hi`, and returns it as the "mappable physical address array"; the Mode-Value write at `0x34C3` uses the same `(hi>>2)|0x80`.

Tracing `map_one_page` arithmetic for **"map logical window at segment `S` ⇐ physical 16 KB DRAM page `P`"**:

| Register | Port | Value written | Derivation |
|----------|------|---------------|------------|
| Mapping (window select) | `BASE\|0xC000` | `(S >> 8) & 0xFC` = **`window_index << 2`** | `([0xBE][slot].hi >> 2)` then `<< 2`; `window_index = S/0x400 = linear/0x4000` |
| Mapping attribute | `BASE\|0xC001` | `attr` (`[0x15ED]`) | board attribute byte |
| **Page (DRAM bank)** | `BASE` (16-bit) | **`(P << 2) \| 0x0002`** | `AL=((P&0x3F)<<2)\|2`, `AH=(P>>6)&7`; bit 1 = active flag; `P ∈ 0..511` (9-bit ⇒ 8 MB) |
| Commit | `BASE\|0x4001` | `1` | global map-enable |

Worked example — window 52 (`0xD0000`) ⇐ DRAM page 12:
- `BASE|0xC000 ← 52<<2 = 0xD0`
- `BASE|0xC001 ← attr`
- `BASE ← (12<<2)|2 = 0x32` (16-bit; AH=0)
- `BASE|0x4001 ← 1`

The `(ModeValue & 0xC0)` term REMM OR-s into the mapping byte is **shifted out** by the subsequent `<<2` (`0xC0<<2` overflows the byte), so it has no effect in this path — your JIT can ignore it for single-frame boards. **This is fully branchless and immediate-computable**: `mapreg = win*4`, `pagereg = (P*4)|2`.

### 9.2 Dual Page Mode — **VERDICT: no single-cycle hardware swap in REMM**  **[CONFIRMED]**

Audited every candidate: AST-private range `0x18E9` (0x60 returns the address array; **0x61 just `ljmp`s to the chained EMM at `[0xC2]`**; 0x68 = raw-page address array; 0x69 = raw↔standard page remap → `ems44_map_page`; 0x6A = a 7-entry software sub-dispatch) and the EMS 5Bh handler (`case.0x1171.*`), which **allocates software save areas** (`[0x90]/[0x9e]/[0x9c]`), `rep stosw`-zeros them, and re-maps via `map_one_page`. **No path performs a one-`OUT` register-bank swap.** REMM always re-blasts the registers.

⇒ **Pivot confirmed:** build the context switch as a pre-computed re-blast (consecutive `OUT`s or `REP OUTSB` of the window set). Do not design around an atomic bit-flip; this binary provides no evidence one is usable, and the user manual documents no such bit. The hardware's two register banks (SW1-9) remain a *possible* optimization to validate later against an AST technical reference, but treat it as unproven.

### 9.3 BASE status read-back  **[CONFIRMED behaviour; INFERRED meaning]**

`save_page_map`/`restore_page_map` do `IN AL, BASE` after selecting a window and test:
- **Newer (type-`0x20`) boards: bit `0x02`** = window mapped/active — this is the **same active flag** written into the page register (§9.1 bit 1). Set ⇒ read the mapped page from `BASE+1`.
- **Older boards: bit `0x80`** = window mapped/valid.

There is **no polled parity/contention bit** in the mapping hot path. RAM parity/data/address faults are caught only by INIT's write-readback memory test (`memtest_cell` 0x2503 → the `RAM parity/data/address error` strings) and, at runtime, by the PC's standard **parity NMI** — not by reading `BASE`. So for low-overhead runtime error catching, the one cheap copper-layer check is the **mapped/active bit** (`IN AL,BASE; TEST AL,2` on current hardware); integrity must come from NMI handling, not polling.

---

## 10. Implementation rules (rev 3) — synchronization & interrupt safety

Derived for the `rampage-jit` driver; see `../../rampage-jit/`.

### 10.1 Per-window commit
**`[CONFIRMED]` behaviour:** `ems50_map_multiple` [0x735] → `map_page_list_*`
[0x75E/0x792] calls `map_one_page` [0x15F2] per page, and `map_one_page`
issues `board_commit` [0x16AB] on *every* iteration. REMM never stages
multiple register writes behind a single trailing commit.

**`[INFERRED]` consequence (not bench-proven):** withholding the commit
(`BASE|0x4001`) until after a batch *may* leave only the final window latched
(if the commit latches the most-recent pending write) — or *may* be harmless
(if writes take effect immediately and the commit is a refresh). REMM's
per-page commit is consistent with both; the binary does not distinguish.
**Rule, safe either way: commit per window.** Integration-harness item 2
(map two windows, one trailing commit, read both back) settles it on hardware.

### 10.2 Interrupt-state preservation `[CONFIRMED]`
Every mapping primitive uses `PUSHF; CLI … POPF`, never bare `CLI … STI`
(`map_one_page` opens `9C FA`; `restore_page_map` ends `9D C3` @0x178A).
Bare `STI` would re-enable interrupts when the primitive is invoked from an
already-masked context — a latent corruption source. JIT-emitted blocks and
hand-written asm must both follow this.

### 10.3 Batch-loop displacement `[CONFIRMED]`
For the string-blaster loop, the body is 19 bytes; including the 2-byte `LOOP`
(`E2 rel8`) the backward displacement is **−21 = `0xEB`** — *not* the 19-byte
body size (−19/`0xED`); the `LOOP` instruction's own 2 bytes count toward the
distance. Confirmed by the `rampage-jit` byte-verification harness.

*Generated 2026-06-18 13:36:14 CEST; rev 2 13:55:54; rev 3 14:54:17 CEST. From REMM431.SYS + Rampage 286 manual. Companion to `REMM431_ANALYSIS.md`; consumed by `../../rampage-jit/`.*
