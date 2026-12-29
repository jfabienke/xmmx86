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
/* io_read_word/io_write_word (16-bit bus, TACT83442 /C=16) are TARGET-defined in
 * ck_shadow.c so they land ONLY in the CHIP blob, not the resident (ck_io.c links
 * into every XMS tier -- keeping inpw/outpw out of it preserves the byte-identical
 * lean resident). The host build defines the simulated versions below. */
/* bd_mem_read/bd_mem_write (the EMS frame probe seam) are TARGET-defined in
 * bd_io.c, which the tier-0 EMS blob links instead of this file; the XMS tiers
 * that link ck_io.c don't use them. The host simulation below provides them. */

#else /* ---- host I/O simulation ---- */

static unsigned char sim_regs[256];   /* 0x22/0x23 index/data register file */

/* VLSI VL82C202 (/C=02): two 8-bit config regs behind port 0x9F, reached by an
 * access counter (VTI databook + VLSI VEMM.ASM: 8 don't-care accesses to arm, then
 * access 9 = RER read-enable, access 10 = WPR write-protect; EITHER direction counts;
 * counter wraps after 10). sim_vl[0]=RER (per-64K read/shadow enable), sim_vl[1]=WPR
 * (per-64K write-protect, bit SET = protected). sim_vl_cnt = 0..9 access index. */
static unsigned char sim_vl[2];
static int           sim_vl_cnt;

/* OPTi 82C682 (/C=10): EISA nibble-paired port bank 0xC36-0xC3F. 10 ports, each
 * latching one 4-bit region-state nibble (byte b lo=0xC36+2b, hi=0xC37+2b). */
static unsigned char sim_682[10];
/* EISA machine gate for /C=10: cksim_set_eisa(1) makes ck_eisa_present() report an
 * EISA box so c10_probe proceeds; default 0 (non-EISA) so the gate is exercised. */
static int           sim_eisa;

/* SiS 85C310 (/C=17): shadow config at index 0x83 (OUT 0x22,0x83), then two
 * contiguous accesses to port 0x23 -> Register 00 then Register 01 (auto-advance).
 * sim_sis[0]=Reg00, sim_sis[1]=Reg01; sim_sis_cnt = which of the 2 is next. Port
 * 0x822 = refresh-disable toggle (reads only, harmless). */
static unsigned char sim_sis[2];
static int           sim_sis_cnt;
static int           sim_sis_active;   /* 0 => idx 0x83 floats (no SiS present) */
static unsigned char sim_idx;         /* last index written to 0x22         */
static unsigned char sim_p92;         /* port 0x92                          */
/* Configurable index/data port pair so the non-C&T families are host-testable
 * through the same register file: default 0x22/0x23 (leaves every existing test
 * unchanged); cksim_set_ports() retargets to 0x22/0x24 (OPTi/SiS/ETEQ Class B) or
 * 0xEC/0xED (VLSI SCAMP/TOPCAT + SUNTAC Class C). The index port keeps latch
 * read-back (real NEAT/VLSI behavior). Only the register-file path is retargeted;
 * the board/Kingston/Headland sims and 0x92/0x64/0x60 keep their fixed ports. */
static unsigned int  sim_idx_port = 0x22;
static unsigned int  sim_data_port = 0x23;
static int           sim_win_lo = 0x00; /* readable data-port window low     */
static int           sim_win_hi = 0xFF; /* readable data-port window high    */
static unsigned char sim_kbc_out = 0x01; /* 8042 output port: bit1=A20, bit0=!reset */
static unsigned char sim_kbc_cmd;        /* last command byte written to 0x64       */
static int           sim_kbc_rdpend;     /* 1 => next 0x60 read returns output port */

/* Simulated bank-switched EMS board (for board_detect.c probe tests). Models the
 * two register decodes from 86Box isamem.c: high-offset (window W reg at
 * base|(W<<14)) and consecutive (base+W). A page register reads back as
 * page | (enabled ? 0x80 : 0); an absent board floats to 0xFF (default below). */
static int           sim_bd_active;
static unsigned int  sim_bd_base;
static int           sim_bd_hioff;       /* 1 = high-offset, 0 = consecutive       */
static unsigned char sim_bd_windows;
static unsigned int  sim_bd_maxpage;
static unsigned char sim_bd_page[8];
static unsigned char sim_bd_en[8];
/* Installed-RAM model for the bd_count_pages probe: sim_bd_installed populated
 * 16 KB pages, each holding one signature byte at frame offset 0 (the probe only
 * touches offset 0 of window 0). A page >= sim_bd_installed has no RAM -> the
 * frame reads open bus (0xFF) and writes are dropped, mirroring 86Box isamem
 * disabling the window when the page exceeds the configured size. */
