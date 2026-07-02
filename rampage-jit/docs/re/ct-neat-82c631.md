# C&T 82C631 chipset EMS — Hardware Register Interface (RE'd from `KTCEMM.SYS`)

_Last updated: 2026-07-02 16:55 CEST · Status: RE COMPLETE — encoding fully pinned; implemented as a chipset-enable capability (host-golden; no emulator/hardware validation)_

## 0. One-paragraph summary — the corrected architecture

Deep RE of `KTCEMM.SYS` **overturned the Phase-3 premise.** The C&T chipset EMS does **NOT**
map pages via index/data at runtime. The legacy `0x22`/`0x23` index/data registers are used
**only at INIT** to (1) DETECT which C&T chipset is present, (2) PROGRAM the 82C631's
relocatable EMS I/O-window base + page-frame segment (config register `0x6D`), and (3) ENABLE
the mapper (register `0xB0`). Once enabled, the 82C631 exposes a **Kingston-board-compatible
I/O window** (`OUT base+2,window; OUT base+3,frame_lo; OUT base+4,frame_hi`) and **all runtime
page-mapping flows through that window** — the *same* `0x1744` code path as the Kingston add-in
board, which XMMx86 already implements as **`EMIT_KINGSTON_C631`**. So the chipset needs **no new
map emitter**: it needs an INIT-time **detect + enable + frame-program helper** (`bd_chipset_enable`),
after which the existing Kingston runtime family serves EMS. `EMIT_INDEX_DATA` therefore stays
**declared-but-unimplemented** — the RE proved no board in our set uses index/data as a *map*
primitive; here it is a *config/enable* protocol.

## 1. Provenance & legality

- **Binary:** `KTCEMM.SYS` — Kingston EMM v1.20, "(C)Copyright Chips & Technologies, Inc. 1989-91",
  28200 bytes, a **raw C&T EMS device driver** (device header at file 0; **no MZ header** →
  program-offset == file-offset). Held gitignored under `artifacts/kingston-ktm16at/`.
- **Tool:** radare2 6.0.8 (`r2 -a x86 -b 16 -m 0`). **Legal basis:** interoperability RE (EU SW Dir. Art. 5–6).

## 2. Structural fact that reshapes everything  **[CONFIRMED @0x459c/0x5523]**

Resident break word `[0x85c] = 0x272B`. Everything ≥ 0x272B (detect 0x5Exx, config 0x60xx,
self-test 0x63xx–0x66xx, frame/IO setup 0x69xx) is **INIT-only and discarded**. The resident
runtime EMS handler is `0x0150–0x272B`, and its map path (`0x1BD0 → 0x1744`) uses the **I/O
window**, never `0x22`/`0x23`. So the "0x22/0x23 map primitive" seen at 0x65C0/0x6100 is an
INIT-time **register self-test**, not the runtime mapper.

## 3. Two hardware types, one runtime path  **[CONFIRMED @0x175e, 0x622b/0x627d]**

`[0x132a]` selects the hardware: `2` = Kingston add-in board (I/O card), `1` = C&T **82C631**
on-chipset mapper (NEAT / Chips-250 / LeAP). Both share the runtime mapper at `0x1744`. The only
differences are INIT-time: how they are detected and (for the chipset) that its window base +
frame must be *programmed* and *enabled* via `0x22`/`0x23` first.

## 4. INIT: detect → program → enable (the `0x22`/`0x23` protocol)

### 4.1 The index/data primitives  **[CONFIRMED @0x607d/0x608a]**
`0x607d` write-reg = `OUT 0x22, idx; OUT 0x23, val`. `0x608a` read-reg = `OUT 0x22, idx; IN AL, 0x23`.

### 4.2 Detect — register-writability probe  **[CONFIRMED @0x5eb0, 0x6032]**
`0x6032` writes `0x05` then `0x0A` into the low nibble of a config register and reads back;
`bx==0` (round-trip clean) ⇒ that register is writable ⇒ family present.
- Add-in board first: `OUT 0x20D,0x40; OUT 0x209,0` + probe → `[0x132a]=2` (Kingston board).
- Reg **0x50** writable → LeAP. Reg **0x6D** writable → **NEAT**. Reg **0xBD** writable → Chips-250.
- On a chipset match: `[0x132a]=1`, prints "82C631 EMS Mapper Installed". ID confirmed by summing
  regs 0x6A+0x6C `shr 5` through the 9-byte xlat table `@0x5EA7 = 00 00 08 0A 08 10 20 40 24`.

