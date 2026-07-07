; headland_emspoke.asm — validate the 86Box Headland (HT12/HT18/GC10x) EMS mapper end-to-end.
;
; Freestanding DOS .COM. Drives the Headland EMS map registers directly (the exact
; index/data primitive our EMIT_INDEX_DATA emitter emits) and proves a page maps:
; UMA slot 28 (0xD0000) is open-bus until we enable+map EMS, then it tracks writes,
; then reverts to open-bus on disable.
;
; Register model (86Box src/chipset/headland.c, [CONFIRMED]):
;   OUT 0x1EF, cfg   -> cr[dev->cri&7]; cri defaults to 0 so this writes cr[0].
;                       cr[0] bit1 = global EMS enable, bit0 = active bank.
;                       (On HT18/has_cri the driver first OUT 0x1ED,idx to pick the reg;
;                        on GC103 0x1ED is a no-op but cri is already 0 -> cr[0].)
;   OUT 0x1EE, mar   -> MAR: bits0-5 = page-register slot 0..63, bit5 = bank, bit7 = auto-inc.
;                       slot maps UMA base (slot+16)<<14 (+0x20000 if slot>=24).
;   OUT 0x1EC, page  -> ems_mr[mar].mr (byte write ORs 0xFF00 -> bit9=0x200 per-page enable set;
;                       phys page = (mr&0x1F)<<14 + bank_base[(mr>>7)&3]).
;
; Proven 2026-07-02 on 86Box machine=quadt286 (GC103), mem 2048:
;   B=FF  A5>A5  5A>5A  OFF>FF : PASS   (see docs/re/headland-ht12.md §8)
;
; Build:  nasm -f bin headland_emspoke.asm -o EMSPOKE.COM
; Run:    boot a Headland 286 that boots headless (quadt286), AUTOEXEC: EMSPOKE > RESULT.TXT

        org 0x100
start:
        mov     ax,0xD000
        mov     es,ax
        xor     di,di
        mov     al,[es:di]
        mov     [vb],al            ; before (EMS off)
        mov     dx,0x01EF
        mov     al,0x02
        out     dx,al              ; cr0 |= EMS-enable (=0x62), bank0
        mov     dx,0x01EE
        mov     al,28
        out     dx,al              ; MAR=slot28 (0xD0000), bank0
        mov     dx,0x01EC
        mov     al,0x01
        out     dx,al              ; mr=0xFF01 -> phys 0x104000, enabled
        mov     byte [es:di],0xA5
        mov     al,[es:di]
        mov     [v1],al            ; readback of 0xA5
        mov     byte [es:di],0x5A
        mov     al,[es:di]
        mov     [v2],al            ; readback of 0x5A
        mov     dx,0x01EF
        mov     al,0x00
        out     dx,al              ; EMS off
        mov     al,[es:di]
        mov     [v3],al            ; after unmap
        mov     si,mB
        call    puts
        mov     al,[vb]
        call    hx
        mov     si,m1
        call    puts
        mov     al,[v1]
        call    hx
        mov     si,m2
        call    puts
        mov     al,[v2]
        call    hx
        mov     si,m3
        call    puts
        mov     al,[v3]
        call    hx
        mov     bl,1               ; verdict: PASS iff v1==A5 && v2==5A && v3==vb
        mov     al,[v1]
        cmp     al,0xA5
        je      c2
        xor     bl,bl
c2:     mov     al,[v2]
        cmp     al,0x5A
        je      c3
        xor     bl,bl
c3:     mov     al,[v3]
        cmp     al,[vb]
        je      c4
        xor     bl,bl
c4:     or      bl,bl
        jz      isfail
        mov     si,mpass
        jmp     pr
isfail: mov     si,mfail
pr:     call    puts
        mov     ah,0x4C
        int     0x21
puts:   lodsb
        or      al,al
        jz      pdone
        mov     dl,al
        mov     ah,0x02
        int     0x21
        jmp     puts
pdone:  ret
hx:     push    ax
        mov     bh,al
        shr     al,4
        call    nb
        mov     al,bh
        and     al,0x0F
        call    nb
        pop     ax
        ret
nb:     add     al,0x30
        cmp     al,0x39
        jbe     np
        add     al,7
np:     mov     dl,al
        mov     ah,0x02
        int     0x21
        ret
mB      db "B=",0
m1      db "  A5>",0
m2      db "  5A>",0
m3      db "  OFF>",0
mpass   db "  : PASS map+write+revert",13,10,0
mfail   db "  : FAIL",13,10,0
vb      db 0
v1      db 0
v2      db 0
v3      db 0
