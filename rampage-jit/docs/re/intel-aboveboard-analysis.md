# Intel Above Board Plus 8 — EMM.SYS reverse-engineering analysis

_Last updated: 2026-06-19 20:15 CEST (exhaustive pass: EMS API + interpreter)_
_Binary: `plus8/ABOVEBP8/EMM.SYS` — 87,186 B, 16-bit MZ DOS device driver, LIM
EMS 4.0. radare2 6.0.8 (`-a x86 -b 16`). Method mirrors the REMM/AST RE:
disassembly → 87 functions (`FUNCS.txt`) → call graph (`CALLGRAPH.txt`) →
leaves-up design-intent annotation → hardware register interface
(`HARDWARE_INTERFACE_NOTES.md`), triangulated against 86Box `isamem.c` and the
Intel Above Board Plus manual._

## Architecture (the "why")
`EMM.SYS` is a DOS character device named **`EMMXXXX0`** (the EMS signature apps
use to find INT 67h). Its distinctive design: rather than open-coding each board,
it runs a **byte-code interpreter over a small set of board primitives**, driven
by **per-board-variant scripts**. That is how one binary covers Plus 8, Plus 8
I/O, Plus, Plus I/O, Matched Memory Classic, and the 6 MB Piggyback option (all
named in its diagnostic strings).

## Annotated spine (leaves-up → root)

### Leaves — hardware I/O
- **`fcn.0000834a` / `fcn.00008308`** `io_nmi_refresh_ctl` — program the PIT and
  system-control ports (`0x42/0x43` timer, `0x61` refresh/speaker, `0x70/0xA0`
  CMOS/NMI-enable). Used to silence NMI/refresh during the critical map+copy.

### Critical-section pair (wrap every page remap)
- **`fcn.0000975d`** `nmi_guard_enter(arg)` — saves the INT 2 (NMI) vector
  (`0000:0008/000A` → `[0xB482]/[0xB484]`), installs a private NMI handler
  (`offset 0x296B : cs`), then calls `io_nmi_refresh_ctl` to mask NMI/refresh.
- **`fcn.0000978c`** `nmi_guard_leave(arg)` — restores the saved INT 2 vector.
  Counterpart to `nmi_guard_enter`; called from the map routine and the
  interpreter opcodes.

### Page-map routine
- **`fcn.000089fd`** `ems_map_page` (region ~`0x8a80`) — programs a hardware
  page register and performs the EMS-4.0 context move:
  ```
  nmi_guard_enter()
  cli
  dx = (page_descriptor & 0x36F0) + base[0x4F2A];  out dx, al   ; al = page#|enable
  rep movsw (cx=0x2000 words = 16 KB)              ; move the page/context
  dx = mapping_reg; al = 0; out dx, al             ; reset old register
  dx = (desc & 0x36F0) + base; out dx, al          ; program new register
  dx = desc; al = page_val; out dx, al
  sti
  nmi_guard_leave()
  ```
  Iterates a 3-byte-per-entry context table (`bp += 3; cmp bp,0x48`) — the
  alternate map-register save area. See `HARDWARE_INTERFACE_NOTES.md` for the
  register encoding (value = `page#(0x7F) | enable(0x80)`, confirmed against
  86Box `isamem.c`).

### Board-operation interpreter (mid-tier)
- **`int.00007da4`** `board_op_interp(stream)` — a 2,104-byte byte-code VM. Reads
  a token stream via `lodsb` (BX→SI), uses `0xFF` as an escape, validates
  opcode ≤ 9, and dispatches through a **10-entry jump table at `0xF76`** into
  primitive handlers (case 3 → `nmi_guard_leave`, etc.). Invoked from ~18 call
  sites — the per-variant board scripts run here. Calls `ems_map_page`.

### Root — device lifecycle
- **Device header** `@0x0000`: `EMMXXXX0`, char-device attributes, strategy
  routine `@0x4F00`.
- **`fcn.00006e58`** `device_init` (completion ~`0x6EE4`) — board detection /
  EMS sizing, then **installs the INT 67h handler by direct vector write**:
  ```
  es=0; es:[0x19C] = [0x50AE]   ; INT 67h offset  (67h*4 = 0x19C)
        es:[0x19E] = [0x50B0]   ; INT 67h segment
  ```
  (No `INT 21h/AH=25h`; the vector is written directly, as device drivers do at
  init.) Relocates the stack (`ss/sp` from `cs:[0x362C]/[0x362A]`) and returns
  resident. The installed handler `[0x50AE]:[0x50B0]` is the AH-dispatched EMS
  API (functions 0x40–0x5F).
