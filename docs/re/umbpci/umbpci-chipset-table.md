# UMBPCI.SYS chipset dispatch table (extracted)

284 records at file 0x0EFC, 33 bytes each: vendorID, deviceID, disambig-deviceID, descriptor-ptr, flag8, flag10, name.
descriptor 0x3460 = the recognized-but-UNSUPPORTED reject (flag10=2). Extracted 2026-07-06 from UMBPCI.SYS V3.90 (sha c3ca4c45).

| # | file | vendor | dev | disambig | descr | f8 | f10 | name |
|---|------|--------|-----|----------|-------|----|-----|------|
| 0 | 0x0EFC | Intel | 0483 | 0484 | 0x3504 | 0 | 0 | Intel Saturn |
| 1 | 0x0F1D | Intel | 04A3 | 0484 | 0x3504 | 0 | 0 | Intel Mercury/Neptun |
| 2 | 0x0F3E | Intel | 04A3 | 0000 | 0x36D8 | 0 | 0 | Intel Mercury/Neptun |
| 3 | 0x0F5F | Intel | 122D | 122E | 0x3616 | 0 | 0 | Intel 430FX |
| 4 | 0x0F80 | Intel | 1235 | 0000 | 0x36D8 | 0 | 0 | Intel 430MX |
| 5 | 0x0FA1 | Intel | 1250 | 7000 | 0x3616 | 0 | 0 | Intel 430HX |
| 6 | 0x0FC2 | Intel | 7030 | 122E | 0x3616 | 0 | 0 | Intel 430VX |
| 7 | 0x0FE3 | Intel | 7030 | 7000 | 0x3616 | 0 | 0 | Intel 430VX |
| 8 | 0x1004 | Intel | 7030 | 0000 | 0x36D8 | 0 | 0 | Intel 430VX virtual |
| 9 | 0x1025 | Intel | 7100 | 7110 | 0x3616 | 0 | 0 | Intel 430TX |
| 10 | 0x1046 | Intel | 7180 | 7110 | 0x3616 | 1 | 0 | Intel 440LX/EX |
| 11 | 0x1067 | Intel | 7190 | 7110 | 0x3616 | 1 | 0 | Intel 440BX/ZX |
| 12 | 0x1088 | Intel | 7194 | 0000 | 0x36D8 | 1 | 0 | Intel i440MX |
| 13 | 0x10A9 | Intel | 71A0 | 7110 | 0x3616 | 1 | 0 | Intel 440GX |
| 14 | 0x10CA | Intel | 71A2 | 7110 | 0x3616 | 1 | 0 | Intel 440GX w/o AGP |
| 15 | 0x10EB | Intel | 7120 | 0000 | 0x3960 | 1 | 0 | Intel 810 |
| 16 | 0x110C | Intel | 7122 | 0000 | 0x3960 | 1 | 0 | Intel 810-DC100 |
| 17 | 0x112D | Intel | 7124 | 0000 | 0x3960 | 1 | 0 | Intel 810E |
| 18 | 0x114E | Intel | 7128 | 0000 | 0x3960 | 1 | 1 | Intel 810-M DC100 |
| 19 | 0x116F | Intel | 712A | 0000 | 0x3960 | 1 | 1 | Intel 810-M DC133 |
| 20 | 0x1190 | Intel | 1100 | 0000 | 0x36D8 | 1 | 0 | Intel 815 |
| 21 | 0x11B1 | Intel | 1110 | 0000 | 0x36D8 | 1 | 0 | Intel 815 |
| 22 | 0x11D2 | Intel | 1120 | 0000 | 0x36D8 | 1 | 0 | Intel 815 |
| 23 | 0x11F3 | Intel | 1130 | 0000 | 0x36D8 | 1 | 0 | Intel 815 |
| 24 | 0x1214 | Intel | 2500 | 0000 | 0x36D8 | 1 | 0 | Intel 820 |
| 25 | 0x1235 | Intel | 2501 | 0000 | 0x36D8 | 1 | 0 | Intel 820 |
| 26 | 0x1256 | Intel | 3575 | 0000 | 0x36D8 | 1 | 0 | Intel 830MP |
| 27 | 0x1277 | Intel | 1A21 | 0000 | 0x36D8 | 1 | 1 | Intel 840 |
| 28 | 0x1298 | Intel | 1A30 | 0000 | 0x377A | 1 | 0 | Intel 845 |
| 29 | 0x12B9 | Intel | 2560 | 0000 | 0x377A | 1 | 0 | Intel 845G |
| 30 | 0x12DA | Intel | 2570 | 0000 | 0x377A | 1 | 0 | Intel 848P/865G/P/PE |
| 31 | 0x12FB | Intel | 2530 | 0000 | 0x36D8 | 1 | 0 | Intel 850 |
| 32 | 0x131C | Intel | 3580 | 0000 | 0x36D8 | 1 | 0 | Intel 852GM/855GM |
| 33 | 0x133D | Intel | 3340 | 0000 | 0x377A | 1 | 0 | Intel 855PM |
| 34 | 0x135E | Intel | 2531 | 0000 | 0x377A | 1 | 0 | Intel 860 |
| 35 | 0x137F | Intel | 2578 | 0000 | 0x377A | 1 | 0 | Intel 875P |
| 36 | 0x13A0 | Intel | 2580 | 0000 | 0x377A | 1 | 0 | Intel 915G |
| 37 | 0x13C1 | Intel | 2584 | 0000 | 0x377A | 1 | 0 | Intel 925X |
| 38 | 0x13E2 | Intel | 2590 | 0000 | 0x377A | 1 | 0 | Intel 915GM |
| 39 | 0x1403 | Intel | 2770 | 0000 | 0x377A | 1 | 0 | Intel 945 |
| 40 | 0x1424 | Intel | 2970 | 0000 | 0x377A | 1 | 0 | Intel 946 |
| 41 | 0x1445 | Intel | 2774 | 0000 | 0x377A | 1 | 0 | Intel 955 |
| 42 | 0x1466 | Intel | 277C | 0000 | 0x377A | 1 | 0 | Intel 975 |
| 43 | 0x1487 | Intel | 27A0 | 0000 | 0x377A | 1 | 0 | Intel 945GM |
| 44 | 0x14A8 | Intel | 27AC | 0000 | 0x377A | 1 | 0 | Intel 945GME |
| 45 | 0x14C9 | Intel | 2980 | 0000 | 0x377A | 1 | 0 | Intel 965 |
| 46 | 0x14EA | Intel | 2990 | 0000 | 0x377A | 1 | 0 | Intel 965 |
| 47 | 0x150B | Intel | 29A0 | 0000 | 0x377A | 1 | 0 | Intel 965P |
| 48 | 0x152C | Intel | 2A00 | 0000 | 0x377A | 1 | 0 | Intel 965M |
| 49 | 0x154D | Intel | 2A10 | 0000 | 0x377A | 1 | 0 | Intel 965M |
| 50 | 0x156E | Intel | 2A40 | 0000 | 0x377A | 1 | 0 | Intel 4 Mobile |
| 51 | 0x158F | Intel | 35B0 | 0000 | 0x36D8 | 1 | 0 | Intel 3100 |
| 52 | 0x15B0 | Intel | 29F0 | 0000 | 0x377A | 1 | 0 | Intel 3200 |
| 53 | 0x15D1 | Intel | 4030 | 0000 | 0x36D8 | 1 | 1 | Intel 5400 |
| 54 | 0x15F2 | Intel | 360C | 0000 | 0x36D8 | 1 | 1 | Intel 7300 |
| 55 | 0x1613 | Intel | 29B0 | 0000 | 0x377A | 1 | 0 | Intel Q35 |
| 56 | 0x1634 | Intel | 29C0 | 0000 | 0x377A | 1 | 0 | Intel G33/G35/P35 |
| 57 | 0x1655 | Intel | 29D0 | 0000 | 0x377A | 1 | 0 | Intel Q33 |
| 58 | 0x1676 | Intel | 2E10 | 0000 | 0x377A | 1 | 0 | Intel Q4 Series |
| 59 | 0x1697 | Intel | 2E20 | 0000 | 0x377A | 1 | 0 | Intel 4 Series |
| 60 | 0x16B8 | Intel | 2E30 | 0000 | 0x377A | 1 | 0 | Intel G41 |
| 61 | 0x16D9 | Intel | 2E40 | 0000 | 0x377A | 1 | 0 | Intel B43 |
| 62 | 0x16FA | Intel | 29E0 | 0000 | 0x377A | 1 | 0 | Intel X38/X48 |
| 63 | 0x171B | Intel | 0040 | 0000 | 0x377A | 1 | 0 | Intel Core i3/i5 CPU |
| 64 | 0x173C | Intel | 2C01 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 65 | 0x175D | Intel | 2C70 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 66 | 0x177E | Intel | 2C50 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 67 | 0x179F | Intel | 2C51 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 68 | 0x17C0 | Intel | 2C52 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 69 | 0x17E1 | Intel | 2C53 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 70 | 0x1802 | Intel | 2C54 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 71 | 0x1823 | Intel | 2C55 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 72 | 0x1844 | Intel | 2C56 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 73 | 0x1865 | Intel | 2C57 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 74 | 0x1886 | Intel | 0044 | 0000 | 0x377A | 1 | 0 | Intel Core i3/i5 CPU |
| 75 | 0x18A7 | Intel | 0048 | 0000 | 0x377A | 1 | 0 | Intel Core i3/i5 CPU |
| 76 | 0x18C8 | Intel | D131 | 0000 | 0x377A | 1 | 0 | Intel Core i5/i7 CPU |
| 77 | 0x18E9 | Intel | D132 | 0000 | 0x377A | 1 | 0 | Intel Core i7 CPU |
| 78 | 0x190A | Intel | 0100 | 0000 | 0x381C | 1 | 0 | Intel Core 2nd Gen |
| 79 | 0x192B | Intel | 0104 | 0000 | 0x381C | 1 | 0 | Intel Core 2nd Gen |
| 80 | 0x194C | Intel | 0108 | 0000 | 0x381C | 1 | 0 | Intel Core 2nd Gen |
| 81 | 0x196D | Intel | 010C | 0000 | 0x381C | 1 | 0 | Intel Core 2nd Gen |
| 82 | 0x198E | Intel | 0150 | 0000 | 0x381C | 1 | 0 | Intel Core 3rd Gen |
| 83 | 0x19AF | Intel | 0154 | 0000 | 0x381C | 1 | 0 | Intel Core 3rd Gen |
| 84 | 0x19D0 | Intel | 0158 | 0000 | 0x381C | 1 | 0 | Intel Core 3rd Gen |
| 85 | 0x19F1 | Intel | 015C | 0000 | 0x381C | 1 | 0 | Intel Core 3rd Gen |
| 86 | 0x1A12 | Intel | 0C00 | 0000 | 0x381C | 1 | 0 | Intel Core 4th Gen |
| 87 | 0x1A33 | Intel | 0C04 | 0000 | 0x381C | 1 | 0 | Intel Core 4th Gen |
| 88 | 0x1A54 | Intel | 0D04 | 0000 | 0x381C | 1 | 0 | Intel Core 4th Gen |
| 89 | 0x1A75 | Intel | 0A04 | 0000 | 0x381C | 1 | 0 | Intel Core 4th Gen |
| 90 | 0x1A96 | Intel | 0D00 | 0000 | 0x381C | 1 | 0 | Intel Core 4th Gen |
| 91 | 0x1AB7 | Intel | 0A04 | 0000 | 0x381C | 1 | 0 | Intel Core 4th Gen |
| 92 | 0x1AD8 | Intel | 1900 | 0000 | 0x381C | 1 | 0 | Intel Core 6th Gen |
| 93 | 0x1AF9 | Intel | 190F | 0000 | 0x381C | 1 | 0 | Intel Core 6th Gen |
| 94 | 0x1B1A | Intel | 191F | 0000 | 0x381C | 1 | 0 | Intel Core 6th Gen |
| 95 | 0x1B3B | Intel | 5900 | 0000 | 0x381C | 1 | 0 | Intel Core 7th Gen |
| 96 | 0x1B5C | Intel | 3E10 | 0000 | 0x381C | 1 | 0 | Intel Core 8th Gen |
| 97 | 0x1B7D | Intel | 3E18 | 0000 | 0x381C | 1 | 0 | Intel Core 8th Gen |
| 98 | 0x1B9E | Intel | 3E1F | 0000 | 0x381C | 1 | 0 | Intel Core 8th Gen |
| 99 | 0x1BBF | Intel | 3E30 | 0000 | 0x381C | 1 | 0 | Intel Core 8th Gen |
| 100 | 0x1BE0 | Intel | 3E34 | 0000 | 0x381C | 1 | 0 | Intel Core 8th Gen |
| 101 | 0x1C01 | Intel | 1604 | 0000 | 0x381C | 1 | 0 | Intel Broadwell-U |
| 102 | 0x1C22 | Intel | 0C08 | 0000 | 0x381C | 1 | 0 | Intel XEON E3 1200v3 |
| 103 | 0x1C43 | Intel | 000B | 0000 | 0x381C | 1 | 0 | Intel XEON E3 1200v4 |
| 104 | 0x1C64 | Intel | 3C00 | 0000 | 0x3460 | 1 | 3 | Intel XEON E5 |
| 105 | 0x1C85 | Intel | 2D81 | 0000 | 0x38BE | 1 | 0 | Intel XEON 5600 |
| 106 | 0x1CA6 | Intel | 3CF4 | 0000 | 0x38BE | 1 | 0 | Intel Core CPU |
| 107 | 0x1CC7 | Intel | 1FA4 | 0000 | 0x3A02 | 1 | 1 | Intel US15W/X |
| 108 | 0x1CE8 | Intel | 1FA5 | 0000 | 0x3A02 | 1 | 1 | Intel US11L/15L |
| 109 | 0x1D09 | Intel | A000 | 0000 | 0x377A | 1 | 0 | Intel Atom D4xx/D5xx |
| 110 | 0x1D2A | Intel | A010 | 0000 | 0x377A | 1 | 0 | Intel Atom N4xx |
| 111 | 0x1D4B | Intel | 4114 | 0000 | 0x377A | 1 | 1 | Intel Atom E6xx |
| 112 | 0x1D6C | Intel | 4114 | 0000 | 0x377A | 1 | 1 | Intel Atom E6xx |
| 113 | 0x1D8D | Intel | 22C8 | 0000 | 0x3460 | 1 | 6 | Intel Pentium Nxxxx |
| 114 | 0x1DAE | Intel | 2540 | 0000 | 0x36D8 | 1 | 0 | Intel E7500 |
| 115 | 0x1DCF | Intel | 254C | 0000 | 0x36D8 | 1 | 0 | Intel E7501 |
| 116 | 0x1DF0 | Intel | 2550 | 0000 | 0x36D8 | 1 | 0 | Intel E7505 |
| 117 | 0x1E11 | Intel | 255D | 0000 | 0x36D8 | 1 | 0 | Intel E7205 |
| 118 | 0x1E32 | Intel | 2578 | 0000 | 0x36D8 | 1 | 0 | Intel E7210 |
| 119 | 0x1E53 | Intel | 2588 | 0000 | 0x377A | 1 | 0 | Intel E7221 |
| 120 | 0x1E74 | Intel | 2778 | 0000 | 0x377A | 1 | 0 | Intel E7230 |
| 121 | 0x1E95 | Intel | 3590 | 0000 | 0x36D8 | 1 | 0 | Intel E7520 |
| 122 | 0x1EB6 | Intel | 359E | 0000 | 0x36D8 | 1 | 0 | Intel E7525 |
| 123 | 0x1ED7 | Intel | 3592 | 0000 | 0x36D8 | 1 | 0 | Intel E7350 |
| 124 | 0x1EF8 | Intel | 3600 | 0000 | 0x36D8 | 1 | 0 | Intel E7300 |
| 125 | 0x1F19 | Intel | 25C0 | 0000 | 0x36D8 | 1 | 4 | Intel 5000X |
| 126 | 0x1F3A | Intel | 25C8 | 0000 | 0x36D8 | 1 | 4 | Intel 5000P |
| 127 | 0x1F5B | Intel | 25D0 | 0000 | 0x36D8 | 1 | 4 | Intel 5000Z |
| 128 | 0x1F7C | Intel | 25D4 | 0000 | 0x36D8 | 1 | 4 | Intel 5000V |
| 129 | 0x1F9D | Intel | 25D8 | 0000 | 0x36D8 | 1 | 4 | Intel 5000P |
| 130 | 0x1FBE | Intel | 65C0 | 0000 | 0x36D8 | 1 | 4 | Intel 5100 |
| 131 | 0x1FDF | Intel | 4000 | 0000 | 0x36D8 | 1 | 4 | Intel 5400 |
| 132 | 0x2000 | Intel | 4003 | 0000 | 0x36D8 | 1 | 4 | Intel 5400 |
| 133 | 0x2021 | Intel | 84C5 | 122E | 0x3616 | 1 | 1 | Intel 450KX/GX+PIIX2 |
| 134 | 0x2042 | Intel | 84C5 | 7000 | 0x3616 | 1 | 1 | Intel 450KX/GX+PIIX3 |
| 135 | 0x2063 | Intel | 84CA | 0000 | 0x36D8 | 1 | 1 | Intel 440NX |
| 136 | 0x2084 | Intel | 0486 | 0000 | 0x36D8 | 0 | 1 | Intel Aries |
| 137 | 0x20A5 | ATI | CBB2 | 0000 | 0x3460 | 0 | 2 | ATI RS200 |
| 138 | 0x20C6 | ATI | 5830 | 0000 | 0x3460 | 0 | 2 | ATI RS300 |
| 139 | 0x20E7 | ATI | 5831 | 0000 | 0x3460 | 0 | 2 | ATI RS300 |
| 140 | 0x2108 | ATI | 5832 | 0000 | 0x3460 | 0 | 2 | ATI RS300 |
| 141 | 0x2129 | ATI | 5833 | 0000 | 0x3460 | 0 | 2 | ATI IGP9100 |
| 142 | 0x214A | ATI | 5835 | 0000 | 0x3460 | 0 | 2 | ATI RS300M |
| 143 | 0x216B | ATI | 5A30 | 0000 | 0x3460 | 0 | 2 | ATI RS400/100 |
| 144 | 0x218C | ATI | 5A31 | 0000 | 0x3460 | 0 | 2 | ATI RS400/133& |
| 145 | 0x21AD | ATI | 5A32 | 0000 | 0x3460 | 0 | 2 | ATI RS400/166 |
| 146 | 0x21CE | ATI | 5A33 | 0000 | 0x3460 | 0 | 2 | ATI RS400/200 |
| 147 | 0x21EF | AMD | 3000 | 0000 | 0x3460 | 0 | 2 | AMD Elan SC520 |
| 148 | 0x2210 | nVidia | 0071 | 0000 | 0x3460 | 0 | 2 | nVidia nForce4 |
| 149 | 0x2231 | nVidia | 03A1 | 0000 | 0x3460 | 0 | 2 | nVidia unknown |
| 150 | 0x2252 | VIA | 0691 | 0586 | 0x3AA4 | 1 | 0 | VIA Apollo Pro |
| 151 | 0x2273 | VIA | 0691 | 0596 | 0x3AA4 | 1 | 0 | VIA Apollo Pro |
| 152 | 0x2294 | VIA | 0691 | 0686 | 0x3AA4 | 1 | 0 | VIA Apollo Pro |
| 153 | 0x22B5 | VIA | 0693 | 0596 | 0x3AA4 | 1 | 0 | VIA Apollo Pro Plus |
| 154 | 0x22D6 | VIA | 0693 | 0686 | 0x3AA4 | 1 | 0 | VIA Apollo Pro Plus |
| 155 | 0x22F7 | VIA | 0601 | 0686 | 0x3AA4 | 1 | 0 | VIA Apollo PM601 |
| 156 | 0x2318 | VIA | 0601 | 8231 | 0x3AA4 | 1 | 0 | VIA Apollo PLE133 |
| 157 | 0x2339 | VIA | 0605 | 0686 | 0x3AA4 | 1 | 0 | VIA Apollo PM133 |
| 158 | 0x235A | VIA | 0605 | 0000 | 0x3AA4 | 1 | 0 | VIA Apollo PM133 |
| 159 | 0x237B | VIA | 3091 | 0686 | 0x3460 | 1 | 2 | VIA Apollo Pro 266 |
| 160 | 0x239C | VIA | 3091 | 0000 | 0x3BAE | 1 | 0 | VIA Apollo Pro 266 |
| 161 | 0x23BD | VIA | 3101 | 0000 | 0x3460 | 1 | 2 | VIA VT8653 |
| 162 | 0x23DE | VIA | 3103 | 0000 | 0x3460 | 1 | 2 | VIA VT8615 |
| 163 | 0x23FF | VIA | 3123 | 0000 | 0x3BAE | 1 | 0 | VIA EPIA-M |
| 164 | 0x2420 | VIA | 3128 | 0000 | 0x3BAE | 1 | 0 | VIA P4X266 |
| 165 | 0x2441 | VIA | 3148 | 0000 | 0x3BAE | 1 | 0 | VIA P4M266 |
| 166 | 0x2462 | VIA | 3158 | 0000 | 0x3BAE | 1 | 0 | VIA P4N266 |
| 167 | 0x2483 | VIA | 3168 | 0000 | 0x3BAE | 1 | 0 | VIA P4X333 |
| 168 | 0x24A4 | VIA | 3178 | 0000 | 0x3BAE | 1 | 0 | VIA P4N333 |
| 169 | 0x24C5 | VIA | 3198 | 0000 | 0x3BAE | 1 | 0 | VIA P4X600 |
| 170 | 0x24E6 | VIA | 0258 | 0000 | 0x3BAE | 1 | 0 | VIA PT880 |
| 171 | 0x2507 | VIA | 0259 | 0000 | 0x3BAE | 1 | 0 | VIA PM880 |
| 172 | 0x2528 | VIA | 0296 | 0000 | 0x3BAE | 1 | 0 | VIA P4M800 |
| 173 | 0x2549 | VIA | 0290 | 0000 | 0x3BAE | 1 | 1 | VIA P4 chipset |
| 174 | 0x256A | VIA | 0308 | 0000 | 0x3460 | 1 | 2 | VIA PT880 |
| 175 | 0x258B | VIA | 0336 | 0000 | 0x3460 | 1 | 2 | VIA K8M890CE |
| 176 | 0x25AC | VIA | 0340 | 0000 | 0x3460 | 1 | 2 | VIA PT900 |
| 177 | 0x25CD | VIA | 0351 | 0000 | 0x3460 | 1 | 2 | VIA P4 chipset |
| 178 | 0x25EE | VIA | 0353 | 0000 | 0x3460 | 1 | 2 | VIA chipset |
| 179 | 0x260F | VIA | 0364 | 0000 | 0x3460 | 1 | 2 | VIA P4M900 |
| 180 | 0x2630 | VIA | 3133 | 0000 | 0x3BAE | 1 | 1 | VIA VT3133 |
| 181 | 0x2651 | VIA | 3158 | 0000 | 0x3BAE | 1 | 1 | VIA P4 ??? Dev=3158 |
| 182 | 0x2672 | VIA | 3156 | 0000 | 0x3BAE | 1 | 1 | VIA P/KN266 |
| 183 | 0x2693 | VIA | 0576 | 0000 | 0x3460 | 0 | 4 | VIA Apollo |
| 184 | 0x26B4 | VIA | 0585 | 0586 | 0x3AA4 | 0 | 0 | VIA Apollo VP/VPX |
| 185 | 0x26D5 | VIA | 0595 | 0586 | 0x3AA4 | 0 | 0 | VIA Apollo VP2 |
| 186 | 0x26F6 | VIA | 1595 | 0586 | 0x3AA4 | 0 | 0 | VIA Apollo VP2/97 |
| 187 | 0x2717 | VIA | 0598 | 0586 | 0x3AA4 | 0 | 0 | VIA Apollo MVP3 |
| 188 | 0x2738 | VIA | 0598 | 0596 | 0x3AA4 | 0 | 0 | VIA Apollo MVP3+ |
| 189 | 0x2759 | VIA | 0598 | 0686 | 0x3AA4 | 0 | 0 | VIA Apollo MVP3++ |
| 190 | 0x277A | VIA | 0597 | 0586 | 0x3AA4 | 0 | 0 | VIA Apollo VP3 |
| 191 | 0x279B | VIA | 0598 | 0586 | 0x3AA4 | 0 | 0 | VIA Apollo MVP3 |
| 192 | 0x27BC | VIA | 0597 | 0596 | 0x3AA4 | 0 | 0 | VIA Apollo VP3+ |
| 193 | 0x27DD | VIA | 0597 | 0686 | 0x3AA4 | 0 | 0 | VIA Apollo MVP3++ |
| 194 | 0x27FE | VIA | 0501 | 0686 | 0x3AA4 | 0 | 0 | VIA Apollo MVP4 |
| 195 | 0x281F | VIA | 3324 | 0000 | 0x3C50 | 0 | 0 | VIA CX700 |
| 196 | 0x2840 | VIA | 3353 | 0000 | 0x3C50 | 0 | 0 | VIA VX800/VX820 |
| 197 | 0x2861 | VIA | 3409 | 0000 | 0x3C50 | 0 | 0 | VIA VX855/VX875 |
| 198 | 0x2882 | VIA | 3410 | 0000 | 0x3C50 | 0 | 0 | VIA VX900 |
| 199 | 0x28A3 | SiS | 0496 | 0000 | 0x422E | 0 | 1 | SiS 496 |
| 200 | 0x28C4 | SiS | 0406 | 0000 | 0x4350 | 0 | 0 | SiS 501 |
| 201 | 0x28E5 | SiS | 5511 | 0008 | 0x415C | 0 | 0 | SiS 5511 |
| 202 | 0x2906 | SiS | 5571 | 0008 | 0x408A | 0 | 0 | SiS 5571 |
| 203 | 0x2927 | SiS | 5596 | 0008 | 0x3EE6 | 0 | 0 | SiS 5596 |
| 204 | 0x2948 | SiS | 5597 | 0008 | 0x3FB8 | 0 | 0 | SiS 5581/82/97/98 |
| 205 | 0x2969 | SiS | 5591 | 0008 | 0x3EE6 | 0 | 0 | SiS 5591/92 |
| 206 | 0x298A | SiS | 0530 | 0008 | 0x3EE6 | 0 | 0 | SiS 530 |
| 207 | 0x29AB | SiS | 0540 | 0008 | 0x3EE6 | 0 | 0 | SiS 540 |
| 208 | 0x29CC | SiS | 0550 | 0008 | 0x3EE6 | 0 | 0 | SiS 550 |
| 209 | 0x29ED | SiS | 5600 | 0008 | 0x3E04 | 1 | 0 | SiS 600 |
| 210 | 0x2A0E | SiS | 0620 | 0008 | 0x3E04 | 1 | 0 | SiS 620 |
| 211 | 0x2A2F | SiS | 5630 | 0008 | 0x3E04 | 1 | 0 | SiS 630 |
| 212 | 0x2A50 | SiS | 0630 | 0008 | 0x3E04 | 1 | 0 | SiS 630 |
| 213 | 0x2A71 | SiS | 0635 | 0000 | 0x3E04 | 1 | 0 | SiS 635 |
| 214 | 0x2A92 | SiS | 0640 | 0000 | 0x3E04 | 1 | 0 | SiS 640 |
| 215 | 0x2AB3 | SiS | 0645 | 0000 | 0x3E04 | 1 | 0 | SiS 645 |
| 216 | 0x2AD4 | SiS | 0648 | 0000 | 0x3E04 | 1 | 0 | SiS 648 |
| 217 | 0x2AF5 | SiS | 0646 | 0000 | 0x3E04 | 1 | 0 | SiS 645DX |
| 218 | 0x2B16 | SiS | 0650 | 0000 | 0x3E04 | 1 | 0 | SiS 650 |
| 219 | 0x2B37 | SiS | 0651 | 0000 | 0x3E04 | 1 | 0 | SiS 651 |
| 220 | 0x2B58 | SiS | 0655 | 0000 | 0x3E04 | 1 | 0 | SiS 655 |
| 221 | 0x2B79 | SiS | 0656 | 0000 | 0x3E04 | 1 | 0 | SiS 656 |
| 222 | 0x2B9A | SiS | 0660 | 0000 | 0x3E04 | 1 | 0 | SiS 660 |
| 223 | 0x2BBB | SiS | 0661 | 0000 | 0x3E04 | 1 | 0 | SiS 661 |
| 224 | 0x2BDC | SiS | 0662 | 0000 | 0x3E04 | 1 | 0 | SiS 662 |
| 225 | 0x2BFD | SiS | 0663 | 0000 | 0x3E04 | 1 | 0 | SiS 663 |
| 226 | 0x2C1E | SiS | 0671 | 0000 | 0x3E04 | 1 | 0 | SiS 671 |
| 227 | 0x2C3F | SiS | 0735 | 0000 | 0x3E04 | 1 | 1 | SiS 735 |
| 228 | 0x2C60 | SiS | 0740 | 0000 | 0x3E04 | 1 | 1 | SiS 740 |
| 229 | 0x2C81 | SiS | 0741 | 0000 | 0x3E04 | 1 | 0 | SiS 741 |
| 230 | 0x2CA2 | SiS | 0745 | 0000 | 0x3E04 | 1 | 1 | SiS 745 |
| 231 | 0x2CC3 | SiS | 0750 | 0000 | 0x3E04 | 1 | 1 | SiS 750 |
| 232 | 0x2CE4 | ALi | 1451 | 0000 | 0x4814 | 0 | 1 | ALi M1451 |
| 233 | 0x2D05 | ALi | 1489 | 0000 | 0x4814 | 0 | 1 | ALi M1489 |
| 234 | 0x2D26 | ALi | 1541 | 0000 | 0x4422 | 0 | 0 | ALi Aladdin V |
| 235 | 0x2D47 | ALi | 1531 | 0000 | 0x461E | 0 | 0 | ALi Aladdin IV |
| 236 | 0x2D68 | ALi | 1521 | 0000 | 0x461E | 0 | 0 | ALi Aladdin III |
| 237 | 0x2D89 | ALi | 1511 | 0000 | 0x44FC | 0 | 0 | ALi Aladdin II |
| 238 | 0x2DAA | ALi | 1621 | 0000 | 0x46F8 | 1 | 0 | ALi Aladdin Pro II |
| 239 | 0x2DCB | ALi | 1631 | 0000 | 0x46F8 | 1 | 0 | ALi Aladdin Pro III |
| 240 | 0x2DEC | ALi | 1632 | 0000 | 0x46F8 | 1 | 0 | ALi i1 CyberBlade |
| 241 | 0x2E0D | ALi | 1641 | 0000 | 0x46F8 | 1 | 0 | ALi Aladdin Pro IV |
| 242 | 0x2E2E | ALi | 1651 | 0000 | 0x4772 | 1 | 0 | ALi Aladdin Pro V |
| 243 | 0x2E4F | ALi | 1644 | 0000 | 0x4772 | 1 | 0 | ALi M1644 |
| 244 | 0x2E70 | OPTi | C556 | 0000 | 0x3460 | 0 | 2 | OPTi 82C556 Viper |
| 245 | 0x2E91 | OPTi | C557 | 0000 | 0x3460 | 0 | 2 | OPTi 82C557 Viper |
| 246 | 0x2EB2 | OPTi | C567 | 0000 | 0x3460 | 0 | 2 | OPTi 82C750 Vendetta |
| 247 | 0x2ED3 | OPTi | C701 | 0000 | 0x3460 | 0 | 2 | OPTi 82C701 Firestar |
| 248 | 0x2EF4 | UMC | 0001 | 0000 | 0x3460 | 0 | 2 | UMC 8881 |
| 249 | 0x2F15 | UMC | E881 | 0000 | 0x3460 | 0 | 2 | UMC 8881 Mobile |
| 250 | 0x2F36 | UMC | 0891 | 0000 | 0x3460 | 0 | 2 | UMC 8890 |
| 251 | 0x2F57 | UMC | 8891 | 0000 | 0x3460 | 0 | 2 | UMC 8891 |
| 252 | 0x2F78 | UMC | E891 | 0000 | 0x3460 | 0 | 2 | UMC 8891 Mobile |
| 253 | 0x2F99 | Transmeta | 0395 | 0000 | 0x36D8 | 0 | 0 | Transmeta CPU |
| 254 | 0x2FBA | Hint | 8011 | 8012 | 0x3460 | 0 | 2 | Hint VXPro II |
| 255 | 0x2FDB | VLSI | 0005 | 0000 | 0x3460 | 0 | 2 | VLSI 82C591/2 |
| 256 | 0x2FFC | VLSI | 0007 | 0000 | 0x3460 | 0 | 2 | VLSI 82C594 |
| 257 | 0x301D | VLSI | 0100 | 0000 | 0x3460 | 0 | 2 | VLSI Mobile Chipset |
| 258 | 0x303E | VLSI | 0104 | 0000 | 0x3460 | 0 | 2 | VLSI 82C535 |
| 259 | 0x305F | IBM | 0017 | 0000 | 0x3460 | 0 | 2 | IBM Chipset |
| 260 | 0x3080 | IBM | 003A | 0000 | 0x3460 | 0 | 2 | IBM Chipset |
| 261 | 0x30A1 | IBM | 0302 | 0000 | 0x3460 | 0 | 2 | IBM Chipset |
| 262 | 0x30C2 | PicoPower | 0001 | 0000 | 0x3460 | 0 | 4 | PicoPower 521 |
| 263 | 0x30E3 | ServerWorks | 0005 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 264 | 0x3104 | ServerWorks | 0006 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 265 | 0x3125 | ServerWorks | 0007 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 266 | 0x3146 | ServerWorks | 0008 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 267 | 0x3167 | ServerWorks | 0009 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 268 | 0x3188 | ServerWorks | 0010 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 269 | 0x31A9 | ServerWorks | 0011 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 270 | 0x31CA | ServerWorks | 0012 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 271 | 0x31EB | ServerWorks | 0013 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 272 | 0x320C | ServerWorks | 0014 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 273 | 0x322D | ServerWorks | 0015 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 274 | 0x324E | ServerWorks | 0016 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 275 | 0x326F | ServerWorks | 0017 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 276 | 0x3290 | ServerWorks | 0018 | 0000 | 0x3460 | 0 | 2 | ServerWorks Chipset |
| 277 | 0x32B1 | Compaq | AE6D | 0000 | 0x3460 | 0 | 2 | Compaq NorthStar |
| 278 | 0x32D2 | Compaq | AE6C | 0000 | 0x3460 | 0 | 2 | Compaq DRACO |
| 279 | 0x32F3 | Compaq | AE2A | 0000 | 0x3460 | 0 | 2 | Compaq MPC |
| 280 | 0x3314 | Compaq | 4000 | 0000 | 0x3460 | 0 | 2 | Compaq Triflex |
| 281 | 0x3335 | Toshiba | 0601 | 0000 | 0x3460 | 0 | 2 | Toshiba Notebook |
| 282 | 0x3356 | Toshiba | 0618 | 0000 | 0x3460 | 0 | 2 | Toshiba Notebook |
| 283 | 0x3377 | Cyrix | 0001 | 0000 | 0x3460 | 0 | 2 | Cyrix MediaGX |