static unsigned int  sim_bd_installed;
static unsigned char sim_bd_cell[512];
/* Frame segment the board's RAM appears at (0 = legacy "own all frame reads", the
 * default so existing tests are unchanged). When set, bd_mem_read/write back RAM
 * only at this segment -- so the frame-backing probe (board_detect.c bd_frame_backed)
 * can distinguish same-base boards with different fixed frames (EV-165A E000 vs
 * Above Board Plus 8 C000). */
static unsigned int  sim_bd_frameseg;
/* EV-159 programmable-frame model: odd-port writes assemble a 3-bit frame_val
 * (bit W = bit7 of the write to window W's odd port), and the frame RAM moves to
 * 0xC400 + (frame_val<<10). bd_program_frame drives this; the sim then backs RAM
 * at the newly-programmed segment. */
static unsigned char sim_bd_frameval;

/* Simulated Kingston/82C631 add-in board (EMIT_KINGSTON_C631 probe tests): base+0
 * status/regset, base+1 regset select, base+2 logical-register select, base+3/+4
 * page lo/hi per register, base+5 control/enable. The page registers respond only
 * when the mapper is enabled (base+5 bit7), mirroring KTCEMM's enable-then-test. */
static int           sim_kbd_active;
static unsigned int  sim_kbd_base;
static unsigned char sim_kbd_sel;          /* current logical register (base+2)    */
static unsigned char sim_kbd_lo[64];       /* page-low per register (base+3)       */
static unsigned char sim_kbd_hi[64];       /* page-high/ctrl per register (base+4) */
static unsigned char sim_kbd_ctl;          /* base+5 control/enable                */
static unsigned char sim_kbd_regset;       /* base+1 register-set select           */

/* Simulated C&T 82C631 chipset EMS mapper (bd_chipset_enable tests). When active, the
 * EMS-config register 0x6D round-trips through the 0x22/0x23 file (so the writability
 * detect passes); when inactive, reg 0x6D floats 0xFF (chipset absent). Writing the
 * enable pattern (0xC0) to master-control reg 0xB0 brings up a Kingston-compatible
 * window at the base programmed in reg 0x6D low nibble -- modelling the 82C631 exposing
 * its I/O window once enabled. */
static int           sim_ctn_active;

/* Simulated Headland HT12/HT18 chipset EMS (EMIT_INDEX_DATA / bd_probe_headland tests).
 * Models the four decode ports at the data base (0x1EC): base+1 (0x1ED) = CRI index,
 * base+3 (0x1EF) = CRI data (writes cr0 when index 0; cr0 bit1 = global EMS enable),
 * base+2 (0x1EE) = MAR page-register select, base (0x1EC) = map-register byte (mr =
 * val|0xFF00, bit9 enable set, per headland.c hl_write). The frame's window-0 slot
 * backs a per-page cell when EMS is enabled. Mutually exclusive with the other sims. */
/* Simulated TI TACT83442 (/C=16) 16-bit WORD bus: a register ADDRESS is latched on
 * port 0x26, then a data word is read/written on port 0x24 (address-mapped config
 * space, NOT a byte index/data pair). Address space modelled: config words
 * 0x0000-0x00FF and page-descriptor slots 0x8000-0x80FF. Mutually exclusive with
 * the other sims. Handled in io_read_word/io_write_word below. */
static int           sim_tact_active;
static unsigned int  sim_tact_addr;      /* last address latched on port 0x26     */
static unsigned int  sim_tact_cfg[256];  /* config words 0x0000-0x00FF            */
static unsigned int  sim_tact_desc[256]; /* descriptor slots 0x8000-0x80FF        */

static int           sim_hl_active;
static unsigned int  sim_hl_base;        /* data port (0x1EC)                     */
static unsigned int  sim_hl_frameseg;    /* UMA frame seg (D000)                   */
static unsigned int  sim_hl_baseslot;    /* window-0 page-register slot (28)       */
static unsigned char sim_hl_cr0;         /* cr[0]: bit1 = EMS enable (init 0x04)   */
static unsigned char sim_hl_cri;         /* CRI index latch (base+1)               */
static unsigned char sim_hl_mar;         /* MAR page-register select (base+2)      */
static unsigned int  sim_hl_mr[64];      /* map registers (base data-port writes)  */
static unsigned char sim_hl_cell[64];    /* per-page signature backing             */

static int sim_bd_decode(unsigned int port, int *vpage)
{
    if (!sim_bd_active) return 0;
    if (sim_bd_hioff) {
        if ((port & 0x3FFFu) == sim_bd_base) {
            unsigned int w = port >> 14;
            if (w < sim_bd_windows) { *vpage = (int) w; return 1; }
        }
        return 0;
    }
    if (port >= sim_bd_base && port < sim_bd_base + sim_bd_windows) {
        *vpage = (int)(port - sim_bd_base);
        return 1;
    }
    return 0;
}

