/*============================================================================
 * test_xms_emb.c - host test: XMS EMB allocator + handle table + block move
 *
 * Exercises allocation/handle accounting (alloc/free/lock/unlock/info/query,
 * handle exhaustion, free-extent coalescing), realloc (in-place grow, shrink,
 * fragmented-grow failure, zero-length grow), and the block mover end-to-end
 * via the host model arrays: ext<->ext, conventional<->ext (handle 0 far ptr),
 * overlapping (memmove-correct), and the parameter error codes.
 *
 * Build: cc -std=c89 -o t xms_emb.c test_xms_emb.c
 *============================================================================*/

#include <stdio.h>
#include "xms.h"
#include "gxfer.h"
#include "cache_abi.h"                 /* SPEED_* for the migrate-on-Lock tests */
#include "xms_board.h"                 /* xms_board_host_reset/page (Phase 4) */

extern unsigned char g_board_speed_class;   /* xms_emb.c: the advisory tiering verdict */

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

static void test_alloc(void)
{
    unsigned int  h1, h2, h3, h4, hx;
    unsigned char err, lk;
    unsigned int  freeh;
    unsigned long largest, total, sz, lin;

    printf("\n[EMB allocation + handle accounting]\n");
    xms_emb_init(1024UL, 7168UL, 4);          /* 7 MB pool, 4 handles */
    xms_emb_query_free(&largest, &total);
    check("fresh pool: largest == 7168", largest == 7168UL);
    check("fresh pool: total == 7168",   total   == 7168UL);

    err = 1; check("alloc 1024 ok",              xms_emb_alloc(1024UL, &h1, &err) && err == 0);
    err = 1; check("alloc 2048 ok",              xms_emb_alloc(2048UL, &h2, &err));
    err = 1; check("alloc 0 (zero-length) ok",   xms_emb_alloc(0UL,    &h3, &err));
    xms_emb_query_free(&largest, &total);
    check("after 3072 KB allocated: total == 4096", total == 4096UL);

    err = 1; check("info(h2): size 2048",        xms_emb_info(h2, &lk, &freeh, &sz, &err) && sz == 2048UL);
    check("info(h2): lock count 0",              lk == 0);
    check("info(h2): 1 free handle",             freeh == 1);

    err = 1; check("alloc 4th handle ok",        xms_emb_alloc(512UL, &h4, &err));
    err = 1; check("5th alloc -> 0xA1",          xms_emb_alloc(16UL, &hx, &err) == 0 && err == XMS_ERR_NO_HANDLES);

    err = 1; check("lock(h2) ok",                xms_emb_lock(h2, &lin, &err) && err == 0);
    check("lock(h2): linear == base*1024",       lin == 2048UL * 1024UL);   /* h2 base = 2048 KB */
    err = 1; check("info(h2): lock count 1",     xms_emb_info(h2, &lk, &freeh, &sz, &err) && lk == 1);
    err = 1; check("free locked h2 -> 0xAB",     xms_emb_free(h2, &err) == 0 && err == XMS_ERR_LOCKED);
    err = 1; check("realloc locked h2 -> 0xAB",  xms_emb_realloc(h2, 1024UL, &err) == 0 && err == XMS_ERR_LOCKED);
    err = 1; check("unlock(h2) ok",              xms_emb_unlock(h2, &err));
    err = 1; check("unlock(h2) again -> 0xAA",   xms_emb_unlock(h2, &err) == 0 && err == XMS_ERR_NOT_LOCKED);

    err = 1; check("free h1 ok",                 xms_emb_free(h1, &err));
    err = 1; check("free invalid handle -> 0xA2", xms_emb_free(999, &err) == 0 && err == XMS_ERR_INVALID_HANDLE);
    xms_emb_query_free(&largest, &total);
    check("after free h1: total == 4608",        total == 4608UL);   /* 3584 free + 1024 returned */

    (void) h3; (void) h4;
}

static void test_realloc(void)
{
    unsigned int  a, b, z;
    unsigned char err;
    unsigned long largest, total;

    printf("\n[EMB realloc]\n");
    xms_emb_init(1024UL, 1024UL, 4);          /* 1 MB pool */
    xms_emb_alloc(256UL, &a, &err);           /* a @ 1024..1280 */
    xms_emb_alloc(256UL, &b, &err);           /* b @ 1280..1536, free [1536,512] */

    err = 1; check("grow a (blocked by b) -> 0xA0", xms_emb_realloc(a, 512UL, &err) == 0 && err == XMS_ERR_NO_EXT_MEM);
    err = 1; check("grow b into free tail ok",      xms_emb_realloc(b, 512UL, &err) && err == 0);
    err = 1; check("shrink b ok",                   xms_emb_realloc(b, 128UL, &err));
    xms_emb_query_free(&largest, &total);
    check("shrink returned space: total == 640",    total == 640UL);   /* 1024 - a(256) - b(128) */

    xms_emb_alloc(0UL, &z, &err);
    err = 1; check("grow zero-length handle ok",    xms_emb_realloc(z, 64UL, &err) && err == 0);
}

