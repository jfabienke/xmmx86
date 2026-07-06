/* pciwr.c - validate PCI-chipset shadow-RAM -> R/W UMB on 86Box (parallel to
 * scampwr.c/scatwr.c). Links the real ck_pci.c: confirms the host-bridge PCI ID
 * 86Box presents, runs ops_pci.probe() (host-bridge match + companion disambig),
 * then shadow-enables and write/read-back-tests the D-segment (D000-DFFF) -- the
 * classic-free UMB area, avoiding the C000 video-BIOS and E/F ROM shadows.
 *
 * Build (DOS): wcl -q -ms -0 -bcl=dos -dPCI_CHIP -fe=pciwr.exe pciwr.c ck_pci.c
 */
#include <i86.h>
#include <stdio.h>
#include "ck_hal.h"
#include "ck_pci.h"

int main(void)
{
    unsigned int  ven, dev;
    int           i, ok = 0, cand = 0;
    unsigned char far *p;
    unsigned char b, w1, w2;

    if (!pci_present()) {
        printf("no PCI BIOS present\r\n");
        return 1;
    }
    ven = pci_read8(0, 0) | (pci_read8(0, 1) << 8);
    dev = pci_read8(0, 2) | (pci_read8(0, 3) << 8);
    printf("PCI host bridge = %04X:%04X\r\n", ven, dev);

    if (!ops_pci.probe()) {
        printf("no PCI shadow chipset matched (%04X:%04X)\r\n", ven, dev);
        return 2;
    }
    printf("matched PCI shadow chipset; shadow_regions=%d\r\n",
           ops_pci.shadow_regions);

    /* Test only the D-segment (regions 4..7 = D000,D400,D800,DC00): normally free
     * upper memory. Enable R/W shadow, then prove the DRAM underneath is writable. */
    for (i = 4; i <= 7; i++) {
        unsigned int seg = 0xC000 + (unsigned int)i * 0x400;
        if (ops_pci.shadow_set(i, SHADOW_RW) != HAL_OK) {
            printf("%04X: shadow_set unsupported\r\n", seg);
            continue;
        }
        cand++;
        p  = (unsigned char far *)MK_FP(seg, 0);
        b  = *p;
        *p = 0x55; w1 = *p;
        *p = 0xAA; w2 = *p;
        *p = b;                                  /* restore */
        if (w1 == 0x55 && w2 == 0xAA) {
            ok++;
            printf("%04X: shadow RW OK - writable RAM (UMB)\r\n", seg);
        } else {
            printf("%04X: enabled but NOT writable (%02X/%02X)\r\n", seg, w1, w2);
        }
    }

    printf("RESULT: %d/%d D-segment regions became R/W UMBs\r\n", ok, cand);
    return 0;
}
