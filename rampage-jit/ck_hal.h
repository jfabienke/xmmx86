/*============================================================================
 * ck_hal.h - 286 chipset HAL (lifted from cache-kit)
 *
 * The chipset_ops_t interface and the 286-era legacy chipset implementations,
 * lifted verbatim from the cache-kit project (CK_HAL.H / CK_LEGAC.C / CK_IO.C /
 * CK_HAL.C) and trimmed to only the chipsets that run on an 80286. The struct
 * layout is kept identical to cache-kit so these ops wrap unchanged into the
 * memory manager's mm_from_chipset() adapter.
 *
 * Dropped vs cache-kit: 386SX-only (NEAT-386/CS8230, HT18, VL82C320), 386+
 * (PEAK, VIA VT82C310, ALi Finis/M1217), all PCI/EISA/MCA, and the WBINVD /
 * CPU-tier cache-flush machinery (the 286 has no cache opcode -> flush no-op).
 *
 * Targets Open Watcom C (16-bit real mode). Host-buildable for the lift test:
 * port I/O routes to a simulated index/data register file (see ck_io.c).
 *============================================================================*/

#ifndef CK_HAL_H
#define CK_HAL_H

/*--- result codes (identical to cache-kit HAL_*; == mm_provider MM_*) ---*/
#define HAL_OK          0
#define HAL_ERR_UNSUP  -1
#define HAL_ERR_PARAM  -2
#define HAL_ERR_HW     -3

/*--- cache state flags ---*/
#define CACHE_DISABLED      0x00
#define CACHE_ENABLED       0x01
#define CACHE_WRITEBACK     0x02
#define CACHE_WRITETHROUGH  0x04

/*--- shadow RAM modes ---*/
#define SHADOW_DISABLED 0   /* ROM visible, not cached       */
#define SHADOW_RO       1   /* RAM shadowed, read-only       */
#define SHADOW_RW       2   /* RAM visible, read-write (UMB) */

typedef struct {
    unsigned long base_kb;
    unsigned long size_kb;
    unsigned char active;
} nc_region_t;

/*--- chipset operations table (layout identical to cache-kit chipset_ops_t) ---*/
typedef struct chipset_ops {
    const char   *name;
    const char   *vendor;
    const char   *tier;
    unsigned char score_x10;

    int (*probe)(void);

    int (*cache_get)(void);
    int (*cache_set)(int enable);
    int (*cache_flush)(void);
    unsigned char is_writeback;

    unsigned char nc_count;
    unsigned char nc_granularity;
    unsigned long nc_max_kb;
    int (*nc_read)(int idx, nc_region_t *r);
    int (*nc_write)(int idx, unsigned long base_kb, unsigned long size_kb);
    int (*nc_clear)(int idx);

    unsigned char shadow_regions;
    int (*shadow_get)(int region);
    int (*shadow_set)(int region, int mode);

    int (*a20_get)(void);
    int (*a20_set)(int enable);

    unsigned int reg_count;
    unsigned int reg_base;
    int (*reg_read)(int reg);
    int (*reg_write)(int reg, int val);

    unsigned char info_only;
    unsigned int index_port;
    unsigned int data_port;
} chipset_ops_t;

/*--- the lifted 286 chipset ops (ck286.c) ---*/
extern const chipset_ops_t ops_ct_neat;        /* C&T CS8221 (NEAT)  */
extern const chipset_ops_t ops_ct_scat;        /* C&T 82C235 (SCAT)  */
extern const chipset_ops_t ops_headland_ht12;  /* Headland HT12      */
extern const chipset_ops_t ops_headland_ht101; /* Headland HT101     */
extern const chipset_ops_t ops_headland_ht102; /* Headland HT102     */
extern const chipset_ops_t ops_vlsi_vl82c100;  /* VLSI VL82C100      */
extern const chipset_ops_t ops_vlsi_vl82c311;  /* VLSI VL82C311      */

/*--- lifted UMB_DRVR chipset descriptors (ck_shadow.c) - generic index/data
 * shadow engine; see docs/re/UMBDRVR_CATALOG.md. Class A = 0x22/0x23,
 * Class B = 0x22/0x24. All VERIFY-gated + CHIP-opt-in (shadow maps INFERRED). */