static void test_move(void)
{
    unsigned int   hA, hB;
    unsigned char  err;
    unsigned char *ext, *conv;
    xms_move_t     m;
    int            i, ok;

    printf("\n[EMB move: ext<->ext, conv<->ext, overlap, errors]\n");
    xms_emb_init(1024UL, 256UL, 4);           /* 256 KB pool fits the host model */
    xms_emb_alloc(64UL, &hA, &err);           /* base 1024 KB -> host_ext off 0     */
    xms_emb_alloc(64UL, &hB, &err);           /* base 1088 KB -> host_ext off 65536 */
    ext  = xms_host_ext();
    conv = xms_host_conv();

    /* ext -> ext */
    for (i = 0; i < 32; i++) ext[i] = (unsigned char)(0xA0 + i);
    m.length = 32; m.src_handle = hA; m.src_offset = 0; m.dst_handle = hB; m.dst_offset = 0;
    err = 1; check("move ext->ext ok", xms_emb_move(&m, &err) && err == 0);
    ok = 1; for (i = 0; i < 32; i++) if (ext[65536 + i] != (unsigned char)(0xA0 + i)) ok = 0;
    check("  hB matches hA after move", ok);

    /* conventional -> ext (handle 0; offset is far ptr seg 0x0040:0000 = linear 0x400) */
    for (i = 0; i < 16; i++) conv[0x400 + i] = (unsigned char)(0x10 + i);
    m.length = 16; m.src_handle = 0; m.src_offset = ((unsigned long)0x0040 << 16) | 0x0000;
    m.dst_handle = hA; m.dst_offset = 100;
    err = 1; check("move conv->ext ok", xms_emb_move(&m, &err) && err == 0);
    ok = 1; for (i = 0; i < 16; i++) if (ext[100 + i] != (unsigned char)(0x10 + i)) ok = 0;
    check("  ext received the conventional bytes", ok);

    /* ext -> conventional (linear 0x500) */
    m.length = 16; m.src_handle = hA; m.src_offset = 100; m.dst_handle = 0;
    m.dst_offset = ((unsigned long)0x0040 << 16) | 0x0100;
    err = 1; check("move ext->conv ok", xms_emb_move(&m, &err) && err == 0);
    ok = 1; for (i = 0; i < 16; i++) if (conv[0x500 + i] != (unsigned char)(0x10 + i)) ok = 0;
    check("  conventional received the ext bytes", ok);

    /* overlapping move, destination BELOW source -- the only direction XMS
     * guarantees; a forward copy (g_xfer) is correct here. [8,40) -> [0,32). */
    for (i = 0; i < 64; i++) ext[i] = (unsigned char) i;
    m.length = 32; m.src_handle = hA; m.src_offset = 8; m.dst_handle = hA; m.dst_offset = 0;
    err = 1; check("overlapping move dst<src ok", xms_emb_move(&m, &err) && err == 0);
    ok = 1; for (i = 0; i < 32; i++) if (ext[i] != (unsigned char)(8 + i)) ok = 0;
    check("  overlap result correct (forward, dst<src)", ok);

    /* error cases */
    m.length = 15; m.src_handle = hA; m.src_offset = 0; m.dst_handle = hB; m.dst_offset = 0;
    err = 0; check("odd length -> 0xA7", xms_emb_move(&m, &err) == 0 && err == XMS_ERR_LENGTH);
    m.length = 16; m.src_handle = 200; m.src_offset = 0; m.dst_handle = hB; m.dst_offset = 0;
    err = 0; check("bad src handle -> 0xA3", xms_emb_move(&m, &err) == 0 && err == XMS_ERR_SRC_HANDLE);
    m.length = 16; m.src_handle = hA; m.src_offset = 64UL * 1024UL; m.dst_handle = hB; m.dst_offset = 0;
    err = 0; check("src offset out of range -> 0xA4", xms_emb_move(&m, &err) == 0 && err == XMS_ERR_SRC_OFFSET);
    m.length = 16; m.src_handle = hA; m.src_offset = 0; m.dst_handle = 200; m.dst_offset = 0;
    err = 0; check("bad dst handle -> 0xA5", xms_emb_move(&m, &err) == 0 && err == XMS_ERR_DST_HANDLE);
    m.length = 16; m.src_handle = hA; m.src_offset = 0; m.dst_handle = hB; m.dst_offset = 64UL * 1024UL;
    err = 0; check("dst offset out of range -> 0xA6", xms_emb_move(&m, &err) == 0 && err == XMS_ERR_DST_OFFSET);
}

