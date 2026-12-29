/*============================================================================
 * mm_adapt_chipset.c - Adapt a chipset_ops_t to the mm_provider_t seam
 *
 * Wraps a lifted cache-kit chipset (ck286) as a memory provider:
 *   block_set(mode) -> shadow_set(region, mode)   [MM_MODE_* == SHADOW_*]
 *   block_get       -> shadow_get(region)
 *   nc_set          -> nc_write/nc_clear
 *   probe           -> ops->probe
 * and wires the chipset's A20 method into the mm_a20_* facility.
 *
 * The seg<->region map uses the standard 16 KB-granular UMA convention
 * (region = (seg - 0xC000) / 0x400). Capabilities are derived from the ops:
 * SHADOW/UMB only when shadow_regions > 0, NONCACHE only when nc_count > 0 -
 * so the current info-only 286 set reports A20 + detection + READBACK and
 * its memory ops light up automatically once shadow_set/nc_write are real.
 *============================================================================*/

#include "mm_provider.h"
#include "ck_hal.h"

#define UMA_BASE_SEG   0xC000u   /* shadow region 0 starts here */
#define BLK_SEG_STEP   0x400u    /* 16 KB = 0x400 paragraphs */

static int chip_probe(mm_provider_t *self)
{
    return ((const chipset_ops_t *)self->priv)->probe();
}

static int seg_to_region(const chipset_ops_t *ops, unsigned int seg)
{
    unsigned int idx;
    if (seg < UMA_BASE_SEG) return -1;
    idx = (seg - UMA_BASE_SEG) / BLK_SEG_STEP;
    if (idx >= (unsigned int)ops->shadow_regions) return -1;
    return (int)idx;
}

static int chip_block_set(mm_provider_t *self, mm_region_t r, int mode)
{
    const chipset_ops_t *ops = (const chipset_ops_t *)self->priv;
    int idx, b, n;
    if (ops->shadow_regions == 0) return MM_UNSUP;
    idx = seg_to_region(ops, r.seg);
    if (idx < 0) return MM_ERR_PARAM;
    n = (r.blocks > 0) ? (int)r.blocks : 1;
    if (idx + n > ops->shadow_regions) return MM_ERR_PARAM;
    for (b = 0; b < n; b++) {
        int rc = ops->shadow_set(idx + b, mode);   /* MM_MODE_* == SHADOW_* */
        if (rc != HAL_OK) return rc;
    }
    return MM_OK;
}

static int chip_block_get(mm_provider_t *self, unsigned int seg, int *mode)
{
    const chipset_ops_t *ops = (const chipset_ops_t *)self->priv;
    int idx, m;
    if (ops->shadow_regions == 0) return MM_UNSUP;
    idx = seg_to_region(ops, seg);
    if (idx < 0) return MM_ERR_PARAM;
    m = ops->shadow_get(idx);
    if (m < 0) return m;                  /* HAL_ERR_* passes through */
    if (mode) *mode = m;
    return MM_OK;
}

static int chip_nc_set(mm_provider_t *self, mm_region_t r, int enable)
{
    const chipset_ops_t *ops = (const chipset_ops_t *)self->priv;
    if (ops->nc_count == 0) return MM_UNSUP;
    if (enable)
        return ops->nc_write(0, (unsigned long)r.seg >> 6,        /* seg/64 = KB base */
                                (unsigned long)r.blocks * 16u);   /* 16 KB blocks     */
    return ops->nc_clear(0);
}

static int chip_region_count(mm_provider_t *self)
{
    return ((const chipset_ops_t *)self->priv)->shadow_regions;
}

static int chip_region_get(mm_provider_t *self, int idx, mm_region_t *out, int *mode)
{
    const chipset_ops_t *ops = (const chipset_ops_t *)self->priv;
    if (idx < 0 || idx >= ops->shadow_regions) return MM_UNSUP;
    out->seg    = (unsigned int)(UMA_BASE_SEG + (unsigned int)idx * BLK_SEG_STEP);
    out->blocks = 1;
    if (mode) { int m = ops->shadow_get(idx); *mode = (m < 0) ? MM_MODE_ROM : m; }
    return MM_OK;
}

int mm_from_chipset(mm_provider_t *out, const struct chipset_ops *ops_)
{
    const chipset_ops_t *ops = (const chipset_ops_t *)ops_;

    out->name        = ops->name;
    out->klass       = MM_PROV_CHIPSET;
    out->caps        = MM_CAP_READBACK
                     | (ops->shadow_regions ? (MM_CAP_SHADOW | MM_CAP_UMB) : 0u)
                     | (ops->nc_count       ? MM_CAP_NONCACHE             : 0u);
    out->page_kb     = 16;

    out->probe        = chip_probe;
    out->init         = mm_stub_init;
    out->done         = mm_stub_done;
    out->region_count = chip_region_count;
    out->region_get   = chip_region_get;
    out->block_set    = chip_block_set;
    out->block_get    = chip_block_get;
    out->map_page     = mm_stub_map_page;     /* chipsets don't bank-switch */
    out->unmap_window = mm_stub_unmap_window;
    out->window_count = 0;
    out->max_page     = 0;
    out->nc_set       = chip_nc_set;
    out->ext_base_kb  = mm_stub_ext_kb;
    out->ext_size_kb  = mm_stub_ext_kb;
    out->priv         = (void *)ops;          /* read back as const */

    /* Contribute this chipset's A20 method to the machine A20 facility. */
    mm_a20_register(ops->a20_get, ops->a20_set, ops->name);
    return MM_OK;
}

int mm_chipset_autodetect(mm_provider_t *out)
{
    const chipset_ops_t *cs = ck286_detect();
    if (cs == 0) return MM_UNSUP;
    return mm_from_chipset(out, cs);
}
