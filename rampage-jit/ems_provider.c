/*============================================================================
 * ems_provider.c - INIT-time seeding of the EMS provider (tier-0)
 *
 * The bridge the resident INIT path calls once it has (1) recognized a
 * compatible bank-switched board and (2) reserved a free 64 KB page-frame
 * window in the UMA (the same UMA discovery as #74). ems_provider_init()
 * validates the frame, binds the board JIT backend, and resets the manager --
 * after which INT 67h is live. Pure C (the asm does only the vector hook +
 * device chain), so the provisioning decision is host-testable.
 *
 * EMS is tier-0 only and opt-in (/EMS); the INIT path simply does not call this
 * on 286+ or without the option, and a return of 0 means "EMS not provisioned"
 * (no board, no valid frame, or no pages) -- INIT then skips the INT 67h hook
 * and the EMMXXXX0 device chain. See docs/EMS_DESIGN.md.
 *============================================================================*/

#include "ems.h"
#include "ems_board.h"
#include "board.h"

static int          g_active;    /* 1 once EMS is provisioned                 */
static unsigned int g_frame;     /* the active page-frame segment (0 if off)  */

/* A valid 64 KB EMS page frame sits in the UMA, is 16 KB-aligned, and its four
 * windows fit below 1 MB. (Whether the window is actually free is the UMA
 * scanner's job; here we just sanity-check the segment INIT hands us.) */
static int frame_ok(unsigned int seg)
{
    if (seg < 0xA000u)                                          return 0;
    if (seg & 0x03FFu)                                          return 0;  /* 16 KB-aligned */
    if ((unsigned long)seg + EMS_PHYS_PAGES * 0x400u > 0x10000UL) return 0; /* fits < 1 MB */
    return 1;
}

/* Seed the manager from a recognized board + reserved frame + board page count.
 * frame_seg == 0 takes the board descriptor's default frame. Returns 1 if EMS
 * is now provisioned (INT 67h should be hooked + EMMXXXX0 chained), else 0. */
int ems_provider_init(const board_descriptor_t *bd, unsigned int frame_seg,
                      unsigned int total_pages)
{
    g_active = 0;
    g_frame  = 0;
    ems_backend_set(0, 0u, 0u);                 /* tear down any prior provider */

    if (bd == 0)                  return 0;     /* no board recognized        */
    if (frame_seg == 0)           frame_seg = bd->frame_seg;
    if (!frame_ok(frame_seg))     return 0;     /* no usable page frame       */
    if (total_pages == 0)         return 0;     /* board reports no pages      */

    ems_board_install(bd, frame_seg, total_pages);
    if (ems_status() != EMS_OK)   return 0;     /* backend bind failed (e.g. window off board) */
    ems_init();

    g_active = 1;
    g_frame  = frame_seg;
    return 1;
}

/* INIT queries: did EMS come up, and at which frame? (asm uses these to decide
 * whether to hook INT 67h / chain the device, and to fill 41h's frame.) */
int          ems_provider_active(void) { return g_active; }
unsigned int ems_provider_frame(void)  { return g_frame; }
