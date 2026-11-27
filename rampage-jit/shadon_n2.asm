        cpu 8086
        bits 16
        org 0x100
start:
        cli
        mov al,0x6b            ; read RB7 (DRAM config)
        out 0x22,al
        in al,0x23
        and al,0xBF            ; clear bit6 UMAREL -> keep 640-1024K DRAM local
        mov ah,al
        mov al,0x6b
        out 0x22,al
        mov al,ah
        out 0x23,al
        mov al,0x65            ; RB1 = 0x0E (ROM off C/D/E, R/W)
        out 0x22,al
        mov al,0x0E
        out 0x23,al
        mov al,0x68            ; RB4 = FF (SHEN C-D)
        out 0x22,al
        mov al,0xFF
        out 0x23,al
        mov al,0x69            ; RB5 = 0F (SHEN E)
        out 0x22,al
        mov al,0x0F
        out 0x23,al
        sti
        mov ah,9
        mov dx,msg
        int 21h
        mov ax,4C00h
        int 21h
msg db 'NEAT-SHADOW+UMAREL-CLR',13,10,'$'
