# BocaRAM/AT — Hardware Register Interface (modeled from 86Box `isamem.c`)

_Last updated: 2026-07-07 21:49 CEST · Status: host-golden (map path byte-identical to the 86Box-validated `brxt`); 286 e2e pending a 16-bit AT harness_

## 0. One-paragraph summary

16-bit ISA/AT EMS card — the **AT sibling of BocaRAM/XT**. `isamem.c` routes `ISAMEM_BRAT_CARD`
through the **same init/map case as the Intel AboveBoard** (`@isamem:591`), so its page-mapping model
is identical high-offset to BocaRAM/XT; the **only** difference is the bus width (16-bit vs 8-bit).
This is exactly the Above Board Plus / Plus8 relationship — two descriptors that share one map golden
and differ solely in `bus_width`. Closes the "16-bit/width variants" item left open in
[boca-ramxt.md §6](boca-ramxt.md).

## 1. Provenance & legality

- **Model source:** 86Box `isamem.c` (`ISAMEM_BRAT_CARD`, compiled under `USE_ISAMEM_BRAT`, itself
  `cmake_dependent_option(ISAMEM_BRAT … ON "DEV_BRANCH" OFF)` — a dev-branch board). Register-accurate
  emulator model.
- **Legal basis:** interoperability against an open-source emulator model.

## 2. Shared-case finding  **[CONFIRMED — isamem.c @591]**

`isamem_init` handles BocaRAM/AT and the Intel AboveBoard in one fall-through case:
```c
case ISAMEM_ABOVEBOARD_CARD: /* Intel AboveBoard */
case ISAMEM_BRAT_CARD:       /* BocaRAM/AT */
    dev->base_addr[0]  = device_get_config_hex16("base");
    dev->frame_addr[0] = device_get_config_hex20("frame");
    dev->flags        |= FLAG_EMS;
    if (width) dev->flags |= FLAG_WIDE;        /* 16-bit memory transfers */
    ...
```
The EMS page-register I/O is wired by the same non-Lotech branch as every high-offset card
(`base | (W<<14)`, `@isamem:842`), so the decode, page encoding, enable bit, unmap value and
read-back are **identical to BocaRAM/XT**. `FLAG_WIDE` only widens the *memory* transfers; it is not
an input to the page-map `OUT`.

## 3. Register model  **[CONFIRMED — isamem.c `ems_out`]**

| Field | Value |
|---|---|
| decode | high-offset: window W reg at `base \| (W<<14)`, even sub-port |
| page reg | `val & 0x7F` = page, `val & 0x80` = enable |
| max_page | 127 (7-bit page field) |
| unmap | write bit7 clear (0x00) |
| base | default **0x268**, options {208,218,258,268} |
| frame | config-selectable **D000** (default) / E000 |
| bus | 16-bit AT (`width` default 8, selectable 16) → `BUS16_FALLBACK` |

Because the map primitive is width-independent, `board_boca_ramat` **reuses `board_boca_ramxt`'s map
golden verbatim** (`g_bocaxt_map` / `g_bocaxt_unmap` in `test_frag_parity.c`) — the same modeling
already proven for Above Board Plus (16-bit) reusing Plus8's (8-bit) golden.

## 4. Emitter-family mapping

**`EMIT_HIGH_OFFSET`** (`board_boca_ramat`, base 0x268, frame D000, `bus_width 16`,
`slot_compat BUS16_FALLBACK`). **Detection:** electrically indistinguishable from BocaRAM/XT by port
probe (same ports, same frame, same read-back), so it sits *after* the XT in `board_detect.c`'s
table — auto-detect resolves to the 8-bit XT (as Plus8 precedes Plus), and BocaRAM/AT is reached
explicitly (`boardmap bocaat`) for a 286 that wants the 16-bit variant.

## 5. Validation

- **Host-golden (done):** `test_frag_parity` (map/unmap goldens), `test_ems_board` (install / emit /
  fast-path), `test_board_detect` (probe hits; auto-detect still yields the XT). Whole suite 0 FAIL.
- **Map-path e2e (covered transitively):** the emitted page-map bytes are byte-identical to
  BocaRAM/XT, which is validated end-to-end on 86Box `brxt` ([boca-ramxt.md §5](boca-ramxt.md)) — so
  the map/read-back round-trip is already proven on silicon-model.
- **AT-specific delta (pending):** the 16-bit *memory-transfer* path needs a 286 machine (86Box forces
  8-bit on non-286 — `@isamem` "forcing 8-bit mode"). `box_bocaat.cfg` is the profile (isamem `brat`,
  286, width 16); an e2e run needs the 286 EMS harness (CMOS-primed per the isolation notes) and is
  left as a follow-up. Not overclaimed.

## 6. RE gates — CLOSED vs open

**Closed:** shared-case finding (BRAT ≡ AboveBoard map model), decode/base/frame/page encoding,
host-golden parity, and — via the byte-identical brxt — the map/read-back e2e. **Open:** a native
16-bit 286 e2e run exercising `FLAG_WIDE` memory transfers.

## 7. Codebase footprint

`board.c` (`board_boca_ramat`), `board.h` (extern), `board_detect.c` (table entry after the XT),
`test_frag_parity.c` (bocaat goldens, reusing the XT bytes), `test_ems_board.c` (install/emit/
fast-path), `test_board_detect.c` (probe + auto-detect-yields-XT), `boardmap.c` (`bocaat`),
`box_bocaat.cfg`. Default build byte-identical (21400 B / 1db1a8fad48b3c9f).
