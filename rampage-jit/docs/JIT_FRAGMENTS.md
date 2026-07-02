# JIT Fragments — the sentinel pipeline for board primitives

_Last updated: 2026-07-02 12:16 CEST · adopted from the 3com-pktdrv study (its
`docs/02-resident-construction.md`; that project's docs cite this repo's `*_smc.asm`
lineage as "exactly the fragment palette" — the technique came home improved)._

## What this is

The board map/unmap primitives (the JIT-emitted `PUSHF/CLI … OUT … POPF/RET` blocks
that program a RAM board's bank registers) are no longer hand-encoded `EMIT_BYTE` C.
They are **NASM templates** in `frag/`, assembled flat and **sentinel-scanned** at
build time by `tools/mkfrag.py` into `build/board_frags.h` (byte templates + slot
tables + role tables), consumed by one generic synthesizer in `board.c`
(`frag_synthesize`). The legacy emitters were deleted 2026-07-02 after a **204/204
byte-parity run**; the captured vectors live on as goldens in `test_frag_parity.c`.

## The pipeline

```
frag/out1.asm ┐  nasm -f bin   sentinel scan     build/board_frags.h   frag_synthesize()
frag/out1c.asm│ ───────────▶  (exactly-one    ▶  templates + slots  ▶  memcpy template,
frag/king3.asm│                per slot, or       + roles              compute slot values
frag/ast4.asm ┘                BUILD FAILS)                            from (bd,window,page)
```

- **Templates are natural assembly** — auditable, diffable, `bits 16`, flat (`org 0`),
  position-independent by discipline (no absolute self-references; register args;
  the values arrive as patched immediates).
- **Every patch slot is a sentinel immediate** declared in `mkfrag.py`'s `FRAGS`
  table (imm16 pool `0xE3A7…`, imm8 pool `0xD1…`, chosen off the template opcode
  set). The scanner requires **exactly one occurrence per sentinel** — editing a
  template can never silently move or duplicate a slot; the build fails loudly.
- **Four shapes serve nine roles**: the 10-byte single-OUT shape (`out1`) is the
  consecutive map, the high-offset map, and every single-OUT unmap; `out1c` (16 B)
  adds the per-map commit; `king3` (18 B) is the Kingston 3-write map AND unmap;
  `ast4` (27 B) is the REMM.SYS-verified AST sequence. The `ROLES` table binds each
  (family × map/unmap) to a shape plus one **value-id per slot**.
- **The key delta vs the pktdrv model**: their one slot (NIC io_base) is patched
  once at compose time; our slot values (window, page) change **per call** — so the
  fragment is a *template* and `frag_synthesize` re-applies the slot table on every
  synthesis, computing values in one `VID_*` switch (`board.c`). Keep that enum in
  sync with `mkfrag.py`'s `ROLES` — the generated tables reference it by name.

## Patch-in-place (the walk optimization)

`bd_page_repatch` (board.c) re-applies **only the page-value slots** of a
previously synthesized map buffer: the windowed-Move walk (`xb_bank`,
xms_board_move.c) synthesizes once per (board, window) and repatches 1–3 bytes per
≤16 KB chunk on the families the direct-OUT fast path declines (AST, Kingston).
`test_frag_parity.c` asserts repatch(A→B) ≡ fresh synthesis(B) for every family.

**SMC invariant (do not lose this):** re-patching an already-executed buffer is
self-modifying code. The **indirect call into the buffer on every invocation is
itself the prefetch-flushing jump** on 286–486 (and P6+ snoops SMC). Never cache a
fall-through or a direct call into a repatched buffer. Fragments composed once at
INIT/seed before their first dispatch need nothing.

## The composition grain map (how this repo specializes code)

| Grain | Mechanism | Decided by |
|---|---|---|
| Whole engine | 3 pre-linked tier blobs; one relocated + copied at INIT (#77) | CPU class |
| Feature | EMS / CACHE blobs placed only when a board answers; reclaimed otherwise | board detect |
| Primitive | fragment templates + `frag_synthesize` (this doc) | family × call args |
| Bytes | `bd_page_repatch` per walk chunk | page only |

**Engine-grain fragment composition (the full pktdrv model) was assessed and
REJECTED** for XMMx86: our hot calls move kilobytes per invocation, so per-call
dispatch amortizes to noise (a packet driver's per-packet economics do not apply);
the resident is Watcom C with a DGROUP (fragments-without-data doesn't fit C); and
board-UMA load-high already reduced the conventional footprint to a ~158 B stub.
The blob architecture IS the C-compatible version of that idea.

## Debuggability (the pktdrv rule: you cannot single-step code that didn't exist at build time)

- `python3 tools/mkfrag.py frag build/board_frags.h --dump` — build-time hex +
  slot-offset dump per template.
- `boardmap <board> frags` — on-target hex dump of the primitives
  `frag_synthesize` actually produces (verified byte-identical to the host goldens
  on 86Box ems5150, 2026-07-02). Usable on real hardware during a board RE.
- Goldens: `test_frag_parity.c` (captured vectors + repatch equivalence + rejects),
  `test_ems_board.c` (manager-path, fast-path-vs-bytes, Kingston literals).

## Adding a board (the RE payoff)

1. If the register model fits an existing shape: add the descriptor (`board.c`) —
   done (that's the point).
2. New register sequence: write `frag/<shape>.asm` with sentinels, add one `FRAGS`
   line + `ROLES` line(s) in `mkfrag.py`, add the `VID_*` value computations to
   `frag_synthesize`'s switch, capture goldens in `test_frag_parity.c`.
3. `boardmap <board> frags` on target to eyeball, `boardmap <board>` to bank-switch
   verify against the real card.

## Build integration

All three entrypoints regenerate `build/board_frags.h` unconditionally (a stale
generated header is the pipeline's one drift risk): `build_loadhigh.sh` (top),
`host_test.sh` (top), `Makefile` (`build/board_frags.h` rule; `board.obj` depends
on it). The header is gitignored and included ONLY by board.c. Requires `nasm` +
`python3` — both already build prerequisites.

## Validation record (2026-07-02)

Parity 204/204 (all families × window × page grid, fragment vs legacy, before
deletion) → goldens 35/35; host suite 28/28 suites; default build byte-identical
(21400 B / sha `a69c3c98d5f5b2b0`); live 86Box: ems5150 bank-switch PASS + full
XMS e2e (HIGH @D800, 1920/2947 KB profiles, Move + Lock-migrate) PASS, lotech
PASS, aboveboard (iab) PASS, and the tier-0 **8088 EMS-provider smoke PASS**
(glabios + ems5150, `EMS=1` build, restored `86box_ems_card.cfg` harness:
EMSPROBE `[POST80]` stream shows 128 pages / EMS 4.0 / frame D000 / statuses 00
and the decisive `EB AA EC 55` bank-switch read-back through fragment-emitted
primitives). AST FAIL-as-documented (86Box emulates only the XT variant —
pre-existing #90 state; the AST bytes are anchored by the REMM.SYS golden).