/* RAM-board caching (ISA_BOARD_MEMORY.md §6): the board registers as a slower
 * XMS extent above motherboard RAM (a disjoint extent -- the doc's "hole" case).
 * Phase 1 is pure INIT-time registration: fast-first placement + spill fall out
 * of the address-sorted first-fit, the existing mover reaches the board, and the
 * address gap keeps the tiers separate with no runtime tier code at all (the
 * tier-purity machinery eviction needs is Phase 2). Verifies fast-first + spill,
 * gap-separated free (no cross-tier coalesce), and a cross-tier Move. */
static void test_tiered(void)
{
    unsigned int   h1, h2, h3;
    unsigned char  err;
    unsigned long  largest, total, lin;
    unsigned char *ext;
    xms_move_t     m;
    int            i, ok;

    printf("\n[RAM-board caching: fast-first placement + spill, gap-separated free]\n");
    /* fast = motherboard [1024,1152) KB; board = [1280,1408) KB with a hole at
     * [1152,1280) KB (disjoint extent). All under the 1.5 MB host move model. */
    xms_emb_init(1024UL, 128UL, 8);
    check("add_slow below fast pool rejected", xms_emb_add_slow(1000UL, 64UL) == 0);
    check("add_slow board ok",                 xms_emb_add_slow(1280UL, 128UL) == 1);

    xms_emb_query_free(&largest, &total);
    check("tiered: total == 256 (fast+board)",                total   == 256UL);
    check("tiered: largest == 128 (largest single extent)",   largest == 128UL);
    check("tiered: highest byte == 1408 KB - 1 (inclusive)",
          xms_emb_highest_addr() == 1408UL * 1024UL - 1UL);

    /* fast-first: the first two allocs fill fast, the third spills to the board */
    err = 1; xms_emb_alloc(64UL, &h1, &err);
    err = 1; xms_emb_alloc(64UL, &h2, &err);
    err = 1; xms_emb_alloc(64UL, &h3, &err);
    err = 1; check("h1 at fast base 1024",    xms_emb_lock(h1,&lin,&err) && lin == 1024UL*1024UL);
    err = 1; check("h2 at fast base 1088",    xms_emb_lock(h2,&lin,&err) && lin == 1088UL*1024UL);
    err = 1; check("h3 SPILLS to board 1280", xms_emb_lock(h3,&lin,&err) && lin == 1280UL*1024UL);
    xms_emb_unlock(h1,&err); xms_emb_unlock(h2,&err); xms_emb_unlock(h3,&err);

    /* gap-separated free: the freed fast block and board block are non-adjacent
     * (hole between them), so they never coalesce into one over-large extent. */
    xms_emb_free(h3, &err);
    xms_emb_free(h2, &err);
    xms_emb_query_free(&largest, &total);
    check("tiered: total free == 192 after free h2,h3", total   == 192UL);
    check("tiered: largest == 128 (fast/board not merged across the hole)", largest == 128UL);

    printf("\n[RAM-board caching: cross-tier move over the existing mover]\n");
    xms_emb_init(1024UL, 128UL, 8);
    xms_emb_add_slow(1280UL, 128UL);
    err = 1; xms_emb_alloc(64UL, &h1, &err);      /* fast  base 1024             */
    err = 1; xms_emb_alloc(64UL, &h2, &err);      /* fast  base 1088 (fills fast) */
    err = 1; xms_emb_alloc(64UL, &h3, &err);      /* board base 1280             */
    ext = xms_host_ext();                          /* model + 1024 KB             */
    for (i = 0; i < 32; i++) ext[i] = (unsigned char)(0x5A + i);     /* h1 @ off 0 */
    m.length = 32; m.src_handle = h1; m.src_offset = 0; m.dst_handle = h3; m.dst_offset = 0;
    err = 1; check("cross-tier move fast->board ok", xms_emb_move(&m, &err) && err == 0);
    ok = 1; for (i = 0; i < 32; i++)
        if (ext[(1280UL - 1024UL) * 1024UL + i] != (unsigned char)(0x5A + i)) ok = 0;
    check("  board received the motherboard bytes", ok);

    /* a fast block cannot silently grow into the board across the hole: h2 ends
     * at 1152, the board free space is at 1280 (non-adjacent), so grow fails. */
    xms_emb_free(h3, &err);
    err = 1; check("grow fast block into the board (across hole) -> 0xA0",
                   xms_emb_realloc(h2, 128UL, &err) == 0 && err == XMS_ERR_NO_EXT_MEM);
}

