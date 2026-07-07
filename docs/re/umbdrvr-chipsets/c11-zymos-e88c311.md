# /C=11  ELT/Zymos e88C311 (386DX), e88C411 (486)

_RE of UMB_DRVR.SYS 5.22, handler 0x226e–0x2506. Last updated 2026-07-03._

- **CPU**: 386DX (e88C311) / 486 (e88C411).
- **Handler**: 0x226e–0x2506.
- **I/O port(s)**: **0x22 (index) / 0x23 (data)** — same physical ports as C&T, but a
  completely different register map. CONFIRMED: uses shared `write_ct_reg`@0x116d
  (out 0x22=idx, out 0x23=val) and `read_ct_reg`@0x117e (out 0x22=idx, in 0x23);
  the handler also carries its own identical write stub @0x24b0 (out 0x22 / out 0x23,
  used by the far-callable unload routine).
- **Detection/signature**: read reg **0x46**, `and al,0x0f`, then a valid-value gate
  @0x229b–0x22ad — low nibble must be one of {0, 4, 6..0xD, ≥0xE}; values 1,2,3,5 →
  `jmp 0x10e5` (chip-not-usable abort). Reg 0x46 low nibble encodes the current
  per-64K remap state, so this is a config-sanity/plausibility check rather than a
  true ID register. CONFIRMED (INFERRED that it doubles as detection).
- **Config lock**: reg **0x10** guards writes to the shadow register file.
  `mov ax,0x1000; call 0x116d` writes reg 0x10=**0x00 = unlock** (@0x2351, 0x23dd, 0x242f);
  `mov ax,0x1001` writes reg 0x10=**0x01 = lock** (@0x239d, 0x240b, 0x245d). Every write
  burst is bracketed cli / unlock / … / lock / sti. CONFIRMED.
- **Shadow-enable + write-protect**: registers **0x42, 0x43, 0x44, 0x45** — four bytes =
  32 bits = **16 × 16K segments** covering C0000–FFFFF, **2 bits per 16K segment**
  (one map/enable bit + one write-protect bit, interleaved bit0/bit1). Read back at
  init @0x226e–0x228b into [0x2264/66/68/6a]; the handler validates/re-packs them with
  the `test al,2 / test al,1 / test dl,8` + `shr bx / rcr ax` two-bit-at-a-time loops
  (@0x22c8 and @0x2307/0x23c1). To arm shadow the driver first blasts all-on
  (`0x42ff,0x43ff,0x44ff,0x45ff` @0x2357–0x2367) then writes the computed masks
  [0x2265/67/69/6b] @0x23e3–0x2400. Granularity: **16K map, 16K protect** (matches DOC:
  "map and protect in 16k segments for the entire area C0000-FFFFF; all shadowed roms
  are write-protected"). CONFIRMED.
- **ROM-enable**: no dedicated ROM-enable register; shadowing = the map bit of the 2-bit
  pair. All shadowed ROMs are force-write-protected (the paired WP bit), per DOC.
- **DRAM / memory-config / relocation**: reg **0x46** (low nibble) = per-64K-block remap
  control. These sets always remap A0000–BFFFF to top-of-RAM (A0000–BFFFF therefore
  **unusable** as UMB, per DOC) and can remap each C/D/E/F 64K block to top-of-RAM when
  no shadowing is done in that block. Enabling shadow inside a remapped 64K block tears
  down that block's remap and shrinks extended memory — handler compares the pre/post
  reg-46 nibble ([0x226c] vs [0x226d], @0x233c–0x2347 and @0x2467) and if changed
  accounts the lost 64K via `sub bx,0x40` per cleared block into [0x0112] (ext-mem
  reduction). A0000–BFFFF is never offered (bh starts at 0xC000 in the arm-scan @0x2418).
  CONFIRMED.
- **EMS handling**: none — no EMS-frame port. "Remap" here is the A0000–FFFFF→top-of-RAM
  backfill, disabled per-64K as shadow is enabled.
- **Notes / quirks**:
  - Not a static lookup table — the large handler size comes from the 2-bit-per-segment
    interleave transforms between the chip's reg 0x42–0x45 bit layout and the driver's
    linear segment bitmaps at [0x17e]/[0x17f]/[0x180]. The only "index table" is the
    hard-coded register sequence 0x42,0x43,0x44,0x45,0x46.
  - Unload/restore routine pointer parked in [0x0172] (=0x2489). Far routine @0x248b
    (retf @0x24af) rewrites reg 0x10=0x00, 0x42=0, 0x43=0, 0x44=0, **0x45=0x55**, 0x46=0
    via the local 0x24b0 stub — the driver's teardown-to-safe-state path. CONFIRMED.
  - The 0xEC/0xED and 0xFB/0xF9 I/O stubs physically sitting at 0x24c9/0x24db/0x24ea/
    0x24f8 (inside this handler's tail) are **not used by /C=11** — they are the shared
    VLSI-SCAMP helpers called by /C=12 and /C=13.
- **vs our ck286 model**: same 0x22/0x23 index/data transport as our SCAT model, but the
  register map is unrelated — no ROM(0x48)/WP(0x49)/shadow(0x4B/0x4C) split. Instead a
  lock register (0x10) plus four packed 2-bit-per-segment shadow/WP registers (0x42–0x45)
  and a per-64K remap nibble (0x46). Would need a new descriptor, not a SCAT variant.
- **Confidence**: CONFIRMED for all ports and register indices/values (offset-cited);
  INFERRED only for the semantic split of the interleaved bit pair (map vs WP) and for
  reg-0x46 doubling as the detection gate.
