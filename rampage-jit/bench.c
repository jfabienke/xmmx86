/* ========================================================================
 * bench.c - On-hardware integration harness for the RAMpage 286 driver
 *
 * The "four-step strike": prove the bare-metal mapping path end-to-end and
 * hand a committed UMA window to a bus-mastering peripheral.
 *
 *   [1] contention sweep   - is the UMA window free of ROM / shadow RAM?
 *   [2] map + commit       - point AST DRAM page at the window, latch it
 *   [3] status read-back   - confirm the copper "active" bit is high
 *   [4] bus-master strike  - DMA a sector into the window via MASTER#  (STUB)
 *
 * Safe by default: a DRY RUN that prints the plan and exercises the JIT.
 * Rebuild with -DRUN_ON_HARDWARE on the bench to actually poke the board.
 *
 * Build (DOS dry-run):  wmake bench.exe
 * Build (DOS bench):    wcc -ms -0 -s -DRUN_ON_HARDWARE -fo=bench.obj bench.c
 * Build (host dry-run): cc -o bench_host jit.c bench.c
 * ======================================================================== */

#include <stdio.h>
#include "rampage.h"

#if defined(__WATCOMC__)
#  include <i86.h>            /* MK_FP for far pointers */
#endif

#define UMA_WINDOW_IDX   52u      /* 0xD0000 / 16 KB                       */
#define UMA_WINDOW_SEG   0xD000u  /* real-mode segment of that window      */
#define UMA_WINDOW_KB    16u
#define SCRATCH_PAGE     12u      /* physical DRAM page mapped for the test */

#define R_OK   0
#define R_FAIL 1
#define R_SKIP 2                  /* needs hardware; dry run                */

static const char *rstr(int r)
{
    return (r == R_OK) ? "OK" : (r == R_FAIL) ? "FAIL" : "SKIP";
}

/* ---- [1] contention sweep -------------------------------------------- *
 * Before pointing the AST board at the window, make sure nothing else owns
 * it. Heuristic: option ROMs start 0x55 0xAA; motherboard shadow RAM is
 * writable. (Both checks are non-destructive: writes are restored.) */
static int contention_sweep(void)
{
#if defined(__WATCOMC__) && defined(RUN_ON_HARDWARE)
    unsigned char __far *p = (unsigned char __far *)MK_FP(UMA_WINDOW_SEG, 0);
    unsigned i, n = UMA_WINDOW_KB * 1024u;

    if (p[0] == 0x55 && p[1] == 0xAA) {
        printf("    option-ROM signature at %04X:0000 -> CONFLICT\n", UMA_WINDOW_SEG);
        return R_FAIL;
    }
    for (i = 0; i < n; i += 0x400u) {            /* sample every 1 KB */
        unsigned char orig  = p[i];
        unsigned char probe = (unsigned char)(orig ^ 0xFF);
        p[i] = probe;
        if (p[i] == probe) {                     /* stuck -> writable RAM */
            p[i] = orig;                         /* restore */
            printf("    writable RAM at %04X:%04X -> shadow/conflict\n", UMA_WINDOW_SEG, i);
            return R_FAIL;
        }
        p[i] = orig;
    }
    return R_OK;
#else
    printf("    (dry run) scan %04X:0000..%04X for option-ROM sig / writable RAM\n",
           UMA_WINDOW_SEG, UMA_WINDOW_KB * 1024u - 1u);
    return R_SKIP;
#endif
}

/* ---- [2] map + commit ------------------------------------------------ *
 * Emit the map primitive and execute it. The block lives in a data buffer,
 * so we patch its trailing near RET (0xC3) to a far RET (0xCB) and far-call
 * it (in the resident driver the block is near-called from CS, keeps 0xC3). */
