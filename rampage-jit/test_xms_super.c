/*============================================================================
 * test_xms_super.c - host test: XMS 3.0 32-bit "super" functions (#70)
 *
 * 88h/89h/8Eh/8Fh carry sizes/addresses in EAX/EBX/ECX/EDX so a block (or the
 * free total) can exceed the 65535-KB / 64-MB ceiling the 16-bit fields impose.
 * This drives xms_dispatch32() directly over a ~97 MB pool and verifies the wide
 * values survive -- exactly the case where the 16-bit 08h/09h/0Eh would truncate.
 *
 * Build: cc -std=c89 -o t xms_core.c xms_a20.c xms_hma.c xms_emb.c xms_umb.c \
 *                         ext_mem.c mm_provider.c ck_io.c gxfer.c test_xms_super.c
 *============================================================================*/

#include <stdio.h>
#include <string.h>
#include "xms.h"
#include "ext_mem.h"
#include "ck_hal.h"
#include "gxfer.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

/* Drive xms_dispatch32 with AH=fn and the given EBX/EDX. */
static xms_regs32_t call32(unsigned char fn, unsigned long ebx, unsigned long edx)
{
    xms_regs32_t r;
    memset(&r, 0, sizeof r);
    r.eax = (unsigned long) fn << 8;          /* AH = fn */
    r.ebx = ebx;
    r.edx = edx;
    xms_dispatch32(&r);
    return r;
}

#define BL32(r) ((unsigned char)((r).ebx & 0xFFu))
#define BH32(r) ((unsigned char)(((r).ebx >> 8) & 0xFFu))
#define AX32(r) ((unsigned int)((r).eax & 0xFFFFu))
#define CX32(r) ((unsigned int)((r).ecx & 0xFFFFu))
#define DX32(r) ((unsigned int)((r).edx & 0xFFFFu))

int main(void)
{
    xms_regs32_t r;
    unsigned int h;
    unsigned long POOL = 100000UL;       /* 100,000 KB (~97 MB): exceeds 16-bit KB */

    printf("=== XMS 3.0 super-functions 88h/89h/8Eh/8Fh (host) ===\n");

    cksim_reset();
    ext_sim_set_kb(POOL);
    gxfer_test_force_cpu(GXFER_CPU_386_PLUS);     /* super-fns are 386+ only */
    xms_driver_init(0u, 16u);                     /* HMAMIN 0, 16 handles    */

    printf("\n[88h Query Any Free Extended Memory]\n");
    r = call32(XMS_FN_QUERY_FREE_ANY, 0, 0);
    check("88h: BL == 0",                          BL32(r) == 0);
    check("88h: EAX largest == POOL-64 (HMA reserved)", r.eax == POOL - 64UL);
    check("88h: EDX total   == POOL-64 (HMA reserved)", r.edx == POOL - 64UL);
    check("88h: EAX exceeds 16-bit (true 32-bit)", r.eax > 0xFFFFUL);
    check("88h: ECX highest byte (inclusive) == (1024+POOL)*1024 - 1",
                                                   r.ecx == (1024UL + POOL) * 1024UL - 1UL);

    printf("\n[89h Allocate Any -- 70,000 KB (>64 MB, impossible via 09h)]\n");
    r = call32(XMS_FN_ALLOC_ANY, 0, 70000UL);
    check("89h: AX == 1",                          AX32(r) == 1 && BL32(r) == 0);
    h = DX32(r);
    check("89h: handle returned in DX == 1",       h == 1u);

    printf("\n[8Eh Get Any Extended EMB Info]\n");
    r = call32(XMS_FN_GET_INFO_ANY, 0, (unsigned long) h);
    check("8Eh: AX == 1",                          AX32(r) == 1);
    check("8Eh: BH lock count == 0",               BH32(r) == 0);
    check("8Eh: CX free handles == 15",            CX32(r) == 15u);
    check("8Eh: EDX size == 70000 KB (32-bit)",    r.edx == 70000UL);

    printf("\n[8Fh Reallocate Any -- grow to 80,000 KB]\n");
    r = call32(XMS_FN_REALLOC_ANY, 80000UL, (unsigned long) h);
    check("8Fh: AX == 1",                          AX32(r) == 1 && BL32(r) == 0);
    r = call32(XMS_FN_GET_INFO_ANY, 0, (unsigned long) h);
    check("8Fh: size now 80000 KB",                r.edx == 80000UL);

    printf("\n[88h total free reflects the 80,000 KB allocation]\n");
    r = call32(XMS_FN_QUERY_FREE_ANY, 0, 0);
    check("88h: total free == POOL - 64 - 80000 KB", r.edx == (POOL - 64UL - 80000UL));

    printf("\n[error paths]\n");
    r = call32(XMS_FN_GET_INFO_ANY, 0, 999UL);
    check("8Eh bad handle -> AX=0, BL=0xA2",       AX32(r) == 0 && BL32(r) == XMS_ERR_INVALID_HANDLE);

    printf("\n--------------------------------------------\n");
    printf("XMS super-function host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