unsigned char io_read_byte(unsigned int port)
{
    if (sim_kbd_active && port >= sim_kbd_base && port <= sim_kbd_base + 5) {
        unsigned int off = port - sim_kbd_base;
        if (off == 0) return (unsigned char)(sim_kbd_regset & 0x07); /* status/current regset */
        if (off == 5) return sim_kbd_ctl;
        if (!(sim_kbd_ctl & 0x80)) return 0xFF;             /* mapper disabled -> float */
        if (off == 3) return sim_kbd_lo[sim_kbd_sel & 0x3F];
        if (off == 4) return sim_kbd_hi[sim_kbd_sel & 0x3F];
        return 0xFF;
    }
    if (sim_hl_active && port >= sim_hl_base && port <= sim_hl_base + 3u) {
        unsigned int off = port - sim_hl_base;
        if (off == 2u) return sim_hl_mar;                                  /* MAR read-back */
        if (off == 0u) return (unsigned char)(sim_hl_mr[sim_hl_mar & 0x3Fu] & 0xFFu); /* mr low */
        return 0xFF;
    }
    if (port == sim_idx_port) return sim_idx;   /* index latch reads back (real NEAT/VLSI) */
    if (port == sim_data_port) {
        if (sim_idx == 0x83u) {         /* SiS 85C310: 2-access window Reg00/Reg01 */
            unsigned char r;
            if (!sim_sis_active) return 0xFF;   /* no SiS -> undecoded index floats */
            r = sim_sis[sim_sis_cnt & 1];
            if (sim_sis_cnt < 2) sim_sis_cnt++;
            return r;
        }
        if (sim_idx == 0x6Du && !sim_ctn_active)
            return 0xFF;                /* EMS-config reg 0x6D decodes only on a C&T EMS chipset */
        if ((int) sim_idx >= sim_win_lo && (int) sim_idx <= sim_win_hi)
            return sim_regs[sim_idx];
        return 0xFF;                    /* index outside decoded window -> float */
    }
    if (port == 0x822) return 0x00;     /* SiS 85C310 refresh-disable toggle (harmless read) */
    if (port == 0x92) return sim_p92;
    if (port == 0x9F) {                 /* VL82C20x: return AH then AL after the 8x arm */
        unsigned char r = (sim_vl_cnt == 8) ? sim_vl[0]      /* access 9 = RER */
                        : (sim_vl_cnt == 9) ? sim_vl[1]      /* access 10 = WPR */
                        : 0x00;                              /* arm reads: don't-care */
        if (++sim_vl_cnt >= 10) sim_vl_cnt = 0;
        return r;
    }
    if (port >= 0xC36 && port <= 0xC3F)  /* OPTi 82C682: one nibble per port */
        return (unsigned char)(sim_682[port - 0xC36] & 0x0F);
    if (port == 0x64) return (unsigned char)(sim_kbc_rdpend ? 0x01 : 0x00); /* 8042 status: OBF */
    if (port == 0x60) {                 /* 8042 data: output-port readback after cmd 0xD0 */
        if (sim_kbc_rdpend) { sim_kbc_rdpend = 0; return sim_kbc_out; }
        return 0xFF;
    }
    {   /* simulated board page register? */
        int vp;
        if (sim_bd_decode(port, &vp))
            return (unsigned char)(sim_bd_page[vp] | (sim_bd_en[vp] ? 0x80 : 0));
    }
    return 0xFF;                        /* unmapped -> floating bus */
}

