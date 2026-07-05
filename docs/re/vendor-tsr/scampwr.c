/* scampwr.c - validate VLSI SCAMP shadow-RAM -> R/W UMB on 86Box (parallel to
 * scatwr.c for SCAT). Drives the Class-C 0xEC/0xED index/data pair per our
 * ops_vlsi_scamp: signature reg0 & 0xF8 == 0xD0; 2-bit-per-16K packed shadow map
 * in regs 0x0E-0x11 (C0000 = field 4). Field=3 (bit0=write-int, bit1=read-int) =
 * R/W shadow. C/D window = regs 0x0F (fields 4-7 = C0000-CC000) + 0x10 (fields
 * 8-11 = D0000-DC000). Enable the whole C/D window R/W, then write/read-test D0000.
 * Build: wcl -q -ms -0 -bcl=dos -fe=scampwr.exe scampwr.c */
#include <i86.h>
#include <conio.h>
#include <stdio.h>
static unsigned char rd(unsigned char idx){ outp(0xEC,idx); return (unsigned char)inp(0xED); }
static void wr(unsigned char idx, unsigned char v){ outp(0xEC,idx); outp(0xED,v); }
int main(void){
    unsigned char r0=rd(0x00), r03=rd(0x03), r0f=rd(0x0F), r10=rd(0x10), r14=rd(0x14);
    unsigned char far *p; unsigned char b0,w1,w2;
    printf("SCAMP reg0=%02X (sig: %s) RAMMAP03=%02X (REMP384 b4=%d) 0F=%02X 10=%02X 14=%02X\r\n",
           r0, ((r0&0xF8)==0xD0)?"YES":"NO", r03, (r03>>4)&1, r0f, r10, r14);
    /* CFG_RAMMAP(0x03) bit4 REMP384 is a GLOBAL gate: while set, all C/D shadowing
     * is forced external. Clear it FIRST, then set the per-16K R/W fields. */
    wr(0x03, (unsigned char)(r03 & ~0x10));
    wr(0x0F, 0xFF);
    wr(0x10, 0xFF);
    p=(unsigned char far*)MK_FP(0xD000,0);
    b0=*p; *p=0x55; w1=*p; *p=0xAA; w2=*p;
    printf("D000 rd0=%02X w55->%02X wAA->%02X => %s\r\n",
           b0,w1,w2,(w1==0x55&&w2==0xAA)?"WRITABLE-RW-UMB":"NOT-writable");
    /* also probe C800 (region2) as a second point */
    p=(unsigned char far*)MK_FP(0xC800,0);
    b0=*p; *p=0x33; w1=*p;
    printf("C800 rd0=%02X w33->%02X => %s\r\n", b0,w1,(w1==0x33)?"WRITABLE":"NOT-writable");
    printf("post: 0F=%02X 10=%02X\r\n", rd(0x0F), rd(0x10));
    return 0;
}
