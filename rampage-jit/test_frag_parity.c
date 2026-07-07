/*============================================================================
 * test_frag_parity.c - golden-byte anchors for the fragment pipeline
 *
 * History: this began as fragment-vs-legacy parity (204/204 on 2026-07-02,
 * every family x window x page grid byte-identical to the hand-encoded
 * EMIT_BYTE emitters), after which the legacy emitters were deleted (user
 * decision). The literals below were captured from that passing run and are
 * now the permanent anchors: if a frag/ template edit, a mkfrag.py change, or
 * a frag_synthesize value-id change moves a single byte, this fails.
 * (test_ems_board.c holds the independent Kingston vectors and the
 * fast-path-vs-bytes lock; boardmap.c `frags` dumps these same primitives
 * on-target.)
 *
 * Build (host): cc test_frag_parity.c board.c jit.c
 *============================================================================*/
#include <stdio.h>
#include <string.h>
#include "board.h"

static int g_pass = 0, g_fail = 0;

static void check(const char *what, int ok)
{
    if (ok) { g_pass++; printf("  PASS  %s\n", what); }
    else    { g_fail++; printf("  FAIL  %s\n", what); }
}

/* Captured 2026-07-02 from the fragment pipeline at map(w=1, p=63) /
 * unmap(w=1), after the 204-check legacy parity run. */
