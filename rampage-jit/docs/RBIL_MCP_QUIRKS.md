# RBIL MCP server — known quirks

_Living doc. Last updated: 2026-06-25 18:51 CEST. (Q1–Q13 logged; **12 of 13 fixed + regression-verified**; **Q6 fix now shipped** (resilience + `tools.listChanged`) and awaiting downstream re-verification. Q4's fix needs a client reconnect to be reachable — now signalled via `listChanged`. See the two newest update sections below.)_

Notes on the **RBIL MCP server** (Ralf Brown's Interrupt List, served over MCP)
as we lean on it to validate XMMx86's interrupt and DOS-structure usage. RBIL
itself is authoritative; the quirks below are in the **MCP wrapper's
indexing/lookup**, not in RBIL. When the MCP is wrong or silent, fall back to the
canonical RBIL text. We're still rooting these out — append as we find more.

**Ground truth** is the local source list at
`/Users/johnfabienke/Development/rbil-mcp/data/rbil/INTERRUP.LST` (151,173 lines).
The quirks below are confirmed by `grep`'ing it directly (recipe at the bottom);
line numbers cited are into that file.

Tools in play (all under `mcp__rbil-mcp__…`): `find_interrupts` (keyword search),
`list_interrupt_functions` (functions for an INT; now paginated — `limit`/`offset`),
`lookup_interrupt_info` (detail for an INT/function; `format` = brief|detailed|code|json),
and `find_tables` (new — keyword search over RBIL data-structure tables; see Q4).

## Re-verification — 2026-06-24 23:35 CEST (2nd server build)
Re-ran all 12 against a freshly-rebuilt `./target/release/rbil-mcp` (pid 8321,
HTTP 200 on `:3000`). Between probe rounds the launch scripts were corrected
(`int-mcp` → `rbil-mcp`) and the binary rebuilt, so several quirks are now fixed:

- ✅ **Q1 fixed** — `15h/88h` now returns "SYSTEM - GET EXTENDED MEMORY SIZE
  (286+)" (was Hunter-16) with full notes + correct `returns`; `2Fh/4310h` now
  returns "XMS v2+ - GET DRIVER ADDRESS" (was NEC PC-9800). Impl counts now
  plausible (88h=2, 4310h=4) and the **canonical** variant is surfaced.
- ✅ **Q7 fixed** — all three scripts now run `cargo run --release --bin rbil-mcp`.
- ✅ **Q10 mostly fixed** — `sources` is deduped (`21h/0000h` →
  `["RBIL","advanced-ms-dos-…"]`, not 91× "RBIL"); canonical variant surfaced.
  Residual: still one variant per lookup, no way to enumerate/select the others.
- 🟡 **Q3 improved** — `"GET EXTENDED MEMORY SIZE"` now returns `15h/0088h` first
  (was noise); `"allocate memory"` finds `21h/0048h` but ranks it 3rd behind
  GSX-86/CauseWay noise. `relevance` is still always `1`.
- 🟡 **Q5 partial** — `15h/88h` now carries full notes + `returns`, but `21h/25h`
  STILL returns an empty `returns` (no `DS:DX -> handler`). Enrichment is uneven.
- ⬜ **Still open:** Q2 (`2Fh/43h` → -32004; needs full AX), Q4 (structures → 0
  results), Q6 (resilience — and `logs/mcp-server.pid` is now **stale**: it names a
  dead pid while pid 8321 actually serves), Q8 (list overflow, 69,981 chars),
  Q9 (`code` still a bare `int 21h`). *(Q11/Q12 fixed in the 3rd build — below.)*

**Update 2026-06-25 00:01 CEST (3rd build, commit `f8c3fac`):** the rbil-mcp
session shipped **Q11/Q12**. `query_interrupt` now parses the function (`0x4C`,
bare `21`, `4Ch` all normalize via `parse_*_number`) then does a direct
`get_multi(id)` lookup; a no-function call returns an **interrupt overview**
(`function_count: 666` for INT 21h) instead of the `0000h` junk bucket; an unknown
function (`7777h`) returns `-32004 NotFound`. Their end-to-end table + two
regression tests pass (`test_query_interrupt_accepts_0x_function`,
`test_query_interrupt_no_function_returns_overview`), full suite green, 0 clippy.

**Independently re-verified 2026-06-25 00:04 CEST (server restarted):**
- ✅ **Q12** — `21h+0x4C` → `21h/004Ch` "EXIT" (full notes/params/returns);
  `21h+7777h` → clean `-32004 NotFound`.
- ✅ **Q11** — `21h` (no fn) → interrupt-overview schema (`{function_count,
  functions[], note}`), not the `0000h` record.
- ✅ **Q1** no regression — `15h/88h` still canonical.
- ⚠️ **Q13 still open, sharper repro** — `21h+00h` → `21h/0000h` **"Gravis UltraSound
  MegaEm INSTALLATION CHECK"** (AX=FD12h), 91 impls — a *different* junk entry than
  the earlier "SET MACHINE NAME" (AX=5E01h), so the `0000h` bucket is a
  non-deterministic 91-entry pile.
- 🔎 **Q11 fix inherits Q8** — the new no-function overview is **51,871 chars** for
  INT 21h and overflows the token limit; Q8 pagination must cover the overview path
  too (its schema is `{function_count, functions[], interrupt, note}`).

## Update 2026-06-25 10:09 CEST (rbil-mcp session — full sweep)
The rbil-mcp session cleared every remaining quirk except Q6. Commits land on the
`chore/rbil-mcp-rebrand-and-build-fixes` branch; full suite green, 0 clippy. New
this round, with regression tests:

- ✅ **Q2 fixed (`a3cf443`)** — `query_interrupt` now does **AH↔AX widening** when the
  exact key misses: a 2-digit AH widens to `AX = AH·256` (`2Fh/43h` → `4300h`), and a
  4-digit `AX` with `AL=00` narrows to the AH byte (`21h/3500h` → `0035h`). The 404 on
  `2Fh/43h` is gone; the workaround (retry with the other width) is now automatic.
- ✅ **Q3 fixed (`f1acf9f`)** — the search scorer matched the whole query as **one
  substring**, so verbose/reordered queries scored 0. Rewrote it term-based (name ×3 /
  desc ×1 / notes ×0.5, coverage filter, exact-phrase + all-terms-in-name bonus).
  `"GET EXTENDED MEMORY SIZE"` → `15h/0088h` **first**; the verbose `…AH=88h` query now
  finds it instead of 0 results. *Cosmetic residual:* `relevance` still displays `1`
  (the real score isn't threaded into `QueryResult` yet).
- ✅ **Q4 fixed (`7b9eabf`)** — RBIL's ~4,000 data-structure tables are now searchable
  via a **new `find_tables(query, limit)` tool** (term-based, name-weighted, returns
  fields with offset/size/description). Verified: `"PSP"` → Program Segment Prefix
  (49 fields); `"device driver request header"` → 92 fields (the #02597 we used);
  `"memory control block"` → MCB; `"DPB"` → Disk Parameter Block. *Residual:* the
  function→table linkage is still empty (loader doesn't populate
  `MultiInterruptFunction.tables`), so `get_tables` **on an interrupt** still returns
  `[]` — use `find_tables` directly for now.
- ✅ **Q5 fixed (`fd833e0`)** — `parse_parameter_line` was `=`-only and alphanumeric-only,
  so pointer params (`DS:DX -> handler`) and register pairs were dropped (and `many0`
  then dropped everything after the first miss). Now accepts `:` pairs and `->`/`=`
  separators and extracts bare hex into `value`. `21h/25h` now carries `AL` **and**
  `DS:DX`; `21h/09h` has `DS:DX`. *Residual:* `returns` are still lumped under one
  `"Various"` entry (captured, not split per-register) — minor structural follow-up.
- ✅ **Q8 fixed (`f88fd74`)** — `list_interrupt_functions` is **paginated** (`limit`
  default 50 / max 500, `offset`, `has_more`, `next_offset`); the no-function overview
  (the Q11 path) is likewise capped at 50 with a `truncated` flag, so the 51,871-char
  overflow is gone. Same commit reclassifies client errors (NotFound/validation) to
  **WARN** so the server error log is meaningful again.
- ✅ **Q9 fixed (`85e772a`)** — the asm/C/Pascal `code` generators now always emit the
  **call selector** (`mov ah,NNh` / `mov ax,NNNNh` from the function id) and document
  value-less/segment params, instead of a bare `int NNh`. `2Fh/4300h` is runnable;
  `21h/4Ch` emits `mov ah,4Ch`. (`21h/09h`'s `DS:DX` now appears too — that was Q5.)
- ✅ **Q13 fixed (`fc9f40f` + `ecc2ff9`)** — root cause was `extract_function_from_header`
  **over-reading** the selector past the AX into a trailing subregister condition
  (`AX=5E01h` + `CH00` read `5E01C` → u16 overflow → `0000h`). Clamped to AX width
  (2/4 hex): ~1,303 entries now key correctly and the `0000h` pile dropped **91 → a
  few**, deterministically. The residual (`ecc2ff9`) keeps genuinely-no-selector
  entries (CPU exceptions, vendor hooks) but orders the **real `AH=00h`** first at the
  `0000h` key (selector-first sort + loader header-reconstruction fix). `21h/00h` →
  **TERMINATE PROGRAM**, not the junk megarecord.
- ✅ **Bonus — INT 01/06 dropped-entries (`b38cf72`), a big one found via Q13.**
  `parse_interrupt_line` only skipped `P`/`Pu` flags between the INT number and ` - `;
  RBIL also uses `C` (CPU-generated), `U` (undocumented), `R`, …, so `INT 01 C - SINGLE
  STEP` failed the `-` match and the **whole entry was dropped**. Generalized to any
  short alphabetic marker — **recovered +2,058 entries** (6,690 → 8,748 interrupts).
  INT 01/06 are back, and INT 00 **DIVIDE ERROR** reappears as the primary (a vendor
  entry had been masking it).

**Still open: Q6 only** — server died mid-session with an opaque "Unable to connect".
Needs a crash/panic log to root-cause; the fail-fast bind (`2614b0b`) only covers the
startup port-conflict case, not a mid-run death. If you hit it again, grab
`logs/mcp-server.log` (and any panic backtrace) so it can be reproduced.

**Cosmetic/structural residuals carried forward** (none block usage): Q3 `relevance`
display still `1`; Q4 function→table linkage empty (`find_tables` works directly);
Q5 `returns` lumped under one `"Various"` entry.

## Independent regression — 2026-06-25 10:50 CEST (xmmx86 session)
Rebuilt the complete sweep from HEAD (`7b9eabf`; all 9 fix commits confirmed
ancestors — 49 s incremental compile) and re-ran every testable quirk against the
fresh binary. **All 12 server-side fixes reachable from the MCP client PASS:**

- **Q1** `2Fh/4310h` → XMS GET DRIVER ADDRESS (impl 4, canonical) ✓
- **Q2** `2Fh/43h` → widened to `4300h` (XMS install check); `21h/3500h` → narrowed
  to `0035h` (GET INT VECTOR) — the −32004 is gone ✓
- **Q3** verbose `"system get extended memory size 286 above 1MB AH=88h"` →
  `15h/0088h` **first** (was 0 results) ✓
- **Q5** `21h/25h` → params now carry `AH`, `AL`, **and** `DS:DX -> handler` ✓
- **Q7** scripts → `--bin rbil-mcp` ✓ (static)
- **Q8** `list 2Fh` → paginated (`count 50, has_more, next_offset 50, total 1120`) ✓
- **Q9** `21h/4Ch` `code` → `mov ah, 4Ch` + `int 21h` (runnable) ✓
- **Q10** `sources` deduped; bonus — `parameters.value` now populated (`"4310h"`,
  `"00h"`, `"4300h"`, …; was `null`) ✓
- **Q11** no-fn → clean overview (`{function_count, functions[], note, truncated}`) ✓
- **Q12** `21h/0x4C` → EXIT ✓
- **Q13** `21h/00h` → **TERMINATE PROGRAM** (the `0000h` bucket dropped 91→3 impls,
  real entry ordered first) ✓
- **Bonus** INT `01h` → SINGLE STEP recovered ✓

**Not verifiable from here:** **Q4** — the new `find_tables` tool is not exposed to
my already-connected MCP client (ToolSearch returns only `find_interrupts` /
`list_interrupt_functions` / `lookup_interrupt_info`); picking up a server-added
tool needs a client-side reconnect.

**Q6 (open) recurred hard:** the server was unreachable >12.5 min mid-regression
(graceful "terminate signal" at 21:16, no auto-restart). I rebuilt from HEAD and
relaunched it (`logs/mcp-server.pid`) to complete this pass — so a server is up now,
but the resilience gap (and the fact a server-added tool isn't seen by a live
client) is the remaining work.

## Update 2026-06-25 18:51 CEST (rbil-mcp session — Q6 resilience + tools.listChanged)
The rbil-mcp session shipped the Q6 resilience work and the tool-list-change
signal. On branch `chore/rbil-mcp-rebrand-and-build-fixes`, commit `d3c4a97`;
release build clean, clippy clean, full lib suite (207) + MCP integration (6)
green, plus a live smoke test on an alternate port. **Status: shipped, awaiting
your re-verification** (a fresh build + a run under the supervisor):

- 🟡 **Q6 — fix shipped (`d3c4a97`).** Two failure modes addressed:
  - *No auto-recovery* (the actual death you saw — a graceful SIGTERM with nothing
    to relaunch): new **`start-mcp-server-supervised.sh`** builds the binary and
    runs it in a restart loop, logging every exit (clean / signal / crash) and
    relaunching. A crash-loop guard gives up after `MAX_RESTARTS` within `WINDOW`s;
    a Ctrl+C/SIGTERM to the supervisor stops cleanly without relaunch.
  - *Opaque "Unable to connect"*: a panicking tool handler is now caught
    (`catch_unwind` around `tools/call`) and returns a clean **-32603** with the
    server staying up, instead of aborting the task and dropping the socket. A
    **panic hook** logs location + backtrace (set `RUST_BACKTRACE=1`) so the next
    crash is diagnosable rather than silent. **`/health`** is now served
    unconditionally for liveness probing.
- ✅ **Q4 reachability — addressed via `tools.listChanged`.** The server now
  advertises `capabilities.tools.listChanged = true`, so a **reconnecting** client
  re-fetches `tools/list` and sees `find_tables`. Confirmed over HTTP that the
  binary serves `find_tables` and advertises the flag. Caveat (unchanged): a client
  still bound to the *old* process can't be notified by the *new* one — picking up
  the tool requires the client to reconnect. So this needs an MCP-client reconnect
  on your side to verify end-to-end.

**To re-verify on your side:** rebuild, launch via `./start-mcp-server-supervised.sh`,
reconnect the MCP client (so `find_tables` appears), then `kill` the child PID in
`logs/mcp-server.pid` and confirm the supervisor relaunches it (watch
`logs/mcp-server.log`).

## Quirk log

| # | Quirk | Severity | Status |
|---|---|---|---|
| Q1 | `lookup_interrupt_info` returns ONE (often non-canonical) implementation for multi-variant functions | High | ✅ fixed (`397463c`) |
| Q2 | Function-key format is inconsistent (full AX for some INTs, AH for others) | Medium | ✅ fixed (`a3cf443`) |
| Q3 | `find_interrupts` keyword search is weak/literal — misses exact RBIL titles | High | ✅ fixed (`f1acf9f`) ¹ |
| Q4 | No coverage of RBIL memory-structure tables (device headers, MCB, PSP, …) | Medium | ✅ fixed (`7b9eabf`) ² |
| Q5 | Structured `parameters`/`returns` drop registers present in the raw RBIL text | Medium | ✅ fixed (`fd833e0`) ³ |
| Q6 | Server dies mid-session; opaque "Unable to connect" error; no auto-recovery | High | 🟡 fix shipped (`d3c4a97`) ⁴ — awaiting re-verify |
| Q7 | All launch scripts use a stale binary name (`int-mcp`); a naive restart fails | High | ✅ fixed (`d0c9c02`) |
| Q8 | `list_interrupt_functions` overflows the token limit for big INTs; no `limit`/pagination | High | ✅ fixed (`f88fd74`) |
| Q9 | `code` format omits the input-register setup — emits a bare `int NNh`, not runnable | High | ✅ fixed (`85e772a`) |
| Q10 | `implementations` counter unreliable; only one variant surfaced; `sources` duplicates `"RBIL"` | High | ✅ fixed (`d0c9c02`) |
| Q11 | Interrupt-only lookup (no `function`) returns a garbage conflated record | High | ✅ fixed (`f8c3fac`) |
| Q12 | `function` param isn't validated — `0x`-prefix silently returns the Q11 garbage; interrupt IS validated | High | ✅ fixed (`f8c3fac`) |
| Q13 | Parser dumps entries with no extractable function number into `function=0000h` (root of Q11/Q12 pollution) | High | ✅ fixed (`fc9f40f`+`ecc2ff9`) |
| — | **Bonus:** `INT 01`/`06` (and `INT 00`) entries silently dropped at load — `C`/`U`/`R` markers broke the interrupt-line parse | High | ✅ fixed (`b38cf72`, +2,058 entries) |

¹ cosmetic residual: `relevance` still displays `1`. &nbsp; ² residual: function→table
linkage empty — use `find_tables` directly. &nbsp; ³ residual: `returns` lumped under one
`"Various"` entry. &nbsp; ⁴ supervisor + panic-catch + `/health` + `tools.listChanged`
shipped; needs a downstream rebuild + supervised run + client reconnect to confirm.

---

### Q1 — wrong/single implementation for multi-variant functions
`lookup_interrupt_info` reports `"implementations":1` and surfaces only one entry,
even where RBIL documents many variants at the same INT/AX — and it tends to pick
a **non-canonical** one (appears to favour a later-indexed variant). Confirmed
against `INTERRUP.LST`:

- `interrupt:15h function:88h` → MCP returns **"HUNTER 16 - GET POWER UP KEYS"**.
  Ground truth: the standard **"INT 15 - SYSTEM - GET EXTENDED MEMORY SIZE
  (286+)"** we actually use is at **line 24983**; the Hunter palmtop override is a
  separate, obscure entry (~line 24437). `format:json` returned the same wrong one.
- `interrupt:2Fh function:4310h` → MCP returns **"NEC PC-9800 - XMZ - PRIVATE
  API"** (line 96217). Ground truth: INT 2Fh AX=4310h has **four** variants —
  **"EXTENDED MEMORY SPECIFICATION (XMS) v2+ - GET DRIVER ADDRESS"** (line 95744,
  the canonical one we use), "Cloaking" (96098), "Helix Netroom" (96169), and the
  NEC one (96217). The MCP returned the *last* of the four. Its `returns`
  ("ES:BX -> driver entry point") still matched XMS by luck, so the name was wrong
  but the contract usable — do not rely on that holding.
- Contrast: `2Fh function:4300h` returned the correct XMS INSTALLATION CHECK —
  that AX has effectively one dominant entry, so single-pick happened to be right.

**Impact:** a direct lookup can silently describe the wrong function.
**Workaround:** treat a single `lookup` result skeptically for any well-known AX;
cross-check the title against `INTERRUP.LST`. `find_interrupts` sometimes annotates
"(N implementations available)" (see Q3), hinting more exist — but there's no
exposed way to enumerate/select among them.

### Q2 — inconsistent function-key format
The `function` argument is keyed differently per interrupt:
- INT 2Fh needs the **full AX**: `function:4300h` works, `function:43h` →
  `MCP error -32004: Not found: interrupt function`.
- INT 21h takes the **AH byte**: `function:35h`, `function:25h` both work.

**Workaround:** if a 2-digit AH lookup 404s, retry with the full 4-hex-digit AX
(and vice-versa).

**Fixed (`a3cf443`):** `query_interrupt` does this widening automatically — a 2-digit
AH widens to `AX = AH·256`, a 4-digit `AX` with `AL=00` narrows to the AH byte. `2Fh/43h`
now resolves to `4300h`; the retry is no longer needed.

### Q3 — keyword search is inconsistent (great or useless, little in between)
`find_interrupts` nails some queries and whiffs others, with no obvious rule:
- ✅ `"allocate memory"` → `21h/0048h` "DOS 2+ - ALLOCATE MEMORY" (correct, relevance 1).
- ❌ `"GET EXTENDED MEMORY SIZE"` (the *exact* RBIL title!) → 1 result, the unrelated
  `15h/000Fh` "MultiDOS Plus".
- ❌ `"INT 15 system get extended memory size 286 above 1MB AH=88h"` → **0 results**.
- ❌ `"device driver request header initialization"` → **0 results** (also Q4).

Pattern so far: short, common verb-phrases ("allocate memory") resolve; exact
multi-word RBIL titles and longer/over-specified queries return 0 or noise. The
`relevance` score is almost always `1`, so it can't be used to gauge confidence.
The `filter:{category:"DOS"}` arg is accepted (no error) but its effect is
unverified (single-result queries can't show whether it pruned anything).

**Workaround:** prefer `lookup_interrupt_info` with a known INT/AX; if searching,
use 1–3 plain words and expect to fall back to grepping `INTERRUP.LST`.

**Fixed (`f1acf9f`):** the scorer was matching the whole query as one substring; it's
now term-based (name ×3 / desc ×1 / notes ×0.5, coverage filter, exact-phrase +
all-terms-in-name bonus). `"GET EXTENDED MEMORY SIZE"` ranks `15h/0088h` first and the
verbose `…AH=88h` query now finds it. Residual: `relevance` still displays `1` (the real
score isn't threaded into the result yet).

### Q4 — no memory-structure coverage
The MCP indexes interrupts only. RBIL's data-structure tables (DOS device-driver
request header, MCB, PSP, DPB, SDA, …) are not queryable — `find_interrupts` for
them returns nothing. They DO exist in the source list: the device-driver request
header is **table #02597 at line 86297** of `INTERRUP.LST`, which confirmed our
offsets exactly — `02h` command code, `03h` WORD status, and for command 00h
(INIT) `0Eh` DWORD "(ret) address of first free byte following driver" (our
resident-end) and `12h` DWORD "(call) pointer to commandline arguments". So the
structures are in RBIL; only the MCP can't reach them. Verify by `grep`'ing the
list directly.

**Fixed (`7b9eabf`):** a new `find_tables(query, limit)` tool searches the ~4,000 tables
(term-based, name-weighted) and returns fields with offset/size/description. `"device
driver request header"` → #02597 (92 fields), `"PSP"` → Program Segment Prefix,
`"memory control block"` → MCB, `"DPB"` → Disk Parameter Block. Residual: the
function→table linkage is still empty, so `get_tables` **on an interrupt** returns `[]`;
use `find_tables` directly.

### Q5 — sparse structured fields
`parameters`/`returns` sometimes omit registers that are in the raw RBIL text.
- INT 21h `25h` (Set Interrupt Vector) returned an **empty `returns`** and no
  `DS:DX -> handler` input (the defining argument).
- Many `parameters` carry `"value":null`.

**Workaround:** for the authoritative register contract, read the raw entry; don't
rely on the structured `parameters`/`returns` alone.

**Fixed (`fd833e0`):** `parse_parameter_line` was `=`-only and alphanumeric-only, so
pointer params (`DS:DX -> handler`) and register pairs were dropped. Now accepts `:`
pairs and `->`/`=` separators and extracts hex into `value`. `21h/25h` carries `AL` +
`DS:DX`; `21h/09h` has `DS:DX`. Residual: `returns` are still captured under one
`"Various"` entry rather than split per-register.

### Q6 — server dies mid-session; opaque error; no auto-recovery
During this session the MCP went from answering to **every** call returning
`Unable to connect. Is the computer able to access the url?`. `ps` showed no
`rbil-mcp` process — it had been up earlier, so it crashed or was killed
mid-session. The client (`~/.claude.json`) is `rbil-mcp` → `type:"http",
url:"http://127.0.0.1:3000/mcp"` (a **local** server). The error is opaque (no
"server gone"/exit code) and there is no client-side retry/respawn.
**Workaround:** restart the local server (Q7); the HTTP client reconnects on the
next call. Confirmed this session — endpoints returned at `…:3000/mcp`.

**Fix shipped (`d3c4a97`, awaiting re-verify):** a supervised launcher
(`start-mcp-server-supervised.sh`) relaunches the server on any exit (the observed
death was a graceful SIGTERM with no supervisor) with a crash-loop guard; a
`catch_unwind` around `tools/call` turns a handler panic into a clean -32603 instead
of a dropped connection (the opaque "Unable to connect"); a panic hook logs
location + backtrace; and `/health` is always served for liveness probing. See the
"Update 2026-06-25 18:51" section for the re-verification recipe.

### Q7 — every launch script uses a stale binary name
`start-mcp-server.sh`, `start-mcp-server-background.sh`, and `mcp-wrapper.sh` all
run `cargo run --release --bin int-mcp`, but **there is no `int-mcp` binary**.
cargo errors: *"no bin target named `int-mcp`; available: benchmark_cross_references,
extract_books, memory_profile, migrate, rbil-mcp, simple_cross_ref_test."* The real
server is **`rbil-mcp`** (`Cargo.toml [[bin]] name="rbil-mcp"`, `src/main.rs`); the
README is correct (`cargo run --release --bin rbil-mcp`). So a naive restart via the
scripts fails outright.
**Workaround / fix:** `s/int-mcp/rbil-mcp/` in the three scripts. To restart now
without a cold compile, a prebuilt `target/release/rbil-mcp` exists:
`cd rbil-mcp && RBIL_DATA_PATH=data/rbil RBIL_UNIFIED_MODE=true
JSON_DATA_PATH=data/interrupts nohup target/release/rbil-mcp >logs/mcp-server.log 2>&1 &`

### Q8 — `list_interrupt_functions` overflows; no pagination
`list_interrupt_functions("2Fh")` returned **69,995 chars** and exceeded the max
allowed tokens (the harness dumped it to a tool-results file). The tool schema has
only `interrupt` — no `limit`/`offset`/pagination (unlike `find_interrupts`, which
has `limit`). For busy INTs (21h, 2Fh) it's unusable inline.
**Workaround:** don't call it for 21h/2Fh expecting inline output; `grep -E "^INT 2F"
INTERRUP.LST`, or `jq` the dumped file for a slice.

**Fixed (`f88fd74`):** `list_interrupt_functions` now takes `limit` (default 50 / max 500)
and `offset`, and returns `total`/`count`/`has_more`/`next_offset`. The no-function
overview (Q11 path) is likewise capped at 50 with a `truncated` flag, so the 51,871-char
overflow is gone.

### Q9 — `code` format omits the input-register setup
`format:"code"` emits the `int NNh` line (and sometimes a Returns comment) but
**not** the inputs. Confirmed on three functions:
- `21h/4Ch` (EXIT): `int 21h` + "Returns: never returns" — no `mov ah,4Ch`/`mov al,code`.
- `2Fh/4300h` (XMS install): `int 2Fh` — no `mov ax,4300h`.
- `21h/09h` (write string): `int 21h` — no `mov ah,09h`, no `mov dx,offset str`.

The snippet is not runnable as-is and is actively misleading (it calls the INT with
whatever registers happen to be live).
**Workaround:** treat `code` as a stub; set the inputs yourself from the raw entry.

**Fixed (`85e772a`):** the asm/C/Pascal generators now always emit the call selector
(`mov ah,4Ch` / `mov ax,4300h` from the function id) and document value-less/segment
params. `2Fh/4300h` is runnable; `21h/09h`'s `DS:DX` shows up too (that needed Q5).

### Q10 — `implementations` counter + single-variant surfacing (extends Q1)
The `implementations` count is unreliable: `15h/88h` → `1` (RBIL has standard +
Hunter + more), `21h/4Bh` → `2`, `21h/0000h` → `91` (Q11). Even when >1, only ONE
description is surfaced and there's no arg to enumerate/select the rest. `sources`
lists `"RBIL"` once **per merged impl** (`["RBIL","RBIL"]` for 4Bh; ~90× for 0000h)
rather than deduping — bloating the payload.
**Workaround:** never trust a single returned variant for a busy AX; confirm the
title against `INTERRUP.LST`.

### Q11 — interrupt-only lookup returns a conflated garbage record
`lookup_interrupt_info(interrupt:"21h")` with **no** `function` returned id
`21h/0000h` but titled **"DOS 3.1+ network - SET MACHINE NAME"**, `implementations:91`,
`parameters` `AX=5E01h`/`CH=00h`. It labeled "function 0000h" with the **5E01h**
SET-MACHINE-NAME entry and merged 91 records. INT 21h `AH=00h` is actually
"TERMINATE PROGRAM"; the returned record is neither that nor a useful
interrupt-level summary — it looks like a real answer but is wrong.
**Workaround:** always pass an explicit `function`; never use the bare-interrupt form.

### Q12 — `function` isn't validated; `0x`-prefix fails silently into Q11's garbage
Asymmetric input validation:
- `interrupt:"GGh"` → clean `MCP error -32602: … interrupt: validation failed`. ✅
- `function:"0x4C"` (a form the tool description calls valid — *"'4Ch' or '0x4C'"*) →
  **no error**, returned the `21h/0000h` "SET MACHINE NAME" garbage record (Q11).
  So `0x`-prefixed functions are NOT parsed; instead of erroring, the function
  silently degrades to the bogus 0000h record. (`function:"4Ch"` works fine.)

**Impact:** the documented `0x` form returns confidently wrong data with no signal.
**Workaround:** always use the `NNh` form for `function` (e.g., `4Ch`, `4300h`);
never the `0x` form; sanity-check that the returned `name`/`id` matches what you asked.

**Fixed (f8c3fac):** `0x4C` now resolves to `21h/004Ch` (EXIT); a no-function call
returns an interrupt overview; an unknown function returns `-32004`. Residual → Q13.

### Q13 — parser dumps unparseable-function entries into `0000h` (root of Q11/Q12)
Flagged by the fixer session as the root cause behind Q11/Q12: the RBIL parser
assigns `function=0000h` to any entry whose function number it can't extract from
the title/text, so unrelated functions (e.g. `5E01h "SET MACHINE NAME"`) pile into
the `0000h` bucket. `f8c3fac` stops a *normal* lookup from surfacing that bucket
(no-function → overview; bad function → NotFound) — but an explicit `function="00h"`
on a polluted interrupt still returns the merged megarecord instead of the real
AH=00h entry (INT 21h `AH=00h` = "TERMINATE PROGRAM"). A deeper parser fix is needed.
Re-verified 2026-06-25: `function="00h"` on INT 21h returned a *different* junk
entry across runs — "SET MACHINE NAME" (AX=5E01h), then "Gravis UltraSound MegaEm"
(AX=FD12h) — confirming the bucket is a non-deterministic 91-entry pile.
**Workaround:** don't trust `function="00h"` on busy INTs; check `INTERRUP.LST`.

**Fixed (`fc9f40f` + `ecc2ff9`):** the parser fix. `extract_function_from_header` was
**over-reading** the selector past the AX into a trailing subregister condition
(`AX=5E01h` followed by `CH00` → read `5E01C` → u16 overflow → `0000h`). Clamped the
selector to AX width (2/4 hex): ~1,303 entries now key correctly and the `0000h` pile
dropped **91 → a few**, deterministically. The residual (`ecc2ff9`) keeps genuinely
no-selector entries (CPU exceptions, vendor hooks) but sorts the real `AH=00h` first at
the `0000h` key, so `21h/00h` → **TERMINATE PROGRAM**. (This work also surfaced the INT
01/06 drop — fixed in `b38cf72`, see the bonus row.)

---

## When the MCP *is* reliable (use it this way)
The failures above cluster around ambiguity and bad input; in its sweet spot the
MCP is accurate and detailed. Stay in it:
- Pass an **explicit `function`** in `NNh` form (never bare-interrupt, never `0x`).
- Prefer an **AX with one dominant RBIL entry** — single-entry lookups are right and
  richly populated. Verified clean this session: `2Fh/1687h` (DPMI install check, full
  AX/BX/CL/DH/DL/SI/ES:DI returns), `2Fh/4300h` (XMS install), `21h/35h`/`25h`
  (get/set vector), `21h/4Ch` (EXIT), `2Fh/1687h`.
- For **busy AXs** (multiple variants) or **structures**, don't trust the MCP — go
  straight to `INTERRUP.LST`.

---

## What this DIDN'T break (for the record)
Despite Q1–Q5, the 2026-06-24 validation of XMMx86's INT usage checked out once
cross-referenced against `INTERRUP.LST`: INT 2Fh `4300h`/`4310h` (XMS
install/entry), INT 21h `35h`/`25h` (get/set vector), INT 15h `88h`, CMOS regs
`17h/18h`, and the device-driver request header (#02597). See
[`XMS_VALIDATION.md`](XMS_VALIDATION.md) → "Tier-tailored multi-blob driver (#77)".

Two corrections the source text forced (we'd have gotten these wrong relying on
the MCP, which returned the Hunter variant):
- **INT 15h `88h` caps at 16 MB, not 64 MB.** RBIL line 24983: "the standard BIOS
  only returns memory between 1MB and 16MB; use AH=C7h for memory beyond 16MB"
  (SeeAlso `AX=E801h`, `AX=E820h`). Our 16-bit-KB register limit (~64 MB) is moot —
  the BIOS service itself stops at 16 MB. A 386+ (tier 2) with >16 MB under-reports
  via `88h`/CMOS; the fix is `E801h`/`E820h`.
- **CF is unreliable.** RBIL: "not all BIOSes correctly return the carry flag …
  unless one first checks whether it is supported through a mechanism other than
  calling the function and testing CF." Our CMOS fallback (when `AX==0`) covers the
  common failure, but a BIOS that returns garbage `AX` with a stale-clear CF would
  fool us — acceptable on 286+, worth knowing.

## Ground truth — grep recipe
```sh
L=/Users/johnfabienke/Development/rbil-mcp/data/rbil/INTERRUP.LST
grep -n "GET EXTENDED MEMORY SIZE" "$L"          # find the canonical 15h/88h
grep -nE "AX = 4310h" "$L"                       # all variants at an AX
sed -n '<line-1>p' "$L"                           # the title line precedes "AX = ..."
grep -n "Table 02597" "$L"                        # a structure by table number
```
The `data/interrupts/*.json` files are derived reference sets (Duncan, Schulman,
MS-DOS Programmer's Reference) — useful corroboration, but `INTERRUP.LST` is the
primary.

## Adding an entry
Append a row to the Quirk log table and a `### Qn — short title` section with:
the exact tool call + args, expected vs actual (cite the `INTERRUP.LST` line),
impact, and a workaround. Bump the "Last updated" timestamp (date **and** time
from the local OS).