void io_write_byte(unsigned int port, unsigned char val)
{
    if (sim_kbd_active && port >= sim_kbd_base && port <= sim_kbd_base + 5) {
        unsigned int off = port - sim_kbd_base;
        if      (off == 1) sim_kbd_regset = val;
        else if (off == 2) sim_kbd_sel = (unsigned char)(val & 0x3F);
        else if (off == 5) sim_kbd_ctl = val;
        else if (sim_kbd_ctl & 0x80) {              /* page regs writable only when enabled */
            if      (off == 3) sim_kbd_lo[sim_kbd_sel] = val;
            else if (off == 4) sim_kbd_hi[sim_kbd_sel] = val;
        }
        return;
    }
    if (sim_hl_active && port >= sim_hl_base && port <= sim_hl_base + 3u) {
        unsigned int off = port - sim_hl_base;
        if      (off == 1u) sim_hl_cri = val;                        /* CRI index (0x1ED) */
        else if (off == 3u) { if (sim_hl_cri == 0u) sim_hl_cr0 = val; }  /* CRI data -> cr0 (0x1EF) */
        else if (off == 2u) sim_hl_mar = val;                        /* MAR select (0x1EE) */
        else if (off == 0u) sim_hl_mr[sim_hl_mar & 0x3Fu] = 0xFF00u | val; /* mr byte (0x1EC) */
        return;
    }
    if (port == sim_idx_port)      { sim_idx = val; if (val == 0x83u) sim_sis_cnt = 0; }
    else if (port == sim_data_port) {
        if (sim_idx == 0x83u) {         /* SiS 85C310: 2-access window -> Reg00, Reg01 */
            if (sim_sis_active && sim_sis_cnt < 2) sim_sis[sim_sis_cnt++] = val;
            return;
        }
        sim_regs[sim_idx] = val;
        /* C&T 82C631: writing the enable pattern (0xC0) to master-control reg 0xB0 brings
         * up the Kingston-compatible I/O window at the base programmed in reg 0x6D low
         * nibble (base = 0x208 | (nibble<<4)) -- the chipset exposing its window. */
        if (sim_ctn_active && sim_idx == 0xB0u && (val & 0xC0u) == 0xC0u) {
            unsigned int base = 0x208u + (((unsigned int)(sim_regs[0x6Du] & 0x0Fu)) << 4);
            int i;
            sim_kbd_active = 1; sim_kbd_base = base;
            sim_kbd_sel = 0; sim_kbd_ctl = 0; sim_kbd_regset = 0;
            for (i = 0; i < 64; i++) { sim_kbd_lo[i] = 0; sim_kbd_hi[i] = 0; }
            sim_bd_active = 0;
        }
    }
    else if (port == 0x92) sim_p92 = val;
    else if (port == 0x9F) {            /* VL82C20x: 8x arm, then AH, then AL */
        if      (sim_vl_cnt == 8) sim_vl[0] = val;   /* access 9  = RER */
        else if (sim_vl_cnt == 9) sim_vl[1] = val;   /* access 10 = WPR */
        if (++sim_vl_cnt >= 10) sim_vl_cnt = 0;      /* arm writes: don't-care */
    }
    else if (port >= 0xC36 && port <= 0xC3F)  /* OPTi 82C682: latch one nibble per port */
        sim_682[port - 0xC36] = (unsigned char)(val & 0x0F);
    else if (port == 0x64) { sim_kbc_cmd = val; if (val == 0xD0) sim_kbc_rdpend = 1; }
    else if (port == 0x60) { if (sim_kbc_cmd == 0xD1) { sim_kbc_out = val; sim_kbc_cmd = 0; } }
    /* EV-159 frame-config: odd port of window W carries bit7 of frame_val bit W. */
    else if (sim_bd_active && sim_bd_hioff && (port & 1u) &&
             ((port & 0x3FFEu) == sim_bd_base)) {
        unsigned int w = port >> 14;
        if (w < 3u) {
            if (val & 0x80u) sim_bd_frameval |= (unsigned char)(1u << w);
            else             sim_bd_frameval &= (unsigned char)(~(1u << w) & 0xFFu);
            sim_bd_frameseg = 0xC400u + ((unsigned int)sim_bd_frameval << 10);
        }
    }
    else {
        int vp;
        if (sim_bd_decode(port, &vp)) {
            if (sim_bd_hioff) {
                sim_bd_page[vp] = (unsigned char)(val & 0x7f);
                sim_bd_en[vp]   = (val & 0x80) ? 1 : 0;
            } else {                            /* consecutive: value is the page */
                sim_bd_page[vp] = val;
                sim_bd_en[vp]   = (val <= sim_bd_maxpage) ? 1 : 0;
            }
        }
    }
}

/* 16-bit word bus (TACT83442 /C=16 on 0x24/0x26; Headland map reg on 0x1EC). */
unsigned int io_read_word(unsigned int port)
{
    if (sim_hl_active && port == sim_hl_base)
        return sim_hl_mr[sim_hl_mar & 0x3Fu];
    if (sim_tact_active && port == 0x24u) {
        unsigned int a = sim_tact_addr;
        if (a < 0x100u) return sim_tact_cfg[a];
        if (a >= 0x8000u && a < 0x8100u) return sim_tact_desc[a - 0x8000u];
        return 0xFFFFu;                       /* undecoded address floats */
    }
    return 0xFFFFu;                           /* word bus floats */
}
void io_write_word(unsigned int port, unsigned int val)
{
    if (sim_hl_active && port == sim_hl_base) {
        sim_hl_mr[sim_hl_mar & 0x3Fu] = val & 0xFFFFu;
        return;
    }
    if (!sim_tact_active) return;
    if (port == 0x26u) { sim_tact_addr = val & 0xFFFFu; return; }   /* address latch */
    if (port == 0x24u) {
        unsigned int a = sim_tact_addr;
        if (a < 0x100u) sim_tact_cfg[a] = val & 0xFFFFu;
        else if (a >= 0x8000u && a < 0x8100u) sim_tact_desc[a - 0x8000u] = val & 0xFFFFu;
    }
}

