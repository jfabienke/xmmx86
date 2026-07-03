        cpu 8086
        bits 16
        org 0x100
start:
        cli
        ; RB2 (0x66) memory-enable: all sysboard DRAM on (top128+mid256+bot256)
        mov al,066h
        out 022h,al
        mov al,0E0h
        out 023h,al
        ; RB1 (0x65): ROM off C/D/E (bits 1,2,3), shadow R/W (bits 4-7 clear)
        mov al,065h
        out 022h,al
        mov al,00Eh
        out 023h,al
        ; RB4 (0x68): shadow-enable C0000-DFFFF
        mov al,068h
        out 022h,al
        mov al,0FFh
        out 023h,al
        ; RB5 (0x69): shadow-enable E0000-EFFFF (skip F)
        mov al,069h
        out 022h,al
        mov al,00Fh
        out 023h,al
        sti
        mov ah,09h
        mov dx,msg
        int 21h
        mov ax,4C00h
        int 21h
msg db 'NEAT-SHADOW-ON',0Dh,0Ah,'$'
