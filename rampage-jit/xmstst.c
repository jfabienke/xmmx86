/*============================================================================
 * xmstst.c - Phase 4 end-to-end XMS-from-EMS-board exerciser (DOS, on 86Box)
 *
 * Runs on a 286 whose ONLY extended memory is a bank-switched ISA board (the
 * box_ems5150.cfg profile: 640 KB base + a 2 MB Micro Mainframe EMS-5150 card at
 * 0x208, frame D000 -- a *readable* board so bd_probe/bd_detect recognize it; the
 * real Lo-tech 2 MB is write-only [readable=0] and would not be auto-detected).
 * XMMX86.SYS (CACHE build) detects the board, finds no linear extent, and
 * registers its pages as the XMS pool (Phase 4 inc 5). So:
 *   - QueryFree ~= 2 MB is itself proof the board was registered as XMS.
 *   - every AllocEMB is board-backed; a Move round-trip proves the windowed Move
 *     (inc 1/4) drives the real card; Lock must fail 0xAD (no fast RAM to migrate
 *     into) -- the correct answer here, and proof the migrate path is wired.
 *
 * Output goes to stdout; FDAUTO.BAT redirects it to RESULT.TXT, read back from the
 * floppy after FDAPM POWEROFF. Build (DOS): wcl -ms -0 -bt=dos xmstst.c
 *============================================================================*/
#include <stdio.h>
#include <string.h>
#include <dos.h>              /* int86, FP_SEG/FP_OFF, MK_FP */

/* Far pointer to the XMS driver entry (INT 2Fh AX=4310h -> ES:BX), stored as
 * offset-in-low-word, segment-in-high-word so `call dword ptr [xmsentry]` is a
 * direct indirect far call. */
unsigned long xmsentry;

/* XMS fn 08h QueryFreeExtended: AX=largest free KB, DX=total free KB. Return both
 * packed as DX:AX (high:low) -- passing an output pointer in BX is unsafe here
 * because the call returns BL=error, clobbering the pointer before we store. */
unsigned long xms_query(void);
#pragma aux xms_query =              \
    "mov ah,8"                       \
    "call dword ptr [xmsentry]"      \
    value [dx ax] modify [ax bx cx dx];

/* XMS fn 09h AllocExtended: DX=KB -> AX=1 ok (DX=handle), AX=0 (BL=err).      */
unsigned int xms_alloc(unsigned int kb, unsigned int *handle, unsigned char *err);
#pragma aux xms_alloc =             \
    "mov ah,9"                       \
    "call dword ptr [xmsentry]"      \
    "mov [si],dx"                    \
    "mov [di],bl"                    \
    parm [dx] [si] [di] value [ax] modify [ax bx cx dx];

/* XMS fn 0Dh UnlockExtended: DX=handle -> AX=1 ok.                           */
unsigned int xms_unlock(unsigned int handle);
#pragma aux xms_unlock =            \
    "mov ah,0Dh"                     \
    "call dword ptr [xmsentry]"      \
    parm [dx] value [ax] modify [ax bx cx dx];

/* XMS fn 0Ah FreeExtended: DX=handle -> AX=1 ok.                             */
unsigned int xms_free(unsigned int handle);
#pragma aux xms_free =              \
    "mov ah,0Ah"                     \
    "call dword ptr [xmsentry]"      \
    parm [dx] value [ax] modify [ax bx cx dx];

/* XMS fn 0Bh MoveExtended: DS:SI -> move struct -> AX=1 ok (BL=err on fail). */
unsigned int xms_move(void *m, unsigned char *err);
#pragma aux xms_move =              \
    "mov ah,0Bh"                     \
    "call dword ptr [xmsentry]"      \
    "mov [di],bl"                    \
    parm [si] [di] value [ax] modify [ax bx cx dx];

/* XMS fn 0Ch LockExtended: DX=handle -> AX=1 (DX:BX=linear), AX=0 (BL=err).  */
unsigned int xms_lock(unsigned int handle, unsigned long *linear, unsigned char *err);
#pragma aux xms_lock =             \
    "mov ah,0Ch"                     \
    "call dword ptr [xmsentry]"      \
    "mov [si],bx"                    \
    "mov [si+2],dx"                  \
    "mov [di],bl"                    \
    parm [dx] [si] [di] value [ax] modify [ax bx cx dx];

/* The XMS Move struct is byte-packed on the wire (WORD handle at 4, DWORD offset
 * at 6 -- default alignment would pad it and corrupt the call). */
#pragma pack(push,1)
struct xmove {
    unsigned long length;       /* 0  */
    unsigned int  src_handle;   /* 4  */
    unsigned long src_offset;   /* 6  (handle 0: seg<<16 | off) */
    unsigned int  dst_handle;   /* 10 */
    unsigned long dst_offset;   /* 12 */
};
#pragma pack(pop)

