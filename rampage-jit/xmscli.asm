;============================================================================
; xmscli.asm - client-side XMS access helpers (for xmsload.exe)
;
;   unsigned char xms_detect(void)         INT 2Fh 4300h; if AL=80h, fetch the
;                                          entry point via 4310h. Returns AL.
;   void xms_call(struct xregs near *p)    load ax/bx/cx/dx from *p, far-call the
;                                          XMS entry point, store results back.
;
; Small model (Watcom watcall): arg/return in registers; callee preserves SI/DS.
;============================================================================
        bits 16
        cpu 286

        segment _DATA public class=DATA use16
entry_off       dw 0
entry_seg       dw 0
        group DGROUP _DATA

        segment _TEXT public class=CODE use16
        global  xms_detect_
        global  xms_call_
        global  xms_move_

; unsigned char xms_detect(void) -> AL
xms_detect_:
        mov     ax, 4300h
        int     2Fh
        cmp     al, 80h
        jne     .none
        mov     ax, 4310h
        int     2Fh                     ; ES:BX = entry point
        mov     word [entry_off], bx
        mov     word [entry_seg], es
        mov     al, 80h
.none:
        xor     ah, ah
        ret

; void xms_call(struct xregs near *p)   ; p in AX ; xregs = {ax,bx,cx,dx}
xms_call_:
        push    si
        mov     si, ax
        mov     ax, [si+0]
        mov     bx, [si+2]
        mov     cx, [si+4]
        mov     dx, [si+6]
        push    si
        call    far [entry_off]         ; far-call the XMS entry point
        pop     si
        mov     [si+0], ax
        mov     [si+2], bx
        mov     [si+4], cx
        mov     [si+6], dx
        pop     si
        ret

; unsigned int xms_move(void near *desc) -> AX (1=ok)
;   desc in AX; DS:desc = 16-byte XMS move structure. Issues AH=0Bh (Move EMB)
;   through the entry point, which reads the descriptor from DS:SI.
xms_move_:
        push    si
        mov     si, ax                  ; DS:SI -> move descriptor
        mov     ax, 0B00h               ; AH=0Bh
        call    far [entry_off]
        pop     si
        ret