/* Install (present=1) / remove (0) a simulated TI TACT83442 word-bus chipset. Seeds
 * the CONFIRMED power-on signature: reg0 low 12 bits clear (ID nibble 0x1), 0x0002
 * shadow-control = 0x8162 (remap-active), protection words 0, 0x00FF I/O base 0x0024
 * (matches the Mylex MTI386 OEM BIOS + UMB_DRVR /C=16). Mutually exclusive with the
 * other board/chipset sims. */
void cksim_tact_install(int present)
{
    int i;
    sim_tact_active = present ? 1 : 0;
    sim_tact_addr = 0;
    for (i = 0; i < 256; i++) { sim_tact_cfg[i] = 0; sim_tact_desc[i] = 0; }
    if (present) {
        sim_tact_cfg[0x00] = 0x1000u;    /* (v & 0x0FFF)==0, ID nibble 0x1000        */
        sim_tact_cfg[0x02] = 0x8162u;    /* master shadow-control, bit15 remap-active */
        sim_tact_cfg[0x06] = 0x0000u;    /* protection word (0 = all writable)        */
        sim_tact_cfg[0x07] = 0x0000u;
        sim_tact_cfg[0xFF] = 0x0024u;    /* I/O-base relocation register default      */
        sim_bd_active = 0; sim_kbd_active = 0; sim_ctn_active = 0; sim_hl_active = 0;
    }
}
unsigned int cksim_get_tact(unsigned int addr)
{
    if (addr < 0x100u) return sim_tact_cfg[addr];
    if (addr >= 0x8000u && addr < 0x8100u) return sim_tact_desc[addr - 0x8000u];
    return 0xFFFFu;
}

void          cksim_reset(void)                              { int i; for (i=0;i<256;i++) sim_regs[i]=0; sim_idx=0; sim_p92=0; sim_win_lo=0x00; sim_win_hi=0xFF; sim_kbc_out=0x01; sim_kbc_cmd=0; sim_kbc_rdpend=0; sim_bd_active=0; sim_kbd_active=0; sim_ctn_active=0; sim_hl_active=0; sim_tact_active=0; sim_idx_port=0x22; sim_data_port=0x23; sim_vl[0]=0; sim_vl[1]=0; sim_vl_cnt=0; sim_sis[0]=0; sim_sis[1]=0; sim_sis_cnt=0; sim_sis_active=0; { int _j; for(_j=0;_j<10;_j++) sim_682[_j]=0; } sim_eisa=0; }
/* VL82C20x (/C=02): seed the 16-bit config reg (AH=enable, AL=WP) for probe/tests. */
void          cksim_set_vl20x(unsigned char ah, unsigned char al)      { sim_vl[0]=ah; sim_vl[1]=al; sim_vl_cnt=0; }
unsigned int  cksim_get_vl20x(void)                          { return ((unsigned int)sim_vl[0]<<8)|sim_vl[1]; }
/* OPTi 82C682 (/C=10): seed one region nibble (idx 0..9 = port 0xC36..0xC3F). */
void          cksim_set_682(int idx, unsigned char nib)      { if (idx>=0 && idx<10) sim_682[idx] = (unsigned char)(nib & 0x0F); }
unsigned char cksim_get_682(int idx)                         { return (idx>=0 && idx<10) ? (unsigned char)(sim_682[idx] & 0x0F) : 0; }
void          cksim_set_eisa(int present)                    { sim_eisa = present ? 1 : 0; }
int           ck_eisa_present(void)                          { return sim_eisa; }
/* SiS 85C310 (/C=17): seed/read Reg00 (idx 0) and Reg01 (idx 1) of the 0x83 window. */
void          cksim_set_sis(unsigned char r0, unsigned char r1) { sim_sis[0]=r0; sim_sis[1]=r1; sim_sis_cnt=0; sim_sis_active=1; }
unsigned char cksim_get_sis(int idx)                         { return (idx>=0 && idx<2) ? sim_sis[idx] : 0; }
/* Retarget the simulated index/data register file to a chipset's port pair
 * (0x22/0x23 default, 0x22/0x24 Class B, 0xEC/0xED Class C). cksim_reset restores
 * the 0x22/0x23 default. */
