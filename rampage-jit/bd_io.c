/*============================================================================
 * bd_io.c - bare port + frame-memory primitives for the tier-0 EMS blob
 *
 * The EMS blob needs only four HAL primitives: io_read_byte/io_write_byte to
 * drive the board page registers, and bd_mem_read/bd_mem_write for the
 * installed-RAM frame probe (board_detect.c bd_count_pages). It does NOT use
 * the 286 chipset HAL (the legacy_ / generic_ / hal_stub_ helpers) that ck_io.c
 * also carries for the XMS tiers -- so the blob links THIS file instead of
 * ck_io.c, keeping that chipset code out of the resident tier-0 image.
 *
 * Target-only: host builds (unit tests) use ck_io.c's simulation, which defines
 * the same four primitives plus the cksim_* board model, so this file compiles
 * to nothing off-target and never collides with it.
 *============================================================================*/

#include "ck_hal.h"

#if defined(__WATCOMC__)
#include <conio.h>
#include <i86.h>   /* MK_FP */

unsigned char io_read_byte(unsigned int port)                     { return (unsigned char)inp(port); }
void          io_write_byte(unsigned int port, unsigned char val) { outp(port, val); }

unsigned char bd_mem_read(unsigned int seg, unsigned int off)
{
    return *(volatile unsigned char far *)MK_FP(seg, off);
}
void bd_mem_write(unsigned int seg, unsigned int off, unsigned char val)
{
    *(volatile unsigned char far *)MK_FP(seg, off) = val;
}

#endif
