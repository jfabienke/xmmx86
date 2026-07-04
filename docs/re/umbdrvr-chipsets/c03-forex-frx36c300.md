# /C=03  Forex FRX36C300
_Last updated: 2026-07-03 08:55 (local)_

- **CPU**: 386DX (DOC line 645)
- **Handler**: 0x14DB–0x1616 (with a post-init "finalize" fragment at 0x15F2–0x1600 and its local write helper at 0x1601)
- **I/O port(s)**: **0x22 (index) / 0x23 (data)** — the same C&T-style index/data pattern as NEAT/SCAT.
  - Uses the shared `write_ct_reg @0x116D` (`mov ax,IDX<<8|VAL; call 0x116D`) and `read_ct_reg @0x117E` (`mov ah,IDX; call 0x117E` → `in al,0x23`).
  - The finalize fragment has its own inline writer `0x1601`: `out 0x22,al` (index) then `out 0x23,ah` (data).
- **Detection/signature** (0x14DB–0x150C, CONFIRMED): read **register 0x09** (`mov ah,0x09; call 0x117E`, 0x14DB) → `[0x14D8]`:
  - bit7 must be **set** (`test al,0x80; jnz`, 0x14E3),
  - bit6 must be **set** (`test al,0x40; jz →fail`, 0x14EA),
  - bit5 must be **clear** (`test al,0x20; jnz →fail`, 0x14EE).
  Then read **register 0x0B** (`mov ah,0x0B; call 0x117E`, 0x14F2) → `[0x14D9]`, and cross-check reg0B low-7 bits against reg09 bit4 (0x14FA–0x150C) for a consistent power-on state. Any mismatch → `jmp 0x10E5` (abort). Reg 0x09 bits {7=1,6=1,5=0} are the FRX36C300 signature.
- **Shadow-enable**: **register 0x0B**. Granularity is mixed (DOC line 647): **32K segments C0000–EFFFF** (six 32K segments) plus **one 64K segment F0000–FFFFF** for the system BIOS.
  - Enable mask built 0x151E–0x153E from the requested-region bitmap `[0x17F]/[0x180]` (note: `[0x17E]` for A0000–BFFFF is **not** used — that RAM is unusable, see DRAM below). Inner loop consumes 2×16K=32K per bit for 6 iterations (`test al,0x3` / `shr ax,2`, dh rotated) → reg0B bits0-5 = C0000, C8000, D0000, D8000, E0000, E8000. A final `test al,0xF` maps the remaining request to dh bit6 = F0000-FFFFF (64K).
  - Final value `[0x14DA] = (reg0B_orig & 0x80) | per-segment-mask` (0x153E–0x1545) — reg0B bit7 is a preserved global bit; bits0-6 are the segment enables.
- **ROM-enable / copy sequence** (0x154E–0x158C, CONFIRMED writes):
  1. `reg09 = 0x30 | orig09` (`ax=0x0930; or al,[0x14D8]; call 0x116D`, 0x154F) — set bits 4,5 (shadow-write/decode-open for copy).
  2. `reg0B = 0x7F | orig0B` (`ax=0x0B7F`, 0x1559) — enable **all** shadow segments C0000–FFFFF so ROMs can be copied in.
  3. `call 0xDEF`, then `reg09 = orig09 & 0xCF` (clear bits 4,5, 0x1566) and `reg0B = orig0B` restore (0x1570).
  4. `call 0xFD2` (main install/ROM copy).
  5. `reg09 = 0x30 | orig09` again (0x157D) and `reg0B = [0x14DA]` — write the **final** per-segment enable mask (0x1587).
- **Write-protect / RW**: **global**, not per-segment (DOC line 650: "Protection is set globally, meaning that all used ram (shadow or UMBs) is marked read/write"). No per-segment WP register is programmed; the R/W state is a side effect of the reg09 bits 4/5 toggling above. This is why the driver never builds a WP bitmap the way /C=02 does.
- **DRAM / memory-config** (CONFIRMED, the backing/relocation step):
  - **A0000–BFFFF is permanently remapped to the top of memory** by the chipset and cannot be used by the driver (DOC line 648) — hence `[0x17E]` is ignored in the enable-mask build.
  - **D0000–EFFFF is remapped to top-of-memory if nothing is shadowed there**; enabling shadow in that region removes the remap and reduces extended memory by 128K (DOC line 652). The driver accounts for this at 0x15C1–0x15E7: `int 15h AH=88h` (get ext-mem KB) → `cmp ax,0x2D00`; depending on whether reg0B bits2-5 (`test byte [0x14D9],0x3C` / `[0x14DA],0x3C`, the D0000-EFFFF 32K segments) were shadowed, it stores a ±128K adjustment (`bx=0x80` or `0xFF80`) into the reported ext-mem field `[0x112]`.
  - Failure of the final RAM verify loop (0x158F–0x15A8, `bx=0xC000`, `cx=0x0E`=14×16K = C0000–EFFFF) restores reg09 and reg0B (0x15AD) and errors (`jmp 0x1094`).
- **EMS handling**: none in this handler.
- **Notes / quirks**:
  - **Post-init "finalize" fragment** (`[0x172]=0x15F2`, run at a later init stage): writes `reg09 = 0xC0` (`ax=0xC009→ index 0x09, data 0xC0`, 0x15F4) and `reg0B = 0x00` (`ax=0x000B`, 0x15FA) via helper 0x1601. reg09=0xC0 restores just the signature bits (7,6); reg0B=0x00 clears the shadow-enable register. INFERRED to be a state-normalization/cleanup step; exact trigger not fully traced.
  - Force-unshadow granularity for a ROM is 32K (must exclude on a 32K boundary), consistent with the 32K enable granularity.
- **vs our ck286 model**: **fits the C&T 0x22/0x23 index/data family** (same ports and helpers as NEAT /C=01 and SCAT /C=05), but with Forex-specific registers: shadow-enable = reg 0x0B (mixed 32K/64K granularity), ROM/shadow-write open = reg 0x09 bits 4,5, signature = reg 0x09 bits {7=1,6=1,5=0}. Unlike SCAT there is **no separate write-protect register** — protection is global (all used RAM forced R/W). DRAM relocation is handled by reading actual ext-mem via INT 15h and adjusting the reported size ±128K, analogous to SCAT's EXTENDED_BOUNDARY/DRAM policy but Forex remaps A0000-BFFFF (always) and D0000-EFFFF (conditionally) to top-of-memory rather than the 640K-1M relocate.
- **Confidence**: CONFIRMED for ports, signature regs/bits, enable register 0x0B (granularity + mask build), ROM-copy reg09 bit4/5 sequence, global-RW behavior, and INT 15h/128K DRAM adjustment — all offset-cited. INFERRED for the precise purpose/trigger of the 0x15F2 finalize writes and the exact meaning of reg09 bits 4/5 (decode vs write-enable).
