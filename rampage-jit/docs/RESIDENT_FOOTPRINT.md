# Resident footprint matrix — conventional bytes by build × tier × placement

_Last updated: 2026-07-02 13:52 CEST · baselines: default 21400 B / sha
a69c3c98d5f5b2b0; CACHE 50880 (five engines — see the board axis below); EMS
34148 (with the /EMS32 + /EMSHIGH options). Measured cells via FreeDOS/MS-DOS
`MEM /C` on 86Box; static cells from `ENG_END` prints + stub `_TEXT` sizes._

> **Board axis of tier-tailoring (2026-07-02, after review):** the CACHE build's
> boardless row originally measured 15,840 B because the engine-side board seam
> (~4 KB of spill/dispatch/pool/seed code woven into xms_emb) rode the tier
> engine regardless of board presence — a violation of the project's JIT
> principle (never keep modules this machine doesn't need). Fixed: the CACHE
> build now carries FIVE engine images (t0, t1, t1x, t2, t2x — plain tiers are
> byte-identical to the default build's), the stub runs the blob's I/O-only
> board DETECT in-image *before* engine selection, and composes plain vs
> board-flavored accordingly. File size +17 K (INIT-reclaimed); boardless
> resident **15,840 → 11,776 B measured**, ~240 B above the default build (the
> stub's own board-decision machinery — the honest minimum).

## How to read this

Conventional resident = the stub's `_TEXT` (survives in ALL modes) + the tier
engine's `ENG_END` extent (LOW only) + a kept blob's resident extent (LOW only).
With load-high AUTO (#73), a machine offering claimable UMA — which any supported
bank-switched board provides via the pin — keeps **only the stub** low.
`MEM` figures exceed the label math by paragraph rounding + the 16-byte device
block header; predictions below match measurements exactly under that accounting.

Stub `_TEXT` per build: **default 158 B (0x9E) · CACHE 386 B (0x182) · EMS 410 B (0x19A)**.
Engine `ENG_END`: t0 4,154 (0x103A) all builds; t1/t2 default+EMS 11,356/11,482
(0x2C5C/0x2CDA); t1/t2 CACHE 15,424/15,550 (0x3C40/0x3CBE — the board/EMB plumbing).
Blob extents: CACHE FULL 4,882 (0x1312·kept whole); EMS lean-3.2 8,964 (0x2304),
full-4.0 10,731 (0x29EB).

## The matrix (conventional resident bytes)

| Build | Tier / rig | LOW (no claimable UMA) | HIGH (board-UMA / real UMA) |
|---|---|---|---|
| default | 8088 (t0) | 4,312 *(static)* | 158 *(static)* |
| default | 286 (t1) | 11,514 → **MEM 11,536 ✓** | 158 |
| default | 386+ (t2) | 11,640 *(static)* | 158 |
| CACHE | 8088 (t0)¹ | 4,540 *(static)* | 386 |
| CACHE | 286, no board | ~~15,840~~ → **MEM 11,776 ✓** *(board axis: plain t1 composed)* | — (nothing to claim) |
| CACHE | 286, board | 20,692 *(hypothetical: pin failed, x-blob kept low)* | 386 → **MEM 416 ✓** *(re-verified post-axis)* |
| CACHE | 386+, no board | 11,902 *(static: plain t2)* | — |
| CACHE | 386+, board | 20,818 *(same hypothetical)* | 386 |
| EMS | 8088, no board | ~4,590 *(static; blob reclaimed)* | ~436 |
| EMS | 8088, board (4.0, default) | **MEM 15,440 ✓** | see /EMSHIGH |
| EMS | 8088, board, **/EMS32** | **MEM 13,648 ✓** *(lean forced; 4.0 fns refused with 84h)* | — |
| EMS | 8088, board, **/EMSHIGH** | — | **MEM 464 ✓** *(whole driver in pinned window 3)* |
| EMS | 286/386 (t1/t2) | ~11,790 / ~11,915 *(static; EMS blob is t0-only)* | ~436 |

> **The EMS options (2026-07-02, both measured on glabios + ems5150):**
> `/EMS32` caps the API level — the 4.0 CODE40 tail is reclaimed at INIT and the
> dispatcher refuses 4.0 functions (probe shows `E3 32`, `EE 84`); pool unchanged.
> `/EMSHIGH` pins the board's TOP page into frame window 3 as writable UMA and the
> stock HIGH path relocates the whole driver into it: **464 bytes conventional**,
> the XT twin of the 286 flagship. Consequences, by design: the client-mappable
> frame drops to 3 windows (fn 58h reports it; 44h/50h/restore refuse window 3),
> the pinned page leaves the EMS pool (probe shows `E6 7F` = 127), and **strict
> EMS 3.2 clients that assume the 4-page frame WILL break — opt-in only, never
> automatic**. The two options compose (`/EMSHIGH /EMS32`).

¹ caching is tier-1/2; the CACHE build on an 8088 is the plain engine + bigger stub.
² an 8088 EMS rig goes HIGH only with genuinely free UMA (the board-UMA pin is
  CACHE-blob machinery, tier 1/2); no emulated rig provides it — static cells.

**Measured cells** (86Box, 2026-07-02): FreeDOS `MEM /C` on ami286
(`box_ems5150*.cfg` rigs) for default-LOW / CACHE-LOW / CACHE-HIGH; MS-DOS 6.22
`MEM /C` on glabios+ems5150 for EMS-4.0 (from the tier-0 smoke run's screen dump —
the 15,312 figure also *identifies* the mode: the stub keeps the full-4.0 extent
when a board answers). All four match prediction to the byte under para+header
accounting. `xmshigh` verdicts corroborate placement (engine `0290:009E`/`0290:0182`
low; `D800:0000` high).

## The complete 8088 permutation sweep (ALL cells measured, 2026-07-02)

Every tier-0 permutation, MS-DOS `MEM /C` on 86Box glabios (± ems5150):

| Build | Board | Options | Conventional resident | Notes |
|---|---|---|---|---|
| default | any | — | **4,336** | board irrelevant: no board machinery exists |
| CACHE | any | — | **4,576** | t0 composes the PLAIN engine (board axis is tier-1/2); probe confirms no EMM |
| EMS | absent | — | **4,624** | blob reclaimed whole |
| EMS | absent | /EMSHIGH | **4,624** | option falls back cleanly on a boardless rig (safety cell) |
| EMS | present | — (auto 4.0) | **15,440** | `E3 40`, 128-page pool, full probe |
| EMS | present | /EMS32 | **13,648** | `E3 32`, `EE 84` (4.0 refused), CODE40 reclaimed |
| EMS | present | /EMSHIGH | **464** | driver in pinned window 3; `E6 7F` pool, 3-window frame |
| EMS | present | /EMSHIGH /EMS32 | **464** | composition verified: `E3 32` + `EE 84` + `E6 7F` + bank-switch green; the lean blob leaves more spare inside the pinned window |

Every number matches the static prediction under para+device-header accounting.
The spread tells the composition story end-to-end: the same binary is a 4.3 KB
plain XMS shim on a bare XT, a 15 KB full EMS 4.0 manager when a board earns it,
and a **464-byte** sliver when told the board may also house it.

## The headline row

**CACHE build, 286-class machine with a bank-switched EMS board (the flagship
config): 416 bytes of conventional memory** — measured — for a full XMS manager
serving ~2 MB of board-backed XMS, with the engine + blob resident in the board's
own RAM (windows 2+3) and 569 K conventional free on a 640 K machine. FreeDOS MEM
counts the machine at 2,944 K total (the board pool reported as XMS).

## Board-RAM budget in the HIGH rows (t1 CACHE)

The 32 KB pinned claim (frame windows 2+3) carries: engine 964 paras + CACHE blob
306 paras = 1,270 of 2,048 → **778 paras (12,448 B) left as DOS-UMB pool** (offered
via XMS fn 10h/11h; `MEM` shows Upper Memory 0 unless `DOS=UMB` links it — FreeDOS
FDCONFIG needs `DOS=UMB` + `DOSDATA=UMB` to consume them). The two pinned pages
come out of the XMS pool: 128 → 126 pages (2,016 K).

## Reproducing the sweep

- Static: `./build_loadhigh.sh` (and `CACHE=1`/`EMS=1`) print `ENG_END*`; stub
  `_TEXT` from `wlink op map` on `xmmx86.obj`.
- Measured: FDAUTO = `XMSHIGH > RESULT.TXT` + `\FREEDOS\BIN\MEM /C >> RESULT.TXT`,
  boot the target rig (CMOS nvr ext-field must match the cfg's mem_size), read
  RESULT.TXT back via mtools. Full rig recipes: COMPACTION_HANDOFF §6.2/§6.2a.
