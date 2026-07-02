# <Board / chipset name> — Hardware Register Interface (RE'd from `<DRIVER.SYS>`)

_Last updated: YYYY-MM-DD HH:MM TZ · Status: <DRAFT | GATES-CLOSED | VALIDATED>_

> **Capture rule.** Every register fact is tagged **[CONFIRMED]** (a cited disasm
> offset, published source, or emulator source line) or **[INFERRED]** (a reasoned
> guess, gated to host-golden until proven). Never write an untagged register value.
> The vendor binary itself stays **out of git** (gitignored under `artifacts/<board>/`);
> this findings file + the r2 scripts + text dumps are what we commit.

## 0. One-paragraph summary

<What the board/chipset is, bus width → tier, which `EMIT_*` family it maps to, and
the single most important correction or gotcha the RE surfaced.>

## 1. Provenance & legality

- **Source:** <URL / archive> (e.g. archive.org, Ardent Tool, lo-tech.co.uk, theretroweb)
- **Legal basis:** interoperability RE (EU Software Directive 2009/24/EC Art. 5–6), as with the qemm386 corpus.
- **Acquired:** YYYY-MM-DD.
- **License note (if any):** <e.g. Lo-tech LTEMM is BSD-3-Clause published source — legitimately trackable.>

## 2. Binary fingerprint

| Field | Value |
|---|---|
| File | `<DRIVER.SYS>` |
| Size | `<bytes>` |
| SHA-256 | `<hash>` |
| DOS device name | `EMMXXXX0` (or `XMSXXXX0`) |
| Version banner(s) | `<strings>` |
| r2 invocation | `r2 -a x86 -b 16 -i names.r2 <driver>` (MZ stripped ⇒ `vaddr = file_off − 0x200`) |

## 3. I/O port map  **[CONFIRMED/INFERRED per row]**

| Port | Meaning | Tag |
|---|---|---|
| `base+0` | … | [ ] |
| … | … | [ ] |

- **Base I/O options:** `<list>`
- **Page-frame options:** `<list>` (and whether the frame is FIXED or runtime-programmed)

## 4. Register encoding

- **Window numbering:** <how a logical window maps to the register write> — offset cited.
- **Page encoding:** <width in bits, enable bit, attribute byte, any high-byte control mask> — offset.
- **Unmap / disable value:** <value written to disable a window> — offset.
- **Commit model:** `COMMIT_NONE | COMMIT_ENABLE_ONCE | COMMIT_PER_MAP` — offset.
- **Readback:** <does the register read back? what value?> — gates the round-trip probe.

## 5. The map / unmap primitive (verbatim from the binary)

```asm
; map one page  @0x<offset>
<the exact OUT sequence the driver emits>
```
```asm
; unmap / disable  @0x<offset>
<sequence>
```

## 6. Probe protocol (mirror the driver's own detect)

<The driver's board-detect routine @0x<offset>: what it enables, what it round-trips,
what readback confirms presence. This becomes `bd_probe_X` (or reuses the generic
round-trip / Kingston probe). Non-destructive at INIT.>

## 7. Emitter-family mapping

- Fits **`EMIT_<FAMILY>`** — <why>. OR: **needs a new family** — <the register shape no
  existing family expresses, and the frag-template + VID_* slots it requires>.

## 8. Validation

- **Tier:** host-model / 86Box (`box_<board>.cfg`, `isamem` local=<n> or chipset device) / real-iron.
- **Result:** <boardmap read-back PASS/FAIL; `[POST80]` stream; MEM footprint; date>.

## 9. RE gates — CLOSED vs open follow-ups

**Closed** (resolved from the disassembly, now in `board.c`/`board_detect.c`):
- <gate> — `@0x<offset>`

**Open follow-ups** (not blockers; recorded distinctly):
- <item> — needs <hardware / tech-ref / more disasm>.

## 10. Codebase footprint

Files touched (per `docs/ADD_A_BOARD.md`): `board.c` descriptor, `board.h` extern,
`board_detect.c` table [+probe], goldens (`test_frag_parity.c`, `test_ems_board.c`,
`test_board_detect.c`), `boardmap.c` argv [, and for a new family: `frag/<f>.asm`,
`tools/mkfrag.py`, `board.c` VID_*/dispatch]. Default build stays byte-identical.
