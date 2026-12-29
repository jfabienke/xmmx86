/*============================================================================
 * dma_probe.c - INIT-time DMA-reachability probe (see dma_probe.h)
 *
 * Target: programs the 8237 for an 8-bit memory-to-memory transfer (channel 0
 * source -> channel 1 destination) of DMA_N bytes, software-requested, and polls
 * for terminal count. Mem-to-mem is the cleanest reachability test: it writes
 * KNOWN bytes to the block via a real DMA bus cycle, so the CPU read-back is an
 * unambiguous "did DMA reach here". Channels 0/1 are BIOS-default-idle at
 * CONFIG.SYS init; we mask them during programming and restore them masked, and
 * touch no channel state we cannot put back (mode/command are write-only, so we
 * only ever leave them at the standard idle values). If a machine lacks mem-to-
 * mem, the positive control fails and the gate disables itself (fail-open).
 *
 * Host: a byte-addressed 8237 model with an optional DMA-dark window and a
 * "mem-to-mem unsupported" switch, so the accept/reject + self-calibration logic
 * is unit-testable off-target (test_dma_probe.c).
 *============================================================================*/

#include "dma_probe.h"

#define DMA_N       16          /* bytes per probe transfer */
#define DMA_SIG     0xA5        /* signature byte DMA writes into the block */

static unsigned long g_src_phys;
static unsigned long g_ctl_phys;
static int           g_calibrated;
static int           g_gate_on;    /* 1 = DMA test trusted; 0 = fail-open */

/*--- low-level seam (target 8237 + far mem / host sim) ---------------------*/
static void dma_poke(unsigned long phys, unsigned char v);   /* CPU-fill DMA_N bytes */
static int  dma_peek(unsigned long phys, unsigned char v);   /* CPU-verify DMA_N == v */
static int  dma_xfer(unsigned long src, unsigned long dst);  /* 8237 mem->mem; 1 = TC ok */

/*--- probe core ------------------------------------------------------------*/

/* Can a DMA cycle write DMA_N bytes to dst_phys? Pre-clear the destination,
 * DMA-copy the signature source over it, and check the signature arrived. */
static int dma_reaches(unsigned long dst_phys)
{
    dma_poke(g_src_phys, DMA_SIG);      /* source holds the signature */
    dma_poke(dst_phys, (unsigned char)~DMA_SIG);  /* dest pre-set to NOT-signature */
    if (!dma_xfer(g_src_phys, dst_phys))
        return 0;                       /* terminal count never arrived */
    return dma_peek(dst_phys, DMA_SIG);
}

void dma_probe_init(unsigned long src_phys, unsigned long ctl_phys)
{
    g_src_phys   = src_phys;
    g_ctl_phys   = ctl_phys;
    g_calibrated = 0;
    g_gate_on    = 0;
}

int dma_probe_calibrate(void)
{
    g_calibrated = 1;
    g_gate_on = dma_reaches(g_ctl_phys);   /* known-good conventional RAM */
    return g_gate_on;
}

int dma_block_reachable(unsigned int seg)
{
    if (!g_calibrated) dma_probe_calibrate();
    if (!g_gate_on) return 1;              /* untrusted -> fail-open */
    return dma_reaches((unsigned long)seg << 4);
}

/*==========================================================================*/
#if defined(__WATCOMC__)
/*--- target: real 8237 + far memory ---------------------------------------*/
#include <i86.h>
#include <conio.h>

/* 8237 (controller #1) ports */
#define DMA_STAT    0x08    /* R: status  W: command                          */
#define DMA_REQ     0x09    /* W: request register                            */
#define DMA_MASK    0x0A    /* W: single mask (bits1:0=chan, bit2=set)         */
#define DMA_MODE    0x0B    /* W: mode                                         */
#define DMA_FF      0x0C    /* W: clear byte-pointer flip-flop                 */
#define DMA_CH0_ADDR 0x00
#define DMA_CH0_CNT  0x01
#define DMA_CH1_ADDR 0x02
#define DMA_CH1_CNT  0x03
#define DMA_CH0_PAGE 0x87
#define DMA_CH1_PAGE 0x83

static void dma_poke(unsigned long phys, unsigned char v)
{
    unsigned char far *p = (unsigned char far *)MK_FP((unsigned)(phys >> 4), (unsigned)(phys & 0x0F));
    int i;
    for (i = 0; i < DMA_N; i++) p[i] = v;
}
static int dma_peek(unsigned long phys, unsigned char v)
{
    unsigned char far *p = (unsigned char far *)MK_FP((unsigned)(phys >> 4), (unsigned)(phys & 0x0F));
    int i;
    for (i = 0; i < DMA_N; i++) if (p[i] != v) return 0;
    return 1;
}

static unsigned int dp_irq_save_cli(void);
#pragma aux dp_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void dp_irq_restore(unsigned int f);
#pragma aux dp_irq_restore = "push ax" "popf" parm [ax];

