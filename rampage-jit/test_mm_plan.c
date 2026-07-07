/*============================================================================
 * test_mm_plan.c - mm_arbitrate() INIT memory-config arbitration
 *
 * Registers simulated providers (a SCAT chipset via cksim + a bank-switch board)
 * and checks the plan mm_arbitrate() produces: chipset serves UMBs, board serves
 * EMS, the board's frame is reserved from the chipset UMB pass, and the fallbacks
 * (chipset-only, board-only, nothing) resolve correctly.
 *============================================================================*/

#include <stdio.h>
#include "mm_plan.h"
#include "mm_provider.h"
#include "ck_hal.h"
#include "board.h"

static int g_pass, g_fail;
static void chk(const char *what, int cond)
{
    printf("  [%s] %s\n", cond ? "PASS" : "FAIL", what);
    if (cond) g_pass++; else g_fail++;
}

static void fake_scat(void) { cksim_reset(); cksim_set_reg(0x40, 0x01); cksim_set_reg(0x48, 0xC0); } /* SCAT version @0x40 */

static int excl_has(const mm_plan_t *p, unsigned int seg)
{
    int i;
    for (i = 0; i < p->n_excl; i++) if (p->excl[i] == seg) return 1;
    return 0;
}

int main(void)
{
    mm_provider_t chip, board, tmp;
    mm_plan_t     plan;

    printf("mm_arbitrate - INIT memory-config arbitration\n");
    printf("---------------------------------------------\n");

    /* --- chipset + bank-switch board: chipset->UMB, board->EMS, frame reserved --- */
    printf("[SCAT chipset + EMS-5150T board]\n");
    fake_scat();
    mm_reset();
    mm_chipset_autodetect(&chip);              /* SCAT: SHADOW|UMB              */
    mm_from_board(&board, &board_ems5150t);    /* bankswitch, frame D000, 4 win */
    mm_register(&chip);
    mm_register(&board);
    mm_arbitrate(&plan);
    chk("UMB served by the chipset (shadow, free)", plan.umb == &chip);
    chk("EMS served by the board (bank-switch)",    plan.ems == &board);
    chk("board frame reserved from shadow pass",    plan.n_excl == 4);
    chk("  excl covers the D000-DFFFF frame",
        excl_has(&plan, 0xD000) && excl_has(&plan, 0xD400) &&
        excl_has(&plan, 0xD800) && excl_has(&plan, 0xDC00));
    chk("no XMS extent provider (board is bank-switched)", plan.extent == 0);

    /* --- chipset only: chipset->UMB, no EMS, nothing reserved --- */
    printf("\n[SCAT chipset only]\n");
    fake_scat();
    mm_reset();
    mm_chipset_autodetect(&chip);
    mm_register(&chip);
    mm_arbitrate(&plan);
    chk("chipset-only: UMB = chipset", plan.umb == &chip);
    chk("chipset-only: no EMS",        plan.ems == 0);
    chk("chipset-only: nothing reserved", plan.n_excl == 0);

    /* --- board only (no chipset): board serves BOTH EMS and UMB (board-backed UMA) --- */
    printf("\n[EMS-5150T board only, no chipset]\n");
    cksim_reset();                             /* all-zero regs -> no chipset */
    mm_reset();
    chk("no chipset detected", mm_chipset_autodetect(&tmp) != MM_OK);
    mm_from_board(&board, &board_ems5150t);
    mm_register(&board);
    mm_arbitrate(&plan);
    chk("board-only: EMS = board",              plan.ems == &board);
    chk("board-only: UMB = board (fallback)",   plan.umb == &board);
    chk("board-only: no self-exclude (umb==ems)", plan.n_excl == 0);

    /* --- nothing detected: an all-zero plan --- */
    printf("\n[nothing detected]\n");
    mm_reset();
    mm_arbitrate(&plan);
    chk("empty: umb/ems/extent all null",
        plan.umb == 0 && plan.ems == 0 && plan.extent == 0 && plan.n_excl == 0);

    printf("---------------------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
