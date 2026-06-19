# Intel Above Board Plus 8 — hardware interface (working notes)

_Last updated: 2026-06-19 13:55 CEST_
_Target: `EMM.SYS` (87,186 B, 16-bit MZ DOS driver) from `ABOVEBP8.ZIP` (Above
Board **Plus 8**, 8-bit ISA, LIM EMS 4.0). RE method mirrors the REMM/AST work:
r2 disassembly → call graph → leaves-up annotation → register interface,
triangulated against 86Box `src/device/isamem.c` and the Intel manual/README._

## Status
- Driver sourced + unpacked; `EMM.SYS` = **87 functions** (`FUNCS.txt`).
- Core EMS page-map routine located and decoded (below).
- **Cross-validated across the family:** the 16-bit Above Board Plus
  (`plus16/`, 75 fns) uses the *identical* `(desc & 0x36F0)+base` / `val=page|en`
  register model and the same driver spine — see `PLUS16_COMPARISON.md`. One
  descriptor covers Plus + Plus 8 (only the EMS-window bus width differs).
- Open: exact `0x36F0` → port-offset decode; full leaves-up annotation.

## Page-mapping register interface (CONFIRMED across 3 sources)
The map routine (around `0x8a80`, fcn.000089fd) programs a hardware page
register per 16 KB page via `out dx, al`:

```
mov dx, cx                  ; cx = (page descriptor) & 0x36F0   <- register selector
add dx, [0x4F2A]            ; + configured board base I/O port
out dx, al                  ; al = page value (page# | enable)
```
- **Base I/O port**: configurable, stored at `[0x4F2A]`. Manual/README example:
  `Device=EMM.SYS AT 258 EP=C000-C7FF` → base **0x258** (also 0x208/0x218/0x268
  class addresses). Set via `SETBOARD.EXE` / the `AT <port>` driver arg.
- **Per-register port**: `port = (descriptor & 0x36F0) + base`. Computed port
  *per page register* — distinct from AST RAMpage's high-nibble bank select.
- **Mapped value (AL)**: `val & 0x7F` = physical 16 KB page number; **bit 7 =
  enable** (86Box `isamem.c`: `dev->page = val & 0x7f`, enable via bit 7).
  `out dx, 0` disables/resets a register.
- **Page size**: 16 KB (`EMS_PGSIZE` = 16<<10 in isamem.c).
- **EMS 4.0 context mgmt**: the routine also does a context save/restore and a
  16 KB `rep movsw` page copy (alternate map-register sets / save-restore).

## How this differs from AST RAMpage (for the emitter family)
| | AST RAMpage 286 | Intel Above Board Plus |
|---|---|---|
| Register select | high nibble of port (BASE\|0xC000 etc.) | computed: `(desc & 0x36F0)+base` |
| Map value | window idx << 2, separate commit | `page# \| enable-bit7`, single write |
| Commit | explicit commit write | none (write-through) |
| ⇒ emitter family | EMIT_AST_RAMPAGE | new: computed-port / `val=page|en` |

## Cross-references
- Driver: `plus8/ABOVEBP8/{EMM.SYS, SETBOARD.EXE, SOFTSET.EXE, README.DOC}`
- 86Box model: `/tmp/86box-src/src/device/isamem.c` (ISAMEM_ABOVEBOARD_CARD;
  shares the BocaRAM/AT code path — `dev->page = val & 0x7f`).
- Manual: Internet Archive "Intel Above Board Plus and Plus I/O Manual".

## TODO
- Pin the exact `0x36F0` mask → port-offset mapping (which descriptor bits form
  the register address; confirm vs isamem.c port decode).
- Confirm `[0x4F2A]` init path (SETBOARD/EMM arg parsing → base port).
- Full leaves-up call-graph annotation (mirror REMM431_ANALYSIS.md).
- Then: add `board_descriptor_t` (new emitter family) + 86Box validation.
