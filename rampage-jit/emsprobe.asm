;============================================================================
; emsprobe.asm - tiny INT 67h EMS client that validates the RESIDENT XMMx86
;                EMS provider (#78) on a real (emulated) 8088. The board-path
;                analogue of xmsprobe.asm: it drives the LIVE ems5150 card
;                through the resident driver, NOT a linked-in engine.
;
; Emits to BOTH port 80h (86Box postcard -> stderr [POST80]) and 0xE9 (QEMU).
; Stream is COLLAPSE-PROOF for 86Box's on-change postcard: every marker is in
; 0xE0..0xEF and every data byte we care about is < 0xE0, so no two adjacent
; emitted bytes are ever equal (nothing is dropped).
;
;   E0 <det>     EMM present?  01 = "EMMXXXX0" at the INT 67h vector segment,
;                              00 = not ours (renamed XMSXXXX0 / no EMM)
;   E1 <xmsAL>   XMS install (INT 2Fh 4300h -> AL; 80 = XMS alive) -- both runs
;   --- the rest only when det==01 (safe to call INT 67h) ---
;   E2 <stat>    AH=40h Get Manager Status      (00 ok)
;   E3 <ver>     AH=46h Get Version             (40 = EMS 4.0 BCD / 32 = lean 3.2)
;   EE <fn40>    AH=58h/01 Get Mappable-Phys count (a 4.0-only fn): 00 = served
;                (full 4.0), 84 = UNDEF_FUNCTION (lean 3.2 reclaimed the handler)
;   DC <lo> DD <hi>  58h/00 Get Mappable Array entry0.segment, copied out by the
;                ems_conv_write rep-movsw port: 00 D0 (D000) on full 4.0 proves
;                the copy works on hardware; 7E 7E sentinel when lean-gated
;   E4 <flo> E5 <fhi>   AH=41h Get Frame Segment (BX; expect 00 D0 = D000)
;   E6 <tlo> E7 <thi>   AH=42h Get Page Count    (DX total pages)
;   E8 <stat>    AH=43h Allocate 2 pages         (00 ok; handle in DX)
;   E9 <stat>    AH=44h map logical 0 -> window 0 ; then write AA to D000:0
;   EA <stat>    AH=44h map logical 1 -> window 0 ; then write 55 to D000:0
;   EB <rb0>     remap logical 0 -> window 0, read D000:0  (expect AA)
;   EC <rb1>     remap logical 1 -> window 0, read D000:0  (expect 55)
;   ED <stat>    AH=45h Deallocate handle        (00 ok)
;   D0 <lo> D1 <hi>  largest free conv block in paragraphs (INT 21h 48h BX=FFFF)
;                    -- emitted in BOTH scenarios; present-vs-absent delta = the
;                       resident cost of the EMS blob (TSR footprint capture)
;   EF           done
;
; The EB/EC bank-switch read-back is the money shot: it proves the resident
; INT 67h path drives the real card register (board JIT) and swaps the backing
; RAM under the D000 window. AA followed by 55 (distinct, both < E0) cannot
; collapse against their EB/EC markers.
;
; Build: nasm -f bin emsprobe.asm -o emsprobe.com
;============================================================================
        cpu 8086
        bits 16
        org 0x100

FRAME   equ 0D000h                      ; EMS-5150T default (kept for reference; the
                                        ; read-back test now uses v_frame from fn 41h)

%macro EMIT 0                           ; AL -> port 80h (86Box) AND 0xE9 (QEMU)
        out     080h, al
        out     0E9h, al
%endmacro

%macro MARK 1                           ; emit marker %1 then fall through
        mov     al, %1
        EMIT
%endmacro

start:
        ; --- XMS install check (works in both runs; 80 = XMS present) ---
        mov     ax, 4300h
        int     2Fh
        mov     [cs:v_xms], al

        ; --- is the INT 67h owner OUR EMM?  vector seg:000Ah == "EMMXXXX0" ---
        mov     ax, 3567h               ; DOS get vector for INT 67h -> ES:BX
        int     21h
        ; compare 8 bytes at ES:000Ah to "EMMXXXX0"
        mov     si, 000Ah
        mov     di, emm_name
        mov     cx, 8
        cld
.cmpname:
        mov     al, [es:si]
        cmp     al, [cs:di]
        jne     .notemm
        inc     si
        inc     di
        loop    .cmpname
        mov     byte [cs:v_det], 1
.notemm:

        ; ============== always-emitted prologue ==============
        MARK    0E0h
        mov     al, [cs:v_det]
        EMIT
        MARK    0E1h
        mov     al, [cs:v_xms]
        EMIT
        cmp     byte [cs:v_det], 1
        jne     .done                   ; not our EMM -> do NOT touch INT 67h

        ; ============== INT 67h surface (det==01) ==============
        mov     ah, 40h                 ; Get Manager Status
        int     67h
        MARK    0E2h
        mov     al, ah
        EMIT

        mov     ah, 46h                 ; Get Version -> AL (BCD)
        int     67h
        mov     [cs:v_ver], al          ; stash (MARK clobbers AL)
        MARK    0E3h
        mov     al, [cs:v_ver]
        EMIT

        mov     ah, 58h                 ; 4.0-only probe: Get Mappable Phys Array
        mov     al, 1                   ;   01 = get the count (no buffer needed)
        int     67h
        mov     [cs:v_fn40], ah         ; 00 = served (4.0); 84 = refused (lean 3.2)
        MARK    0EEh
        mov     al, [cs:v_fn40]
        EMIT

        ; 58h/00 Get Mappable Array -> ES:DI: the manager copies the entries out
        ; with ems_conv_write (the rep movsw port). On full 4.0 entry0.segment ==
        ; the page frame (D000), proving the copy ran correctly ON HARDWARE; on
        ; lean 3.2 the fn is gated (AH=84) and the buffer keeps its 7E7E sentinel.
        mov     word [cs:arraybuf], 07E7Eh
        push    es
        mov     ax, cs
        mov     es, ax
        mov     di, arraybuf
        mov     ah, 58h
        mov     al, 0
        int     67h
        pop     es
        mov     ax, [cs:arraybuf]       ; entry0.segment
        mov     [cs:v_arr0], ax
        MARK    0DCh                     ; entry0 seg lo (expect 00 on 4.0)
        mov     al, [cs:v_arr0]
        EMIT
        MARK    0DDh                     ; entry0 seg hi (expect D0 on 4.0)
        mov     al, [cs:v_arr0+1]
        EMIT

        mov     ah, 41h                 ; Get Page Frame Segment -> BX
        int     67h
        mov     [cs:v_frame], bx
        MARK    0E4h
        mov     al, [cs:v_frame]
        EMIT
        MARK    0E5h
        mov     al, [cs:v_frame+1]
        EMIT

        mov     ah, 42h                 ; Get Page Count -> BX=free, DX=total
        int     67h
        mov     [cs:v_total], dx
        MARK    0E6h
        mov     al, [cs:v_total]
        EMIT
        MARK    0E7h
        mov     al, [cs:v_total+1]
        EMIT

        mov     ah, 43h                 ; Allocate 2 pages -> DX=handle
        mov     bx, 2
        int     67h
        mov     [cs:v_handle], dx
        MARK    0E8h
        mov     al, ah
        EMIT
        cmp     ah, 0
        jne     .done                   ; alloc failed -> skip map/bank tests

        ; --- map logical 0 -> window 0, write AA ---
        mov     ah, 44h
        mov     al, 0                   ; physical window 0
        mov     bx, 0                   ; logical page 0
        mov     dx, [cs:v_handle]
        int     67h
        MARK    0E9h
        mov     al, ah
        EMIT
        push    ds
        mov     ax, [cs:v_frame]        ; use the fn-41h frame (board-agnostic: D000
        mov     ds, ax                  ; on EMS-5150T, E000 on EV-165A, ...)
        mov     byte [0], 0AAh          ; pattern -> logical page 0
        pop     ds

        ; --- map logical 1 -> window 0, write 55 ---
        mov     ah, 44h
        mov     al, 0
        mov     bx, 1                   ; logical page 1
        mov     dx, [cs:v_handle]
        int     67h
        MARK    0EAh
        mov     al, ah
        EMIT
        push    ds
        mov     ax, [cs:v_frame]        ; use the fn-41h frame (board-agnostic: D000
        mov     ds, ax                  ; on EMS-5150T, E000 on EV-165A, ...)
        mov     byte [0], 055h          ; pattern -> logical page 1
        pop     ds

        ; --- remap logical 0, read back (expect AA) ---
        mov     ah, 44h
        mov     al, 0
        mov     bx, 0
        mov     dx, [cs:v_handle]
        int     67h
        push    ds
        mov     ax, [cs:v_frame]        ; use the fn-41h frame (board-agnostic: D000
        mov     ds, ax                  ; on EMS-5150T, E000 on EV-165A, ...)
        mov     al, [0]
        pop     ds
        mov     [cs:v_rb0], al
        MARK    0EBh
        mov     al, [cs:v_rb0]
        EMIT

        ; --- remap logical 1, read back (expect 55) ---
        mov     ah, 44h
        mov     al, 0
        mov     bx, 1
        mov     dx, [cs:v_handle]
        int     67h
        push    ds
        mov     ax, [cs:v_frame]        ; use the fn-41h frame (board-agnostic: D000
        mov     ds, ax                  ; on EMS-5150T, E000 on EV-165A, ...)
        mov     al, [0]
        pop     ds
        mov     [cs:v_rb1], al
        MARK    0ECh
        mov     al, [cs:v_rb1]
        EMIT

        ; --- deallocate ---
        mov     ah, 45h
        mov     dx, [cs:v_handle]
        int     67h
        MARK    0EDh
        mov     al, ah
        EMIT

.done:
        ; --- runtime resident-footprint capture (BOTH scenarios reach here) ---
        ; INT 21h 48h with BX=FFFF fails and returns BX = largest free block in
        ; paragraphs (~free conventional). Card-present vs -absent delta = the
        ; resident cost of the EMS blob. Framed D0 <lo> D1 <hi> (distinct markers).
        mov     ah, 48h
        mov     bx, 0FFFFh
        int     21h
        mov     [cs:v_free], bx
        mov     al, 0D0h
        EMIT
        mov     al, [cs:v_free]
        EMIT
        mov     al, 0D1h
        EMIT
        mov     al, [cs:v_free+1]
        EMIT
        MARK    0EFh
        mov     ax, 4C00h
        int     21h

emm_name db 'EMMXXXX0'
v_det    db 0
v_xms    db 0
v_ver    db 0
v_fn40   db 0
v_arr0   dw 0
arraybuf resb 32                        ; 58h/00 mappable-array dest (ems_conv_write)
v_frame  dw 0
v_total  dw 0
v_handle dw 0
v_rb0    db 0
v_rb1    db 0
v_free   dw 0