void          cksim_set_ports(unsigned int idx_port, unsigned int data_port) { sim_idx_port = idx_port; sim_data_port = data_port; }
void          cksim_set_reg(unsigned char reg, unsigned char val) { sim_regs[reg] = val; }
unsigned char cksim_get_reg(unsigned char reg)              { return sim_regs[reg]; }
void          cksim_set_p92(unsigned char val)              { sim_p92 = val; }
unsigned char cksim_get_p92(void)                           { return sim_p92; }
void          cksim_set_reg_window(int lo, int hi)          { sim_win_lo = lo; sim_win_hi = hi; }
void          cksim_set_kbc_out(unsigned char v)            { sim_kbc_out = v; }
unsigned char cksim_get_kbc_out(void)                       { return sim_kbc_out; }

/* Install a simulated EMS board so board_detect.c's probe sees it.
 * high_offset: 1 = base|(W<<14) decode (EMS-5150T/Above Board/RAMpage),
 *              0 = consecutive base+W decode (Lo-tech). */
void cksim_board_install(unsigned int base, int high_offset,
                         unsigned char windows, unsigned int max_page)
{
    int i;
    sim_bd_active  = 1;
    sim_bd_base    = base;
    sim_bd_hioff   = high_offset;
    sim_bd_windows = (windows > 8) ? 8 : windows;
    sim_bd_maxpage = max_page;
    sim_bd_installed = (max_page + 1u > 512u) ? 512u : (max_page + 1u);  /* full by default */
    sim_bd_frameseg  = 0;         /* legacy own-all until a test pins a frame */
    sim_bd_frameval  = 0;         /* EV-159 frame-config latch */
    for (i = 0; i < 8; i++) { sim_bd_page[i] = 0; sim_bd_en[i] = 0; }
    for (i = 0; i < 512; i++) sim_bd_cell[i] = 0xFF;
    sim_kbd_active = 0;            /* mutually exclusive with the Kingston sim */
    sim_hl_active  = 0;
}
void cksim_board_clear(void) { sim_bd_active = 0; }

/* Install a simulated Kingston/82C631 add-in board for the EMIT_KINGSTON_C631 probe
 * (base+2 select / base+3 page-lo / base+4 page-hi per logical register, gated by
 * the base+5 enable bit). Mutually exclusive with the simple-board sim above. */
void cksim_kingston_install(unsigned int base)
{
    int i;
    sim_kbd_active = 1; sim_kbd_base = base;
    sim_kbd_sel = 0; sim_kbd_ctl = 0; sim_kbd_regset = 0;
    for (i = 0; i < 64; i++) { sim_kbd_lo[i] = 0; sim_kbd_hi[i] = 0; }
    sim_bd_active = 0;
    sim_hl_active = 0;
}
void cksim_kingston_clear(void) { sim_kbd_active = 0; }

/* Install (present=1) / remove (0) a simulated C&T 82C631 chipset EMS mapper so
 * bd_chipset_enable's 0x22/0x23 detect+program+enable can be host-tested. When present,
 * config reg 0x6D round-trips (writability detect passes) and the reg-0xB0 enable pattern
 * brings up the Kingston window at the programmed base; when absent, reg 0x6D floats 0xFF
 * so the detect fails. Clears the other board sims (mutually exclusive). */
void cksim_ct_neat_install(int present)
{
    sim_ctn_active = present ? 1 : 0;
    sim_kbd_active = 0;
    sim_bd_active  = 0;
    sim_hl_active  = 0;
    sim_regs[0x6Du] = 0;
    sim_regs[0xB0u] = 0;
}

/* Install a simulated Headland HT12/HT18 chipset EMS mapper for bd_probe_headland
 * (EMIT_INDEX_DATA). data_base = 0x1EC; frame_seg pins the UMA frame; base_slot is
 * window 0's page-register (28 for D000). cr0 inits EMS-OFF (0x04, per headland.c),
 * so a probe that never runs the CRI enable sees open bus. Mutually exclusive. */
void cksim_headland_install(unsigned int data_base, unsigned int frame_seg,
                            unsigned int base_slot)
{
    int i;
    sim_hl_active   = 1;
    sim_hl_base     = data_base;
    sim_hl_frameseg = frame_seg;
    sim_hl_baseslot = base_slot;
    sim_hl_cr0      = 0x04;         /* EMS off until the CRI enable */
    sim_hl_cri = 0; sim_hl_mar = 0;
    for (i = 0; i < 64; i++) { sim_hl_mr[i] = 0; sim_hl_cell[i] = 0xFF; }
    sim_bd_active = 0; sim_kbd_active = 0; sim_ctn_active = 0;
}
void cksim_headland_clear(void) { sim_hl_active = 0; }

/* Restrict the populated page count (default = full = max_page+1). */
void cksim_board_set_installed(unsigned int pages)
{
    sim_bd_installed = (pages > 512u) ? 512u : pages;
}

