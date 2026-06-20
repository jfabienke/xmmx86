/*============================================================================
 * test_loadall.c - host test: 286 LOADALL buffer construction
 *
 * Byte-verifies the move-buffer builder and descriptor-cache encoding (the
 * error-prone, host-checkable part of the LOADALL mover) and the chunk planner.
 * The LOADALL execution itself (loadall.asm) is validated on 86Box at packaging.
 *
 * Build: cc -std=c89 -o t xms_loadall.c test_loadall.c
 *============================================================================*/

#include <stdio.h>
#include <string.h>
#include "xms_loadall.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

static unsigned int w(const unsigned char *b, int off)
{
    return (unsigned int) b[off] | ((unsigned int) b[off + 1] << 8);
}

int main(void)
{
    unsigned char buf[LOADALL_BUF_SIZE];

    printf("=== 286 LOADALL buffer construction (host) ===\n\n");

    printf("[descriptor-cache encoding]\n");
    memset(buf, 0xCC, sizeof buf);
    loadall_put_desc(buf, 0, 0x234000UL, LOADALL_ACCESS_DATA, 0xFFFFu);
    check("base[0:15]  byte 0/1 == 00 40", buf[0] == 0x00 && buf[1] == 0x40);
    check("base[16:23] byte 2    == 23",   buf[2] == 0x23);
    check("access      byte 3    == 93",   buf[3] == 0x93);
    check("limit       byte 4/5  == FFFF", buf[4] == 0xFF && buf[5] == 0xFF);

    printf("\n[move buffer: src=0x100000 -> dst=0x234000, 0x300 words]\n");
    memset(buf, 0, sizeof buf);
    loadall_build_move(buf, 0x100000UL, 0x234000UL, 0x300u);

    check("ES cache base == 0x234000",
          buf[LOADALL_OFF_ES_DESC] == 0x00 && buf[LOADALL_OFF_ES_DESC + 1] == 0x40 &&
          buf[LOADALL_OFF_ES_DESC + 2] == 0x23);
    check("ES cache access == 0x93",  buf[LOADALL_OFF_ES_DESC + 3] == 0x93);
    check("ES cache limit  == 0xFFFF",
          buf[LOADALL_OFF_ES_DESC + 4] == 0xFF && buf[LOADALL_OFF_ES_DESC + 5] == 0xFF);

    check("DS cache base == 0x100000",
          buf[LOADALL_OFF_DS_DESC] == 0x00 && buf[LOADALL_OFF_DS_DESC + 1] == 0x00 &&
          buf[LOADALL_OFF_DS_DESC + 2] == 0x10);

    check("SI == 0",  w(buf, LOADALL_OFF_SI) == 0);
    check("DI == 0",  w(buf, LOADALL_OFF_DI) == 0);
    check("CX == 0x300 (word count)", w(buf, LOADALL_OFF_CX) == 0x300u);

    printf("\n[chunk planner]\n");
    check("128 KB -> 64 KB chunk",  loadall_chunk_bytes(0x20000UL) == 0x10000UL);
    check("exactly 64 KB chunk",    loadall_chunk_bytes(0x10000UL) == 0x10000UL);
    check("4 KB -> 4 KB chunk",     loadall_chunk_bytes(0x1000UL)  == 0x1000UL);
    check("1600 B -> 1600 B chunk", loadall_chunk_bytes(1600UL)    == 1600UL);

    printf("\n--------------------------------------------\n");
    printf("LOADALL buffer tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
