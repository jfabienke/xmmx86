; idx2.asm - EMIT_INDEX_DATA two-write map/unmap primitive TEMPLATE (17 bytes)
;
; The Headland HT12/HT18 chipset-EMS map, RE'd from 86Box src/chipset/headland.c
; (+ HT12MM.SYS): a genuine index/data mapper. Select the page-map register via
; the MAR/index port (base+2 = 0x1EE, byte), then write the 16-bit map-register
; value to the data port (base = 0x1EC, WORD). The mr word carries both the
; physical page and the per-page enable bit (bit9 = 0x200); a 0 mr disables the
; window. Runs AFTER the one-time INIT CRI enable (OUT 0x1EF sets cr[0] EMS-on).
;
; Serves the map role (mar = base_slot+window, val = 0x0300|page-enc, enable set)
; and the unmap role (val = 0x0000 -> bit9 clear -> window reverts to open bus).
;
; IF-preserving, clobbers DX/AX, near RET. Sentinels: mar_port=0xE3A7,
; mar_val=0xD1, data_port=0xE4A8, page_val=0xE5A9.
        bits 16
        pushf
        cli
        mov     dx, 0xE3A7             ; slot: mar_port = base+2 (0x1EE)   imm16
        mov     al, 0xD1               ; slot: mar_val = base_slot+window   imm8
        out     dx, al                 ; MAR <- page-register slot (byte)
        mov     dx, 0xE4A8             ; slot: data_port = base (0x1EC)     imm16
        mov     ax, 0xE5A9             ; slot: page_val = 0x0300|page / 0   imm16
        out     dx, ax                 ; map register <- mr word (16-bit OUT)
        popf
        ret
