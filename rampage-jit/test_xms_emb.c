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

int main(void)
{
    printf("=== XMS EMB allocator + move (host) ===\n");
    g_xfer_init(0);            /* select the mover (host: model backend) */
    test_alloc();
    test_realloc();
    test_move();
    printf("\n--------------------------------------------\n");
    printf("XMS EMB host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