static int dma_xfer(unsigned long src, unsigned long dst)
{
    volatile unsigned char far *dstp = (volatile unsigned char far *)MK_FP((unsigned)(dst >> 4), (unsigned)(dst & 0x0F));
    unsigned int  n = DMA_N - 1;
    unsigned int  guard, flags;
    int           done = 0;

    /* Hold CLI across the 16-byte probe + completion wait + cleanup.
     * NEVER read DMA_STAT (port 0x08), which destructively clears terminal-count
     * flags for ALL four 8237 channels (e.g. floppy ch2 - HR10)! Instead poll
     * the last destination byte in memory (pre-seeded to ~DMA_SIG by caller)
     * for a short bounded window (~4096 iterations). */
    flags = dp_irq_save_cli();
    outp(DMA_MASK, 0x04);              /* mask ch0 */
    outp(DMA_MASK, 0x05);              /* mask ch1 */
    outp(DMA_REQ,  0x00);              /* clear any stale ch0 request */
    outp(DMA_FF,   0x00);              /* clear flip-flop */
    outp(DMA_MODE, 0x88);              /* ch0: block, read  (source)     */
    outp(DMA_MODE, 0x85);              /* ch1: block, write (destination) */
    outp(DMA_STAT, 0x01);              /* command: enable memory-to-memory */
    outp(DMA_FF,   0x00);
    outp(DMA_CH0_ADDR, (unsigned char)(src & 0xFF));       /* source addr */
    outp(DMA_CH0_ADDR, (unsigned char)((src >> 8) & 0xFF));
    outp(DMA_CH0_PAGE, (unsigned char)((src >> 16) & 0xFF));
    outp(DMA_CH1_ADDR, (unsigned char)(dst & 0xFF));       /* dest addr   */
    outp(DMA_CH1_ADDR, (unsigned char)((dst >> 8) & 0xFF));
    outp(DMA_CH1_PAGE, (unsigned char)((dst >> 16) & 0xFF));
    outp(DMA_CH0_CNT, (unsigned char)(n & 0xFF));          /* ch0 count = N-1 */
    outp(DMA_CH0_CNT, (unsigned char)((n >> 8) & 0xFF));
    outp(DMA_CH1_CNT, (unsigned char)(n & 0xFF));          /* ch1 count = N-1 (required!) */
    outp(DMA_CH1_CNT, (unsigned char)((n >> 8) & 0xFF));
    outp(DMA_MASK, 0x00);              /* unmask ch0 */
    outp(DMA_MASK, 0x01);              /* unmask ch1 (required for mem-to-mem TC!) */
    outp(DMA_REQ,  0x04);              /* software request ch0 */

    for (guard = 0; guard < 4096u; guard++) {
        if (dstp[DMA_N - 1] == DMA_SIG) { done = 1; break; }
    }

    outp(DMA_REQ,  0x00);              /* explicitly clear software request (incl. timeout!) */
    outp(DMA_MASK, 0x04);              /* re-mask ch0 */
    outp(DMA_MASK, 0x05);              /* re-mask ch1 */
    outp(DMA_FF,   0x00);              /* leave flip-flop clean */
    outp(DMA_STAT, 0x00);              /* command: disable mem-to-mem (idle) */
    dp_irq_restore(flags);

    return done;
}

#else
/*--- host: byte-addressed 8237 model --------------------------------------*/
#include <stdlib.h>
#include <string.h>

#define DMA_SIM_SPAN 0x110000UL     /* 1 MB + UMA, indexed by physical address */
static unsigned char *sim_mem;
static int            sim_mem2mem = 1;
static unsigned long  sim_dark_lo, sim_dark_hi;   /* [lo,hi) DMA-unreachable */

static void sim_ensure(void)
{
    if (!sim_mem) { sim_mem = (unsigned char *)malloc(DMA_SIM_SPAN); if (sim_mem) memset(sim_mem, 0, DMA_SIM_SPAN); }
}

static void dma_poke(unsigned long phys, unsigned char v)   /* CPU always reaches */
{
    int i; sim_ensure();
    for (i = 0; i < DMA_N; i++) if (phys + i < DMA_SIM_SPAN) sim_mem[phys + i] = v;
}
static int dma_peek(unsigned long phys, unsigned char v)
{
    int i; sim_ensure();
    for (i = 0; i < DMA_N; i++) if (phys + i >= DMA_SIM_SPAN || sim_mem[phys + i] != v) return 0;
    return 1;
}
static int dma_xfer(unsigned long src, unsigned long dst)
{
    int i; sim_ensure();
    if (!sim_mem2mem) return 1;        /* TC comes, but no bytes move */
    for (i = 0; i < DMA_N; i++) {
        unsigned long d = dst + i;
        if (d >= sim_dark_lo && d < sim_dark_hi) continue;   /* DMA can't write here */
        if (d < DMA_SIM_SPAN && src + i < DMA_SIM_SPAN) sim_mem[d] = sim_mem[src + i];
    }
    return 1;
}

void dma_sim_reset(void)
{
    sim_ensure();
    if (sim_mem) memset(sim_mem, 0, DMA_SIM_SPAN);
    sim_mem2mem = 1; sim_dark_lo = 0; sim_dark_hi = 0;
}
void dma_sim_set_mem2mem(int supported) { sim_mem2mem = supported ? 1 : 0; }
void dma_sim_set_unreachable(unsigned int seg_lo, unsigned int seg_hi)
{
    sim_dark_lo = (unsigned long)seg_lo << 4;
    sim_dark_hi = (unsigned long)seg_hi << 4;
}
#endif
