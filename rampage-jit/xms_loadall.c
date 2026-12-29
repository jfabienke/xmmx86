/*============================================================================
 * xms_loadall.c - 286 LOADALL buffer construction (host byte-verifiable)
 *
 * Builds the move-specific fields of the 102-byte LOADALL buffer and decomposes
 * a transfer into <=64 KB chunks. The actual LOADALL execution lives in
 * loadall.asm; loadall_xfer() (DOS only) ties them together.
 *============================================================================*/

#include "xms_loadall.h"

#if defined(__WATCOMC__)
#include <dos.h>             /* FP_SEG / FP_OFF */
#include <string.h>          /* memset */
#endif

void loadall_put_desc(unsigned char *buf, int off,
                      unsigned long base24, unsigned char access, unsigned int limit)
{
    buf[off + 0] = (unsigned char)(base24 & 0xFFUL);
    buf[off + 1] = (unsigned char)((base24 >> 8) & 0xFFUL);
    buf[off + 2] = (unsigned char)((base24 >> 16) & 0xFFUL);
    buf[off + 3] = access;
    buf[off + 4] = (unsigned char)(limit & 0xFFu);
    buf[off + 5] = (unsigned char)((limit >> 8) & 0xFFu);
}

void loadall_build_move(unsigned char *buf, unsigned long ds_base,
                        unsigned long es_base, unsigned int words)
{
    loadall_put_desc(buf, LOADALL_OFF_ES_DESC, es_base, LOADALL_ACCESS_DATA, 0xFFFFu);
    loadall_put_desc(buf, LOADALL_OFF_DS_DESC, ds_base, LOADALL_ACCESS_DATA, 0xFFFFu);
    buf[LOADALL_OFF_DI + 0] = 0;
    buf[LOADALL_OFF_DI + 1] = 0;
    buf[LOADALL_OFF_SI + 0] = 0;
    buf[LOADALL_OFF_SI + 1] = 0;
    buf[LOADALL_OFF_CX + 0] = (unsigned char)(words & 0xFFu);
    buf[LOADALL_OFF_CX + 1] = (unsigned char)((words >> 8) & 0xFFu);
}

#ifndef XMM_ENGINE
unsigned long loadall_chunk_bytes(unsigned long remaining)
{
    if (remaining >= 0x10000UL) return 0x10000UL;   /* one rep movsw <= 64 KB */
    return remaining;
}
#endif

#if defined(__WATCOMC__)
static unsigned int la_irq_save_cli(void);
#pragma aux la_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void la_irq_restore(unsigned int f);
#pragma aux la_irq_restore = "push ax" "popf" parm [ax];

/* Static DGROUP buffers (safe under CLI, removes 134 B from 286 stack frames
 * so worst-case 286 Move stays well below the 512 B XMS stack slot -- CR2!). */
static unsigned char la_sb[2];
static unsigned char la_db[2];
static unsigned char la_buf[LOADALL_BUF_SIZE];
static unsigned char la_bounce[32];

static int overlaps_0800(unsigned long base, unsigned long len)
{
    return (base < 0x0866UL && base + len > 0x0800UL);
}

static int loadall_xfer_raw(unsigned long dst_lin, unsigned long src_lin, unsigned long len)
{
    while (len >= 2UL) {
        /* <= 4 KB chunks keep CLI+NMI-mask latency tiny (~20 us on 286, HR4). */
        unsigned long chunk = (len > 4096UL) ? 4096UL : (len & ~1UL);
        unsigned int  words = (unsigned int)(chunk >> 1);
        unsigned int  flags = la_irq_save_cli();
        memset(la_buf, 0, sizeof la_buf);
        loadall_build_move(la_buf, src_lin, dst_lin, words);
        loadall_move(la_buf);                       /* asm: overlay ctx, LOADALL, movsw */
        la_irq_restore(flags);
        src_lin += chunk;
        dst_lin += chunk;
        len     -= chunk;
    }
    if (len == 1UL) {
        unsigned long s_base = (src_lin > 0UL && (src_lin & 0xFFFFUL) == 0xFFFFUL)
                               ? (src_lin - 1UL) : src_lin;
        unsigned long d_base = (dst_lin > 0UL && (dst_lin & 0xFFFFUL) == 0xFFFFUL)
                               ? (dst_lin - 1UL) : dst_lin;
        unsigned int  s_idx  = (unsigned int)(src_lin - s_base);
        unsigned int  d_idx  = (unsigned int)(dst_lin - d_base);
        unsigned long s_lin  = ((unsigned long) FP_SEG((void __far *) la_sb) << 4) +
                               (unsigned long) FP_OFF((void __far *) la_sb);
        unsigned long d_lin  = ((unsigned long) FP_SEG((void __far *) la_db) << 4) +
                               (unsigned long) FP_OFF((void __far *) la_db);
        unsigned int  flags  = la_irq_save_cli();

        memset(la_buf, 0, sizeof la_buf);
        loadall_build_move(la_buf, s_base, s_lin, 1u);
        loadall_move(la_buf);
        memset(la_buf, 0, sizeof la_buf);
        loadall_build_move(la_buf, d_base, d_lin, 1u);
        loadall_move(la_buf);
        la_db[d_idx] = la_sb[s_idx];
        memset(la_buf, 0, sizeof la_buf);
        loadall_build_move(la_buf, d_lin, d_base, 1u);
        loadall_move(la_buf);
        la_irq_restore(flags);
    }
    return 0;
}

int loadall_xfer(unsigned long dst_lin, unsigned long src_lin, unsigned long len)
{
    /* 286 LOADALL is strictly 24-bit (16 MB ceiling); refuse wrapping spans. */
    if (len > 0x1000000UL || src_lin > 0x1000000UL - len ||
        dst_lin > 0x1000000UL - len) {
        return -1;
    }
    if (len == 0UL) return 0;

    /* Physical 0x0800..0x0865 is overwritten during loadall_move() and then
     * restored afterward. If either endpoint overlaps 0x0800..0x0865, bounce
     * through static DGROUP la_bounce[32] under CLI. */
    if (!overlaps_0800(src_lin, len) && !overlaps_0800(dst_lin, len))
        return loadall_xfer_raw(dst_lin, src_lin, len);

    while (len > 0UL) {
        unsigned int  n = (len > 32UL) ? 32u : (unsigned int)len;
        unsigned long b_lin = ((unsigned long) FP_SEG((void __far *) la_bounce) << 4) +
                              (unsigned long) FP_OFF((void __far *) la_bounce);
        unsigned int  i, flags = la_irq_save_cli();
        int sov = overlaps_0800(src_lin, n);
        int dov = overlaps_0800(dst_lin, n);

        if (sov) {
            const unsigned char __far *sp = (const unsigned char __far *)
                MK_FP((unsigned int)(src_lin >> 4), (unsigned int)(src_lin & 0x0Fu));
            for (i = 0; i < n; i++) la_bounce[i] = sp[i];
        } else {
            loadall_xfer_raw(b_lin, src_lin, n);
        }
        if (dov) {
            unsigned char __far *dp = (unsigned char __far *)
                MK_FP((unsigned int)(dst_lin >> 4), (unsigned int)(dst_lin & 0x0Fu));
            for (i = 0; i < n; i++) dp[i] = la_bounce[i];
        } else {
            loadall_xfer_raw(dst_lin, b_lin, n);
        }
        la_irq_restore(flags);
        src_lin += n;
        dst_lin += n;
        len     -= n;
    }
    return 0;
}
#endif
