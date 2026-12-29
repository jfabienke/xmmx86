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

static unsigned int xc_irq_save_cli(void);
#pragma aux xc_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void xc_irq_restore(unsigned int f);
#pragma aux xc_irq_restore = "push ax" "popf" parm [ax];

/* Retryable fallback ONLY if xms_driver_init() could not enable A20 at lazy
 * init time. Runs under CLI (CR4) and NEVER touches client Move buffers (CR1). */
static void fast_path_ensure(void)
{
    unsigned int  sh;
    unsigned char e   = 0;
    unsigned long lin = 0;
    unsigned int  flags;

    if (g_fast_tested) return;
    flags = xc_irq_save_cli();
    if (!g_fast_tested && xms_emb_alloc(1UL, &sh, &e)) {
        if (xms_emb_lock(sh, &lin, &e)) {
            if (g_xfer_self_test((uint32_t) lin))
                g_fast_tested = 1;                  /* CR1: set only when self-test succeeds */
            xms_emb_unlock(sh, &e);
        }
        xms_emb_free(sh, &e);
    }
    xc_irq_restore(flags);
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
        /* Rare retry only if xms_driver_init() could not prove g_fast (e.g.
         * A20 unavailable at lazy init). Never touches client Move buffers! */
        if (!g_fast_tested) {
            unsigned char a20e = 0;
            int saved_a20 = 0;
            if (xms_a20_move_enter(&saved_a20, &a20e)) {
                fast_path_ensure();
                if (!xms_a20_move_leave(saved_a20, &a20e)) {
                    ok_fail(r, 0, a20e ? a20e : XMS_ERR_A20);
                    break;
                }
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
        if (ok) {
            /* XMS 3.0 Fn 12h: on success AX=1, BL=0, DX (segment) preserved! */
            r->ax = 1;
            set_bl(r, 0);
        } else {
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
#ifndef XMM_ENGINE
unsigned char xms_install_check(void) { return 0x80; }
#endif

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
    unsigned long emb_base = ext_mem_base_kb();
    gxfer_caps_t  caps;
    int           can_reach_ext;
    int           hma_exists;

    g_xfer_init(&caps);        /* detect CPU + select the dispatched mover (#68) */
    can_reach_ext = (caps.flags & GXFER_F_OVER1MB) ? 1 : 0;
    xms_a20_init();

    if (!can_reach_ext) kb = 0UL;

    /* 286 24-bit bus ceiling: clamp extended memory to 15 MB (1..16 MB) so
     * 24-bit LOADALL addresses never wrap modulo 16 MB into conventional RAM. */
    if (caps.cpu == GXFER_CPU_286 && kb > 15360UL) kb = 15360UL;

#ifdef DMA_NIC
    /* Layer 1 hole guard (N4): apply E801/88h hole-honoring ceiling BEFORE any
     * mover self-test or pool carving so probes NEVER touch a 15-16 MB hole! */
    if (kb > 0UL) kb = ext_hole_honoring_kb(kb);
#endif

    /* Establish bottom-up VDISK ownership BEFORE reserving EMBs or running any
     * mover proof (CR1 / VCPI Appendix A.2). Track physical HMA existence
     * separately from VDISK ownership so AH=00h DX stays stable and AH=01h
     * reports XMS_ERR_VDISK (81h) rather than 90h! */
#if defined(__WATCOMC__)
    hma_exists = (can_reach_ext && kb >= 64UL) ? 1 : 0;
    xms_hma_init(hmamin_kb, hma_exists);
    if (can_reach_ext && kb > 0UL) {
        unsigned long vdisk_free_kb = 0UL;
        int vd = xms_hma_vdisk_info(&vdisk_free_kb);
        if (vd < 0) return 0;                   /* A20 failure during VDISK check (HR3/CR1) */
        if (vd > 0) {
            unsigned long pool_end_kb = emb_base + kb;
            if (vdisk_free_kb >= emb_base && vdisk_free_kb < pool_end_kb) {
                emb_base = vdisk_free_kb;       /* exclude entire reconciled VDISK span */
                kb       = pool_end_kb - vdisk_free_kb;
            } else {
                kb = 0UL;                       /* VDISK consumes all ext RAM or invalid */
            }
        } else if (hma_exists) {
            emb_base += 64UL;
            kb       -= 64UL;
        }
    }
#else
    hma_exists = (can_reach_ext && kb >= 64UL) ? 1 : 0;
    xms_hma_init(hmamin_kb, hma_exists);
    if (hma_exists) {
        emb_base += 64UL;
        kb       -= 64UL;
    }
#endif

#if defined(__WATCOMC__)
    /* Prove the CPU-native fast mover non-destructively at the TOP of our
     * verified, hole-clamped, VDISK-excluded extended pool (CR1/N4). Under
     * DMA_NIC, keep the initial scratch below 15 MB whenever the pool spans
     * into >= 15 MB so we never touch an unverified 15-16 MB aperture first.
     * Propagate any A20 restore failure cleanly out of xms_driver_init() (HR3)! */
    if (kb > 0UL && !g_fast_tested) {
        unsigned char a20e = 0;
        int saved_a20 = 0;
        unsigned long scratch_end_kb = emb_base + kb;
#ifdef DMA_NIC
        if (emb_base < 15360UL && scratch_end_kb > 15360UL)
            scratch_end_kb = 15360UL;
#endif
        {
            uint32_t top_scratch = (uint32_t)(scratch_end_kb * 1024UL - 16UL);
            if (!xms_a20_move_enter(&saved_a20, &a20e)) return 0;
            {
                int proved = g_xfer_self_test(top_scratch);
                if (!xms_a20_move_leave(saved_a20, &a20e)) {
                    g_fast_tested = 0;
                    return 0;                   /* HR3: never succeed after A20 restore fail */
                }
                if (proved) g_fast_tested = 1;
            }
        }
    }
#endif

#ifdef DMA_NIC
    dma_pool_init(0UL, 0UL);
    dma_set_nc_active(0);

    /* Layer 2A — 15-16 MB ISA memory-hole aperture guard (N4):
     * Decoupled from DMA carving eligibility (top_phys <= 16 MB) and active on
     * BOTH 286 and 386+. Any contiguous pool intersecting [15360, 16384) KB —
     * including pools ending >16 MB (e.g. 16,385 KB or 32 MB CMOS fallback
     * without E801), <=128 KB remnants crossing 16 MB, and 286 systems — must
     * pass affirmative DRAM verification across the intersecting aperture or
     * be clamped below 15 MB! */
    if (kb > 0UL && emb_base < 16384UL &&
        kb > ((15360UL > emb_base) ? (15360UL - emb_base) : 0UL)) {
        unsigned long hole_lo = (emb_base > 15360UL) ? emb_base : 15360UL;
        unsigned long hole_hi = (emb_base + kb < 16384UL) ? (emb_base + kb) : 16384UL;
        unsigned long h_base  = hole_lo * 1024UL;
        unsigned long h_size  = (hole_hi - hole_lo) * 1024UL;
        int aperture_ok = 0;
        int a20_ok      = 1;
        unsigned char a20e = 0;
        int saved_a20 = 0;

        if (xms_a20_move_enter(&saved_a20, &a20e)) {
#if defined(__WATCOMC__)
            if (!g_fast_tested && emb_base < 15360UL) {
                if (g_xfer_self_test((uint32_t)(15360UL * 1024UL - 16UL)))
                    g_fast_tested = 1;
            }
            if (g_xfer_fast()) {
                aperture_ok = dma_span_is_dram(h_base, h_size);
            }
#else
            if (!g_xfer_fast())
                g_xfer_self_test((uint32_t)(emb_base * 1024UL));
            if (g_xfer_fast() &&
                h_base <= gxfer_test_mem_size() &&
                h_size <= gxfer_test_mem_size() - h_base) {
                aperture_ok = dma_span_is_dram(h_base, h_size);
            }
#endif
            a20_ok = xms_a20_move_leave(saved_a20, &a20e);
        } else {
            a20_ok = 0;
        }
        if (!aperture_ok) {
            kb = (15360UL > emb_base) ? (15360UL - emb_base) : 0UL;
        }
        if (!a20_ok) return 0;                  /* HR3: propagate A20 restore failure */
    }

    /* Layer 2B — XDMABUF top-of-pool reserve (<= 16 MB ISA bus-master window):
     * Active uniformly on BOTH 286 and 386+. Requires affirmative DRAM
     * verification; on open bus OR failed mover proof, never carves XDMABUF
     * and conservatively excludes the unverified top span from EMBs (N4). */
    if (kb > (unsigned long) DMA_NIC_RESERVE_KB) {
        unsigned long top_phys = (emb_base + kb) * 1024UL;
        if (top_phys <= DMA_ISA_MAX_PHYS) {
            unsigned long size    = (unsigned long) DMA_NIC_RESERVE_KB * 1024UL;
            unsigned long base_ph = top_phys - size;
            int dram_ok   = 0;
            int probe_ran = 0;
            int a20_ok    = 1;
            unsigned char a20e = 0;
            int saved_a20 = 0;

            if (xms_a20_move_enter(&saved_a20, &a20e)) {
#if defined(__WATCOMC__)
                if (!g_fast_tested) {
                    if (g_xfer_self_test((uint32_t)(top_phys - 16UL)))
                        g_fast_tested = 1;
                }
                if (g_xfer_fast()) {
                    probe_ran = 1;
                    dram_ok   = dma_span_is_dram(base_ph, size);
                }
#else
                if (!g_xfer_fast())
                    g_xfer_self_test((uint32_t)(emb_base * 1024UL));
                if (g_xfer_fast() &&
                    base_ph <= gxfer_test_mem_size() &&
                    size <= gxfer_test_mem_size() - base_ph) {
                    probe_ran = 1;
                    dram_ok   = dma_span_is_dram(base_ph, size);
                }
#endif
                a20_ok = xms_a20_move_leave(saved_a20, &a20e);
            } else {
                a20_ok = 0;
            }
            if (!dram_ok) {
#if !defined(__WATCOMC__)
                if (probe_ran || (base_ph <= gxfer_test_mem_size() &&
                                  size <= gxfer_test_mem_size() - base_ph))
#endif
                {
                    kb -= (unsigned long) DMA_NIC_RESERVE_KB;
                }
            }
            if (!a20_ok) return 0;              /* HR3: propagate A20 restore failure */
            if (dram_ok) {
                unsigned int nc_ok;
                dma_pool_init(base_ph, size);
                nc_ok = dma_mark_noncacheable((emb_base + kb) - DMA_NIC_RESERVE_KB,
                                              (unsigned long) DMA_NIC_RESERVE_KB);
                dma_set_nc_active((int) nc_ok);
                kb -= (unsigned long) DMA_NIC_RESERVE_KB;
            }
        }
    }
#endif

    if (kb > 0UL) xms_emb_init(emb_base, kb, num_handles);
    else          xms_emb_init(emb_base, 0UL, num_handles);
#else
    (void) hmamin_kb;
    (void) num_handles;
    xms_a20_init();
#endif

    xms_umb_init(0, 0);

    return 1;
}
#if defined(__WATCOMC__)
#pragma code_seg ("_TEXT", "CODE")
#endif
