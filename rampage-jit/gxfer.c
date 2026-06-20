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
#include <dos.h>                         /* MK_FP / FP_SEG / FP_OFF / int86x */
#include <string.h>                      /* memset */
#include "xms_loadall.h"                 /* loadall_xfer (286), ck_cpu_type */
extern int g_xfer_unreal(const gxfer_op_t *op);   /* unreal.asm (386+) */
#endif

/*--- selected backend state ------------------------------------------------*/
static gxfer_cpu_t g_cpu   = GXFER_CPU_386_PLUS;
static unsigned    g_flags = 0;
static const char *g_name  = "?";
static int         g_fast  = 0;          /* use LOADALL/unreal vs INT 15h/87h */

void g_xfer_set_fast(int on) { g_fast = on ? 1 : 0; }
int  g_xfer_fast(void)       { return g_fast; }

/*--- 386 unreal-mode flat GDT (host byte-verifiable) -----------------------*/
#if defined(__WATCOMC__)
#pragma code_seg ("_ITEXT", "ITEXT")    /* copydown (#66): host-test helper, unused at runtime */
#endif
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
#if defined(__WATCOMC__)
#pragma code_seg ("_TEXT", "CODE")
#endif

/*============================================================================
 * Backend copy
 *============================================================================*/
#if !defined(__WATCOMC__)
/* ---- host model: a flat memory array; faithful forward chunked copy ----
 * 1.5 MB so it spans conventional (<1 MB) plus a 1 MB-based extended pool the
 * EMB/DMA tests move through. */
#define GXFER_MODEL_SIZE  (0x180000UL)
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

/* Build a 286 INT 15h/87h descriptor (8 bytes): limit, base[0:15], base[16:23],
 * access 0x93, reserved word 0. */
static void set_desc(unsigned char *d, uint32_t base, unsigned int limit)
{
    d[0] = (unsigned char)(limit & 0xFF);
    d[1] = (unsigned char)((limit >> 8) & 0xFF);
    d[2] = (unsigned char)(base & 0xFF);
    d[3] = (unsigned char)((base >> 8) & 0xFF);
    d[4] = (unsigned char)((base >> 16) & 0xFF);
    d[5] = 0x93;
    d[6] = 0;
    d[7] = 0;
}

/* Universal correctness-first mover: BIOS INT 15h AH=87h (block move) in
 * <=32 KB chunks. Works on any 286+; the safe default until LOADALL/unreal are
 * proven (g_xfer_set_fast). */
static int int1587_xfer(uint32_t dst, uint32_t src, uint32_t len)
{
    union REGS   r;
    struct SREGS sr;
    unsigned char gdt[48];
    unsigned char far *p = gdt;

    while (len > 0) {
        unsigned int chunk = (len > 0x8000UL) ? 0x8000U : (unsigned int) len;
        memset(gdt, 0, sizeof(gdt));
        set_desc(gdt + 0x10, src, chunk - 1);
        set_desc(gdt + 0x18, dst, chunk - 1);
        segread(&sr);
        sr.es  = FP_SEG(p);
        r.x.si = FP_OFF(p);
        r.h.ah = 0x87;
        r.x.cx = (unsigned int)(chunk >> 1);
        int86x(0x15, &r, &r, &sr);
        if (r.x.cflag || r.h.ah) return -1;
        src += chunk;
        dst += chunk;
        len -= chunk;
    }
    return 0;
}

static int backend_copy(uint32_t dst, uint32_t src, uint32_t len)
{
    gxfer_op_t op;
    switch (g_cpu) {
    case GXFER_CPU_386_PLUS:
        if (g_fast) { op.dst = dst; op.src = src; op.len = len; return g_xfer_unreal(&op); }
        return int1587_xfer(dst, src, len);
    case GXFER_CPU_286:
        if (g_fast) return loadall_xfer(dst, src, len);
        return int1587_xfer(dst, src, len);
    default:
        return seg_copy(dst, src, len);   /* 8086: conventional only */
    }
}
#endif

/*============================================================================
 * Public API
 *============================================================================*/
#if defined(__WATCOMC__)
#pragma code_seg ("_ITEXT", "ITEXT")    /* copydown (#66): init-only */
#endif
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
#if defined(__WATCOMC__)
#pragma code_seg ("_TEXT", "CODE")
#endif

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

/*============================================================================
 * Fast-path self-test (#64): prove the CPU-native mover before trusting it.
 * Round-trips a 16-byte pattern conv -> ext(scratch) -> conv via the CPU-native
 * mover (forced on) and compares. Enables g_fast iff it verifies; otherwise the
 * INT 15h/87h fallback stays selected. A 16-byte pattern with both A20-line bits
 * (offset 4 / 0x10) and high bytes set catches a wrap or a stuck-low mover.
 *============================================================================*/
static const unsigned char g_selftest_pat[16] = {
    0x55, 0xAA, 0x01, 0xFE, 0x10, 0xEF, 0x7C, 0x83,
    0x00, 0xFF, 0x5A, 0xA5, 0x3C, 0xC3, 0x69, 0x96
};

int g_xfer_self_test(uint32_t scratch_lin)
{
    int i, ok;

    if (!(g_flags & GXFER_F_OVER1MB)) { g_fast = 0; return 0; }   /* no >1 MB mover */

#if defined(__WATCOMC__)
    {
        /* conventional staging: near->far cast carries DS (small model) */
        unsigned char back[16];
        const void __far *pf = (const void __far *) g_selftest_pat;
        const void __far *bf = (const void __far *) back;
        uint32_t src_lin  = ((uint32_t) FP_SEG(pf) << 4) + (uint32_t) FP_OFF(pf);
        uint32_t back_lin = ((uint32_t) FP_SEG(bf) << 4) + (uint32_t) FP_OFF(bf);

        g_fast = 1;
        ok = (g_xfer_copy_lin(scratch_lin, src_lin, 16UL) == 0);     /* conv -> ext  */
        if (ok) ok = (g_xfer_copy_lin(back_lin, scratch_lin, 16UL) == 0); /* ext -> conv */
        if (ok) for (i = 0; i < 16; i++) if (back[i] != g_selftest_pat[i]) { ok = 0; break; }
    }
#else
    {
        /* host: stage through low model memory, distinct from the scratch */
        unsigned char *m = gxfer_test_mem();
        for (i = 0; i < 16; i++) m[0x40 + i] = g_selftest_pat[i];

        g_fast = 1;
        ok = (g_xfer_copy_lin(scratch_lin, 0x40UL, 16UL) == 0);
        if (ok) ok = (g_xfer_copy_lin(0x60UL, scratch_lin, 16UL) == 0);
        if (ok) for (i = 0; i < 16; i++) if (m[0x60 + i] != g_selftest_pat[i]) { ok = 0; break; }
    }
#endif

    g_fast = ok ? 1 : 0;                          /* keep fast only if proven */
    return ok;
}