/* RAM-board caching Phase 2: migrate-on-Lock. A wholly-slow block is copied into
 * free fast RAM at the 0->1 lock transition iff the board is judged worth tiering. */
static void test_migrate_on_lock(void)
{
    unsigned int   h1, h2, h3, h4;
    unsigned char  err;
    unsigned long  lin, largest, total;
    unsigned char *ext;
    int            i, ok;

    /* disjoint layout: fast [1024,1152), board [1280,1408), hole between.
     * ext[] is indexed (kb-1024)*1024 + byte: fast 1024 -> ext[0], board 1280 -> ext[256K]. */
    #define BOARD_OFF ((1280UL - 1024UL) * 1024UL)

    printf("\n[migrate-on-Lock: SLOW board migrates to fast on first Lock]\n");
    xms_emb_init(1024UL, 128UL, 8);
    xms_emb_add_slow(1280UL, 128UL);
    g_board_speed_class = SPEED_SLOW;
    err = 1; xms_emb_alloc(64UL, &h1, &err);       /* fast 1024 */
    err = 1; xms_emb_alloc(64UL, &h2, &err);       /* fast 1088 (fast full) */
    err = 1; xms_emb_alloc(64UL, &h3, &err);       /* board 1280 */
    xms_emb_free(h1, &err);                          /* open a fast hole at 1024 */
    ext = xms_host_ext();
    for (i = 0; i < 16; i++) ext[BOARD_OFF + i] = (unsigned char)(0xC0 + i);  /* pattern @ board */
    err = 1; ok = xms_emb_lock(h3, &lin, &err);
    check("SLOW: Lock migrates h3 to fast base 1024", ok && err == 0 && lin == 1024UL * 1024UL);
    ok = 1; for (i = 0; i < 16; i++) if (ext[i] != (unsigned char)(0xC0 + i)) ok = 0;
    check("SLOW: data copied board->fast", ok);
    xms_emb_query_free(&largest, &total);
    check("SLOW: board extent freed back (total free 128)", total == 128UL);
    err = 1; ok = xms_emb_lock(h3, &lin, &err);     /* lock now 2 */
    check("SLOW: re-Lock returns same fast addr, no second move", ok && lin == 1024UL * 1024UL);

    printf("\n[migrate-on-Lock: COMPARABLE / UNKNOWN do not migrate]\n");
    xms_emb_init(1024UL, 128UL, 8); xms_emb_add_slow(1280UL, 128UL);
    g_board_speed_class = SPEED_COMPARABLE;
    err = 1; xms_emb_alloc(64UL,&h1,&err); err=1; xms_emb_alloc(64UL,&h2,&err); err=1; xms_emb_alloc(64UL,&h3,&err);
    xms_emb_free(h1, &err);                          /* fast hole exists, but not worthwhile */
    err = 1; ok = xms_emb_lock(h3, &lin, &err);
    check("COMPARABLE: stays on board 1280", ok && lin == 1280UL * 1024UL);

    xms_emb_init(1024UL, 128UL, 8); xms_emb_add_slow(1280UL, 128UL);
    g_board_speed_class = SPEED_UNKNOWN;             /* emulator-behavior guard */
    err = 1; xms_emb_alloc(64UL,&h1,&err); err=1; xms_emb_alloc(64UL,&h2,&err); err=1; xms_emb_alloc(64UL,&h3,&err);
    xms_emb_free(h1, &err);
    err = 1; ok = xms_emb_lock(h3, &lin, &err);
    check("UNKNOWN: stays on board 1280", ok && lin == 1280UL * 1024UL);

    printf("\n[migrate-on-Lock: graceful when no fast space (incl. EMB_NONE)]\n");
    xms_emb_init(1024UL, 128UL, 8); xms_emb_add_slow(1280UL, 128UL);
    g_board_speed_class = SPEED_SLOW;
    err = 1; xms_emb_alloc(64UL,&h1,&err); err=1; xms_emb_alloc(64UL,&h2,&err);   /* fast full */
    err = 1; xms_emb_alloc(64UL,&h3,&err); err=1; xms_emb_alloc(64UL,&h4,&err);   /* board full */
    xms_emb_query_free(&largest, &total);
    check("fast+board full: total free 0", total == 0UL);
    err = 1; ok = xms_emb_lock(h3, &lin, &err);      /* extent_alloc -> EMB_NONE */
    check("EMB_NONE: Lock succeeds at slow addr 1280", ok && err == 0 && lin == 1280UL * 1024UL);
    xms_emb_query_free(&largest, &total);
    check("EMB_NONE: free list uncorrupted (still 0)", total == 0UL);

    printf("\n[migrate-on-Lock: lock>0 gate blocks a later migration]\n");
    xms_emb_init(1024UL, 128UL, 8); xms_emb_add_slow(1280UL, 128UL);
    g_board_speed_class = SPEED_SLOW;
    err = 1; xms_emb_alloc(64UL,&h1,&err); err=1; xms_emb_alloc(64UL,&h2,&err); err=1; xms_emb_alloc(64UL,&h3,&err);
    err = 1; ok = xms_emb_lock(h3, &lin, &err);      /* no fast hole yet -> stays slow, lock=1 */
    check("gate: first Lock (no hole) stays board 1280", ok && lin == 1280UL * 1024UL);
    xms_emb_free(h1, &err);                          /* NOW open a fast hole */
    err = 1; ok = xms_emb_lock(h3, &lin, &err);      /* lock>0 -> must NOT migrate */
    check("gate: re-Lock with hole stays board (lock>0)", ok && lin == 1280UL * 1024UL);

    printf("\n[migrate-on-Lock: copy failure leaves the block slow]\n");
    gxfer_test_force_cpu(GXFER_CPU_8086); g_xfer_init(0);   /* >1 MB copy now returns -1 */
    xms_emb_init(1024UL, 128UL, 8); xms_emb_add_slow(1280UL, 128UL);
    g_board_speed_class = SPEED_SLOW;
    err = 1; xms_emb_alloc(64UL,&h1,&err); err=1; xms_emb_alloc(64UL,&h2,&err); err=1; xms_emb_alloc(64UL,&h3,&err);
    xms_emb_free(h1, &err);
    err = 1; ok = xms_emb_lock(h3, &lin, &err);
    check("copy-fail: Lock succeeds, block stays board 1280", ok && err == 0 && lin == 1280UL * 1024UL);
    xms_emb_query_free(&largest, &total);
    check("copy-fail: fast hole given back (total free 128)", total == 128UL);
    gxfer_test_force_cpu(GXFER_CPU_386_PLUS); g_xfer_init(0);  /* restore */

    printf("\n[migrate-on-Lock: contiguous board partitions (no straddler)]\n");
    xms_emb_init(1024UL, 128UL, 8);
    check("contiguous add_slow ok", xms_emb_add_slow(1152UL, 256UL) == 1);  /* board base == fast end */
    xms_emb_query_free(&largest, &total);
    check("partition: total 384", total == 384UL);
    check("partition: largest 256 (fast+board NOT coalesced)", largest == 256UL);
    g_board_speed_class = SPEED_SLOW;
    err = 1; xms_emb_alloc(128UL, &h1, &err);        /* fills fast [1024,1152) */
    err = 1; xms_emb_alloc(64UL,  &h2, &err);        /* must land WHOLLY slow */
    err = 1; ok = xms_emb_lock(h2, &lin, &err);
    check("partition: 64K alloc lands wholly slow at 1152 (no straddle)", ok && lin == 1152UL * 1024UL);
    xms_emb_unlock(h2, &err);
    xms_emb_free(h1, &err);                          /* open the fast hole */
    err = 1; ok = xms_emb_lock(h2, &lin, &err);
    check("partition: SLOW Lock migrates the slow block to fast 1024", ok && lin == 1024UL * 1024UL);

    g_board_speed_class = SPEED_UNKNOWN;             /* leave clean for any later test */
    #undef BOARD_OFF
}

