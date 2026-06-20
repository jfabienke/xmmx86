/*============================================================================
 * test_xmem.c - host test: DMA xmem/xpkt primitives over g_xfer
 *
 * Verifies the DMA half of the unified substrate: packet write/read, the scalar
 * 16-bit accessors, and the bulk conventional<->extended copies all round-trip
 * correctly through g_xfer's model memory (conventional far pointers modelled as
 * offsets into it).
 *
 * Build: cc -std=c89 -o t gxfer.c xmem.c test_xmem.c
 *============================================================================*/

#include <stdio.h>
#include "dma.h"
#include "gxfer.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

int main(void)
{
    unsigned char *m;
    xpkt_t         pkt;
    void __far    *src_far;
    void __far    *dst_far;
    uint32_t       ext = 0x100000UL;     /* a 1 MB-based packet buffer */
    int            i, ok;

    printf("=== DMA xmem/xpkt primitives over g_xfer (host) ===\n\n");
    g_xfer_init(0);
    m = gxfer_test_mem();

    src_far = (void __far *)(m + 0x800);  /* conventional windows in the model */
    dst_far = (void __far *)(m + 0x0C00);

    pkt.phys = ext; pkt.len = 0; pkt.headroom = 0; pkt.tailroom = 0;
    pkt.pool_id = 0; pkt.flags = 0; pkt.state = 0;

    for (i = 0; i < 64; i++) { m[0x800 + i] = (unsigned char)(0x20 + i); m[0x0C00 + i] = 0; }
    xpkt_write(&pkt, 0, src_far, 64);
    ok = 1; for (i = 0; i < 64; i++) if (m[ext + i] != (unsigned char)(0x20 + i)) ok = 0;
    check("xpkt_write conv -> ext", ok);

    xpkt_read(dst_far, &pkt, 0, 64);
    ok = 1; for (i = 0; i < 64; i++) if (m[0x0C00 + i] != (unsigned char)(0x20 + i)) ok = 0;
    check("xpkt_read ext -> conv (round trip)", ok);

    xmem_write16(ext + 100, 0xBEEFu);
    check("xmem_write16 / xmem_read16 round trip", xmem_read16(ext + 100) == 0xBEEFu);
    check("xpkt_get_u16 reads the same word",      xpkt_get_u16(&pkt, 100) == 0xBEEFu);

    for (i = 0; i < 32; i++) m[0x800 + i] = (unsigned char)(0xA0 + i);
    xmem_copy_from_low(ext + 200, src_far, 32);
    for (i = 0; i < 32; i++) m[0x0C00 + i] = 0;
    xmem_copy_to_low(dst_far, ext + 200, 32);
    ok = 1; for (i = 0; i < 32; i++) if (m[0x0C00 + i] != (unsigned char)(0xA0 + i)) ok = 0;
    check("xmem_copy_from_low / xmem_copy_to_low round trip", ok);

    printf("\n--------------------------------------------\n");
    printf("DMA xmem host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