extern const chipset_ops_t ops_ct_82c30x;      /* /C=04 C&T 82C30x  (A) */
extern const chipset_ops_t ops_eteq_82c491;    /* /C=06 ETEQ Cougar (A) */
extern const chipset_ops_t ops_sis_85c401;     /* /C=18 SiS 85C401  (A) */
extern const chipset_ops_t ops_ct_82c28x;      /* /C=07 C&T 82C28x  (B) */
extern const chipset_ops_t ops_opti_82c496;    /* /C=08 OPTi 82C496 (B) */
extern const chipset_ops_t ops_opti_82c391;    /* /C=09 OPTi 82C391 (B) */
extern const chipset_ops_t ops_sis_82c382;     /* /C=14 SiS 82C382  (B) */
extern const chipset_ops_t ops_vlsi_scamp;     /* /C=12 VLSI SCAMP  (C) */
extern const chipset_ops_t ops_vlsi_topcat;    /* /C=13 VLSI TOPCAT (C) */
extern const chipset_ops_t ops_suntac_st62c24x;/* /C=15 SUNTAC      (C) */
extern const chipset_ops_t ops_forex_frx36c300;/* /C=03 Forex       (A) */
extern const chipset_ops_t ops_zymos_e88c311;  /* /C=11 Zymos/ELT   (A) */
extern const chipset_ops_t ops_vlsi_vl82c20x;  /* /C=02 VLSI 20x    (E) */
extern const chipset_ops_t ops_opti_82c682;    /* /C=10 OPTi 682    (E) */
extern const chipset_ops_t ops_sis_85c310;     /* /C=17 SiS 85C310  (D) */
extern const chipset_ops_t ops_ti_tact83442;   /* /C=16 TI TACT83442 (F) word bus */

/* Walk the 286 chipset table; return the first whose probe() matches, or NULL. */
const chipset_ops_t *ck286_detect(void);

/*--- low-level I/O + generic helpers (ck_io.c) ---*/
unsigned char io_read_byte(unsigned int port);
void          io_write_byte(unsigned int port, unsigned char val);
/* 16-bit (word) port I/O -- only the TI TACT83442 (/C=16) word bus uses these
 * (address latched on 0x26, data on 0x24). Target: inpw/outpw; host: TACT sim. */
unsigned int  io_read_word(unsigned int port);
void          io_write_word(unsigned int port, unsigned int val);
/* EISA machine gate for /C=10 OPTi 82C682: 1 if the "EISA" ROM signature is at
 * F000:FFD9. Target: far read (defined in ck_shadow.c, CHIP blob only, so it adds
 * no resident bytes); host: returns cksim_set_eisa() state. */
int           ck_eisa_present(void);

/* Absolute (segment:offset) memory byte access, for the EMS installed-RAM probe
 * (board_detect.c bd_count_pages): on the target a far-pointer read/write; on a
 * host build it routes to the simulated board so the probe is unit-testable. */
unsigned char bd_mem_read(unsigned int seg, unsigned int off);
void          bd_mem_write(unsigned int seg, unsigned int off, unsigned char val);

unsigned char legacy_read_reg(unsigned int index_port, unsigned int data_port,
                              unsigned char reg);
void          legacy_write_reg(unsigned int index_port, unsigned int data_port,
                               unsigned char reg, unsigned char val);
unsigned char legacy_read_22_23(unsigned char reg);
void          legacy_write_22_23(unsigned char reg, unsigned char val);
int           legacy_port_valid(unsigned int index_port, unsigned int data_port);

int generic_invd_flush(void);            /* no-op on 286 (no cache opcode) */
int generic_port92_a20_get(void);
int generic_port92_a20_set(int enable);
int generic_kbc_a20_get(void);           /* 8042 keyboard-controller A20 (port 64h/60h) */
int generic_kbc_a20_set(int enable);

int hal_stub_unsupported_i(int x);
int hal_stub_unsupported_ii(int x, int y);
int hal_stub_unsupported_iull(int x, unsigned long y, unsigned long z);
int hal_stub_nc_read(int idx, nc_region_t *r);

