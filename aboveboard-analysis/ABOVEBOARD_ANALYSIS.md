# Intel Above Board Plus 8 — EMM.SYS reverse-engineering analysis

_Last updated: 2026-06-19 14:10 CEST_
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

## Call graph
Global call graph in `CALLGRAPH.txt` (root cluster `fcn.00006fe2`). Reproduce the
naming with `r2 -a x86 -b 16 -i names.r2 EMM.SYS`.

## Open items
- Disassemble the AH-dispatched INT 67h handler at `[0x50AE]:[0x50B0]` and map
  EMS functions 0x40–0x5F to their handlers.
- Pin the exact `0x36F0` descriptor-bits → port-offset decode.
- Enumerate the 10 interpreter opcodes (`0xF76` table) as named primitives.
- Full leaves-up pass over the remaining ~70 utility functions.
