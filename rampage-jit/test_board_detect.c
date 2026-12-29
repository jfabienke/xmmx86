/*============================================================================
 * test_board_detect.c - host test: run-time board recognition (board_detect.c)
 *
 * Exercises the slot-eligibility gate (pure policy) and the I/O round-trip probe
 * + bd_detect selector against a simulated board (ck_io.c cksim_board_*):
 * present/absent/wrong-base, both register models, and the BUS16_ONLY decline.
 *
 * Build: cc -std=c89 -o t board.c jit.c ck_io.c board_detect.c test_board_detect.c
 *============================================================================*/

#include <stdio.h>
#include "board.h"
#include "ck_hal.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

int main(void)
{
    printf("=== board recognition (host) ===\n\n");

    /* --- slot-eligibility gate (pure policy, no I/O) --- */
    check("BUS8 (EMS-5150T) eligible on tier 0",   bd_slot_eligible(&board_ems5150t, 0) == 1);
    check("BUS8 (Lo-tech) eligible on tier 0",     bd_slot_eligible(&board_lotech_2mb, 0) == 1);
    check("BUS16_FALLBACK (Above Board) on tier 0",bd_slot_eligible(&board_above_board_plus, 0) == 1);
    check("BUS16_ONLY (RAMpage 286) declined t0",  bd_slot_eligible(&board_ast_rampage286, 0) == 0);
    check("BUS16_ONLY accepted on tier 1",         bd_slot_eligible(&board_ast_rampage286, 1) == 1);
    check("null descriptor -> not eligible",       bd_slot_eligible(0, 0) == 0);

    /* --- probe: high-offset board (EMS-5150T) present at its base 0x208 --- */
    cksim_reset();
    cksim_board_install(0x0208, 1 /*high-offset*/, 4, 127);
    check("EMS-5150T present -> probe hit",        bd_probe(&board_ems5150t) == 1);
    check("  window 0 left unmapped after probe",  io_read_byte(0x0208) == 0x00);

    /* --- probe: absent board -> floating bus, no hit --- */
    cksim_board_clear();
    check("no board -> probe miss",                bd_probe(&board_ems5150t) == 0);

    /* --- probe: board at the WRONG base -> no hit at 0x208 --- */
    cksim_reset();
    cksim_board_install(0x0268, 1, 4, 255);        /* something else at 0x268 */
    check("board at 0x268 -> EMS-5150T(0x208) miss", bd_probe(&board_ems5150t) == 0);

    /* --- probe: write-only board (Lo-tech, readable=0) is NOT round-trip
     *     probeable, even when present (real registers don't read back) --- */
    cksim_reset();
    cksim_board_install(0x0260, 0 /*consecutive*/, 4, 127);
    check("Lo-tech (write-only) not round-trip probed", bd_probe(&board_lotech_2mb) == 0);

    /* --- probe: readable consecutive board (PicoMEM) present at 0x268 --- */
    cksim_reset();
    cksim_board_install(0x0268, 0 /*consecutive*/, 4, 255);
    check("PicoMEM present -> probe hit",            bd_probe(&board_picomem_ems) == 1);

    /* --- probe: non-probeable family (AST) never hits, even with a board there --- */
    cksim_reset();
    cksim_board_install(0x0218, 1, 4, 127);        /* a board sits at AST's base */
    check("AST family not probed by round-trip",    bd_probe(&board_ast_rampage286) == 0);

    /* --- frame-backing disambiguates same-base boards (EV-165A vs Above Board) ---
     * Both are high-offset at 0x258, register-indistinguishable; only the fixed
     * frame tells them apart (EV-165A E000, Above Board Plus 8 C000). */
    cksim_reset();
    cksim_board_install(0x0258, 1 /*high-offset*/, 4, 127);
    cksim_board_set_frame(0xE000);                 /* the card backs E000 -> EV-165A */
    check("EV-165A (0x258/E000) frame-backed -> hit",    bd_probe(&board_everex_ev165a) == 1);
    check("Above Board (same base, C000) -> rejected",   bd_probe(&board_above_board_plus8) == 0);
    check("bd_detect(0) at 0x258/E000 -> EV-165A",       bd_detect(0) == &board_everex_ev165a);

    cksim_reset();
    cksim_board_install(0x0258, 1, 4, 127);
    cksim_board_set_frame(0xC000);                 /* same base, backs C000 -> Above Board */
    check("Above Board (0x258/C000) frame-backed -> hit", bd_probe(&board_above_board_plus8) == 1);
    check("EV-165A (same base, E000) -> rejected",        bd_probe(&board_everex_ev165a) == 0);
    check("bd_detect(0) at 0x258/C000 -> Above Board 8",  bd_detect(0) == &board_above_board_plus8);

    /* --- programmable page frame (EV-159): bd_program_frame places the frame ---
     * The board powers on with its frame at C400; the EV-159 descriptor targets
     * D000, and bd_program_frame (run inside its probe) drives the odd-port
     * frame-config to MOVE the frame there. */
    cksim_reset();
    cksim_board_install(0x0258, 1 /*high-offset*/, 4, 127);
    cksim_board_set_frame(0xC400);                 /* power-on frame (frame_val 0) */
    check("EV-159 programs frame off C400 -> D000 -> hit", bd_probe(&board_everex_ev159) == 1);
    check("  fixed-E000 descriptor still misses (frame is D000 now)",
          bd_probe(&board_everex_ev165a) == 0);
    check("  frame moved: fixed-C000 descriptor now misses too",
          bd_probe(&board_above_board_plus8) == 0);

    cksim_reset();
    cksim_board_install(0x0258, 1, 4, 127);
    cksim_board_set_frame(0xC400);
    check("bd_detect(0) programmable board -> EV-159", bd_detect(0) == &board_everex_ev159);

    /* --- AST RAMpage/XT (86Box `rampage`): plain high-offset 0x218/E000 ---
     * The 86Box model is a plain high-offset card (not the absolute-window EEMS of
     * board_ast_rampage286), so it IS round-trip probed. Unique base 0x218. */
    cksim_reset();
    cksim_board_install(0x0218, 1 /*high-offset*/, 4, 127);
    cksim_board_set_frame(0xE000);
    check("AST RAMpage/XT (0x218/E000) -> probe hit",  bd_probe(&board_ast_rampagext) == 1);
    check("bd_detect(0) at 0x218/E000 -> RAMpage/XT",  bd_detect(0) == &board_ast_rampagext);
    check("  full 2MB RAMpage/XT -> 128 pages",        bd_count_pages(&board_ast_rampagext) == 128u);

    /* --- BocaRAM/XT (86Box `brxt`): HIGH-OFFSET 0x268/D000 (the doc said consecutive) ---
     * Shares base 0x268 with the consecutive PicoMEM but self-selects: the consecutive
     * PicoMEM probe writes bit7-clear and reads back mismatched on high-offset hardware,
     * and its E000 frame isn't backed at D000. */
    cksim_reset();
    cksim_board_install(0x0268, 1 /*high-offset*/, 4, 127);
    cksim_board_set_frame(0xD000);
    check("BocaRAM/XT (0x268/D000) high-offset -> hit",  bd_probe(&board_boca_ramxt) == 1);
    check("  consecutive PicoMEM (same base) rejected",  bd_probe(&board_picomem_ems) == 0);
    check("bd_detect(0) at 0x268/D000 -> BocaRAM/XT",    bd_detect(0) == &board_boca_ramxt);
    /* BocaRAM/AT is the 16-bit sibling on the identical port/frame -> its probe also
     * hits, but auto-detect still resolves to the XT (listed first): the two are
     * electrically indistinguishable, so BRAT is reached explicitly (boardmap bocaat),
     * mirroring the Plus8-before-Plus precedent. */
    check("BocaRAM/AT (same 0x268/D000) probe -> hit",   bd_probe(&board_boca_ramat) == 1);
    check("  auto-detect still yields the 8-bit XT",     bd_detect(0) == &board_boca_ramxt);

    /* --- bd_detect: selects the present high-offset board --- */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    check("bd_detect(0) finds EMS-5150T",           bd_detect(0) == &board_ems5150t);

    /* --- bd_detect: selects the present readable consecutive board (PicoMEM) --- */
    cksim_reset();
    cksim_board_install(0x0268, 0, 4, 255);
    check("bd_detect(0) finds PicoMEM",             bd_detect(0) == &board_picomem_ems);

    /* --- bd_detect: nothing present -> NULL --- */
    cksim_reset();
    cksim_board_clear();
    check("bd_detect(0) with no board -> NULL",     bd_detect(0) == 0);

    /* === bd_count_pages: installed-RAM sizing (drives the auto API level) === */

    /* fully-stuffed 2MB EMS-5150T -> all 128 pages installed */
    cksim_reset();
    cksim_board_install(0x0208, 1 /*high-offset*/, 4, 127);
    check("count: full 2MB EMS-5150T -> 128 pages",  bd_count_pages(&board_ems5150t) == 128u);

    /* half-populated 512KB -> 32 pages (< 64 = the lean-3.2 threshold) */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    cksim_board_set_installed(32u);
    check("count: 512KB EMS-5150T -> 32 pages",      bd_count_pages(&board_ems5150t) == 32u);

    /* exactly at the 1MB boundary -> 64 pages */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    cksim_board_set_installed(64u);
    check("count: 1MB EMS-5150T -> 64 pages",        bd_count_pages(&board_ems5150t) == 64u);

    /* a single populated page */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    cksim_board_set_installed(1u);
    check("count: 1 page installed -> 1",            bd_count_pages(&board_ems5150t) == 1u);

    /* board answers registers but page 0 has no RAM -> 0 (provider falls back) */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    cksim_board_set_installed(0u);
    check("count: no RAM at page 0 -> 0",            bd_count_pages(&board_ems5150t) == 0u);

    /* consecutive (PicoMEM) full population -> max_page+1 = 255 (0xFF is unmap_value) */
    cksim_reset();
    cksim_board_install(0x0268, 0 /*consecutive*/, 4, 254);
    check("count: full PicoMEM -> 255 pages (0xFF unmap)", bd_count_pages(&board_picomem_ems) == 255u);

    /* non-probeable family (AST: no window-0 page-register port) -> 0 */
    cksim_reset();
    cksim_board_install(0x0218, 1, 4, 127);
    check("count: AST family not page-probed -> 0",  bd_count_pages(&board_ast_rampage286) == 0u);

    /* === Kingston/82C631 (EMIT_KINGSTON_C631): dedicated 3-port probe === */

    /* present at 0x208: bd_probe_kingston enables base+5 then round-trips 0x55/0xAA */
    cksim_reset();
    cksim_kingston_install(0x0208);
    check("Kingston present -> probe hit",            bd_probe(&board_kingston_ktm16at) == 1);
    check("  mapper enabled (base+5 bit7 set)",       (io_read_byte(0x0208 + 5) & 0x80) != 0);

    /* absent -> floating bus, no hit */
    cksim_kingston_clear();
    check("no Kingston -> probe miss",                bd_probe(&board_kingston_ktm16at) == 0);

    /* BUS16_ONLY: declined on a tier-0 8-bit slot, accepted on 286+ */
    check("Kingston declined on tier 0 (BUS16_ONLY)", bd_slot_eligible(&board_kingston_ktm16at, 0) == 0);
    check("Kingston eligible on tier 1",              bd_slot_eligible(&board_kingston_ktm16at, 1) == 1);

    /* bd_detect on a 286 (tier 1) selects the Kingston board when it's the one present */
    cksim_reset();
    cksim_kingston_install(0x0208);
    check("bd_detect(1) finds Kingston",              bd_detect(1) == &board_kingston_ktm16at);
    /* on tier 0 the slot gate skips it -> NULL (no other board present) */
    cksim_reset();
    cksim_kingston_install(0x0208);
    check("bd_detect(0) skips Kingston (BUS16_ONLY)", bd_detect(0) == 0);

    /* === C&T 82C631 chipset EMS (bd_chipset_enable): 0x22/0x23 detect+program+enable === */

    /* present: reg 0x6D writable -> detect passes; programs base 0x258/frame D000 -> enable */
    cksim_reset();
    cksim_ct_neat_install(1);
    check("C&T chipset present -> bd_chipset_enable ok", bd_chipset_enable(&board_ct_neat) == 1);
    check("  reg 0x6D programmed = 0x45 (D000|0x258)",   cksim_get_reg(0x6D) == 0x45);
    check("  reg 0xB0 enabled (bit7|bit6 set)",          (cksim_get_reg(0xB0) & 0xC0) == 0xC0);
    check("  Kingston window came up at 0x258",          io_read_byte(0x0258 + 5) != 0xFF);

    /* full probe path: bd_probe(board_ct_neat) runs enable then verifies the window */
    cksim_reset();
    cksim_ct_neat_install(1);
    check("C&T chipset -> bd_probe hit (enable+verify)", bd_probe(&board_ct_neat) == 1);

    /* absent: reg 0x6D floats 0xFF -> detect fails, nothing enabled */
    cksim_reset();
    cksim_ct_neat_install(0);
    check("C&T chipset absent -> bd_chipset_enable 0",   bd_chipset_enable(&board_ct_neat) == 0);
    check("C&T chipset absent -> bd_probe miss",         bd_probe(&board_ct_neat) == 0);

    /* a non-chipset machine (default reg file) must NOT false-detect the chipset */
    cksim_reset();
    check("no chipset (reg 0x6D floats) -> enable 0",    bd_chipset_enable(&board_ct_neat) == 0);

    /* bd_detect on a 286: selects the chipset EMS when it is the one present */
    cksim_reset();
    cksim_ct_neat_install(1);
    check("bd_detect(1) finds C&T chipset EMS",          bd_detect(1) == &board_ct_neat);

    /* === Headland HT12/HT18 chipset EMS (EMIT_INDEX_DATA): CRI enable + MAR/data map === */

    /* present at 0x1EC / frame D000: bd_probe_headland runs the CRI enable, maps
     * window-0 slot 28 via 16-bit word write, round-trips through frame, restores
     * page 1, and unmaps window 0 via 16-bit word write (bit 9 cleared). */
    cksim_reset();
    cksim_headland_install(0x01EC, 0xD000, 28u);
    check("Headland present -> probe hit",               bd_probe(&board_headland_ht18) == 1);
    check("Headland window 0 left unmapped (bit 9=0)",   (io_read_word(0x01EC) & 0x200u) == 0u);
    check("Headland frame reads open bus after probe",   bd_mem_read(0xD000, 0u) == 0xFFu);

    /* absent -> frame open bus, no hit */
    cksim_headland_clear();
    check("no Headland -> probe miss",                   bd_probe(&board_headland_ht18) == 0);

    /* a default (non-Headland) machine must NOT false-detect */
    cksim_reset();
    check("no chipset -> Headland probe miss",           bd_probe(&board_headland_ht18) == 0);

    /* BUS16_ONLY: motherboard 286 chipsets must NEVER be autodetected on tier-0 PC/XT */
    check("C&T NEAT declined on tier 0 (BUS16_ONLY)",    bd_slot_eligible(&board_ct_neat, 0) == 0);
    check("Headland declined on tier 0 (BUS16_ONLY)",    bd_slot_eligible(&board_headland_ht18, 0) == 0);
    check("Headland eligible on tier 1 (BUS16_ONLY)",    bd_slot_eligible(&board_headland_ht18, 1) == 1);
    cksim_reset();
    cksim_ct_neat_install(1);
    check("bd_detect(0) skips C&T NEAT on PC/XT",        bd_detect(0) == 0);

    /* bd_detect on a 286: selects the Headland chipset EMS when present (last in table,
     * disjoint 0x1EC-0x1EF ports -> no earlier family false-matches) */
    cksim_reset();
    cksim_headland_install(0x01EC, 0xD000, 28u);
    check("bd_detect(1) finds Headland chipset EMS",     bd_detect(1) == &board_headland_ht18);

    printf("\nresult: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
