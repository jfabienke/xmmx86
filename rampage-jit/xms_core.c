/*============================================================================
 * xms_core.c - XMS dispatcher + driver integration
 *
 * xms_dispatch() marshals an XMS call: AH selects the function, inputs are read
 * from the register block, and results are written back per the XMS convention
 * (AX=1 success / AX=0 + BL=error; the query functions return their value in
 * AX). It routes to the A20, HMA, and EMB managers. The resident asm trampoline
 * (Phase 5) copies real CPU registers in/out around this and hooks INT 2Fh
 * AX=4300h (install check -> AL=80h) / AX=4310h (entry point -> ES:BX).
 *
 * Keeping the dispatch in pure C makes the entire register calling convention
 * host-testable (test_xms_core.c constructs xms_regs_t and checks the result).
 *============================================================================*/

#include "xms.h"
#include "ext_mem.h"
#include "gxfer.h"
#include <string.h>

#ifdef DMA_NIC
#include "dma.h"           /* XDMABUF out-of-band reservation (opt-in DMANIC=1) */
#ifndef DMA_NIC_RESERVE_KB
#define DMA_NIC_RESERVE_KB 128       /* default: 128 KB of DMA-safe packet buffers */
#endif
#endif

#if defined(__WATCOMC__)
#include <dos.h>          /* MK_FP */
#endif

/*--- Move (0Bh) descriptor fetch -------------------------------------------
 * The application's 16-byte XMS move structure is byte-packed
 * (DWORD,WORD,DWORD,WORD,DWORD); read it by explicit offset so C struct
 * padding never matters. Tier 1+ only -- the EMB Move (0Bh) is its sole caller. */
#if XMM_TIER >= 1
#if defined(__WATCOMC__)
static void load_move_desc(unsigned int ds, unsigned int si, xms_move_t *out)
{
    unsigned char __far *p = (unsigned char __far *) MK_FP(ds, si);
    out->length     = *(unsigned long __far *)(p + 0);
    out->src_handle = *(unsigned int  __far *)(p + 4);
    out->src_offset = *(unsigned long __far *)(p + 6);
    out->dst_handle = *(unsigned int  __far *)(p + 10);
    out->dst_offset = *(unsigned long __far *)(p + 12);
}
#else
static xms_move_t g_test_move;
void xms_test_set_move(const xms_move_t *m) { g_test_move = *m; }
static void load_move_desc(unsigned int ds, unsigned int si, xms_move_t *out)
{
    (void) ds; (void) si;
    *out = g_test_move;
}
#endif
#endif /* XMM_TIER >= 1 (Move descriptor) */

/*--- register-result helpers -----------------------------------------------*/
static void set_bl(xms_regs_t *r, unsigned char bl)
{
    r->bx = (unsigned int)((r->bx & 0xFF00u) | (unsigned int) bl);
}

static void ok_fail(xms_regs_t *r, int ok, unsigned char err)
{
    if (ok) { r->ax = 1; set_bl(r, 0); }
    else    { r->ax = 0; set_bl(r, err); }
}

/*--- deferred fast-mover self-test (#64) -----------------------------------
 * Prove the CPU-native fast mover (286 LOADALL / 386 unreal) the first time a
 * Move needs it, in normal runtime context -- NOT during CONFIG.SYS init, where
 * a boot-time LOADALL hangs the kernel. Scratch is a throwaway 1 KB EMB block
 * (no pool-layout or HMA assumptions); A20 is guaranteed up by the Move handler.
 * g_xfer_self_test enables g_fast iff the round trip verifies byte-for-byte;
 * otherwise the fast path stays off and Move returns an error -- there is no
 * BIOS fallback. Attempted once. */
#if defined(__WATCOMC__) && XMM_TIER >= 1
static int g_fast_tested = 0;

static void fast_path_ensure(void)
{
    unsigned int  sh;
    unsigned char e   = 0;
    unsigned long lin = 0;

    if (g_fast_tested) return;
    g_fast_tested = 1;                              /* attempt exactly once */

    /* The CPU-native movers run correctly even from the HMA/UMB -- validated:
     * LOADALL and unreal both work at CS=0xFFFF with A20 pinned -- so we prove
     * and use the fast path wherever the engine lives (no high/low gate). */
    if (xms_emb_alloc(1UL, &sh, &e)) {              /* 1 KB scratch from the pool */
        if (xms_emb_lock(sh, &lin, &e)) {
            g_xfer_self_test((uint32_t) lin);       /* sets g_fast iff proven */
            xms_emb_unlock(sh, &e);
        }
        xms_emb_free(sh, &e);
    }
}
#endif

