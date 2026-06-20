/*============================================================================
 * xms_loadall.h - 286 LOADALL block mover (the fast/ethos extended-memory path)
 *
 * The 286 LOADALL instruction (opcode 0F 05) loads the entire CPU state -- INCL.
 * the hidden segment descriptor-cache base registers -- from a 102-byte buffer
 * at the fixed physical address 0x800. By pointing a real-mode segment's hidden
 * base above 1 MB we can `rep movsw` to/from extended memory at full speed with
 * NO protected-mode transition and NO CPU reset. This is the 286-native mover
 * shared by the EMB Move engine and the DMA packet primitives.
 *
 * Split: the 102-byte buffer construction + descriptor encoding (this file's C)
 * is host byte-verifiable; the actual LOADALL execution + the CPU/LOADALL probe
 * (loadall.asm) is real-mode-only and is validated on 86Box at packaging.
 *
 * Buffer layout per the documented 286 LOADALL format (Robert Collins). Each
 * 6-byte descriptor-cache entry: base[0:15] (word), base[16:23] (byte), access
 * (byte), limit (word). MUST be confirmed against the reference during 86Box
 * bring-up.
 *============================================================================*/

#ifndef XMS_LOADALL_H
#define XMS_LOADALL_H

/*--- 286 LOADALL buffer (102 bytes @ physical 0x800) ---*/
#define LOADALL_BUF_SIZE     102

#define LOADALL_OFF_MSW      0x06
#define LOADALL_OFF_FLAGS    0x12
#define LOADALL_OFF_IP       0x14
#define LOADALL_OFF_DS       0x18
#define LOADALL_OFF_SS       0x1A
#define LOADALL_OFF_CS       0x1C
#define LOADALL_OFF_ES       0x1E
#define LOADALL_OFF_DI       0x20
#define LOADALL_OFF_SI       0x22
#define LOADALL_OFF_BP       0x24
#define LOADALL_OFF_SP       0x26
#define LOADALL_OFF_CX       0x2C
#define LOADALL_OFF_ES_DESC  0x30   /* ES descriptor cache (6 bytes) */
#define LOADALL_OFF_CS_DESC  0x36
#define LOADALL_OFF_SS_DESC  0x3C
#define LOADALL_OFF_DS_DESC  0x42

#define LOADALL_ACCESS_DATA  0x93   /* present, ring 0, data, writable          */
#define LOADALL_ACCESS_CODE  0x9B   /* present, ring 0, code, readable           */

/*--- CPU classes (loadall.asm: ck_cpu_type) ---*/
#define CPU_8086  0
#define CPU_286   2
#define CPU_386   3

/*============================================================================
 * Host-testable buffer construction (xms_loadall.c)
 *============================================================================*/

/* Write a 6-byte descriptor-cache entry: 24-bit physical base, access, limit. */
void loadall_put_desc(unsigned char *buf, int off,
                      unsigned long base24, unsigned char access, unsigned int limit);

/* Fill the move-specific fields of the LOADALL buffer: DS cache base = src,
 * ES cache base = dst (both limit 0xFFFF, data access), SI=DI=0, CX=words. The
 * live-context fields (flags/msw/cs/ss/sp/resume IP + the CS/SS caches) are
 * overlaid by loadall.asm just before the instruction. */
void loadall_build_move(unsigned char *buf, unsigned long ds_base,
                        unsigned long es_base, unsigned int words);

/* Bytes to move in one LOADALL pass: min(remaining, 64 KB). Total must be even
 * (the EMB/DMA movers require even length), so every chunk is even. */
unsigned long loadall_chunk_bytes(unsigned long remaining);

/*============================================================================
 * Real-mode executor + probe (loadall.asm) - DOS target only
 *============================================================================*/
int  ck_cpu_type(void);              /* CPU_8086 / CPU_286 / CPU_386            */
void loadall_move(unsigned char *buf);   /* overlay live ctx, LOADALL, rep movsw */

/* Move `len` bytes (even) between two 24-bit linear addresses via LOADALL, in
 * <=64 KB chunks. DOS target only. Returns 0 on success. */
#if defined(__WATCOMC__)
int  loadall_xfer(unsigned long dst_lin, unsigned long src_lin, unsigned long len);

#pragma aux ck_cpu_type  "_*" value [ax] modify [ax bx];
#pragma aux loadall_move "_*" parm [ax] modify [ax bx cx dx si di es];
#endif

#endif /* XMS_LOADALL_H */