### 4.3 The per-family register file  **[CONFIRMED @0x6097]**
`0x6097` fills `[0x131C..0x1327]` with **12 consecutive index numbers** from a per-family base:
**NEAT/LeAP base `0x64`** (→ regs 0x64..0x6F), Chips-250 base `0xB4` (→ 0xB4..0xBF). Resolved
roles: `0x6A`/`0x6C` = chip-ID readback, `0x6B` = control, **`0x6D` = EMS config (lo-nibble
I/O base, hi-nibble frame seg)**, `0x6F` = global-enable/size, plus a hard-coded master-control
reg **`0xB0`**.

### 4.4 Program the frame + base — register `0x6D`  **[CONFIRMED @0x69dd-0x6a06, 0x698e-0x69d7]**
- `frame_seg = 0xC000 | ((reg6D & 0xF0) << 6)`, valid C000–E000, default C000 (nibble 4→D000, 8→E000).
- `io_base  = 0x208 | ((reg6D & 0x0F) << 4)`, ∈ {208,218,258,268,2A8,2B8,2E8}.
- Enable: reg **`0xB0`** = `((base>>4) | 0x40 | 0x80)`, plus reg `0x6F` size/enable bits.

## 5. Runtime map = the Kingston I/O window  **[CONFIRMED @0x1744]**

```
OUT (base+2), window_code       ; window_code = window_linear_addr / 0x4000  (the 16KB slot #)
OUT (base+3), frame & 0xFF      ; frame = 10-bit index of the backing 16KB EMS-RAM page
OUT (base+4), (frame >> 8) & 0x83
```
Unmap: frame `0x3FF` (board style) or window-code with high byte 0 (chipset style). Window count
= `[0x552]` (free-16KB-slot count; 4 for the classic LIM frame, more via "alternate register
sets" written to `base+1` @0x6acc). **This is exactly `EMIT_KINGSTON_C631`** (board.c §map @0x1744),
so the chipset reuses it. NOTE: base+2 takes the *absolute* 16KB slot (`frame_seg>>10 + window`),
which is a shared-encoding follow-up with the Kingston board descriptor (see §8).

## 6. Emitter-family mapping — NO new map family

Runtime map/unmap: **reuse `EMIT_KINGSTON_C631`** (confirmed identical). The genuinely-new
capability is an INIT-time **`bd_chipset_enable()`** helper (analogous to `bd_program_frame`):
detect via reg-0x6D-writable on `0x22`/`0x23`, program reg `0x6D` (frame|base nibbles), enable
reg `0xB0`. `EMIT_INDEX_DATA` stays declared-but-unimplemented — RE showed it is not a map
primitive for any board we hold.

## 7. Validation

- **86Box:** the NEAT (`ami286`) model emulates the CS8221 config/shadow/UMB/A20 registers, but
  **NOT the 82C631 EMS mapper** (not in `isamem.c`; not in the chipset device). So no emulator
  e2e — **host-golden + real-iron-gated**, like `EMIT_KINGSTON_C631`/`EMIT_AST_RAMPAGE`.
- **Encoding confidence:** every constant is [CONFIRMED @offset] from the driver — no guesses.

## 8. RE gates — CLOSED vs open

**Closed:** the whole INIT protocol (detect/program/enable, resolved NEAT indices 0x64–0x6F, reg
0x6D frame/base nibble math, reg 0xB0 enable), the runtime map (= Kingston I/O window), the unmap,
the chipset probe. Every fact cites an offset.

**Open follow-ups (not gates):**
- **base+2 absolute-slot encoding** — the driver writes `frame_seg>>10 + window` to base+2 for
  *both* board and chipset; the existing Kingston descriptor emits a relative `window & 0x3F`.
  Reconcile (a shared correctness question) when a validation path exists — do not silently
  change the committed Kingston goldens.
- **Alternate register sets** (>4 windows via `base+1`) — mechanism confirmed, exact bank layout
  beyond the base frame not exercised.
- **Any** emulator/hardware validation of the 82C631 mapper.