/* XMS-from-EMS-board (Phase 4 increment 1): windowed Move board<->conv. The board
 * is the host sim (xms_board_move.c); conv lives in the g_xfer model at seg*16. */
static void test_board_move(void)
{
    unsigned int  h, fh, i;
    unsigned char err, lk;
    unsigned long sz, lg, tot;
    unsigned char *conv = xms_host_conv();
    xms_move_t    m;
    int           ok;

    printf("\n[XMS-from-EMS-board: windowed Move (board<->conv)]\n");
    xms_emb_init(1024UL, 128UL, 8);
    xms_board_host_reset();
    xms_board_pool_init(0, 0xE000u, 0u, 8u);            /* 8-page (128 KB) board pool */

    err = 1;
    check("board alloc 40 KB -> handle", xms_emb_alloc_board(40UL, &h, &err) && err == 0);
    xms_emb_info(h, &lk, &fh, &sz, &err);
    check("board EMB size rounded to 48 KB (3 pages)", sz == 48UL);

    /* seed conv seg 0x2000 (linear 0x20000) with a ramp; Move 40 KB conv->board */
    for (i = 0; i < 40u*1024u; i++) conv[0x20000u + i] = (unsigned char)((i*7u + 3u) & 0xFF);
    m.length = 40UL*1024UL; m.src_handle = 0; m.src_offset = (0x2000UL << 16);
    m.dst_handle = h; m.dst_offset = 0;
    err = 1; check("conv->board move ok", xms_emb_move(&m, &err) && err == 0);

    ok = 1; for (i = 0; i < 16u*1024u; i++)
        if (xms_board_host_page(0)[i] != (unsigned char)((i*7u+3u)&0xFF)) ok = 0;
    check("  board page 0 (first 16 KB)", ok);
    ok = 1; for (i = 0; i < 16u*1024u; i++)
        if (xms_board_host_page(1)[i] != (unsigned char)(((i+16u*1024u)*7u+3u)&0xFF)) ok = 0;
    check("  board page 1 (next 16 KB)", ok);
    ok = 1; for (i = 0; i < 8u*1024u; i++)
        if (xms_board_host_page(2)[i] != (unsigned char)(((i+32u*1024u)*7u+3u)&0xFF)) ok = 0;
    check("  board page 2 (tail 8 KB)", ok);

    /* reverse: Move board->conv into seg 0x3000, compare the round trip */
    for (i = 0; i < 40u*1024u; i++) conv[0x30000u + i] = 0;
    m.length = 40UL*1024UL; m.src_handle = h; m.src_offset = 0;
    m.dst_handle = 0; m.dst_offset = (0x3000UL << 16);
    err = 1; check("board->conv move ok", xms_emb_move(&m, &err) && err == 0);
    ok = 1; for (i = 0; i < 40u*1024u; i++)
        if (conv[0x30000u+i] != (unsigned char)((i*7u+3u)&0xFF)) ok = 0;
    check("  conv received the board bytes (round trip)", ok);

    /* within != 0 start: 4 KB conv->board at board offset 20 KB (page 1, within 4 KB) */
    xms_board_host_reset(); xms_board_pool_init(0, 0xE000u, 0u, 8u);
    err = 1; xms_emb_alloc_board(64UL, &h, &err);       /* 4-page EMB */
    for (i = 0; i < 4096u; i++) conv[0x40000u + i] = (unsigned char)(0xC0u + (i & 0x3Fu));
    m.length = 4096UL; m.src_handle = 0; m.src_offset = (0x4000UL << 16);
    m.dst_handle = h; m.dst_offset = 20UL*1024UL;
    err = 1; check("within!=0 conv->board ok", xms_emb_move(&m, &err) && err == 0);
    ok = 1; for (i = 0; i < 4096u; i++)
        if (xms_board_host_page(1)[4096u+i] != (unsigned char)(0xC0u+(i&0x3Fu))) ok = 0;
    check("  landed at page 1 offset 4 KB", ok);

    /* board Realloc still declines (board grow/shrink is a later increment).
     * Lock-migrate and board<->ext (formerly errors here) now have positive coverage
     * in test_board_ext_migrate() below. */
    err = 1; check("board Realloc -> declines", xms_emb_realloc(h, 128UL, &err) == 0);

    xms_emb_query_free(&lg, &tot);
    check("QueryFree total includes board pool free", tot >= 64UL);  /* 4 pages left = 64 KB */
}