static int map_and_commit(const RampageConfig *cfg)
{
    uint8_t code[64];
    size_t  n = synthesize_map_page(code, cfg, (uint8_t)UMA_WINDOW_IDX, SCRATCH_PAGE);

    if (n == 0) { printf("    emit failed (out of range)\n"); return R_FAIL; }
    printf("    emitted %u-byte primitive (win %u <- DRAM page %u)\n",
           (unsigned)n, UMA_WINDOW_IDX, SCRATCH_PAGE);

#if defined(__WATCOMC__) && defined(RUN_ON_HARDWARE)
    code[n - 1] = 0xCB;                          /* near RET -> far RET */
    {
        void (__far *fn)(void) = (void (__far *)(void))(void __far *)code;
        fn();                                    /* far-call into the buffer */
    }
    return R_OK;
#else
    (void)cfg;
    printf("    (dry run) would far-call the emitted block to program the ASIC\n");
    return R_SKIP;
#endif
}

/* ---- [3] status read-back -------------------------------------------- */
static int status_readback(const RampageConfig *cfg)
{
#if defined(__WATCOMC__) && defined(RUN_ON_HARDWARE)
    if (verify_uma_target_active(UMA_WINDOW_IDX, cfg->base_port, cfg->attribute_byte)) {
        printf("    IN AL,BASE & 0x02 high -> window active/committed\n");
        return R_OK;
    }
    printf("    status bit low -> window NOT pinned\n");
    return R_FAIL;
#else
    (void)cfg;
    printf("    (dry run) select window %u, then IN AL,BASE; TEST AL,0x02\n", UMA_WINDOW_IDX);
    return R_SKIP;
#endif
}

/* ---- [4] bus-master strike ------------------------------------------- *
 * STUB - peripheral-specific; fill in for your 16-bit ISA bus-master HBA/NIC.
 * Target the now-committed physical address 0x000D0000 directly:
 *   1. program the HBA's DMA address register = 0x000D0000
 *   2. program transfer length (e.g. 512)
 *   3. issue the bus-master read/write command (card asserts MASTER#)
 *   4. wait for completion IRQ / poll HBA status
 *   5. read back the window and verify the bytes settled
 */
#ifndef HBA_CMD_PORT
#  define HBA_CMD_PORT  0x0330u           /* placeholder controller base */
#endif

static int bus_master_strike(void)
{
    printf("    [STUB] program HBA @0x%04X: DMA target=0x000D0000, len=512, assert MASTER#\n",
           (unsigned)HBA_CMD_PORT);
    printf("    [STUB] poll completion, then read back the window and compare\n");
    printf("    [STUB] -> implement for your specific SCSI/NIC controller\n");
    return R_SKIP;
}

int main(void)
{
    RampageConfig cfg;
    int s1, s2, s3, s4;

    cfg.base_port      = RAMPAGE_BASE_0218;
    cfg.attribute_byte = 0x00;

    printf("RAMpage 286 integration harness - four-step bus-master strike\n");
    printf("=============================================================\n");
#if defined(RUN_ON_HARDWARE)
    printf("mode: ON-HARDWARE   base=0x%04X\n\n", cfg.base_port);
#else
    printf("mode: DRY RUN (rebuild with -DRUN_ON_HARDWARE on the bench)   base=0x%04X\n\n",
           cfg.base_port);
#endif

    printf("[1] contention sweep @ %04X:0000\n", UMA_WINDOW_SEG);
    s1 = contention_sweep();
    printf("    -> %s\n\n", rstr(s1));
    if (s1 == R_FAIL) { printf("ABORT: UMA window occupied - choose another window.\n"); return 1; }

    printf("[2] map window %u <- DRAM page %u, commit\n", UMA_WINDOW_IDX, SCRATCH_PAGE);
    s2 = map_and_commit(&cfg);
    printf("    -> %s\n\n", rstr(s2));

    printf("[3] status read-back\n");
    s3 = status_readback(&cfg);
    printf("    -> %s\n\n", rstr(s3));
    if (s3 == R_FAIL) { printf("ABORT: window not pinned - do NOT release the bus.\n"); return 1; }

    printf("[4] bus-master strike -> physical 0x000D0000\n");
    s4 = bus_master_strike();
    printf("    -> %s\n\n", rstr(s4));

    printf("-------------------------------------------------------------\n");
    printf("summary: [1]%s [2]%s [3]%s [4]%s\n", rstr(s1), rstr(s2), rstr(s3), rstr(s4));
    return 0;
}
