/*============================================================================
 * mm_provider.c - UNSUP stubs, provider registry, action-layer convenience
 *============================================================================*/

#include "mm_provider.h"

#ifdef XMM_ENGINE
/* Resident XMS engines never register mm_provider_t or A20 hooks; keep only
 * the two symbols referenced by xms_a20.c so dead registry code stays out. */
int mm_a20_get(void)       { return MM_UNSUP; }
int mm_a20_set(int enable) { (void)enable; return MM_UNSUP; }
#else

/*--- UNSUP stubs -----------------------------------------------------------*/
int  mm_stub_probe(mm_provider_t *self)            { (void)self; return 0; }
int  mm_stub_init(mm_provider_t *self)             { (void)self; return MM_OK; }
void mm_stub_done(mm_provider_t *self)             { (void)self; }
int  mm_stub_region_count(mm_provider_t *self)     { (void)self; return 0; }
int  mm_stub_region_get(mm_provider_t *self, int idx, mm_region_t *out, int *mode)
                                                   { (void)self;(void)idx;(void)out;(void)mode; return MM_UNSUP; }
int  mm_stub_block_set(mm_provider_t *self, mm_region_t r, int mode)
                                                   { (void)self;(void)r;(void)mode; return MM_UNSUP; }
int  mm_stub_block_get(mm_provider_t *self, unsigned int seg, int *mode)
                                                   { (void)self;(void)seg;(void)mode; return MM_UNSUP; }
int  mm_stub_map_page(mm_provider_t *self, unsigned char window, unsigned int page)
                                                   { (void)self;(void)window;(void)page; return MM_UNSUP; }
int  mm_stub_unmap_window(mm_provider_t *self, unsigned char window)
                                                   { (void)self;(void)window; return MM_UNSUP; }
int  mm_stub_nc_set(mm_provider_t *self, mm_region_t r, int enable)
                                                   { (void)self;(void)r;(void)enable; return MM_UNSUP; }
unsigned long mm_stub_ext_kb(mm_provider_t *self)  { (void)self; return 0; }

/*--- registry --------------------------------------------------------------*/
static mm_provider_t *g_reg[MM_MAX_PROVIDERS];
static int            g_reg_n = 0;

int mm_register(mm_provider_t *p)
{
    if (g_reg_n >= MM_MAX_PROVIDERS) return MM_ERR_PARAM;
    g_reg[g_reg_n++] = p;
    return MM_OK;
}

int            mm_provider_count(void) { return g_reg_n; }
mm_provider_t *mm_provider_at(int idx) { return (idx >= 0 && idx < g_reg_n) ? g_reg[idx] : 0; }
#ifndef __WATCOMC__
void           mm_reset(void)          { g_reg_n = 0; }   /* host/test re-init; not in the resident yet */
#endif

mm_provider_t *mm_find(unsigned int need, unsigned int seg)
{
    int i;
    for (i = 0; i < g_reg_n; i++) {
        mm_provider_t *p = g_reg[i];
        if ((p->caps & need) == need) {
            int n = p->region_count(p);
            int j;
            for (j = 0; j < n; j++) {
                mm_region_t r;
                int mode;
                if (p->region_get(p, j, &r, &mode) == MM_OK) {
                    unsigned int end = r.seg + (unsigned int)r.blocks * 0x400u;
                    if (seg >= r.seg && seg < end) return p;
                }
            }
        }
    }
    return 0;
}

/*--- action-layer convenience ----------------------------------------------*/
int mm_claim_umb(mm_region_t r)
{
    mm_provider_t *p = mm_find(MM_CAP_UMB, r.seg);
    return p ? p->block_set(p, r, MM_MODE_RW) : MM_UNSUP;
}

int mm_shadow_rom(mm_region_t r)
{
    mm_provider_t *p = mm_find(MM_CAP_SHADOW, r.seg);
    return p ? p->block_set(p, r, MM_MODE_RO) : MM_UNSUP;
}

int mm_make_noncacheable(mm_region_t r)
{
    mm_provider_t *p = mm_find(MM_CAP_NONCACHE, r.seg);
    return p ? p->nc_set(p, r, 1) : MM_UNSUP;
}

/*--- A20 facility -----------------------------------------------------------*/
static int        (*g_a20_get)(void)   = 0;
static int        (*g_a20_set)(int)    = 0;
static const char  *g_a20_name         = 0;

void mm_a20_register(int (*get)(void), int (*set)(int), const char *name)
{
    g_a20_get  = get;
    g_a20_set  = set;
    g_a20_name = name;
}

int         mm_a20_get(void)        { return g_a20_get ? g_a20_get() : MM_UNSUP; }
int         mm_a20_set(int enable)  { return g_a20_set ? g_a20_set(enable) : MM_UNSUP; }
const char *mm_a20_name(void)       { return g_a20_name ? g_a20_name : "(none)"; }
#endif /* !XMM_ENGINE */
