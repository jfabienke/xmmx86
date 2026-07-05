#include <i86.h>
#include <conio.h>
#include <stdio.h>
static unsigned char rd(unsigned char idx){ outp(0x22,idx); return (unsigned char)inp(0x23); }
static void wr(unsigned char idx, unsigned char v){ outp(0x22,idx); outp(0x23,v); }
int main(void){
    unsigned char ver=rd(0x40), rom=rd(0x48), dram=rd(0x4D), she=rd(0x4B), ext=rd(0x4E);
    unsigned char far *p; unsigned char b0,w1,w2;
    printf("SCAT ver=%02X rom48=%02X wp49=%02X shen4B=%02X dram4D=%02X(nib=%X) ext4E=%02X\r\n",
           ver, rom, rd(0x49), she, dram, dram&0x0F, ext);
    wr(0x48,(unsigned char)(rom & ~0x04));         /* ROMCS off (D0000/32K bit2) */
    wr(0x49,(unsigned char)(rd(0x49) & ~0x04));    /* WP off */
    wr(0x4B,(unsigned char)(she | 0x10));          /* shadow-enable region4 (D0000) */
    p=(unsigned char far*)MK_FP(0xD000,0);
    b0=*p; *p=0x55; w1=*p; *p=0xAA; w2=*p;
    printf("D000 rd0=%02X w55->%02X wAA->%02X => %s\r\n",
           b0,w1,w2,(w1==0x55&&w2==0xAA)?"WRITABLE-RW-UMB":"NOT-writable");
    printf("post: 4B=%02X 4D=%02X\r\n", rd(0x4B), rd(0x4D));
    return 0;
}
