/*============================================================================
 * xms_umb.c - XMS upper-memory-block allocator (fn 10h-12h)
 *
 * A paragraph-granular first-fit allocator with coalescing over the UMB regions
 * reclaimed from the UMA. Pure: seeded via xms_umb_init() with a region list
 * (the UMA discovery + mm_claim_umb glue lives in xms_umb_uma.c). Segments and
 * sizes are in paragraphs, so an extent's next segment is seg + size_para.
 *============================================================================*/

#include "xms.h"
/* All UMB calls (10h/11h/12h) run with IF=0 inside xmmeng.asm (.d16) -> atomic. */
#define UMB_LOCK(f)   do { (void)0; } while (0)
#define UMB_UNLOCK(f) do { (void)0; } while (0)

#define UMB_MAX 24

typedef struct {
    unsigned int seg;
    unsigned int size_para;
} umb_ext_t;

#define UMB_FREE_MAX (UMB_MAX * 2 + 2)

static umb_ext_t g_ufree[UMB_FREE_MAX];
static int       g_ufreen = 0;
static umb_ext_t g_ualloc[UMB_MAX + 2];
static int       g_uallocn = 0;

/*--- free-extent helpers (paragraph units) ---------------------------------*/
static void ufree_insert(unsigned int seg, unsigned int size)
{
    int i, pos;
    if (size == 0) return;

    pos = g_ufreen;
    for (i = 0; i < g_ufreen; i++) if (g_ufree[i].seg > seg) { pos = i; break; }

    /* Merge directly into adjacent extent before requiring a new slot! */
    if (pos > 0 &&
        (unsigned int)(g_ufree[pos - 1].seg + g_ufree[pos - 1].size_para) == seg) {
        g_ufree[pos - 1].size_para += size;
        if (pos < g_ufreen &&
            (unsigned int)(g_ufree[pos - 1].seg + g_ufree[pos - 1].size_para) == g_ufree[pos].seg) {
            g_ufree[pos - 1].size_para += g_ufree[pos].size_para;
            for (i = pos; i < g_ufreen - 1; i++) g_ufree[i] = g_ufree[i + 1];
            g_ufreen--;
        }
        return;
    }
    if (pos < g_ufreen && (unsigned int)(seg + size) == g_ufree[pos].seg) {
        g_ufree[pos].seg = seg;
        g_ufree[pos].size_para += size;
        return;
    }

    if (g_ufreen >= UMB_FREE_MAX) return;
    for (i = g_ufreen; i > pos; i--) g_ufree[i] = g_ufree[i - 1];
    g_ufree[pos].seg = seg;
    g_ufree[pos].size_para = size;
    g_ufreen++;
}

unsigned int xms_umb_largest(void)
{
    int i;
    unsigned int m = 0;
    for (i = 0; i < g_ufreen; i++) if (g_ufree[i].size_para > m) m = g_ufree[i].size_para;
    return m;
}

/*--- API -------------------------------------------------------------------*/
#if defined(__WATCOMC__)
#pragma code_seg ("_ITEXT", "ITEXT")    /* copydown (#66): init-only */
#endif
int xms_umb_init(const xms_umb_region_t *regions, int n)
{
    int i;
    g_ufreen = 0;
    g_uallocn = 0;
    for (i = 0; i < n && i < UMB_MAX; i++) {
        if (regions[i].size_para > 0) ufree_insert(regions[i].seg, regions[i].size_para);
    }
    return 1;
}
#if defined(__WATCOMC__)
#pragma code_seg ("_TEXT", "CODE")
#endif

int xms_umb_request(unsigned int size_para, unsigned int *seg,
                    unsigned int *actual_para, unsigned char *err)
{
    unsigned int largest;
    int i;
    UMB_LOCK(flags);
    largest = xms_umb_largest();

    if (largest == 0) {                               /* no UMBs at all -> 0xB1 */
        UMB_UNLOCK(flags);
        if (actual_para) *actual_para = 0;
        if (err) *err = XMS_ERR_NO_UMB;
        return 0;
    }
    if (size_para == 0 || size_para > largest) {       /* too big / query -> 0xB0 */
        UMB_UNLOCK(flags);
        if (actual_para) *actual_para = largest;
        if (err) *err = XMS_ERR_UMB_SMALLER;
        return 0;
    }
    if (g_uallocn >= UMB_MAX) {                        /* allocation table full */
        UMB_UNLOCK(flags);
        if (err) *err = XMS_ERR_NO_UMB;
        return 0;
    }
    for (i = 0; i < g_ufreen; i++) {
        if (g_ufree[i].size_para >= size_para) {
            unsigned int base = g_ufree[i].seg;
            g_ufree[i].seg += size_para;
            g_ufree[i].size_para -= size_para;
            if (g_ufree[i].size_para == 0) {
                int j; for (j = i; j < g_ufreen - 1; j++) g_ufree[j] = g_ufree[j + 1];
                g_ufreen--;
            }
            g_ualloc[g_uallocn].seg = base;
            g_ualloc[g_uallocn].size_para = size_para;
            g_uallocn++;
            UMB_UNLOCK(flags);
            if (seg) *seg = base;
            if (actual_para) *actual_para = size_para;
            if (err) *err = 0;
            return 1;
        }
    }
    UMB_UNLOCK(flags);
    if (actual_para) *actual_para = largest;           /* unreachable in practice */
    if (err) *err = XMS_ERR_UMB_SMALLER;
    return 0;
}