/*--- the dispatch core -----------------------------------------------------*/
void xms_dispatch(xms_regs_t *r)
{
    unsigned char fn  = (unsigned char)((r->ax >> 8) & 0xFFu);   /* AH */
    unsigned char err = 0;
    int           ok;

    switch (fn) {

    case XMS_FN_VERSION: {
#if XMM_TIER >= 1
        unsigned int ver, rev;
        int hma;
        xms_get_version(&ver, &rev, &hma);
        r->ax = ver;                                   /* BCD version */
        r->bx = rev;                                   /* internal revision */
        r->dx = (unsigned int)(hma ? 1 : 0);           /* HMA exists */
#else
        /* tier 0 (8086): xms_hma is not linked. Report XMS 3.0 with no HMA. */
        r->ax = XMS_VERSION_BCD;                        /* 0x0300 */
        r->bx = XMS_INTERNAL_REV;                       /* 0x0301 */
        r->dx = 0;                                      /* HMA does not exist */
#endif
        break;
    }

#if XMM_TIER >= 1
    case XMS_FN_REQUEST_HMA:  ok = xms_hma_request(r->dx, &err); ok_fail(r, ok, err); break;
    case XMS_FN_RELEASE_HMA:  ok = xms_hma_release(&err);        ok_fail(r, ok, err); break;
#else  /* tier 0: no HMA on an 8086 */
    case XMS_FN_REQUEST_HMA:  r->ax = 0; set_bl(r, XMS_ERR_HMA_NOT_EXIST); break;   /* 0x90 */
    case XMS_FN_RELEASE_HMA:  r->ax = 0; set_bl(r, XMS_ERR_HMA_NOT_ALLOC); break;   /* 0x93 */
#endif

    case XMS_FN_GLOBAL_ENABLE:  ok = xms_a20_global_enable(&err);  ok_fail(r, ok, err); break;
    case XMS_FN_GLOBAL_DISABLE: ok = xms_a20_global_disable(&err); ok_fail(r, ok, err); break;
    case XMS_FN_LOCAL_ENABLE:   ok = xms_a20_local_enable(&err);   ok_fail(r, ok, err); break;
    case XMS_FN_LOCAL_DISABLE:  ok = xms_a20_local_disable(&err);  ok_fail(r, ok, err); break;

    case XMS_FN_QUERY_A20:
        r->ax = (unsigned int) xms_a20_query();        /* AX = 1 enabled / 0 disabled */
        set_bl(r, 0);
        break;

#if XMM_TIER >= 1
    case XMS_FN_QUERY_FREE: {
        unsigned long largest, total;
        xms_emb_query_free(&largest, &total);
        if (largest > 0xFFFFUL) largest = 0xFFFFUL;    /* 16-bit KB fields */
        if (total   > 0xFFFFUL) total   = 0xFFFFUL;
        r->ax = (unsigned int) largest;                /* largest free block (KB) */
        r->dx = (unsigned int) total;                  /* total free (KB)         */
        set_bl(r, (unsigned char)(largest == 0 ? XMS_ERR_NO_EXT_MEM : 0));
        break;
    }

    case XMS_FN_ALLOC: {
        unsigned int handle = 0;
        ok = xms_emb_alloc((unsigned long) r->dx, &handle, &err);
        if (ok) { r->ax = 1; set_bl(r, 0); r->dx = handle; }
        else    { r->ax = 0; set_bl(r, err); }
        break;
    }

    case XMS_FN_FREE: ok = xms_emb_free(r->dx, &err); ok_fail(r, ok, err); break;

    case XMS_FN_MOVE: {
        xms_move_t mv;
        load_move_desc(r->ds, r->si, &mv);
#if defined(__WATCOMC__)
        /* One-time deferred self-test of the CPU-native mover before the first
         * move (A20 bracketed only while proving; xms_emb_move brackets its own). */
        if (!g_fast_tested) {
            unsigned char a20e = 0;
            if (xms_a20_local_enable(&a20e)) {
                fast_path_ensure();
                xms_a20_local_disable(&a20e);
            }
        }
#endif
        ok = xms_emb_move(&mv, &err);
        ok_fail(r, ok, err);
        break;
    }

    case XMS_FN_LOCK: {
        unsigned long lin = 0;
        ok = xms_emb_lock(r->dx, &lin, &err);
        if (ok) {                                      /* DX:BX = 32-bit linear */
            r->ax = 1;
            r->dx = (unsigned int)((lin >> 16) & 0xFFFFUL);
            r->bx = (unsigned int)(lin & 0xFFFFUL);
        } else { r->ax = 0; set_bl(r, err); }
        break;
    }

    case XMS_FN_UNLOCK: ok = xms_emb_unlock(r->dx, &err); ok_fail(r, ok, err); break;

    case XMS_FN_GET_INFO: {
        unsigned char lk = 0;
        unsigned int  freeh = 0;
        unsigned long sz = 0;
        ok = xms_emb_info(r->dx, &lk, &freeh, &sz, &err);
        if (ok) {                                      /* BH=lock count, BL=free handles */
            if (freeh > 0xFFu) freeh = 0xFFu;
            if (sz > 0xFFFFUL) sz = 0xFFFFUL;          /* XMS 3.0: clamp >64 MB in 16-bit 0Eh */
            r->ax = 1;
            r->bx = (unsigned int)(((unsigned int) lk << 8) | (freeh & 0xFFu));
            r->dx = (unsigned int) sz;                 /* size in KB */
        } else { r->ax = 0; set_bl(r, err); }
        break;
    }

    case XMS_FN_REALLOC:
        ok = xms_emb_realloc(r->dx, (unsigned long) r->bx, &err);
        ok_fail(r, ok, err);
        break;
#else  /* tier 0 (8086): no extended memory -- xms_emb is not linked. Conformant
        * negatives, identical to the full build's empty-pool replies on a forced
        * 8086 CPU (see test_xms_8086.c). */
    case XMS_FN_QUERY_FREE: r->ax = 0; r->dx = 0; set_bl(r, XMS_ERR_NO_EXT_MEM); break; /* 0xA0 */
    case XMS_FN_ALLOC:      r->ax = 0; set_bl(r, XMS_ERR_NO_EXT_MEM); break;            /* 0xA0 */
    case XMS_FN_FREE:
    case XMS_FN_MOVE:
    case XMS_FN_LOCK:
    case XMS_FN_UNLOCK:
    case XMS_FN_GET_INFO:
    case XMS_FN_REALLOC:    r->ax = 0; set_bl(r, XMS_ERR_INVALID_HANDLE); break;        /* 0xA2 */
#endif

    case XMS_FN_REQUEST_UMB: {
        unsigned int seg = 0, actual = 0;
        ok = xms_umb_request(r->dx, &seg, &actual, &err);   /* DX = size in paragraphs */
        if (ok) { r->ax = 1; set_bl(r, 0); r->bx = seg; r->dx = actual; }
        else    { r->ax = 0; set_bl(r, err); r->dx = actual; }  /* 0xB0: DX = largest */
        break;
    }

    case XMS_FN_RELEASE_UMB:
        ok = xms_umb_release(r->dx, &err);                  /* DX = UMB segment */
        ok_fail(r, ok, err);
        break;

    case XMS_FN_REALLOC_UMB: {
        unsigned int seg = r->dx, newp = r->bx;             /* DX = seg, BX = new paras */
        ok = xms_umb_realloc(seg, newp, &err);
        if (ok) { r->ax = 1; set_bl(r, 0); r->bx = seg; r->dx = newp; }
        else    {
            r->ax = 0; set_bl(r, err);
            if (err == XMS_ERR_UMB_SMALLER) r->dx = xms_umb_max_size(seg);
        }
        break;
    }

    default:
        /* Unimplemented function -> the conformant XMS response (AX=0, BL=80h).
         * The XMS 3.0 32-bit super-functions (88h/89h/8Eh/8Fh) are handled on a
         * 386+ by xms_dispatch32 (the engine entry routes them there with full
         * EAX/EBX/ECX/EDX). On a 286/8086 they have no 32-bit registers, so the
         * entry never routes them and they fall through to here -> BL=80h, which
         * is correct (clients then use the 16-bit 08h/09h/0Eh calls). #70 */
        r->ax = 0;
        set_bl(r, XMS_ERR_NOT_IMPL);
        break;
    }
}

