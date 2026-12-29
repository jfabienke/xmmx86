/*============================================================================
 * mm_adapt_board.c - Adapt a board_descriptor_t to the mm_provider_t seam
 *
 * map_page  -> the descriptor-driven JIT emitter (AST path = the byte-verified
 *              synthesize_map_page).
 * block_set(RW)  -> convert UMA segment to the board's native window, map a
 *                   DRAM page there and leave it (a static UMB from the card).
 * block_set(RO)  -> MM_UNSUP (a card can't shadow motherboard ROM it doesn't decode).
 * nc_set / ext_* -> MM_UNSUP (chipset / extended-memory provider territory).
 *============================================================================*/

#include "mm_provider.h"
#include "board.h"

#if defined(__WATCOMC__) && defined(RUN_ON_HARDWARE)
#  include <conio.h>   /* outp */
#  include <i86.h>     /* far pointers */
#endif

typedef struct {
    const board_descriptor_t *bd;
    unsigned char             code[64];   /* last synthesized primitive */
    unsigned int              code_len;
    unsigned int              next_page;  /* trivial UMB page allocator */
} board_state_t;

static board_state_t g_bstate[MM_MAX_PROVIDERS];
static int           g_bstate_n = 0;

static board_state_t *bstate(mm_provider_t *self) { return (board_state_t *)self->priv; }

static int board_probe(mm_provider_t *self)
{
    (void)self;
    /* TODO(hw): EMS port write/read-back signature probe. Assume present here. */
    return 1;
}

static int board_init(mm_provider_t *self)
{
    board_state_t *st = bstate(self);
    if (st->bd->commit == COMMIT_ENABLE_ONCE) {
#if defined(__WATCOMC__) && defined(RUN_ON_HARDWARE)
        outp(st->bd->commit_port, 1);   /* one-time banking enable (e.g. smbaker) */
#endif
    }
    return MM_OK;
}

static int board_map_page(mm_provider_t *self, unsigned char window, unsigned int page)
{
    board_state_t *st = bstate(self);
    st->code_len = (unsigned int)bd_synthesize_map(st->bd, st->code, window, page);
    if (st->code_len == 0) return MM_ERR_PARAM;

#if defined(__WATCOMC__) && defined(RUN_ON_HARDWARE)
    /* Execute the synthesized block. It lives in a data buffer, so patch its
     * trailing near RET (0xC3) to a far RET (0xCB) and far-call it. */
    st->code[st->code_len - 1] = 0xCB;
    {
        void (__far *fn)(void) = (void (__far *)(void))(void __far *)st->code;
        fn();
    }
    st->code[st->code_len - 1] = 0xC3;   /* restore for inspection */
#endif
    return MM_OK;
}

static int board_block_set(mm_provider_t *self, mm_region_t r, int mode)
{
    board_state_t *st = bstate(self);
    int w, b, n;

    if (mode == MM_MODE_RW) {
        w = bd_window_for_seg(st->bd, r.seg);
        if (w < 0) return MM_ERR_PARAM;
        n = (r.blocks > 0) ? (int)r.blocks : 1;
        /* Prevalidate the entire window and page interval before emitting any
         * hardware map so a failed request never leaves partial state! (M5) */
        if (w + n > (int)st->bd->window_count) return MM_ERR_PARAM;
        if (st->next_page > st->bd->max_page ||
            (unsigned int)n > (st->bd->max_page - st->next_page + 1u))
            return MM_ERR_PARAM;
        for (b = 0; b < n; b++) {
            int rc = board_map_page(self, (unsigned char)(w + b), st->next_page + (unsigned int)b);
            if (rc != MM_OK) return rc;
        }
        st->next_page += (unsigned int)n;
        return MM_OK;
    }
    if (mode == MM_MODE_ROM) return MM_UNSUP;   /* TODO: unmap window */
    return MM_UNSUP;                            /* MM_MODE_RO: card can't shadow ROM */
}

static int board_region_count(mm_provider_t *self) { (void)self; return 1; }

static int board_region_get(mm_provider_t *self, int idx, mm_region_t *out, int *mode)
{
    board_state_t *st = bstate(self);
    if (idx != 0) return MM_UNSUP;
    if (st->bd->emitter == EMIT_AST_RAMPAGE) {
        out->seg = 0xA000; out->blocks = 20;       /* 0xA0000-0xEFFFF mappable */
    } else {
        out->seg = st->bd->frame_seg; out->blocks = st->bd->window_count;
    }
    if (mode) *mode = MM_MODE_ROM;                 /* unclaimed until block_set */
    return MM_OK;
}

int mm_from_board(mm_provider_t *out, const struct board_descriptor *bd)
{
    board_state_t *st;
    if (g_bstate_n >= MM_MAX_PROVIDERS) return MM_ERR_PARAM;
    st = &g_bstate[g_bstate_n++];
    st->bd = bd; st->code_len = 0; st->next_page = 0;

    out->name        = bd->name;
    out->klass       = MM_PROV_BOARD;
    out->caps        = MM_CAP_UMB | MM_CAP_BANKSWITCH | MM_CAP_BACKFILL
                     | (bd->readable ? MM_CAP_READBACK : 0u);
    out->page_kb     = 16;

    out->probe        = board_probe;
    out->init         = board_init;
    out->done         = mm_stub_done;
    out->region_count = board_region_count;
    out->region_get   = board_region_get;
    out->block_set    = board_block_set;
    out->block_get    = mm_stub_block_get;
    out->map_page     = board_map_page;
    out->unmap_window = mm_stub_unmap_window;
    out->window_count = bd->window_count;
    out->max_page     = bd->max_page;
    out->nc_set       = mm_stub_nc_set;
    out->ext_base_kb  = mm_stub_ext_kb;
    out->ext_size_kb  = mm_stub_ext_kb;
    out->priv         = st;
    return MM_OK;
}

/* Test/inspection accessor: the last primitive synthesized by map_page. */
const unsigned char *mm_board_last_code(mm_provider_t *self, unsigned int *len)
{
    board_state_t *st = bstate(self);
    if (len) *len = st->code_len;
    return st->code;
}
