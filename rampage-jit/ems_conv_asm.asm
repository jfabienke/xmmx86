;============================================================================
; ems_conv_asm.asm - target conv/frame byte-copy primitives for the EMS blob
;
; A hand-coded `rep movsw` (+ odd-tail `movsb`) replacement for the far byte
; loop that previously lived in ems_conv.c (#78). Word moves with no per-byte
; loop overhead, and pulls no C-runtime memcpy. Measured 5.57x faster at the
; n=32 bounce-chunk size on a 4.77 MHz 8088 (86Box, PIT-timed: 4491 -> 806 CPU
; cycles per 32-byte copy) -- the byte loop's ~140 cyc/byte is the per-iteration
; pointer recompute + far EA on a prefetch-starved 8088, which the primed string
; op erases. The host build keeps the C simulation in ems_conv.c (#else branch);
; the byte-for-byte equivalence to the original loop (all lengths/alignments, no
; overrun) is locked by test_ems_conv.c.
;
; Watcom register calling convention (verified by disassembly): the four word
; args arrive AX, DX, BX, CX; the callee may destroy AX/BX/CX/DX/ES and MUST
; preserve SI/DI/DS/BP/SS/SP. Small model => the C-side buffer is near (its
; segment is DGROUP = the entry DS); the seg:off side is far.
;
;   void ems_conv_read (unsigned seg, unsigned off, void near *dst, unsigned n)
;       AX=seg DX=off BX=dst CX=n  -- copy far seg:off -> near dst
;   void ems_conv_write(unsigned seg, unsigned off, const void near *src, unsigned n)
;       AX=seg DX=off BX=src CX=n  -- copy near src    -> far seg:off
;
; `shr cx,1` sets CF = the odd bit; string ops leave CF untouched, so the
; post-`rep` `jnc` still sees it. CX=0 is safe (rep with CX=0 copies nothing).
;============================================================================
        bits 16
        cpu  8086                       ; tier-0 only: 8086-safe codegen
        segment _TEXT public class=CODE use16

        global ems_conv_read_
        global ems_conv_write_

;----------------------------------------------------------------------------
; ems_conv_read: far seg:off (DS:SI) -> near dst (ES:DI = DGROUP:dst)
;----------------------------------------------------------------------------
ems_conv_read_:
        push    ds
        push    si
        push    di
        mov     si, dx                  ; SI = source offset
        mov     di, bx                  ; DI = dest offset (near, DGROUP)
        mov     bx, ds                  ; BX = DGROUP
        mov     es, bx                  ; ES = DGROUP (near dest segment)
        mov     ds, ax                  ; DS = source far segment
        cld
        shr     cx, 1                   ; CX = words; CF = odd bit
        rep     movsw
        jnc     .rd_even
        movsb                           ; trailing odd byte
.rd_even:
        pop     di
        pop     si
        pop     ds
        ret

;----------------------------------------------------------------------------
; ems_conv_write: near src (DS:SI = DGROUP:src) -> far seg:off (ES:DI)
; DS stays = DGROUP (the source), so only ES is reloaded.
;----------------------------------------------------------------------------
ems_conv_write_:
        push    si
        push    di
        mov     di, dx                  ; DI = dest offset
        mov     si, bx                  ; SI = source offset (near, DS=DGROUP)
        mov     es, ax                  ; ES = dest far segment
        cld
        shr     cx, 1                   ; CX = words; CF = odd bit
        rep     movsw
        jnc     .wr_even
        movsb
.wr_even:
        pop     di
        pop     si
        ret
