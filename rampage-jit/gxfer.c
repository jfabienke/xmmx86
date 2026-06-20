/*============================================================================
 * gxfer.c - g_xfer transfer substrate: CPU dispatch + linear/far cores
 *
 * Host build: the copy runs over a model memory array so the verifier exercises
 * every length/boundary case off-target. DOS build: dispatches to the 286
 * LOADALL mover (xms_loadall), the 386 unreal-mode mover (unreal.asm), or an
 * 8086 segmented (huge-pointer) conventional copy.
 *============================================================================*/

#include "gxfer.h"

#if defined(__WATCOMC__)
#include <dos.h>                         /* MK_FP / FP_SEG / FP_OFF */
#include "xms_loadall.h"                 /* loadall_xfer (286), ck_cpu_type */
extern int g_xfer_unreal(const gxfer_op_t *op);   /* unreal.asm (386+) */
#endif

/*--- selected backend state ------------------------------------------------*/
static gxfer_cpu_t g_cpu   = GXFER_CPU_386_PLUS;
static unsigned    g_flags = 0;
static const char *g_name  = "?";

/*--- 386 unreal-mode flat GDT (host byte-verifiable) -----------------------*/
void gxfer_build_flat_gdt(unsigned char *gdt)
{
    int i;
    for (i = 0; i < 8; i++) gdt[i] = 0;   /* [0] null descriptor */
    gdt[8]  = 0xFF;                        /* [1] flat data: limit 0-15        */
    gdt[9]  = 0xFF;
    gdt[10] = 0x00;                        /* base 0-15                        */
    gdt[11] = 0x00;
    gdt[12] = 0x00;                        /* base 16-23                       */
    gdt[13] = 0x92;                        /* access: present, ring0, data, RW  */
    gdt[14] = 0xCF;                        /* G=1, D/B=1 | limit 16-19 = F      */
    gdt[15] = 0x00;                        /* base 24-31                       */
}

/*============================================================================
 * Backend copy
 *============================================================================*/
#if !defined(__WATCOMC__)
/* ---- host model: a flat memory array; faithful forward chunked copy ---- */
#define GXFER_MODEL_SIZE  (512UL * 1024UL)
static unsigned char g_model[GXFER_MODEL_SIZE];
static gxfer_cpu_t   g_forced = GXFER_CPU_386_PLUS;

void           gxfer_test_force_cpu(gxfer_cpu_t cpu) { g_forced = cpu; }
unsigned char *gxfer_test_mem(void)                  { return g_model; }
uint32_t       gxfer_test_mem_size(void)             { return GXFER_MODEL_SIZE; }

static gxfer_cpu_t detect_cpu(void) { return g_forced; }

static int backend_copy(uint32_t dst, uint32_t src, uint32_t len)
{
    /* 286/8086 move in <=64 KB passes; 386 in one flat pass -- result is the
     * same for non-overlap, but this exercises the chunk loop the real movers
     * use. Forward semantics (matches rep movs). */
    uint32_t chunk = (g_cpu == GXFER_CPU_386_PLUS) ? len : 0x10000UL;
    uint32_t done = 0;
    if ((unsigned long) dst + len > GXFER_MODEL_SIZE) return -1;
    if ((unsigned long) src + len > GXFER_MODEL_SIZE) return -1;
    while (done < len) {
        uint32_t n = len - done;
        uint32_t i;
        if (n > chunk) n = chunk;
        for (i = 0; i < n; i++) g_model[dst + done + i] = g_model[src + done + i];
        done += n;
    }
    return 0;
}

#else
/* ---- DOS target: dispatch to the per-CPU mover ---- */
static gxfer_cpu_t detect_cpu(void) { return (gxfer_cpu_t) ck_cpu_type(); }

/* 8086 conventional copy via a huge pointer (auto-normalizes across 64 KB). */
static int seg_copy(uint32_t dst, uint32_t src, uint32_t len)
{
    unsigned char __huge *d;
    unsigned char __huge *s;
    uint32_t i;
    d = (unsigned char __huge *) MK_FP((unsigned)(dst >> 4), (unsigned)(dst & 0x0F));
    s = (unsigned char __huge *) MK_FP((unsigned)(src >> 4), (unsigned)(src & 0x0F));
    for (i = 0; i < len; i++) d[i] = s[i];
    return 0;
}

static int backend_copy(uint32_t dst, uint32_t src, uint32_t len)
{
    gxfer_op_t op;
    switch (g_cpu) {
    case GXFER_CPU_386_PLUS:
        op.dst = dst; op.src = src; op.len = len;
        return g_xfer_unreal(&op);
    case GXFER_CPU_286:
        return loadall_xfer(dst, src, len);
    default:
        return seg_copy(dst, src, len);
    }
}
#endif

/*============================================================================
 * Public API
 *============================================================================*/
int g_xfer_init(gxfer_caps_t *caps)
{
    g_cpu = detect_cpu();
    switch (g_cpu) {
    case GXFER_CPU_386_PLUS: g_flags = GXFER_F_OVER1MB | GXFER_F_OVER64K; g_name = "unreal";    break;
    case GXFER_CPU_286:      g_flags = GXFER_F_OVER1MB | GXFER_F_OVER64K; g_name = "loadall";   break;
    default:                 g_flags = GXFER_F_OVER64K;                   g_name = "segmented"; break;
    }
    if (caps) { caps->cpu = g_cpu; caps->flags = g_flags; caps->name = g_name; }
    return 0;
}

int g_xfer_copy_lin(uint32_t dst_lin, uint32_t src_lin, uint32_t len)
{
    if (len == 0) return 0;
    if (!(g_flags & GXFER_F_OVER1MB) &&
        (dst_lin >= 0x100000UL || src_lin >= 0x100000UL)) return -1;   /* no >1 MB path */
    if (!(g_flags & GXFER_F_OVER64K) && len > 0x10000UL) return -1;
    return backend_copy(dst_lin, src_lin, len);
}

int g_xfer_copy_far(void __far *dst, const void __far *src, uint32_t len)
{
#if defined(__WATCOMC__)
    uint32_t d = ((uint32_t) FP_SEG(dst) << 4) + (uint32_t) FP_OFF(dst);
    uint32_t s = ((uint32_t) FP_SEG(src) << 4) + (uint32_t) FP_OFF(src);
    return g_xfer_copy_lin(d, s, len);
#else
    (void) dst; (void) src; (void) len;
    return -1;                          /* far pointers are a target concept */
#endif
}