#if XMM_TIER >= 2
/*--- 32-bit "super" register helpers (overwrite a sub-register of a field) --*/
static void put_ax32(xms_regs32_t *r, unsigned int ax)
{
    r->eax = (r->eax & 0xFFFF0000UL) | (unsigned long)(ax & 0xFFFFu);
}
static void put_bl32(xms_regs32_t *r, unsigned char bl)
{
    r->ebx = (r->ebx & 0xFFFFFF00UL) | (unsigned long) bl;
}

/*--- the 32-bit "super" dispatch (XMS 3.0 88h/89h/8Eh/8Fh) -------------------
 * The 32-bit analogues of 08h/09h/0Eh/0Fh: sizes/addresses ride in EAX/EBX/ECX/
 * EDX so a block (or the free total) can exceed the 65535-KB / 64-MB ceiling the
 * 16-bit fields impose. Reached only from the engine's 386+ entry gate (the
 * registers don't exist on a 286/8086, where these route to the 16-bit
 * dispatcher's default -> BL=80h). The managers already track KB sizes as 32-bit
 * unsigned long, so this just plumbs the wide registers in/out -- and it is
 * ordinary 8086 C operating on the register block in memory; only the asm
 * marshalling needs 386 register ops. */
void xms_dispatch32(xms_regs32_t *r)
{
    unsigned char fn  = (unsigned char)((r->eax >> 8) & 0xFFu);   /* AH */
    unsigned char err = 0;
    int           ok;

    switch (fn) {

    case XMS_FN_QUERY_FREE_ANY: {                  /* 88h */
        unsigned long largest = 0, total = 0;
        xms_emb_query_free(&largest, &total);
        r->eax = largest;                          /* EAX = largest free block (KB)    */
        r->edx = total;                            /* EDX = total free extended (KB)   */
        r->ecx = xms_emb_highest_addr();           /* ECX = highest ending addr (bytes) */
        put_bl32(r, (unsigned char)(largest == 0 ? XMS_ERR_NO_EXT_MEM : 0));
        break;
    }

    case XMS_FN_ALLOC_ANY: {                       /* 89h: EDX = KB requested */
        unsigned int handle = 0;
        ok = xms_emb_alloc(r->edx, &handle, &err);
        if (ok) {
            put_ax32(r, 1); put_bl32(r, 0);
            r->edx = (r->edx & 0xFFFF0000UL) | (unsigned long) handle;   /* DX = handle */
        } else { put_ax32(r, 0); put_bl32(r, err); }
        break;
    }

    case XMS_FN_GET_INFO_ANY: {                    /* 8Eh: DX = handle */
        unsigned char lk = 0;
        unsigned int  freeh = 0;
        unsigned long sz = 0;
        ok = xms_emb_info((unsigned int)(r->edx & 0xFFFFu), &lk, &freeh, &sz, &err);
        if (ok) {                                  /* BH=lock, CX=free handles, EDX=size */
            put_ax32(r, 1);
            r->ebx = (r->ebx & 0xFFFF0000UL) | ((unsigned long) lk << 8);
            r->ecx = (r->ecx & 0xFFFF0000UL) | (unsigned long)(freeh & 0xFFFFu);
            r->edx = sz;
        } else { put_ax32(r, 0); put_bl32(r, err); }
        break;
    }

    case XMS_FN_REALLOC_ANY:                       /* 8Fh: EBX = new KB, DX = handle */
        ok = xms_emb_realloc((unsigned int)(r->edx & 0xFFFFu), r->ebx, &err);
        if (ok) { put_ax32(r, 1); put_bl32(r, 0); }
        else    { put_ax32(r, 0); put_bl32(r, err); }
        break;

    default:                                       /* not a super-fn (defensive) */
        put_ax32(r, 0); put_bl32(r, XMS_ERR_NOT_IMPL);
        break;
    }
}
#endif /* XMM_TIER >= 2 (super-functions) */

