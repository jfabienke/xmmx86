/* ========================================================================
 * main.c - Pre-flight test bench for the RAMpage 286 JIT engine
 *
 * Default build verifies the JIT emitters against golden opcode vectors -
 * a fully deterministic check that needs no hardware and runs on the DOS
 * target, in DOSBox, or on a host (clang/gcc) for CI.
 *
 * Build (host verify):   cc -o test_host jit.c main.c && ./test_host
 * Build (DOS target):    wmake           (-> test.exe)
 * Build (DOS + bench):   wcc ... -DRUN_ON_HARDWARE ...   (executes on board)
 * ======================================================================== */

#include <stdio.h>
#include "rampage.h"

#if defined(__WATCOMC__) && defined(RUN_ON_HARDWARE)
#  include <i86.h>
#endif

static int g_pass = 0, g_fail = 0;

static void hexdump(const char *label, const uint8_t *p, size_t n)
{
    size_t i;
    printf("  %s (%u bytes):", label, (unsigned)n);
    for (i = 0; i < n; ++i) {
        if ((i & 0x0F) == 0) printf("\n    ");
        printf("%02X ", p[i]);
    }
    printf("\n");
}

static void check_bytes(const char *what, const uint8_t *got, size_t got_len,
                        const uint8_t *want, size_t want_len)
{
    size_t i;
    if (got_len != want_len) {
        printf("  [FAIL] %s: length %u, expected %u\n",
               what, (unsigned)got_len, (unsigned)want_len);
        g_fail++;
        return;
    }
    for (i = 0; i < want_len; ++i) {
        if (got[i] != want[i]) {
            printf("  [FAIL] %s: byte %u = 0x%02X, expected 0x%02X\n",
                   what, (unsigned)i, got[i], want[i]);
            g_fail++;
            return;
        }
    }
    printf("  [PASS] %s: %u bytes match golden vector\n", what, (unsigned)want_len);
    g_pass++;
}

static void check_eq(const char *what, unsigned got, unsigned want)
{
    if (got == want) {
        printf("  [PASS] %s = 0x%02X\n", what, got);
        g_pass++;
    } else {
        printf("  [FAIL] %s = 0x%02X, expected 0x%02X\n", what, got, want);
        g_fail++;
    }
}

int main(void)
{
    RampageConfig cfg;
    uint8_t map_buf[64], swap_buf[64];
    size_t  map_len, swap_len;

    /* Golden vector: map window 52 (0xD0000) <- physical DRAM page 12,
     * base 0x0218, attribute 0x00.  win<<2 = 0xD0 ; (12<<2)|2 = 0x32 ;
     * ports 0xC218 / 0xC219 / 0x0218 / 0x4219. */
    static const uint8_t WANT_MAP[] = {
        0x9C, 0xFA,                   /* PUSHF ; CLI                       */
        0xBA, 0x18, 0xC2, 0xB0, 0xD0, 0xEE, /* MOV DX,C218 ;MOV AL,D0;OUT  */
        0x42, 0xB0, 0x00, 0xEE,             /* INC DX ;MOV AL,00 ;OUT      */
        0xBA, 0x18, 0x02, 0xB8, 0x32, 0x00, 0xEF, /* MOV DX,0218;MOV AX,0032;OUT */
        0xBA, 0x19, 0x42, 0xB0, 0x01, 0xEE, /* MOV DX,4219;MOV AL,01 ;OUT  */
        0x9D, 0xC3                    /* POPF ; RET                        */
    };

    cfg.base_port      = RAMPAGE_BASE_0218;
    cfg.attribute_byte = 0x00;

    printf("RAMpage 286 JIT engine - pre-flight byte verification\n");
    printf("=====================================================\n");
    printf("config: base=0x%04X attr=0x%02X\n\n", cfg.base_port, cfg.attribute_byte);

    /* --- test 1: single map primitive --- */
    printf("[1] synthesize_map_page(win=52, page=12)\n");
    map_len = synthesize_map_page(map_buf, &cfg, 52, 12);
    hexdump("emitted", map_buf, map_len);
    check_bytes("map_page", map_buf, map_len, WANT_MAP, sizeof(WANT_MAP));

    /* --- test 2: batch context swap (8 windows) --- */
    printf("\n[2] synthesize_batch_context_swap(windows=8)\n");
    swap_len = synthesize_batch_context_swap(swap_buf, &cfg, 8);
    hexdump("emitted", swap_buf, swap_len);
    check_eq("emitted length", (unsigned)swap_len, 28);
    check_eq("LOOP opcode @24", swap_len > 24 ? swap_buf[24] : 0, 0xE2);
    check_eq("LOOP displacement @25", swap_len > 25 ? swap_buf[25] : 0, 0xEB);

    /* --- test 3: range guards --- */
    printf("\n[3] range guards\n");
    check_eq("map_page(win=64) rejected", (unsigned)synthesize_map_page(map_buf, &cfg, 64, 0), 0);
    check_eq("map_page(page=512) rejected", (unsigned)synthesize_map_page(map_buf, &cfg, 0, 512), 0);
    check_eq("batch(windows=0) rejected", (unsigned)synthesize_batch_context_swap(swap_buf, &cfg, 0), 0);

#if defined(__WATCOMC__) && defined(RUN_ON_HARDWARE)
    /* On the real bench only: execute the emitted block, then confirm the
     * window reads back active. The block lives in DGROUP (not CS), so we
     * patch its trailing near RET (0xC3) to a far RET (0xCB) and FAR-call it.
     * In the resident driver the block is near-called from the code segment
     * and keeps its 0xC3. */
    printf("\n[HW] executing emitted map primitive on hardware...\n");
    map_len = synthesize_map_page(map_buf, &cfg, 52, 12);
    map_buf[map_len - 1] = 0xCB;                 /* near RET -> far RET */
    {
        void (__far *fn)(void) = (void (__far *)(void))(void __far *)map_buf;
        fn();                                    /* far call into the buffer */
    }
    if (verify_uma_target_active(52, cfg.base_port, cfg.attribute_byte))
        printf("  [HW] window 52 reads ACTIVE\n");
    else
        printf("  [HW] window 52 NOT active (check board base / jumpers)\n");
#endif

    printf("\n-----------------------------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
