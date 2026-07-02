; hlemit.asm - validate the SHIPPING board_headland_ht18 emitter encoding on 86Box.
; Uses the emitter's exact OUT sequence: byte MAR select + WORD data write (mr word),
; map mr=0x0301 (headland_mr(1): enable bit9 + banc2 + page1 -> phys 0x104000),
; unmap mr=0x0000. Slot 28 = frame D000 base (headland_base_slot(0xD000)).
        org 0x100
        ; --- INIT CRI enable: OUT 0x1ED,0 (sel cr0) ; OUT 0x1EF,0x02 (cr0=EMS-on,bank0) ---
        mov     dx,0x01ED
        xor     al,al
        out     dx,al
        mov     dx,0x01EF
        mov     al,0x02
        out     dx,al
        mov     ax,0xD000
        mov     es,ax
        xor     di,di
        mov     al,[es:di]
        mov     [vb],al
        ; --- EMITTER MAP (w0,p1): OUT 0x1EE,28 ; OUT 0x1EC(word),0x0301 ---
        mov     dx,0x01EE
        mov     al,28
        out     dx,al
        mov     dx,0x01EC
        mov     ax,0x0301
        out     dx,ax
        mov     byte [es:di],0xA5
        mov     al,[es:di]
        mov     [v1],al
        mov     byte [es:di],0x5A
        mov     al,[es:di]
        mov     [v2],al
        ; --- EMITTER UNMAP (w0): OUT 0x1EE,28 ; OUT 0x1EC(word),0x0000 ---
        mov     dx,0x01EE
        mov     al,28
        out     dx,al
        mov     dx,0x01EC
        xor     ax,ax
        out     dx,ax
        mov     al,[es:di]
        mov     [v3],al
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
        mov     bl,1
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
        jz      bad
        mov     si,mok
        jmp     pr
bad:    mov     si,mno
pr:     call    puts
        mov     ah,0x4C
        int     0x21
puts:   lodsb
        or      al,al
        jz      pd
        mov     dl,al
        mov     ah,0x02
        int     0x21
        jmp     puts
pd:     ret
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
        jbe     pn
        add     al,7
pn:     mov     dl,al
        mov     ah,0x02
        int     0x21
        ret
mB      db "EMIT B=",0
m1      db " A5>",0
m2      db " 5A>",0
m3      db " OFF>",0
mok     db " : PASS emitter maps",13,10,0
mno     db " : FAIL",13,10,0
vb db 0
v1 db 0
v2 db 0
v3 db 0