- Diagnostic/validation strings drive the init error paths: duplicate-load check
  ("EMM device driver is already installed"), <256 K load-address check, page-
  frame placement (768–896 K AT / 800–960 K PC; `EXPF`/`EXPL` params), and
  "could not find any expanded memory" / SETBOARD guidance.

## Resident segment layout (cold/hot)
The whole resident EMS engine lives in one relocated segment (file-image base
`0x6E50`, "seg 0x6E5"): the INT 67h dispatcher, all 32 function handlers, the
byte-code interpreter, the map routine, and the NMI guard. `device_init`
(`fcn.00006e58`) is cold init in the same image and is discarded after install;
it picks the handler offset (`0xCC` normal, or `0x9A` for the alt path via
`[0x50A4]`) and writes `[0x50AE]:[0x50B0]`.

## EMS 4.0 API dispatch (INT 67h) — complete
Handler at **`0x6F1C`** (seg 0x6E5:0x00CC). Textbook LIM dispatch:
```
sub ah, 0x40 ; test ah, 0xe0 ; jne err     ; require AH in 0x40-0x5F
mov bl, ah ; xor bh,bh ; shl bx,1
mov bx, cs:[bx + 0xFD]                      ; 32-entry jump table @ seg:0x00FD
pushf ; push cs ; push cs:[0x8AB8] ; ljmp cs:[0x8ABA]
err: mov ah, 0x84 ; iret                    ; EMS status 84h = undefined function
```
The 32-entry table (`0x6F4D`, offsets seg-relative; handler r2 = `0x6E50+off`)
is **fully populated 0x40-0x5F → full LIM EMS 4.0**:

| AH | off | function | AH | off | function |
|----|------|----------|----|------|----------|
|40|0100|Get Manager Status|50|08c8|Map/Unmap Multiple Pages|
|41|0104|Get Page Frame Segment|51|0a15|Reallocate Pages|
|42|010e|Get Page Count|52|0b84|Get/Set Handle Attribute|
|43|012e|Allocate Pages|53|0bfa|Get/Set Handle Name|
|44|01d8|Map Handle Page|54|0cd2|Get Handle Directory|
|45|0287|Deallocate Pages|55|0d90|Alter Page Map & Jump|
|46|0350|Get EMM Version|56|0f18|Alter Page Map & Call|
|47|036a|Save Page Map|57|1248|Move/Exchange Memory|
|48|0413|Restore Page Map|58|1b46|Get Mappable Phys Array|
|49-4A|049c/04e8|3.x-compat / stub|59|1b94|Get Hardware Config|
|4B|055a|Get Handle Count|5A|1bd4|Allocate Standard/Raw Pages|
|4C|0564|Get Handle Pages|5B|1bf0|Alternate Map Register Set|
|4D|0590|Get All Handle Pages|5C|1cba|Prepare for Warm Boot|
|4E|05c2|Get/Set Page Map|5D|1dc8|Enable/Disable OS Fn Set|
|4F|0734|Get/Set Partial Page Map|5E-5F|1e8e/00bd|stub|

The function handlers (`0x6F50`-`0x8CDE`) call `board_op_interp` for the actual
register programming, wrapped by `ems_map_page` / `nmi_guard_*`.

## Board-operation interpreter opcodes
`board_op_interp` (`0x7DA4`) dispatches `jmp word [bx+0xF76]` → 10 opcode
handlers (table `0x7DC6`, seg-relative offsets `0x1134, 0x110D, 0x1104, 0x10E0,
0x10AF, 0x1039, 0x106D, 0x112D, 0x10F9, 0x10EB` → r2 `0x7E89`-`0x7F84`). These
are the board primitives the per-variant scripts execute (map, context
save/restore via `nmi_guard_*`, etc.).

## Call graph
Global call graph in `CALLGRAPH.txt` (root cluster `fcn.00006fe2`). Reproduce the
naming with `r2 -a x86 -b 16 -i names.r2 EMM.SYS`.

## Open item (one fine detail)
- The exact `0x36F0` descriptor-bits → port-offset packing in `ems_map_page`.
  The map *value* (`page#|enable 0x80`) and the 4-window frame port
  (`base|(W<<14)`) are confirmed and live-validated on 86Box's `iab` card
  (`docs/BOARD_VALIDATION.md`); 86Box abstracts the finer `0x36F0` port layout
  the real EMM uses, so it's documented but not bit-exactly decoded.