/* Pin the segment the board's frame RAM appears at, so the frame-backing probe
 * can reject a same-base descriptor whose fixed frame is elsewhere. 0 restores the
 * legacy "own all frame reads" behavior. */
void cksim_board_set_frame(unsigned int seg)
{
    sim_bd_frameseg = seg;
}

/* Absolute memory access through the simulated board: window 0's currently
 * latched page selects a per-page signature cell when that page has RAM, else
 * open bus. The probe uses only window 0 / frame offset 0, so seg/off only need
 * to resolve "is this the frame?" -- modelled as "the board owns all reads here".*/
unsigned char bd_mem_read(unsigned int seg, unsigned int off)
{
    unsigned int pg;
    (void)off;
    if (sim_hl_active) {                            /* Headland: window-0 slot mr -> cell */
        unsigned int mr = sim_hl_mr[sim_hl_baseslot & 0x3Fu];
        if (sim_hl_frameseg && seg != sim_hl_frameseg) return 0xFF;
        if (!(sim_hl_cr0 & 0x02u) || !(mr & 0x200u)) return 0xFF;  /* EMS off / page disabled */
        return sim_hl_cell[mr & 0x3Fu];
    }
    if (!sim_bd_active) return 0xFF;
    if (sim_bd_frameseg && seg != sim_bd_frameseg) return 0xFF;  /* frame is elsewhere */
    pg = sim_bd_page[0];
    if (sim_bd_en[0] && pg < sim_bd_installed && pg < 512u) return sim_bd_cell[pg];
    return 0xFF;                                   /* no RAM behind this page */
}
void bd_mem_write(unsigned int seg, unsigned int off, unsigned char val)
{
    unsigned int pg;
    (void)off;
    if (sim_hl_active) {                            /* Headland: window-0 slot mr -> cell */
        unsigned int mr = sim_hl_mr[sim_hl_baseslot & 0x3Fu];
        if (sim_hl_frameseg && seg != sim_hl_frameseg) return;
        if (!(sim_hl_cr0 & 0x02u) || !(mr & 0x200u)) return;      /* EMS off / page disabled */
        sim_hl_cell[mr & 0x3Fu] = val;
        return;
    }
    if (!sim_bd_active) return;
    if (sim_bd_frameseg && seg != sim_bd_frameseg) return;       /* frame is elsewhere */
    pg = sim_bd_page[0];
    if (sim_bd_en[0] && pg < sim_bd_installed && pg < 512u) sim_bd_cell[pg] = val;
}

#endif

/*--- IRQ-safe helper on target (Watcom) ------------------------------------*/
#if defined(__WATCOMC__)
static unsigned int ck_irq_save_cli(void);
#pragma aux ck_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void ck_irq_restore(unsigned int f);
#pragma aux ck_irq_restore = "push ax" "popf" parm [ax];
#endif

/*--- legacy index/data port access (0x22/0x23) - CHIP blob & host only ---*/
#if !defined(__WATCOMC__) || defined(CHIP_BLOB)
unsigned char legacy_read_reg(unsigned int index_port, unsigned int data_port,
                              unsigned char reg)
{
    unsigned char v;
#if defined(__WATCOMC__)
    unsigned int flags = ck_irq_save_cli();
#endif
    io_write_byte(index_port, reg);
    v = io_read_byte(data_port);
#if defined(__WATCOMC__)
    ck_irq_restore(flags);
#endif
    return v;
}

void legacy_write_reg(unsigned int index_port, unsigned int data_port,
                      unsigned char reg, unsigned char val)
{
#if defined(__WATCOMC__)
    unsigned int flags = ck_irq_save_cli();
#endif
    io_write_byte(index_port, reg);
    io_write_byte(data_port, val);
#if defined(__WATCOMC__)
    ck_irq_restore(flags);
#endif
}

unsigned char legacy_read_22_23(unsigned char reg)            { return legacy_read_reg(0x22, 0x23, reg); }
void          legacy_write_22_23(unsigned char reg, unsigned char val) { legacy_write_reg(0x22, 0x23, reg, val); }

int legacy_port_valid(unsigned int index_port, unsigned int data_port)
{
    unsigned char val1, val2;
#if defined(__WATCOMC__)
    unsigned int flags = ck_irq_save_cli();
#endif
    /* Select benign index 0x00 and read data twice; floating/unmapped bus
       returns 0xFF or inconsistent reads. (Lifted from cache-kit.) */
    io_write_byte(index_port, 0x00);
    val1 = io_read_byte(data_port);
    val2 = io_read_byte(data_port);
#if defined(__WATCOMC__)
    ck_irq_restore(flags);
#endif
    if (val1 != val2) return 0;
    if (val1 == 0xFF) return 0;
    return 1;
}

