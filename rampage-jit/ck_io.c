/*============================================================================
 * ck_io.c - Legacy port I/O + generic helpers for the lifted 286 chipsets
 *
 * Lifted/trimmed from cache-kit CK_IO.C and CK_HAL.C. On the DOS target the
 * port primitives use Watcom inp()/outp(); on a host build they route to a
 * simulated 0x22/0x23 index/data register file + port 0x92, so the lifted
 * chipset detection / A20 / register logic can be unit-tested off-target.
 *============================================================================*/

#include "ck_hal.h"

#if defined(__WATCOMC__)
#include <conio.h>

unsigned char io_read_byte(unsigned int port)            { return (unsigned char)inp(port); }
void          io_write_byte(unsigned int port, unsigned char val) { outp(port, val); }

#else /* ---- host I/O simulation ---- */

static unsigned char sim_regs[256];   /* 0x22/0x23 index/data register file */
static unsigned char sim_idx;         /* last index written to 0x22         */
static unsigned char sim_p92;         /* port 0x92                          */
static int           sim_win_lo = 0x00; /* readable data-port window low     */
static int           sim_win_hi = 0xFF; /* readable data-port window high    */

unsigned char io_read_byte(unsigned int port)
{
    if (port == 0x22) return sim_idx;   /* index latch reads back (real NEAT) */
    if (port == 0x23) {
        if ((int) sim_idx >= sim_win_lo && (int) sim_idx <= sim_win_hi)
            return sim_regs[sim_idx];
        return 0xFF;                    /* index outside decoded window -> float */
    }
    if (port == 0x92) return sim_p92;
    return 0xFF;                        /* unmapped -> floating bus */
}

void io_write_byte(unsigned int port, unsigned char val)
{
    if (port == 0x22)      sim_idx = val;
    else if (port == 0x23) sim_regs[sim_idx] = val;
    else if (port == 0x92) sim_p92 = val;
}

void          cksim_reset(void)                              { int i; for (i=0;i<256;i++) sim_regs[i]=0; sim_idx=0; sim_p92=0; sim_win_lo=0x00; sim_win_hi=0xFF; }
void          cksim_set_reg(unsigned char reg, unsigned char val) { sim_regs[reg] = val; }
unsigned char cksim_get_reg(unsigned char reg)              { return sim_regs[reg]; }
void          cksim_set_p92(unsigned char val)              { sim_p92 = val; }
unsigned char cksim_get_p92(void)                           { return sim_p92; }
void          cksim_set_reg_window(int lo, int hi)          { sim_win_lo = lo; sim_win_hi = hi; }

#endif

/*--- legacy index/data port access (0x22/0x23) ---*/

unsigned char legacy_read_reg(unsigned int index_port, unsigned int data_port,
                              unsigned char reg)
{
    io_write_byte(index_port, reg);
    return io_read_byte(data_port);
}

void legacy_write_reg(unsigned int index_port, unsigned int data_port,
                      unsigned char reg, unsigned char val)
{
    io_write_byte(index_port, reg);
    io_write_byte(data_port, val);
}

unsigned char legacy_read_22_23(unsigned char reg)            { return legacy_read_reg(0x22, 0x23, reg); }
void          legacy_write_22_23(unsigned char reg, unsigned char val) { legacy_write_reg(0x22, 0x23, reg, val); }

int legacy_port_valid(unsigned int index_port, unsigned int data_port)
{
    unsigned char val1, val2;
    /* Select benign index 0x00 and read data twice; floating/unmapped bus
       returns 0xFF or inconsistent reads. (Lifted from cache-kit.) */
    io_write_byte(index_port, 0x00);
    val1 = io_read_byte(data_port);
    val2 = io_read_byte(data_port);
    if (val1 != val2) return 0;
    if (val1 == 0xFF) return 0;
    return 1;
}

/*--- generic helpers ---*/

/* 286 has no CPU cache instruction; CPU-level flush is a safe no-op.
 * (cache-kit routes this through a 486+ WBINVD; on a 286 that path no-ops.) */
int generic_invd_flush(void) { return HAL_OK; }

#define PORT_92        0x92
#define PORT_92_RESET  0x01
#define PORT_92_A20    0x02

int generic_port92_a20_get(void)
{
    unsigned char val = io_read_byte(PORT_92);
    return (val & PORT_92_A20) ? 1 : 0;
}

int generic_port92_a20_set(int enable)
{
    unsigned char val = io_read_byte(PORT_92);
    val &= ~PORT_92_RESET;                 /* never set the reset bit! */
    if (enable) val |= PORT_92_A20;
    else        val &= ~PORT_92_A20;
    io_write_byte(PORT_92, val);
    return HAL_OK;
}

/*--- unsupported-op stubs ---*/

int hal_stub_unsupported_i(int x)                          { (void)x; return HAL_ERR_UNSUP; }
int hal_stub_unsupported_ii(int x, int y)                  { (void)x; (void)y; return HAL_ERR_UNSUP; }
int hal_stub_unsupported_iull(int x, unsigned long y, unsigned long z)
                                                           { (void)x; (void)y; (void)z; return HAL_ERR_UNSUP; }
int hal_stub_nc_read(int idx, nc_region_t *r)
{
    (void)idx;
    if (r) { r->base_kb = 0; r->size_kb = 0; r->active = 0; }
    return HAL_ERR_UNSUP;
}
