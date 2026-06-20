/*============================================================================
 * xms_loadall.c - 286 LOADALL buffer construction (host byte-verifiable)
 *
 * Builds the move-specific fields of the 102-byte LOADALL buffer and decomposes
 * a transfer into <=64 KB chunks. The actual LOADALL execution lives in
 * loadall.asm; loadall_xfer() (DOS only) ties them together.
 *============================================================================*/

#include "xms_loadall.h"

#if defined(__WATCOMC__)
#include <string.h>          /* memset */
#endif

void loadall_put_desc(unsigned char *buf, int off,
                      unsigned long base24, unsigned char access, unsigned int limit)
{
    buf[off + 0] = (unsigned char)(base24 & 0xFFUL);
    buf[off + 1] = (unsigned char)((base24 >> 8) & 0xFFUL);
    buf[off + 2] = (unsigned char)((base24 >> 16) & 0xFFUL);
    buf[off + 3] = access;
    buf[off + 4] = (unsigned char)(limit & 0xFFu);
    buf[off + 5] = (unsigned char)((limit >> 8) & 0xFFu);
}

void loadall_build_move(unsigned char *buf, unsigned long ds_base,
                        unsigned long es_base, unsigned int words)
{
    loadall_put_desc(buf, LOADALL_OFF_ES_DESC, es_base, LOADALL_ACCESS_DATA, 0xFFFFu);
    loadall_put_desc(buf, LOADALL_OFF_DS_DESC, ds_base, LOADALL_ACCESS_DATA, 0xFFFFu);
    buf[LOADALL_OFF_DI + 0] = 0;
    buf[LOADALL_OFF_DI + 1] = 0;
    buf[LOADALL_OFF_SI + 0] = 0;
    buf[LOADALL_OFF_SI + 1] = 0;
    buf[LOADALL_OFF_CX + 0] = (unsigned char)(words & 0xFFu);
    buf[LOADALL_OFF_CX + 1] = (unsigned char)((words >> 8) & 0xFFu);
}

unsigned long loadall_chunk_bytes(unsigned long remaining)
{
    if (remaining >= 0x10000UL) return 0x10000UL;   /* one rep movsw <= 64 KB */
    return remaining;
}

#if defined(__WATCOMC__)
int loadall_xfer(unsigned long dst_lin, unsigned long src_lin, unsigned long len)
{
    unsigned char buf[LOADALL_BUF_SIZE];
    while (len > 0) {
        unsigned long chunk = loadall_chunk_bytes(len);
        unsigned int  words = (unsigned int)(chunk >> 1);
        memset(buf, 0, sizeof buf);
        loadall_build_move(buf, src_lin, dst_lin, words);
        loadall_move(buf);                          /* asm: overlay ctx, LOADALL, movsw */
        src_lin += chunk;
        dst_lin += chunk;
        len     -= chunk;
    }
    return 0;
}
#endif
