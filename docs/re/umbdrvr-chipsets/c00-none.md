# /C=00  None (no chipset — BIOS/CMOS-controlled)
_Last updated: 2026-07-03 08:55 (local)_

- **CPU**: 286 / 386SX / 386DX / 486 (chipset-agnostic; DOC line 557)
- **Handler**: 0x10EB–0x118C (the tail 0x116D/0x117E are the shared C&T 0x22/0x23 read/write helpers, physically located here but used by other handlers, not by /C=00)
- **I/O port(s)**: **NONE.** Confirmed: the entire 0x10EB–0x118C range issues no `out`, no `in`, no `int`. This mode performs zero chipset programming — matches DOC point (2) "No verification or manipulation of any chip set is done."
- **Detection/signature**: none. No chip is probed or identified.
- **Shadow-enable**: not done by the driver. The user must have already mapped read/write RAM into A0000–FFFFF via CMOS setup, a vendor utility, or an AT-bus memory card (DOC points 1 & 3: "Rom shadowing is totally controlled by your system BIOS and CMOS setup"). The driver only *uses* whatever RAM the BIOS already exposed.
- **ROM-enable**: n/a — BIOS-controlled.
- **Write-protect / RW**: n/a — no protection register touched. Whatever the BIOS left is used as-is.
- **DRAM / memory-config**: none. DOC point (5) "Warm boots are *NOT* forced to be cold boots" — because no chipset state is changed, no re-init is needed.
- **EMS handling**: none.
- **Notes / quirks**:
  - Region selection is driven purely by the `/M=` parameter: segments the user marks with the `'+'` (plus) character are candidates for UMB use. In the handler the `/M=` string parse recognizes `'++'` (0x2B2B at [0xF1F], offset 0x1117) and sets a flag bit `or byte [0x180],0x30` (0x111F); `'##'` (0x2323, offset 0x110F) is the alternate marker.
  - After parsing, the driver walks the requested 16K segments (`bx=0xA000`, `cx=0x16`=22 segments of 16K → A0000–F7FFF; loop 0x1138–0x1146) and for each requested segment calls the RAM read/write + DMA test routine (`call 0x1036`, offset 0x113E). Only segments that pass become UMBs. This is DOC point (4): "No checking is performed other than the memory read-write and DMA tests."
  - **Provisioning summary**: pure RAM probe. The chipset's shadow RAM must already be enabled and R/W by the BIOS/CMOS *before* this driver loads; /C=00 never enables shadow, never sets write-protect, never relocates DRAM. It is the "trust the BIOS, just verify the RAM is there" fallback. DOC point (6): "It is *YOUR RESPONSIBILITY* to properly determine and specify which areas can be used."
- **vs our ck286 model**: n/a — no index/data programming; this is the degenerate no-chipset case (analogous to booting with BIOS shadow already on and simply claiming the pages as UMBs).
- **Confidence**: CONFIRMED (offset-cited; zero-I/O verified by exhaustive scan of the handler range).