int xms_umb_release(unsigned int seg, unsigned char *err)
{
    int i;
    UMB_LOCK(flags);
    for (i = 0; i < g_uallocn; i++) {
        if (g_ualloc[i].seg == seg) {
            ufree_insert(g_ualloc[i].seg, g_ualloc[i].size_para);
            for (; i < g_uallocn - 1; i++) g_ualloc[i] = g_ualloc[i + 1];
            g_uallocn--;
            UMB_UNLOCK(flags);
            if (err) *err = 0;
            return 1;
        }
    }
    UMB_UNLOCK(flags);
    if (err) *err = XMS_ERR_UMB_SEG;                   /* 0xB2 invalid UMB segment */
    return 0;
}

int xms_umb_realloc(unsigned int seg, unsigned int new_para, unsigned char *err)
{
    int i;
    UMB_LOCK(flags);
    for (i = 0; i < g_uallocn; i++) {
        if (g_ualloc[i].seg == seg) {
            unsigned int cur = g_ualloc[i].size_para;
            if (new_para == cur) { UMB_UNLOCK(flags); if (err) *err = 0; return 1; }

            if (new_para == 0) {                      /* cannot resize a UMB to 0 paras (use Release 11h) */
                UMB_UNLOCK(flags);
                if (err) *err = XMS_ERR_UMB_SMALLER;
                return 0;
            }
            if (new_para < cur) {                     /* shrink: return the tail */
                ufree_insert((unsigned int)(seg + new_para), (unsigned int)(cur - new_para));
                g_ualloc[i].size_para = new_para;
                UMB_UNLOCK(flags);
                if (err) *err = 0;
                return 1;
            } else {                                  /* grow into adjacent free extent */
                unsigned int want = (unsigned int)(seg + cur);
                unsigned int need = (unsigned int)(new_para - cur);
                int k;
                for (k = 0; k < g_ufreen; k++) {
                    if (g_ufree[k].seg == want && g_ufree[k].size_para >= need) {
                        g_ufree[k].seg += need;
                        g_ufree[k].size_para -= need;
                        if (g_ufree[k].size_para == 0) {
                            int j; for (j = k; j < g_ufreen - 1; j++) g_ufree[j] = g_ufree[j + 1];
                            g_ufreen--;
                        }
                        g_ualloc[i].size_para = new_para;
                        UMB_UNLOCK(flags);
                        if (err) *err = 0;
                        return 1;
                    }
                }
                UMB_UNLOCK(flags);
                if (err) *err = XMS_ERR_UMB_SMALLER;   /* 0xB0: cannot grow in place */
                return 0;
            }
        }
    }
    UMB_UNLOCK(flags);
    if (err) *err = XMS_ERR_UMB_SEG;
    return 0;
}

/* Maximum paragraph size `seg` can grow to in place (current + immediately
 * following free extent). Returned in DX on XMS 3.0 Fn 12h 0xB0 failure. */
unsigned int xms_umb_max_size(unsigned int seg)
{
    int i, k;
    unsigned int res = 0;
    UMB_LOCK(flags);
    for (i = 0; i < g_uallocn; i++) {
        if (g_ualloc[i].seg == seg) {
            unsigned int cur  = g_ualloc[i].size_para;
            unsigned int want = (unsigned int)(seg + cur);
            res = cur;
            for (k = 0; k < g_ufreen; k++) {
                if (g_ufree[k].seg == want) {
                    res = (unsigned int)(cur + g_ufree[k].size_para);
                    break;
                }
            }
            break;
        }
    }
    UMB_UNLOCK(flags);
    return res;
}