/*--- generic helpers ---*/

#ifndef CHIP_MIN
/* 286 has no CPU cache instruction; CPU-level flush is a safe no-op. */
int generic_invd_flush(void) { return HAL_OK; }
#endif
#endif /* !__WATCOMC__ || CHIP_BLOB */

#ifndef CHIP_MIN
#define PORT_92        0x92
#define PORT_92_RESET  0x01
#define PORT_92_A20    0x02

#ifndef XMM_ENGINE
int generic_port92_a20_get(void)
{
    unsigned char val = io_read_byte(PORT_92);
    return (val & PORT_92_A20) ? 1 : 0;
}
#endif

int generic_port92_a20_set(int enable)
{
    unsigned char val;
#if defined(__WATCOMC__)
    unsigned int flags = ck_irq_save_cli();
#endif
    val = io_read_byte(PORT_92);
    val &= ~PORT_92_RESET;                 /* never set the reset bit! */
    if (enable) val |= PORT_92_A20;
    else        val &= ~PORT_92_A20;
    io_write_byte(PORT_92, val);
#if defined(__WATCOMC__)
    ck_irq_restore(flags);
#endif
    return HAL_OK;
}

/*--- keyboard-controller (8042) A20: the universal AT method ---
 * Guarded by CLI/POPF on target so INT 09h cannot race on 0x60/0x64 between
 * 0xD0/read or 0xD1/write (which steals keystrokes or asserts #CPURESET!). */
#define KBC_DATA     0x60
#define KBC_STA      0x64
#define KBC_CMD      0x64
#define KBC_OBF      0x01   /* status bit0: output buffer full */
#define KBC_IBF      0x02   /* status bit1: input buffer full  */
#define KBC_RD_OUT   0xD0   /* command: read 8042 output port  */
#define KBC_WR_OUT   0xD1   /* command: write 8042 output port */
#define KBC_OUT_A20  0x02   /* output-port bit1: A20 gate       */
#define KBC_OUT_NRST 0x01   /* output-port bit0: !system reset  */

static int kbc_wait(unsigned char mask, unsigned char want)
{
    unsigned int g = 0;
    while ((io_read_byte(KBC_STA) & mask) != want) {
        if (++g == 0u) return 0;               /* timed out */
    }
    return 1;
}

#ifndef XMM_ENGINE
int generic_kbc_a20_get(void)
{
    unsigned char v = 0;
#if defined(__WATCOMC__)
    unsigned int flags = ck_irq_save_cli();
    if (io_read_byte(KBC_STA) & KBC_OBF) goto done;
#endif
    if (!kbc_wait(KBC_IBF, 0)) goto done;
    io_write_byte(KBC_CMD, KBC_RD_OUT);
    if (!kbc_wait(KBC_OBF, KBC_OBF)) goto done;
    v = io_read_byte(KBC_DATA);
done:
#if defined(__WATCOMC__)
    ck_irq_restore(flags);
#endif
    return (v & KBC_OUT_A20) ? 1 : 0;
}
#endif

int generic_kbc_a20_set(int enable)
{
    unsigned char v;
    int rc = HAL_ERR_HW;
#if defined(__WATCOMC__)
    unsigned int flags = ck_irq_save_cli();
    if (io_read_byte(KBC_STA) & KBC_OBF) goto done;
#endif
    if (!kbc_wait(KBC_IBF, 0)) goto done;
    io_write_byte(KBC_CMD, KBC_RD_OUT);
    if (!kbc_wait(KBC_OBF, KBC_OBF)) goto done;
    v = io_read_byte(KBC_DATA);
    if (enable) v = (unsigned char)(v | KBC_OUT_A20);
    else        v = (unsigned char)(v & ~KBC_OUT_A20);
    v = (unsigned char)(v | KBC_OUT_NRST);   /* keep reset deasserted */
    if (!kbc_wait(KBC_IBF, 0)) goto done;
    io_write_byte(KBC_CMD, KBC_WR_OUT);
    if (!kbc_wait(KBC_IBF, 0)) goto done;
    io_write_byte(KBC_DATA, v);
    if (!kbc_wait(KBC_IBF, 0)) goto done;
    rc = HAL_OK;
done:
#if defined(__WATCOMC__)
    ck_irq_restore(flags);
#endif
    return rc;
}

/*--- unsupported-op stubs (CHIP blob & host only, omitted in CHIP_MIN) ---*/
#if !defined(__WATCOMC__) || (defined(CHIP_BLOB) && !defined(CHIP_MIN))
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
#endif /* !__WATCOMC__ || (CHIP_BLOB && !CHIP_MIN) */
#endif /* !CHIP_MIN */
