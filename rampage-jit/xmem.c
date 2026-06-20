/*============================================================================
 * xmem.c - DMA/packet access primitives, implemented over g_xfer
 *
 * The CPU-side xmem/xpkt accessors from dma.h are thin wrappers around the
 * g_xfer substrate: a conventional far pointer becomes a linear address and the
 * transfer rides whatever mover g_xfer selected (INT 15h/87h, 286 LOADALL, or
 * 386 unreal). This is the DMA half of "one substrate beneath every mover."
 *
 * Host-buildable: a conventional far pointer is modelled as an offset into the
 * g_xfer model memory, so the round trips are verifiable off-target.
 *============================================================================*/

#include "dma.h"
#include "gxfer.h"

#if defined(__WATCOMC__)
#include <dos.h>                         /* FP_SEG / FP_OFF */
#endif

/* conventional far pointer -> 24-bit linear address */
static uint32_t conv_lin(const void __far *p)
{
#if defined(__WATCOMC__)
    return ((uint32_t) FP_SEG(p) << 4) + (uint32_t) FP_OFF(p);
#else
    return (uint32_t)((const unsigned char *) p - gxfer_test_mem());
#endif
}

/*--- bulk copies: conventional <-> extended ---------------------------------*/
void xmem_copy_to_low(void __far *dst, uint32_t src_phys, uint16_t len)
{
    g_xfer_copy_lin(conv_lin(dst), src_phys, (uint32_t) len);     /* ext -> conv */
}

void xmem_copy_from_low(uint32_t dst_phys, const void __far *src, uint16_t len)
{
    g_xfer_copy_lin(dst_phys, conv_lin(src), (uint32_t) len);     /* conv -> ext */
}

/*--- scalar accessors (small bounce through a conventional word) -------------*/
uint16_t xmem_read16(uint32_t phys)
{
#if defined(__WATCOMC__)
    unsigned char b2[2];
    g_xfer_copy_lin(conv_lin(b2), phys, 2UL);
    return (uint16_t)(b2[0] | ((uint16_t) b2[1] << 8));
#else
    unsigned char *m = gxfer_test_mem();
    g_xfer_copy_lin(0x10UL, phys, 2UL);             /* scratch at linear 0x10 */
    return (uint16_t)(m[0x10] | ((uint16_t) m[0x11] << 8));
#endif
}

void xmem_write16(uint32_t phys, uint16_t value)
{
#if defined(__WATCOMC__)
    unsigned char b2[2];
    b2[0] = (unsigned char)(value & 0xFF);
    b2[1] = (unsigned char)(value >> 8);
    g_xfer_copy_lin(phys, conv_lin(b2), 2UL);
#else
    unsigned char *m = gxfer_test_mem();
    m[0x10] = (unsigned char)(value & 0xFF);
    m[0x11] = (unsigned char)(value >> 8);
    g_xfer_copy_lin(phys, 0x10UL, 2UL);
#endif
}

/*--- packet-handle accessors (payload at pkt->phys) -------------------------*/
uint16_t xpkt_get_u16(const xpkt_t *p, uint16_t off)
{
    return xmem_read16(p->phys + off);
}

void xpkt_read(void __far *dst, const xpkt_t *p, uint16_t off, uint16_t len)
{
    g_xfer_copy_lin(conv_lin(dst), p->phys + off, (uint32_t) len);
}

void xpkt_write(xpkt_t *p, uint16_t off, const void __far *src, uint16_t len)
{
    g_xfer_copy_lin(p->phys + off, conv_lin(src), (uint32_t) len);
}