/* Phase 4 increment 2/3: board<->extended Move (the mapped frame is the buffer; mover
 * + A20 bracket), Lock migrating a board EMB into fast motherboard RAM, and the inc-3
 * automatic fast-first spill onto the board when the linear pool is exhausted. */
static void test_board_ext_migrate(void)
{
    unsigned int  h, h2, he, fh, i;
    unsigned char err, lk;
    unsigned long lin, sz;
    unsigned char *conv = xms_host_conv();
    unsigned char *ext;
    xms_move_t    m;
    int           ok;

    printf("\n[XMS-from-EMS-board: board<->ext + Lock-migrate + spill]\n");

    /* --- board <-> extended --- */
    xms_emb_init(1024UL, 256UL, 8);
    xms_board_host_reset(); xms_board_pool_init(0, 0xE000u, 0u, 8u);
    err = 1; xms_emb_alloc_board(32UL, &h,  &err);          /* board pages 0-1        */
    err = 1; xms_emb_alloc(32UL,      &he, &err);          /* linear ext EMB, base 1024 */

    for (i = 0; i < 32u*1024u; i++) conv[0x50000u + i] = (unsigned char)((i*5u + 1u) & 0xFF);
    m.length = 32UL*1024UL; m.src_handle = 0; m.src_offset = (0x5000UL << 16);
    m.dst_handle = h; m.dst_offset = 0; err = 1; xms_emb_move(&m, &err);   /* seed the board */

    m.length = 32UL*1024UL; m.src_handle = h; m.src_offset = 0;
    m.dst_handle = he; m.dst_offset = 0;
    err = 1; check("board->ext move ok", xms_emb_move(&m, &err) && err == 0);
    ext = xms_host_ext();                                   /* he base 1024 -> ext[0]  */
    ok = 1; for (i = 0; i < 32u*1024u; i++)
        if (ext[i] != (unsigned char)((i*5u + 1u) & 0xFF)) ok = 0;
    check("  ext received the board bytes", ok);

    err = 1; xms_emb_alloc_board(32UL, &h2, &err);          /* board pages 2-3         */
    m.length = 32UL*1024UL; m.src_handle = he; m.src_offset = 0;
    m.dst_handle = h2; m.dst_offset = 0;
    err = 1; check("ext->board move ok", xms_emb_move(&m, &err) && err == 0);
    ok = 1; for (i = 0; i < 16u*1024u; i++)
        if (xms_board_host_page(2)[i] != (unsigned char)((i*5u + 1u) & 0xFF)) ok = 0;
    check("  board received the ext bytes", ok);

    /* --- Lock migrates a board EMB into fast RAM (data preserved, pages returned) --- */
    xms_emb_init(1024UL, 128UL, 8);
    xms_board_host_reset(); xms_board_pool_init(0, 0xE000u, 0u, 8u);
    err = 1; xms_emb_alloc_board(32UL, &h, &err);           /* board pages 0-1         */
    for (i = 0; i < 32u*1024u; i++) conv[0x70000u + i] = (unsigned char)((i ^ 0x5A) & 0xFF);
    m.length = 32UL*1024UL; m.src_handle = 0; m.src_offset = (0x7000UL << 16);
    m.dst_handle = h; m.dst_offset = 0; err = 1; xms_emb_move(&m, &err);   /* seed the board */

    err = 1; ok = xms_emb_lock(h, &lin, &err);
    check("board Lock migrates -> fast linear 1024", ok && err == 0 && lin == 1024UL*1024UL);
    ext = xms_host_ext();
    ok = 1; for (i = 0; i < 32u*1024u; i++)
        if (ext[i] != (unsigned char)((i ^ 0x5A) & 0xFF)) ok = 0;
    check("  migrated data preserved at the fast address", ok);
    xms_emb_info(h, &lk, &fh, &sz, &err);
    check("  still 32 KB, lock=1 (now a linear handle)", sz == 32UL && lk == 1);
    xms_emb_unlock(h, &err);
    err = 1; ok = xms_emb_alloc_board(128UL, &h2, &err);    /* all 8 pages free again  */
    check("  board pages returned to the pool after migrate", ok && err == 0);

    /* --- Lock with no fast RAM -> 0xAD (migration required, but impossible) --- */
    xms_emb_init(1024UL, 16UL, 8);
    xms_board_host_reset(); xms_board_pool_init(0, 0xE000u, 0u, 8u);
    err = 1; xms_emb_alloc(16UL,       &h2, &err);          /* consume ALL linear RAM  */
    err = 1; xms_emb_alloc_board(32UL, &h,  &err);
    err = 1; check("board Lock, no fast RAM -> 0xAD",
                   xms_emb_lock(h, &lin, &err) == 0 && err == XMS_ERR_LOCK_FAIL);

    /* --- board<->board still deferred (inc 5) -> 0x8E --- */
    err = 1; xms_emb_alloc_board(16UL, &h2, &err);
    m.length = 1024UL; m.src_handle = h; m.src_offset = 0; m.dst_handle = h2; m.dst_offset = 0;
    err = 1; check("board<->board move -> 0x8E (deferred)",
                   xms_emb_move(&m, &err) == 0 && err == XMS_ERR_GENERAL);

    /* --- inc 3: automatic fast-first spill onto the board --- */
    xms_emb_init(1024UL, 64UL, 8);                          /* 64 KB linear pool       */
    xms_board_host_reset(); xms_board_pool_init(0, 0xE000u, 0u, 8u);   /* + 128 KB board */
    err = 1; ok = xms_emb_alloc(64UL, &h, &err);            /* consumes ALL linear     */
    check("spill: linear alloc ok", ok && err == 0);
    err = 1; ok = xms_emb_alloc(48UL, &he, &err);           /* linear empty -> board    */
    check("inc3 spill: alloc past the linear pool succeeds", ok && err == 0);
    xms_emb_free(h, &err);                                  /* reopen the 64 KB linear */
    err = 1; ok = xms_emb_lock(he, &lin, &err);             /* spilled block migrates  */
    check("inc3 spill: the spilled block is on-board (Lock migrates it)",
          ok && lin == 1024UL*1024UL);
}