/*--- INT 2Fh install check (AX=4300h) --------------------------------------*/
unsigned char xms_install_check(void) { return 0x80; }

/*--- driver integration ----------------------------------------------------
 * Wire the managers together from the detected machine state. NOTE: when the
 * DMA allocator (#63) lands, it reserves XDMABUF out-of-band here BEFORE
 * xms_emb_init, and only the remainder is given to the EMB pool.
 *
 * Copydown (#66): init-only, placed in _ITEXT (reclaimed after INIT returns). */
#if defined(__WATCOMC__)
#pragma code_seg ("_ITEXT", "ITEXT")
#endif
int xms_driver_init(unsigned int hmamin_kb, unsigned int num_handles)
{
#if XMM_TIER >= 1
    unsigned long kb = ext_mem_size_kb();
    gxfer_caps_t  caps;
    int           can_reach_ext;
    int           hma_exists;

    g_xfer_init(&caps);        /* detect CPU + select the dispatched mover (#68) */
    can_reach_ext = (caps.flags & GXFER_F_OVER1MB) ? 1 : 0;
    xms_a20_init();

    /* Honest 8088/8086 degenerate path (#69): the HMA and the entire EMB pool live
     * above 1 MB, reachable only with A20 plus a >1 MB-capable mover. An 8086/8088
     * has just 20 address lines and no A20 gate, so the CPU-dispatched mover reports
     * no >1 MB reach (GXFER_F_OVER1MB clear). Advertise that truthfully -- claim no
     * HMA and carve no EMB -- regardless of what the BIOS/CMOS extended-size byte
     * says (a stale value, or a downgraded board, must not make us promise memory we
     * cannot address). UMBs live below 1 MB and are provided separately, so this
     * stays a real, UMB-only XMS manager on an 8086. */
    if (!can_reach_ext) kb = 0UL;

    hma_exists = (can_reach_ext && kb >= 64UL) ? 1 : 0;   /* >=64 KB above 1 MB */
    xms_hma_init(hmamin_kb, hma_exists);

#ifdef DMA_NIC
    /* Reserve XDMABUF out-of-band from the TOP of the extended pool BEFORE
     * publishing XMS free, so XMS clients never see it (the keystone of the
     * DMA-NIC contract). A 286 addresses at most 16 MB, so the pool top is always
     * <= the ISA ceiling; guard it anyway and only carve when the whole reserved
     * span stays < 16 MB (a 386+ with >16 MB extended keeps its full XMS pool and
     * gets no XDMABUF -- the LOADALL fast path is 286-only regardless). Only the
     * remainder goes to the EMB pool. */
    /* Layer 1 hole guard: on the raw-CMOS fallback our size can over-report past a
     * 15-16 MB memory hole / ISA aperture. Clamp to a hole-honoring extent FIRST,
     * so neither the XDMABUF carve at the top nor the XMS pool below it (kb flows
     * into xms_emb_init) is ever placed in a non-DRAM hole. Usually a no-op --
     * INT 15h/88h already stopped at the hole -- but it closes the CMOS path. */
    kb = ext_hole_honoring_kb(kb);
    if (kb > (unsigned long) DMA_NIC_RESERVE_KB) {
        unsigned long top_phys = (ext_mem_base_kb() + kb) * 1024UL;
        if (top_phys <= DMA_ISA_MAX_PHYS) {
            unsigned long size    = (unsigned long) DMA_NIC_RESERVE_KB * 1024UL;
            unsigned long base_ph = top_phys - size;
            /* Layer 2 of the hole guard (386+ only -- 286 xmem is LOADALL, which
             * hangs on 86Box; there we trust Layer 1's size clamp): write/read-back
             * confirm the span is real DRAM, not an open-bus hole the size oracle
             * missed. Proven-not-DRAM -> skip the carve (the NIC falls back to
             * conventional/bounce buffers); the pool below stays Layer-1-clamped. */
            if (caps.cpu < GXFER_CPU_386_PLUS || dma_span_is_dram(base_ph, size)) {
                dma_pool_init(base_ph, size);
                /* Mark the reserve non-cacheable on a cached SCAMP so a bus-master
                 * DMA buffer stays coherent (best-effort; 0/no-op elsewhere). The
                 * general CHIP-blob NC path is gone by now -- init is lazy. */
                dma_mark_noncacheable((ext_mem_base_kb() + kb) - DMA_NIC_RESERVE_KB,
                                      (unsigned long) DMA_NIC_RESERVE_KB);
                kb -= (unsigned long) DMA_NIC_RESERVE_KB;   /* EMB pool gets the rest */
            }
        }
    }
#endif

    if (kb > 0UL) xms_emb_init(ext_mem_base_kb(), kb, num_handles);
    else          xms_emb_init(1024UL, 0UL, num_handles);

    /* The CPU-native fast mover is NOT proven here: running LOADALL during
     * CONFIG.SYS device init hangs the kernel (the boot context is too fragile;
     * it works fine post-boot). The self-test is deferred to the first XMS Move
     * (fast_path_ensure), which runs in normal runtime context. */
#else
    /* tier 0 (8086): no extended-memory subsystem linked -- A20 + UMB only.
     * No >1 MB reach, so no EMB pool, no HMA, no mover/self-test. */
    (void) hmamin_kb;
    (void) num_handles;
    xms_a20_init();
#endif

    /* UMBs start empty; the resident driver calls xms_umb_setup_from_uma()
     * after a UMB-capable provider is registered (see xms_umb_uma.c). */
    xms_umb_init(0, 0);

    return 1;
}
#if defined(__WATCOMC__)
#pragma code_seg ("_TEXT", "CODE")
#endif