static const unsigned char g_lotech_map[10]        = { 0x9C, 0xFA, 0xBA, 0x61, 0x02, 0xB0, 0x3F, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_lotech_unmap[10]      = { 0x9C, 0xFA, 0xBA, 0x61, 0x02, 0xB0, 0xFF, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_picomem_map[10]       = { 0x9C, 0xFA, 0xBA, 0x69, 0x02, 0xB0, 0x3F, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_picomem_unmap[10]     = { 0x9C, 0xFA, 0xBA, 0x69, 0x02, 0xB0, 0xFF, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_consec_commit_map[16] = { 0x9C, 0xFA, 0xBA, 0x61, 0x02, 0xB0, 0x3F, 0xEE, 0xBA, 0x61, 0x42, 0xB0, 0x01, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_consec_commit_unm[16] = { 0x9C, 0xFA, 0xBA, 0x61, 0x02, 0xB0, 0xFF, 0xEE, 0xBA, 0x61, 0x42, 0xB0, 0x01, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_aboveboard_map[10]    = { 0x9C, 0xFA, 0xBA, 0x58, 0x42, 0xB0, 0xBF, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_aboveboard_unmap[10]  = { 0x9C, 0xFA, 0xBA, 0x58, 0x42, 0xB0, 0x00, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_ems5150_map[10]       = { 0x9C, 0xFA, 0xBA, 0x08, 0x42, 0xB0, 0xBF, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_ems5150_unmap[10]     = { 0x9C, 0xFA, 0xBA, 0x08, 0x42, 0xB0, 0x00, 0xEE, 0x9D, 0xC3 };
/* high-offset at base 0x218 (AST RAMpage/XT) and 0x268 (BocaRAM/XT): window 1 port =
 * base|(1<<14) -> DX = 0x4218 / 0x4268; same primitive as above with the base byte swapped. */
static const unsigned char g_rampagext_map[10]     = { 0x9C, 0xFA, 0xBA, 0x18, 0x42, 0xB0, 0xBF, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_rampagext_unmap[10]   = { 0x9C, 0xFA, 0xBA, 0x18, 0x42, 0xB0, 0x00, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_bocaxt_map[10]        = { 0x9C, 0xFA, 0xBA, 0x68, 0x42, 0xB0, 0xBF, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_bocaxt_unmap[10]      = { 0x9C, 0xFA, 0xBA, 0x68, 0x42, 0xB0, 0x00, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_kingston_map[18]      = { 0x9C, 0xFA, 0xBA, 0x0A, 0x02, 0xB0, 0x01, 0xEE, 0x42, 0xB0, 0x3F, 0xEE, 0x42, 0xB0, 0x00, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_kingston_unmap[18]    = { 0x9C, 0xFA, 0xBA, 0x0A, 0x02, 0xB0, 0x01, 0xEE, 0x42, 0xB0, 0xFF, 0xEE, 0x42, 0xB0, 0x03, 0xEE, 0x9D, 0xC3 };
static const unsigned char g_ast_map[27]           = { 0x9C, 0xFA, 0xBA, 0x18, 0xC2, 0xB0, 0x04, 0xEE, 0x42, 0xB0, 0x00, 0xEE, 0xBA, 0x18, 0x02, 0xB8, 0xFE, 0x00, 0xEF, 0xBA, 0x19, 0x42, 0xB0, 0x01, 0xEE, 0x9D, 0xC3 };
/* Headland HT12/HT18 EMIT_INDEX_DATA @ w1/p63: OUT 0x1EE(MAR),28+1=29; OUT 0x1EC(data,word),mr.
 * mr(63)=0x0300|0x1F|(0x20<<2=0x80)=0x039F (bit9 enable, bank3, page-lo 0x1F). unmap mr=0x0000. */
static const unsigned char g_headland_map[17]      = { 0x9C, 0xFA, 0xBA, 0xEE, 0x01, 0xB0, 0x1D, 0xEE, 0xBA, 0xEC, 0x01, 0xB8, 0x9F, 0x03, 0xEF, 0x9D, 0xC3 };
static const unsigned char g_headland_unmap[17]    = { 0x9C, 0xFA, 0xBA, 0xEE, 0x01, 0xB0, 0x1D, 0xEE, 0xBA, 0xEC, 0x01, 0xB8, 0x00, 0x00, 0xEF, 0x9D, 0xC3 };

static void gold_map(const char *what, const board_descriptor_t *bd,
                     const unsigned char *want, size_t wn)
{
    unsigned char b[64];
    size_t n;
    memset(b, 0xCC, sizeof b);
    n = bd_synthesize_map(bd, b, 1, 63);
    check(what, n == wn && memcmp(b, want, wn) == 0);
}

static void gold_unmap(const char *what, const board_descriptor_t *bd,
                       const unsigned char *want, size_t wn)
{
    unsigned char b[64];
    size_t n;
    memset(b, 0xCC, sizeof b);
    n = bd_synthesize_unmap(bd, b, 1);
    check(what, n == wn && memcmp(b, want, wn) == 0);
}

int main(void)
{
    board_descriptor_t cc = board_lotech_2mb;   /* synthetic: consec + commit */
    cc.commit      = COMMIT_PER_MAP;
    cc.commit_port = 0x4261;

    printf("[fragment golden vectors (captured from the 204/204 parity run)]\n");

    gold_map  ("lotech map golden",         &board_lotech_2mb,       g_lotech_map,        sizeof g_lotech_map);
    gold_unmap("lotech unmap golden",       &board_lotech_2mb,       g_lotech_unmap,      sizeof g_lotech_unmap);
    gold_map  ("picomem map golden",        &board_picomem_ems,      g_picomem_map,       sizeof g_picomem_map);
    gold_unmap("picomem unmap golden",      &board_picomem_ems,      g_picomem_unmap,     sizeof g_picomem_unmap);
    gold_map  ("consec+commit map golden",  &cc,                     g_consec_commit_map, sizeof g_consec_commit_map);
    gold_unmap("consec+commit unmap golden",&cc,                     g_consec_commit_unm, sizeof g_consec_commit_unm);
    gold_map  ("aboveboard map golden",     &board_above_board_plus, g_aboveboard_map,    sizeof g_aboveboard_map);
    gold_unmap("aboveboard unmap golden",   &board_above_board_plus, g_aboveboard_unmap,  sizeof g_aboveboard_unmap);
    gold_map  ("plus8 map golden",          &board_above_board_plus8,g_aboveboard_map,    sizeof g_aboveboard_map);
    gold_unmap("plus8 unmap golden",        &board_above_board_plus8,g_aboveboard_unmap,  sizeof g_aboveboard_unmap);
    /* EV-165A shares base 0x258 + the high-offset family with the Above Board, so its
     * bank-switch primitive is BYTE-IDENTICAL -- the boards differ only in the fixed
     * frame the emulator backs (E000 vs C000), which the OUT sequence never encodes. */
    gold_map  ("ev165a map golden",         &board_everex_ev165a,    g_aboveboard_map,    sizeof g_aboveboard_map);
    gold_unmap("ev165a unmap golden",       &board_everex_ev165a,    g_aboveboard_unmap,  sizeof g_aboveboard_unmap);
    /* EV-159's map hot-path is plain high-offset at base 0x258 too (frame programming
     * is a separate INIT-only step, not part of the per-map primitive). */
    gold_map  ("ev159 map golden",          &board_everex_ev159,     g_aboveboard_map,    sizeof g_aboveboard_map);
    gold_unmap("ev159 unmap golden",        &board_everex_ev159,     g_aboveboard_unmap,  sizeof g_aboveboard_unmap);
    gold_map  ("ems5150 map golden",        &board_ems5150t,         g_ems5150_map,       sizeof g_ems5150_map);
    gold_unmap("ems5150 unmap golden",      &board_ems5150t,         g_ems5150_unmap,     sizeof g_ems5150_unmap);
    gold_map  ("kingston map golden",       &board_kingston_ktm16at, g_kingston_map,      sizeof g_kingston_map);
    gold_unmap("kingston unmap golden",     &board_kingston_ktm16at, g_kingston_unmap,    sizeof g_kingston_unmap);
    gold_map  ("ast map golden",            &board_ast_rampage286,   g_ast_map,           sizeof g_ast_map);
    gold_map  ("rampagext map golden",      &board_ast_rampagext,    g_rampagext_map,     sizeof g_rampagext_map);
    gold_unmap("rampagext unmap golden",    &board_ast_rampagext,    g_rampagext_unmap,   sizeof g_rampagext_unmap);
    gold_map  ("bocaxt map golden",         &board_boca_ramxt,       g_bocaxt_map,        sizeof g_bocaxt_map);
    gold_unmap("bocaxt unmap golden",       &board_boca_ramxt,       g_bocaxt_unmap,      sizeof g_bocaxt_unmap);
    /* BocaRAM/AT: 16-bit sibling, same 0x268/D000 high-offset model -> identical map
     * bytes to the XT (bus_width is not an emitter input; cf. Plus8 sharing Plus). */
    gold_map  ("bocaat map golden",         &board_boca_ramat,       g_bocaxt_map,        sizeof g_bocaxt_map);
    gold_unmap("bocaat unmap golden",       &board_boca_ramat,       g_bocaxt_unmap,      sizeof g_bocaxt_unmap);
    gold_map  ("headland map golden",       &board_headland_ht18,    g_headland_map,      sizeof g_headland_map);
    gold_unmap("headland unmap golden",     &board_headland_ht18,    g_headland_unmap,    sizeof g_headland_unmap);

    /* Patch-in-place (bd_page_repatch): synthesize at page A, repatch to
     * page B -- must equal a fresh synthesis at page B, for every family
     * (the per-chunk walk optimization must never diverge from full
     * synthesis). */
    {
        static const board_descriptor_t *bds[5];
        unsigned char patched[64], fresh[64];
        size_t n, m;
        int i;

        bds[0] = &board_lotech_2mb;
        bds[1] = &cc;
        bds[2] = &board_ems5150t;
        bds[3] = &board_kingston_ktm16at;
        bds[4] = &board_ast_rampage286;

        for (i = 0; i < 5; i++) {
            char what[96];
            n = bd_synthesize_map(bds[i], patched, 1, 1);
            check("repatch: base synthesis emits", n != 0);
            check("repatch: accepts new page", bd_page_repatch(bds[i], patched, 63) == 1);
            m = bd_synthesize_map(bds[i], fresh, 1, 63);
            sprintf(what, "%s repatch(1->63) == fresh synthesis", bds[i]->name);
            check(what, n == m && memcmp(patched, fresh, n) == 0);
        }
        check("repatch rejects page > max_page",
              bd_page_repatch(&board_lotech_2mb, patched, board_lotech_2mb.max_page + 1u) == 0);
    }

    /* Rejects: out-of-range window/page and the roles that must decline. */
    {
        unsigned char b[64];
        check("map rejects window >= window_count",
              bd_synthesize_map(&board_lotech_2mb, b, (unsigned char)board_lotech_2mb.window_count, 0) == 0);
        check("map rejects page > max_page",
              bd_synthesize_map(&board_lotech_2mb, b, 0, board_lotech_2mb.max_page + 1u) == 0);
        check("unmap rejects window >= window_count",
              bd_synthesize_unmap(&board_lotech_2mb, b, (unsigned char)board_lotech_2mb.window_count) == 0);
        check("AST unmap declines (control-bank disable, not a value write)",
              bd_synthesize_unmap(&board_ast_rampage286, b, 1) == 0);
    }

    printf("fragment goldens: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