#if !defined(__WATCOMC__)
/*--- host-only I/O simulation hooks (preload the 0x22/0x23 register file) ---*/
void          cksim_reset(void);
void          cksim_set_reg(unsigned char reg, unsigned char val);
unsigned char cksim_get_reg(unsigned char reg);
void          cksim_set_p92(unsigned char val);
unsigned char cksim_get_p92(void);
/* Restrict the readable data-port window to [lo,hi] (real NEAT decodes only
 * index 0x60-0x6E; out-of-window reads float to 0xFF). Default is 0x00-0xFF. */
void          cksim_set_reg_window(int lo, int hi);
/* Retarget the simulated index/data register file to a chipset's port pair
 * (default 0x22/0x23; 0x22/0x24 for OPTi/SiS/ETEQ Class B; 0xEC/0xED for VLSI/
 * SUNTAC Class C). Reset by cksim_reset() to the 0x22/0x23 default. */
void          cksim_set_ports(unsigned int idx_port, unsigned int data_port);
/* Raw port byte I/O (inp/outp on target; port-switch sim on host) -- the
 * primitive bespoke chipset transports (e.g. VL82C20x port 0x9F) build on. */
unsigned char io_read_byte(unsigned int port);
void          io_write_byte(unsigned int port, unsigned char val);
/* VL82C20x (/C=02) host-sim seed for the single 16-bit reg behind port 0x9F. */
void          cksim_set_vl20x(unsigned char ah, unsigned char al);
unsigned int  cksim_get_vl20x(void);
/* OPTi 82C682 (/C=10) host-sim seed: one 4-bit region nibble (idx 0..9). */
void          cksim_set_682(int idx, unsigned char nib);
unsigned char cksim_get_682(int idx);
/* OPTi 82C682 (/C=10) EISA machine gate host-sim: 1 => c10_probe sees an EISA box. */
void          cksim_set_eisa(int present);
/* SiS 85C310 (/C=17) host-sim: install + seed Reg00/Reg01 of the 0x83 window. */
void          cksim_set_sis(unsigned char r0, unsigned char r1);
unsigned char cksim_get_sis(int idx);
/* TI TACT83442 (/C=16) host-sim: install the word-bus chipset (seeds the CONFIRMED
 * power-on signature) or remove it; peek a config/descriptor word for goldens. */
void          cksim_tact_install(int present);
unsigned int  cksim_get_tact(unsigned int addr);
/* 8042 output-port simulation (bit1 = A20) for the KBC A20 method. */
void          cksim_set_kbc_out(unsigned char v);
unsigned char cksim_get_kbc_out(void);
/* Install/clear a simulated bank-switched EMS board for board_detect.c probe
 * tests. high_offset: 1 = base|(W<<14) decode, 0 = consecutive base+W. */
void          cksim_board_install(unsigned int base, int high_offset,
                                  unsigned char windows, unsigned int max_page);
void          cksim_board_clear(void);
/* Restrict the simulated board's POPULATED page count (default = max_page+1, a
 * fully-stuffed card). Sets how many 16 KB pages bd_mem_read/write back with RAM;
 * pages >= this read open bus (0xFF), modelling a partially-populated board. */
void          cksim_board_set_installed(unsigned int pages);
/* Pin the segment the simulated board's frame RAM appears at (0 = legacy own-all).
 * Lets the frame-backing probe reject a same-base descriptor whose fixed frame is
 * elsewhere (EV-165A E000 vs Above Board Plus 8 C000). */
void          cksim_board_set_frame(unsigned int seg);
/* Install a simulated Kingston/82C631 add-in board (EMIT_KINGSTON_C631) for the
 * bd_probe_kingston test: base+2 select / base+3 page-lo / base+4 page-hi per
 * logical register, gated by the base+5 enable bit. Mutually exclusive with
 * cksim_board_install. */
void          cksim_kingston_install(unsigned int base);
void          cksim_kingston_clear(void);
/* Install/remove a simulated C&T 82C631 chipset EMS mapper (bd_chipset_enable tests). */
void          cksim_ct_neat_install(int present);
/* Install/remove a simulated Headland HT12/HT18 chipset EMS mapper (bd_probe_headland;
 * EMIT_INDEX_DATA). data_base=0x1EC, frame_seg pins the frame, base_slot = window-0 slot. */
void          cksim_headland_install(unsigned int data_base, unsigned int frame_seg,
                                     unsigned int base_slot);
void          cksim_headland_clear(void);
#endif

#endif /* CK_HAL_H */