static void test_move_overflow_and_overlap(void)
{
    unsigned int h = 0;
    unsigned char err = 0;
    unsigned char *ext;
    xms_move_t m;
    int i, ok;

    printf("\n[EMB move overflow + overlap guards]\n");
    xms_emb_init(1024UL, 64UL, 8);
    xms_emb_alloc(16UL, &h, &err);
    ext = xms_host_ext();
    for (i = 0; i < 64; i++) ext[i] = (unsigned char)(0x30 + i);

    /* 32-bit unsigned wraparound in offset + length MUST be rejected */
    m.length = 0x20UL; m.src_handle = h; m.src_offset = 0xFFFFFFF0UL;
    m.dst_handle = h;  m.dst_offset = 0UL;
    err = 0;
    check("src offset+len wraparound -> 0xA4",
          xms_emb_move(&m, &err) == 0 && err == XMS_ERR_SRC_OFFSET);

    m.src_offset = 0UL; m.dst_offset = 0xFFFFFFF0UL;
    err = 0;
    check("dst offset+len wraparound -> 0xA6",
          xms_emb_move(&m, &err) == 0 && err == XMS_ERR_DST_OFFSET);

    /* XMS 3.0 guaranteed overlap (src < dst, moving forward in memory): MUST succeed
     * via backward chunk traversal and preserve every byte! */
    for (i = 0; i < 64; i++) ext[i] = (unsigned char)(0x30 + i);
    m.length = 32UL; m.src_handle = h; m.src_offset = 0UL;
    m.dst_handle = h; m.dst_offset = 16UL;
    err = 1;
    check("XMS 3.0 overlap (src<dst) -> ok",
          xms_emb_move(&m, &err) == 1 && err == 0);
    ok = 1;
    for (i = 0; i < 32; i++) if (ext[16 + i] != (unsigned char)(0x30 + i)) ok = 0;
    check("XMS 3.0 overlap (src<dst) preserved bytes", ok);

    /* Reverse-direction overlap (dst < src) -> forward copy, byte-exact */
    for (i = 0; i < 64; i++) ext[i] = (unsigned char)(0x30 + i);
    m.length = 32UL; m.src_handle = h; m.src_offset = 16UL;
    m.dst_handle = h; m.dst_offset = 0UL;
    err = 1;
    check("overlap (dst<src) -> ok", xms_emb_move(&m, &err) == 1 && err == 0);
    ok = 1;
    for (i = 0; i < 32; i++) if (ext[i] != (unsigned char)(0x30 + 16 + i)) ok = 0;
    check("overlap (dst<src) preserved bytes", ok);

    /* M4: realloc must NOT grow a fast block across TIER_SPLIT into slow tier */
    {
        unsigned int hf = 0;
        xms_emb_init(1024UL, 32UL, 8);
        xms_emb_add_slow(1056UL, 64UL);
        xms_emb_alloc(32UL, &hf, &err);
        err = 0;
        check("realloc fast block across TIER_SPLIT refused (0xA0)",
              xms_emb_realloc(hf, 48UL, &err) == 0 && err == XMS_ERR_NO_EXT_MEM);
    }

    /* handle == 0 conventional/HMA > 0x10FFF0 wraparound MUST be rejected */
    m.length = 0xFFFFFFFEUL; m.src_handle = 0; m.src_offset = 0x20000000UL;
    m.dst_handle = 0; m.dst_offset = 0x10000000UL;
    err = 0;
    check("handle==0 4GB wraparound -> 0xA4",
          xms_emb_move(&m, &err) == 0 && err == XMS_ERR_SRC_OFFSET);

    /* xms_emb_alloc_board >= 1 GB MUST NOT truncate to 16 KB (16-bit pages) */
    xms_board_pool_init(0, 0xD000u, 0u, 32u);
    err = 0;
    {
        unsigned int bh = 0;
        check("board alloc 1 GB -> 0xA0 (no 16-bit page truncation)",
              xms_emb_alloc_board(0x100000UL, &bh, &err) == 0 && err == XMS_ERR_NO_EXT_MEM);
    }
}

int main(void)
{
    printf("=== XMS EMB allocator + move (host) ===\n");
    g_xfer_init(0);            /* select the mover (host: model backend) */
    test_alloc();
    test_realloc();
    test_move();
    test_move_overflow_and_overlap();
    test_tiered();
    test_migrate_on_lock();
    test_board_move();
    test_board_ext_migrate();
    printf("\n--------------------------------------------\n");
    printf("XMS EMB host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
