# Live board-path validation on 86Box (the `boardmap` loop)

_Run: 2026-06-19 ~19:45 CEST · 86Box v6.0 (source build) · FreeDOS 1.3 ·
machine `ami286`, `gfxcard=cga`, `mem_size=640`, headless (`offscreen`)._

The board-path analogue of the NEAT `umafill` validation. `boardmap.exe`
JIT-emits `bd_synthesize_map()` for a board, **far-calls the emitted block** on
the live card (patching the trailing near-`RET`→far-`RET`, per `main.c`), and
proves the emitter really drives the hardware with a **bank-switch test**: map
two physical pages to one window, write distinct patterns, and confirm each page
retains its own content across remaps (`page0=AA11`, `page1=5522`,
`page0_again=AA11`).

## Results
| Board | Emitter family | 86Box card | Result |
|---|---|---|---|
| Lo-tech 2MB EMS | `EMIT_CONSECUTIVE` | `lotechems` @ 0x260, frame E000 | ✅ **PASS** |
| Intel Above Board | `EMIT_HIGH_OFFSET` | `iab` @ 0x258, frame C000, width=1 | ✅ **PASS** |
| AST RAMpage 286 | `EMIT_AST_RAMPAGE` | `rampage` @ 0x218 | ⚠️ blocked (see below) |

Two emitter families are now **live-validated end-to-end** — the
JIT-synthesized opcodes program 86Box's register-accurate cards and bank-switch
distinct physical pages. Configs: `box_lotech.cfg`, `box_aboveboard.cfg`,
`box_ast.cfg`.

## AST RAMpage: an emulator-coverage gap (not a code defect)
`boardmap ast` returned `FFFF` (open bus / unmapped). Root cause: **86Box's
`rampage` card models the RAMpage/XT** — `dev->frame_addr[0] = 0xe0000` is a
*fixed* E0000 frame (EMS 3.x, frame-relative windows 0-3). Our descriptor and
the REMM 4.31 RE target the **RAMpage 286** (EMS 4.0, *map-anywhere*, window =
`seg>>10`). So the emitter wrote window **56** (absolute-UMA encoding for E000)
and the XT model — expecting relative 0-3 for its fixed frame — didn't decode
it. Same class of limit as the Above Board byte-lanes and the NEAT carve-out:
86Box doesn't model the exact variant we reverse-engineered.

`EMIT_AST_RAMPAGE` remains **golden-vector-verified** (byte-exact vs REMM's own
output, `provtest`/`main.c`); only the live cross-check is blocked, for want of
a RAMpage-286 model to run against (would need real hardware).

## Harness notes
- `start=0` for the rampage card: a non-zero start backfills linear RAM from
  640 K up and **clobbers the F0000 BIOS → no POST**. `start=0` = pure EMS via
  the fixed frame (POST OK).
- Reuses the NEAT headless harness (the 5 patches + `gfxcard=cga` + Enter
  injection); capture via `RESULT.TXT` on the floppy (delete the stale one
  first — 86Box buffers floppy writes, so the on-disk image reads pre-run until
  flush). Build: `wmake boardmap.exe`; run `boardmap {lotech|aboveboard|ast}`.
