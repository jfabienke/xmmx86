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

/* Seed the 20 KB ramp, Move conv->handle@0, wipe, Move handle@0->conv, compare.
 * Returns 0 on a clean round-trip, else the failing XMS error / mismatch marker. */
static unsigned int roundtrip(unsigned int h)
{
    struct xmove mv;
    unsigned int i;
    unsigned char err;

    for (i = 0; i < MOVE_LEN; i++) src[i] = (unsigned char)((i * 7u + 3u) & 0xFF);
    memset(dst, 0, MOVE_LEN);

    mv.length = MOVE_LEN; mv.src_handle = 0; mv.src_offset = farlin(src);
    mv.dst_handle = h;    mv.dst_offset = 0;
    if (!xms_move(&mv, &err)) return err ? err : 0xFFu;

    mv.length = MOVE_LEN; mv.src_handle = h; mv.src_offset = 0;
    mv.dst_handle = 0;    mv.dst_offset = farlin(dst);
    if (!xms_move(&mv, &err)) return err ? err : 0xFFu;

    for (i = 0; i < MOVE_LEN; i++) if (dst[i] != src[i]) return 0x100u + (i & 0xFFu);
    return 0;
}

/* Read the handle's first 20 KB back and compare against the ramp (no re-seed):
 * proves data survived whatever happened in between (a Lock migration). */
static unsigned int readback(unsigned int h)
{
    struct xmove mv;
    unsigned int i;
    unsigned char err;

    memset(dst, 0, MOVE_LEN);
    mv.length = MOVE_LEN; mv.src_handle = h; mv.src_offset = 0;
    mv.dst_handle = 0;    mv.dst_offset = farlin(dst);
    if (!xms_move(&mv, &err)) return err ? err : 0xFFu;
    for (i = 0; i < MOVE_LEN; i++) if (dst[i] != src[i]) return 0x100u + (i & 0xFFu);
    return 0;
}

#define CHUNK_KB   256u                 /* greedy-alloc unit for pool exhaustion */
#define MAX_GREEDY 24                   /* 24 x 256 KB = 6 MB cap > any test pool */

int main(void)
{
    union REGS r;
    struct SREGS sr;
    unsigned int total, largest, h1, rc, rt, n, i, fails = 0;
    unsigned int gh[MAX_GREEDY];
    unsigned char err;
    unsigned long lin;
    int have_fast;

    printf("XMMX86 Phase 4 e2e v2 (XMS-from-EMS-board + Lock-migrate)\n");

    /* XMS installed? INT 2Fh AX=4300h -> AL=80h; entry via AX=4310h -> ES:BX. */
    r.x.ax = 0x4300; int86(0x2F, &r, &r);
    if (r.h.al != 0x80) { printf("FAIL: no XMS driver (AL=%02X)\n", r.h.al); return 1; }
    r.x.ax = 0x4310; int86x(0x2F, &r, &r, &sr);
    xmsentry = ((unsigned long) sr.es << 16) | r.x.bx;
    printf("XMS entry %04X:%04X\n", sr.es, r.x.bx);

    {
        unsigned long q = xms_query();      /* DX:AX -> total:largest */
        largest = (unsigned int) (q & 0xFFFFUL);
        total   = (unsigned int) (q >> 16);
    }
    printf("QueryFree total=%u KB largest=%u KB\n", total, largest);
    if (total == 0u) { printf("FAIL: no XMS pool -- nothing registered\n"); return 1; }

    /* Stage 1: first alloc goes fast-first. Lock discriminates the machine:
     * a linear (fast) EMB locks to its address; a board EMB on a 0-ext machine
     * refuses migration with 0xAD. */
    if (!xms_alloc(MOVE_KB * 2u, &h1, &err)) { printf("FAIL: AllocEMB err=%02X\n", err); return 1; }
    rc = xms_lock(h1, &lin, &err);
    if (rc) {
        have_fast = 1;
        xms_unlock(h1);
        printf("fast pool present (h1 lin=%08lX)\n", lin);
        /* conv->fast->conv through the CPU-native mover: the LOADALL/unreal
         * path itself, end-to-end. */
        rt = roundtrip(h1);
        if (rt) { printf("FAIL: fast Move round-trip rc=%03X\n", rt); fails++; }
        else      printf("PASS: %u KB conv->fast->conv round-trip (mover live)\n", MOVE_KB);
    } else if (err == 0xAD) {
        have_fast = 0;
        printf("no fast RAM (Lock -> AD): board-only machine\n");
        /* h1 is board-backed: the windowed frame walk is the whole story here. */
        rt = roundtrip(h1);
        if (rt) { printf("FAIL: board round-trip rc=%03X\n", rt); fails++; }
        else      printf("PASS: %u KB conv->board->conv round-trip (crosses a page)\n", MOVE_KB);
    } else {
        printf("FAIL: Lock-probe rc=%u err=%02X\n", rc, err); return 1;
    }

    /* Stage 2 (machines with a fast pool): exhaust it so allocation spills to
     * the board, then prove the spilled handle end-to-end INCLUDING a migrate. */
    if (have_fast) {
        for (n = 0; n < MAX_GREEDY; n++)
            if (!xms_alloc(CHUNK_KB, &gh[n], &err)) break;
        printf("greedy: %u x %u KB allocated\n", n, CHUNK_KB);
        if (n < 2u) {
            printf("FAIL: pool too small to force a spill\n"); fails++;
        } else {
            xms_free(gh[0]);            /* fast-first => gh[0] is fast: open a
                                         * 256 KB fast hole for the migrate */
            /* deepest alloc: past the fast pool => board-backed (spill) */
            rt = roundtrip(gh[n - 1u]);
            if (rt) { printf("FAIL: spilled-handle round-trip rc=%03X\n", rt); fails++; }
            else      printf("PASS: spilled-handle conv<->board round-trip\n");

            /* Lock migrates board->fast through the borrowed mover (real data,
             * rc-checked); the ramp must survive the copy byte-for-byte. */
            rc = xms_lock(gh[n - 1u], &lin, &err);
            if (!rc) { printf("FAIL: Lock-migrate rc=0 err=%02X\n", err); fails++; }
            else {
                printf("Lock-migrate -> lin=%08lX\n", lin);
                rt = readback(gh[n - 1u]);
                if (rt) { printf("FAIL: data lost in migrate rc=%03X\n", rt); fails++; }
                else      printf("PASS: Lock-migrate preserved %u KB board->fast\n", MOVE_KB);
                xms_unlock(gh[n - 1u]);
            }
            for (i = 1; i < n; i++) xms_free(gh[i]);
        }
    } else {
        /* 0-ext machine: migration is impossible by design; assert it stays loud. */
        rc = xms_lock(h1, &lin, &err);
        if (!rc && err == 0xAD) printf("PASS: Lock -> 0xAD (no fast RAM to migrate into)\n");
        else { printf("FAIL: Lock rc=%u err=%02X (expected 0xAD)\n", rc, err); fails++; }
    }

    xms_free(h1);
    printf(fails ? "DONE: %u FAILED\n" : "DONE: all passed\n", fails);
    return fails ? 1 : 0;
}
