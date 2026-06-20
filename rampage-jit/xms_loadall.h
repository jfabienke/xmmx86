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
 * Buffer layout per the Intel 286 LOADALL format, confirmed byte-for-byte
 * against the 86Box `opLOADALL` reader (src/cpu/x86_ops_misc.h): the 102-byte
 * block sits at physical 0x800 with MSW at +0x06, TR sel +0x16, FLAGS +0x18,
 * IP +0x1A, the GP/segment block +0x1E..+0x34, and the descriptor caches
 * +0x36 (ES) .. +0x60 (TR). Each 6-byte cache entry: base[0:15] (word),
 * base[16:23] (byte), access (byte), limit (word) -- and GDT/IDT use the same
 * layout with the access byte unused (limit still at +4).
 *============================================================================*/

#ifndef XMS_LOADALL_H
#define XMS_LOADALL_H

/*--- 286 LOADALL buffer (102 bytes @ physical 0x800) ---*/
#define LOADALL_BUF_SIZE     102

#define LOADALL_OFF_MSW      0x06
#define LOADALL_OFF_TR       0x16   /* TR selector                              */
#define LOADALL_OFF_FLAGS    0x18
#define LOADALL_OFF_IP       0x1A
#define LOADALL_OFF_LDT      0x1C   /* LDT selector                             */
#define LOADALL_OFF_DS       0x1E
#define LOADALL_OFF_SS       0x20
#define LOADALL_OFF_CS       0x22
#define LOADALL_OFF_ES       0x24
#define LOADALL_OFF_DI       0x26
#define LOADALL_OFF_SI       0x28
#define LOADALL_OFF_BP       0x2A
#define LOADALL_OFF_SP       0x2C
#define LOADALL_OFF_BX       0x2E
#define LOADALL_OFF_DX       0x30
#define LOADALL_OFF_CX       0x32
#define LOADALL_OFF_AX       0x34
#define LOADALL_OFF_ES_DESC  0x36   /* ES descriptor cache (6 bytes)            */
#define LOADALL_OFF_CS_DESC  0x3C
#define LOADALL_OFF_SS_DESC  0x42
#define LOADALL_OFF_DS_DESC  0x48
#define LOADALL_OFF_GDT      0x4E   /* GDTR: base24 + limit (access byte unused) */
#define LOADALL_OFF_LDT_DESC 0x54
#define LOADALL_OFF_IDT      0x5A   /* IDTR: base24 + limit (access byte unused) */
#define LOADALL_OFF_TR_DESC  0x60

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
