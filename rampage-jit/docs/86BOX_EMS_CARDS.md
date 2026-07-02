# 86Box EMS cards — register cheat-sheet

_Status: **REFERENCE** (authoritative for emulator validation). Register maps
pulled from 86Box `src/device/isamem.c` @ **v6.0** (byte-identical to `master`
at fetch on 2026-06-27). Last updated: 2026-06-27 16:22 CEST._

The four ISA EMS cards 86Box emulates that matter to the tier-0 provider (#78),
extracted from the unified `isamem` device. This is the register-level source the
[`EMS_BOARD_CATALOG.md`](EMS_BOARD_CATALOG.md) entries point to, and the basis for
descriptors + `box_*.cfg` validation configs (see [`BOARD_VALIDATION.md`](BOARD_VALIDATION.md)).

## The two register models in `isamem.c`

`isamem.c` implements EMS bank-switching with **two** I/O decode styles. Which one
a card uses is decided at `isamem_init` (line ~842): everything **except Lo-tech**
gets the high-offset handler.

### A. High-offset (`ems_out`/`ems_in`) — port = `base | (window<<14)`

`io_sethandler(base + window*0x4000, 2, …)` for window 0..3. The **even** port is
the page register; the odd port is a frame-config register (used only by the
EV-159 — fixed-frame cards ignore it).

```
map   window W <- page P:   OUT  (base | (W<<14)),  P | 0x80      ; bit7 = enable
unmap window W:             OUT  (base | (W<<14)),  0x00          ; bit7 clear
read-back IN (base|(W<<14)):  page | (enabled ? 0x80 : 0)
```
Page field is 7-bit → `max_page = 127`. **Used by EMS-5150T, RAMpage/XT, Above
Board** (and EV-159, EV-165A, BocaRAM/AT). Maps onto our **`EMIT_HIGH_OFFSET`** family.

### B. Consecutive (`consecutive_ems_out`/`_in`) — ports `base..base+3`

`io_sethandler(base, 4, …)`. Window W register is `base + W`. The written byte **is**
the raw page number (no enable bit); a page ≥ `ems_pages` disables the window.

```
map   window W <- page P:   OUT  (base + W),  P
unmap window W:             OUT  (base + W),  0xFF               ; page out of range
read-back IN (base+W):        page | (enabled ? 0x80 : 0)
```
**Used by Lo-tech ONLY.** Maps onto our **`EMIT_CONSECUTIVE`** family. (CORRECTED 2026-07-02:
BocaRAM/XT was listed here but is actually HIGH-OFFSET — `isamem.c` gates the consecutive handler
solely on Lo-tech @842/873; every other card, BocaRAM/XT included, uses `base+(W<<14)`. See
[`re/boca-ramxt.md`](re/boca-ramxt.md).)

---

## Per-card maps

| Card | `internal_name` | `local` id | Build guard | Model | Base (default / options) | Frame | Bus |
|---|---|---|---|---|---|---|---|
| Micro Mainframe EMS-5150(T) | `ems5150` | 9 | always | **high-offset** | `0x208` / {208,20A,20C,20E} (2-apart, daughterboard-stackable) | **D000 fixed** | 8 |
| Lo-tech EMS Board | `lotechems` | 16 | always | **consecutive** | `0x260` / {260,264,268,26C} | C000/D000/**E000** (cfg) | 8 |
| AST RAMpage/XT | `rampage` | 11 | `USE_ISAMEM_RAMPAGE` | **high-offset** | `0x218` / {208,218,258,268,2A8,2B8,2E8} | **E000 fixed** | 8 |
| Intel AboveBoard | `iab` | 12 | `USE_ISAMEM_IAB` | **high-offset** | `0x258` / {208,218,258,268,2A8,2B8,2E8} | C000/D000/E000 (cfg, default Disabled) | 8/16 |

Notes:
- **`rampage` and `iab` are NOT in a default 86Box build** — they require `-DUSE_ISAMEM_RAMPAGE` / `-DUSE_ISAMEM_IAB`. The BOARD_VALIDATION v6.0 build enabled them. `ems5150` and `lotechems` are always present.
- Size→pages: 16 KB/page. EMS-5150T ≤ 2048 KB ⇒ ≤128 pages; Lo-tech ≤ 4096 KB ⇒ ≤256 pages; Above Board ≤ 8192 KB.
- All four are PC/XT-usable at 8-bit; only Above Board exposes a 16-bit width (and `isamem_init` forces 8-bit on a non-286 host anyway, line 635).

### Micro Mainframe EMS-5150(T) — the #78 emulated validation target

High-offset model, **frame fixed at D000h** (`frame_addr[0]=0xd0000`, init line 549),
4 windows, 7-bit page, read-back, 8-bit. Register-identical to the Above Board;
differs only in the fixed frame and the 2-port base. Derived `board.c` descriptor:

> **Capacity note (2026-07-02).** The emulated card always exposes its full page count
> (`size=2048` ⇒ 128 pages: `start_addr=0` in isamem.c's ems5150 case means no
> conventional/extended carve — everything goes to EMS; the page-reg decode is a full
> `val & 0x7f`). If XMS QueryFree on a 0-ext machine shows **1952 KB**, that is NOT an
> undercount: FreeCOM allocates ~96 KB of XMS for its shell swap at startup, and with no
> motherboard-extended RAM the fast-first spill serves it from the board. Verified by
> board-RAM stash diagnostics (blob count 128 → engine read 128 → `g_bfree[0]={0,128}`),
> `boardmap ems5150 count` (128 pages under both A20 states, driver absent), and
> FreeCOM's transient ASCII visible in board pages 0–5 via `boardmap ems5150 dump`.

```c
/* Micro Mainframe EMS-5150(T): 8-bit PC/XT EMS board. 86Box `ems5150`
 * (isamem.c): high-offset page regs OUT base|(window<<14), val page|0x80;
 * FIXED D000 frame; 4 windows; 7-bit page. Base is a 2-port window
 * {208,20A,20C,20E} (daughterboard-stackable). Same register model as the
 * Above Board, differing only in fixed frame + base. */
const board_descriptor_t board_ems5150t = {
    "Micro Mainframe EMS-5150T", EMIT_HIGH_OFFSET,
    0x0208,            /* io_base (default; {208,20A,20C,20E})     */
    0xD000,            /* frame_seg (FIXED in the 86Box model)     */
    4,                 /* window_count (64KB frame)                */
    127,               /* max_page (7-bit page field; 2MB)         */
    0,                 /* page_bias                                */
    0x80,              /* attr_byte = enable bit OR'd into page    */
    0x00,              /* unmap_value (bit7 clear disables)        */
    COMMIT_NONE, 0,
    1,                 /* readable (page reg returns page|enable)  */
    8                  /* bus_width: 8-bit PC/XT card              */
};
```

A faithful **probe**: write `P|0x80` to `base`, `IN base` must read back `P|0x80`;
write `0x00`, `IN base` must read `< 0x80` (enable bit clear). Floating-bus/absent
reads `0xFF` (page 0x7F, enable set) but won't round-trip a chosen `P`.

### AST RAMpage/XT (`rampage`) — why our descriptor can't validate against it

86Box's `rampage` is the **generic high-offset 4-window model with a fixed E000
frame** (init line 587) — *frame-relative windows 0..3*, 7-bit page. Our
`board_ast_rampage286` descriptor models the real **RAMpage 286**: absolute-UMA
window (`window = seg>>10`), 9-bit page, per-map commit at `base|0x4001`. So our
emitter writes window 56 (for E000) to a card that only decodes relative 0..3 →
no map. This is the [`BOARD_VALIDATION.md`](BOARD_VALIDATION.md) gap, root-caused:
**86Box models the XT card; we RE'd the 286 card.** `EMIT_AST_RAMPAGE` stays
golden-vector-verified; the live cross-check needs real RAMpage-286 hardware.

### Lo-tech (`lotechems`) and Above Board (`iab`) — already modeled, confirmed

- **Lo-tech**: consecutive, base 0x260, frame E000 default, unmap 0xFF — matches `board_lotech_2mb` exactly. ✅ live-validated.
- **Above Board**: high-offset, base 0x258, frame configurable (set C000 in `box_aboveboard.cfg`), attr 0x80, unmap 0x00, readable — matches `board_above_board_plus`/`plus8`. ✅ live-validated.

---

## Correction this fixes upstream

[`EMS_BOARD_CATALOG.md`](EMS_BOARD_CATALOG.md) §3 originally guessed the EMS-5150T
as `EMIT_CONSECUTIVE`. The source shows it is **`EMIT_HIGH_OFFSET`** (it is *not*
the Lo-tech-style consecutive card). Catalog updated accordingly.
