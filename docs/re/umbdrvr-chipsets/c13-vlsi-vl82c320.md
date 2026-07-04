# /C=13  VLSI TOPCAT — VL82C320/320A (286/386SX/486), VL82C330 (386DX); Intel 82343/82343A/82346

_RE of UMB_DRVR.SYS 5.22, handler 0x277c–0x2adc. Last updated 2026-07-03._

- **CPU**: 286 / 386SX (VL82C320, 82343/82346); 386DX (VL82C330); 320A/82343A also 486.
- **Handler**: 0x277c–0x2adc.
- **I/O port(s)**: **0xEC (index) / 0xED (data)** for the shadow register file (shared
  helpers: read @0x24db `out 0xec; in 0xed`, write @0x24ca `out 0xec; out 0xed`), PLUS an
  **EMS/remap engine on 0xE8 / 0xEA** (@0x2a54–0x2a76: `out 0xe8` = page index, `out 0xea`
  = data, walked 12× to reprogram the A/B/high remap window). Global WP toggle @0x24ea
  (`out 0xfb`) / @0x24f8 (`out 0xf9`), gated by reg 0x14 bit7. CONFIRMED.
- **Detection/signature**: read reg **0x00** into [0x276d], `and al,0xec`, require
  `== 0xE0` (@0x277c–0x2788); else `jmp 0x10e5`. CONFIRMED. (Note: distinct from /C=12's
  reg0 & 0xF8 == 0xD0 — this is how the driver tells TOPCAT from SCAMP on the same port.)
- **Revision gate ('A'-part feature enable)**: reg 0x00 value [0x276d] tested @0x281b
  (`cmp 0xf0; jnc`) and @0x2a19 — value ≥ 0xF0 **or bit1 set** ⇒ VL82C320/82343 **'A'
  revision**, which alone may use the **video area A0000–BFFFF and the 'boot page'
  F0000–F7FFF** (non-A parts are restricted to avoid the DMA limitation). Matches DOC.
  CONFIRMED.
- **A0000–BFFFF remap regs 0x0D, 0x0E**: read @0x2795–0x27ab into [0x2770]/[0x2772];
  both must read **0x00** at init or the handler aborts (`jnz 0x2809`). These are the
  low/high A/B relocation registers, later reprogrammed by the 0xE8/0xEA engine. CONFIRMED.
- **Shadow-enable registers 0x0F, 0x10, 0x11, 0x12**: read @0x27ad–0x27ca into
  [0x2774/76/78/7a]; combined with the A/B and boot-page bits into a **24-segment
  (cx=0x18) × 16K bitmap** spread across dx:si:di:ax:bx (map loop @0x2851, rebuild
  @0x2931). Granularity: **16K map for the whole A0000–FFFFF, 16K protect for
  C0000–FFFFF** (per DOC). Written back with cli/unlock brackets @0x28b8–0x28fd (arm) and
  @0x2969–0x299e (final). CONFIRMED.
- **Global control register 0x03**: read into [0x276e]/[0x2ac0] @0x278a, carried as the
  master enable/protect byte ([0x276f] computed @0x2882–0x28ab from the top bits +
  boot-page/video eligibility) and written first in every burst. CONFIRMED.
- **Config/WP-mode register 0x14**: read into [0x24bf] @0x27cd; **bit7** set ⇒ SMC-patch
  `mov word [0x2a88],0x9090` (@0x27d9) to NOP the unload `out 0xfb`, selecting the WP
  mechanism — identical idiom to /C=12. CONFIRMED.
- **ROM-enable / Write-protect**: no separate ROM-enable index; shadowed = map bit. All
  shadowed ROM 16K segments in C0000–FFFFF are protected (DOC). Global WP arm/release via
  0xFB/0xF9 (gated by reg 0x14 bit7) around each write burst. CONFIRMED (ports),
  INFERRED (0xFB=arm vs 0xF9=release polarity).
- **DRAM / memory-config / relocation**: can remap **A0000–FFFFF** to top-of-extended only
  when installed RAM is **exactly 1 MB or 2 MB**; enabling shadow removes the remap and
  shrinks extended memory. When the remap must be torn down for a shadowed region the
  handler reprograms reg **0x0B** (`mov ah,0x0b`, hi=bh|0x80, lo=bl @0x2a3d–0x2a46) and
  then runs the **0xE8/0xEA** page-remap loop (@0x2a4d–0x2a7a, 12 iterations) to relocate
  the freed 64K pages to the top of RAM, booking [0x0112]=0xfe80 (−384K) @0x2a13.
  CONFIRMED.
- **EMS handling**: this is the one handler in your set with an explicit page-mapping
  engine — reg **0x0B** + ports **0xE8 (index) / 0xEA (data)** program the remap/EMS
  window when relocation is active. CONFIRMED (semantics INFERRED as the A/B + high-memory
  relocation window rather than a classic EMS 64K frame).
- **Notes / quirks**:
  - Boot-page (F0000–F7FFF) and video (A0000–BFFFF) usage is hard-gated on the 'A'-revision
    check above; non-A parts silently skip them.
  - Unload/restore pointer in [0x0172]=0x2a86. Far stub @0x2a88: `out 0xfb` (unless
    NOP-patched), then restore regs 0x0B,0x0C,0x0D,0x0E,0x0F,0x10,0x11,0x12,0x03 from
    saved copies via the 0x2ac5 (out 0xec/0xed) stub; retf. CONFIRMED.
- **vs our ck286 model**: fully divergent from SCAT — 0xEC/0xED transport, reg0 signature
  (& 0xEC == 0xE0), 24×16K packed shadow bitmap (regs 0x0F–0x12 + control 0x03),
  WP-mode select (reg 0x14 bit7), global WP toggles (0xFB/0xF9), and a reg-0x0B + 0xE8/0xEA
  relocation engine. Shares the SCAMP (/C=12) port and helper family but a different
  signature, register set and remap path — model as a TOPCAT descriptor sibling to SCAMP.
- **Confidence**: CONFIRMED for all ports, both signatures, the revision gate, and every
  register index (offset-cited); INFERRED for the exact 0xFB/0xF9 polarity and the precise
  meaning of the reg-0x0B/0xE8-0xEA window (relocation vs EMS).