#define MOVE_KB   20u                       /* 20 KB: crosses a 16 KB board page */
#define MOVE_LEN  (MOVE_KB * 1024u)
static unsigned char src[MOVE_LEN];         /* conv pattern  */
static unsigned char dst[MOVE_LEN];         /* conv readback */

static unsigned long farlin(void *p)        /* seg<<16 | off of a DGROUP buffer */
{
    void far *fp = (void far *) p;
    return ((unsigned long) FP_SEG(fp) << 16) | FP_OFF(fp);
}

int main(void)
{
    union REGS r;
    struct SREGS sr;
    unsigned int total, largest, h, i, rc, bad;
    unsigned char err;
    unsigned long lin;
    struct xmove mv;

    printf("XMMX86 Phase 4 e2e (XMS-from-EMS-board)\n");

    /* XMS installed? INT 2Fh AX=4300h -> AL=80h. */
    r.x.ax = 0x4300; int86(0x2F, &r, &r);
    if (r.h.al != 0x80) { printf("FAIL: no XMS driver (AL=%02X)\n", r.h.al); return 1; }

    /* Entry point: INT 2Fh AX=4310h -> ES:BX. */
    r.x.ax = 0x4310; int86x(0x2F, &r, &r, &sr);
    xmsentry = ((unsigned long) sr.es << 16) | r.x.bx;
    printf("XMS entry %04X:%04X\n", sr.es, r.x.bx);

    /* QueryFree: on a 640 KB machine the only source is the board -> ~2 MB proves
     * the bank-switched board was registered as the XMS pool. */
    {
        unsigned long q = xms_query();      /* DX:AX -> total:largest */
        largest = (unsigned int) (q & 0xFFFFUL);
        total   = (unsigned int) (q >> 16);
    }
    printf("QueryFree total=%u KB largest=%u KB\n", total, largest);
    if (total == 0u)          { printf("FAIL: no XMS pool -- board not registered\n"); return 1; }
    if (largest < MOVE_KB*2u) { printf("FAIL: largest board run %u KB < %u KB needed\n", largest, MOVE_KB*2u); return 1; }

    /* Board-backed alloc (no motherboard extended RAM to fall back on). */
    if (!xms_alloc(MOVE_KB * 2u, &h, &err)) {         /* 40 KB EMB (>= our move) */
        printf("FAIL: AllocEMB err=%02X\n", err); return 1;
    }
    printf("AllocEMB %u KB -> handle %u\n", MOVE_KB * 2u, h);

    /* DIAGNOSTIC: what kind of handle is this? A LINEAR EMB Locks to a linear
     * address (revealing where the pool sits); a bank-switched BOARD EMB declines
     * migration with 0xAD (this 640 KB machine has no fast RAM). This distinguishes
     * "board registered" from "phantom linear extent". */
    {
        unsigned long dlin = 0; unsigned char derr = 0;
        unsigned int drc = xms_lock(h, &dlin, &derr);
        printf("Lock-probe rc=%u err=%02X lin=%08lX\n", drc, derr, dlin);
        if (drc) xms_unlock(h);
    }

    /* Seed a ramp, Move conv->board, wipe dst, Move board->conv, compare. */
    for (i = 0; i < MOVE_LEN; i++) src[i] = (unsigned char)((i * 7u + 3u) & 0xFF);
    memset(dst, 0, MOVE_LEN);

    mv.length = MOVE_LEN; mv.src_handle = 0; mv.src_offset = farlin(src);
    mv.dst_handle = h;    mv.dst_offset = 0;
    if (!xms_move(&mv, &err)) { printf("FAIL: Move conv->board err=%02X\n", err); return 1; }

    mv.length = MOVE_LEN; mv.src_handle = h; mv.src_offset = 0;
    mv.dst_handle = 0;    mv.dst_offset = farlin(dst);
    if (!xms_move(&mv, &err)) { printf("FAIL: Move board->conv err=%02X\n", err); return 1; }

    for (bad = 0, i = 0; i < MOVE_LEN; i++) if (dst[i] != src[i]) { bad = i + 1; break; }
    if (bad) printf("FAIL: round-trip mismatch at byte %u\n", bad - 1);
    else     printf("PASS: %u KB conv->board->conv round-trip (crosses a page)\n", MOVE_KB);

    /* Lock must fail 0xAD here: migration needs fast motherboard RAM, of which a
     * 640 KB machine has none. A success or any other error is wrong. */
    rc = xms_lock(h, &lin, &err);
    if (!rc && err == 0xAD) printf("PASS: Lock -> 0xAD (no fast RAM to migrate into)\n");
    else printf("FAIL: Lock rc=%u err=%02X lin=%08lX (expected 0xAD)\n", rc, err, lin);

    xms_free(h);
    printf("DONE\n");
    return 0;
}
