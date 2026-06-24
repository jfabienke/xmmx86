;============================================================================
; xmmx86.asm - XMMx86 low stub: UMB-at-INIT load-high (#67.1, primary path)
;
; The bulk of the driver -- xms_entry + the C engine + state + stack -- is built
; into a base-0 raw-bin blob (xmmeng.asm + the C objs) and incbin'd here. The
; stub places the engine one of two ways at DEVICE= INIT:
;
;   LOAD-HIGH (build -dLOADHIGH): actively verify free UMA RAM
;     (write/read/restore, D000h-EFFFh), copy the engine DIRECTLY into a claimed
;     UMB (no INT 21h 48h -- the manager owns the RAM; UMA is not the frozen
;     device block), point eng_entry at it, hook INT 2Fh, and report a resident-
;     end right after this tiny stub. DOS keeps only the stub; the engine lives
;     in UMA. Frees conventional memory; coexists with DOS=HIGH (DOS takes the
;     HMA, we take a UMB).
;
;   LOW (default): relocate the engine in place (patch the reloc table by the
;     blob's own offset) and keep it resident low -- no conventional saving, but
;     boots everywhere. This is the default until the UMA verify/claim is
;     validated on a UMA-capable machine (the dev ami286 has no usable UMA, and
;     a destructive UMA probe at boot must not ship as the default).
;
; Build: nasm -dENG_END=<engine _end> [-dLOADHIGH] xmmx86.asm
;        (incbin xmmeng.bin + reloc.bin);
;        wlink ORDER CLNAME CODE CLNAME ITEXT format raw bin.
;============================================================================
        bits 16
        cpu 286

%ifndef ENG_END
%define ENG_END 0x31F4                  ; engine extent (code+data+BSS); from xmmeng.map
%endif
%define ENG_PARA ((ENG_END + 15) / 16)

%ifndef UMA_LO
%define UMA_LO 0D000h                     ; scan floor (skip A000-CFFF: video / VGA option ROM)
%endif
%ifndef UMA_HI
; Scan ceiling D000-DFFF. NOT E000-FFFF: E000-EFFF is commonly the system-BIOS
; shadow -- writable RAM but IN USE. Demonstrated on QEMU/SeaBIOS (#67): the old
; D000-EFFF range made uma_find claim a 0xE800 run that was the live BIOS; copying
; the engine over it hung the machine after INIT returned. Raw writability != free,
; so restrict to the conservative D000-DFFF window. A /CLAIM= override (TODO) can
; widen it on hardware where E000-EFFF is genuinely free UMA.
%define UMA_HI 0E000h
%endif

        segment _TEXT  public align=1 class=CODE  use16
        segment _ITEXT public align=1 class=ITEXT use16
        group DGROUP _TEXT _ITEXT

        segment _TEXT

;----------------------------------------------------------------------------
; Device header + resident data (the only conventional residue after INIT)
;----------------------------------------------------------------------------
header:
        dd      -1
        dw      08000h
        dw      strategy
        dw      interrupt
        db      'XMSXXXX0'

rh_off    dw    0
rh_seg    dw    0
old_2f    dd    0
eng_entry dd    0                        ; far ptr to the engine (UMB:0, or low fallback)

strategy:
        mov     [cs:rh_off], bx
        mov     [cs:rh_seg], es
        retf

interrupt:
        ; PUSHA/POPA are 186+; this device handler must stay 8086-safe (a real
        ; 8088 has no #UD trap, so a 286-only opcode would execute as garbage and
        ; crash). Save/restore the GP regs explicitly. #69
        push    ax
        push    cx
        push    dx
        push    bx
        push    bp
        push    si
        push    di
        push    ds
        push    es
        mov     ax, cs
        mov     ds, ax
        les     bx, [rh_off]
        cmp     byte [es:bx+2], 0
        jne     .done
        call    do_init
.done:
        les     bx, [rh_off]
        mov     word [es:bx+3], 0100h
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     bp
        pop     bx
        pop     dx
        pop     cx
        pop     ax
        retf

;----------------------------------------------------------------------------
; INT 2Fh handler (resident). 4300h -> AL=80h; 4310h -> ES:BX = entry tramp.
;----------------------------------------------------------------------------
int2f_handler:
        cmp     ax, 4300h
        je      .installed
        cmp     ax, 4310h
        je      .getentry
        jmp     far [cs:old_2f]
.installed:
        mov     al, 80h
        iret
.getentry:
        push    cs
        pop     es
        mov     bx, xms_entry_tramp
        iret

;----------------------------------------------------------------------------
; xms_entry trampoline (resident). Far-jmp to wherever the engine lives.
;----------------------------------------------------------------------------
xms_entry_tramp:
        jmp     far [cs:eng_entry]

;============================================================================
; Init-only (_ITEXT): verify+claim UMA, copy the engine in, hook INT 2Fh, report
; a stub-only resident-end. Reclaimed by DOS (incl. the engine blob + reloc table)
; on the UMB path.
;============================================================================
        segment _ITEXT
init_base:

do_init:
%ifdef LOADHIGH
        call    parse_opts              ; /CLAIM= /EXCLUDE= /ADAPTER* /VERIFY (#72)
        ; --- verify + claim a free UMA window >= ENG_PARA paragraphs ---
        call    uma_find                ; -> AX = UMB segment (0 if none)
%ifdef LHTRACE
        ; #67 trace: emit to port 80h (86Box postcard) AND port E9h (QEMU debugcon).
        ; 0x67 + uma_find result hi, then a per-16K writability map of C000-F000
        ; (<seg_hi>,<01=RW/00=not>), then staged markers 68..6B in the HIGH path.
        push    ax
        push    bx
        push    cx
        push    es
        mov     al, 067h
        out     080h, al
        out     0E9h, al
        mov     al, ah                  ; uma_find result hi
        out     080h, al
        out     0E9h, al
        mov     bx, 0C000h              ; map the whole adapter area C000-EFFF
.tloop:
        cmp     bx, 0F000h
        jae     .tdone
        mov     es, bx
        cli
        mov     ah, [es:0]
        mov     al, ah
        not     al
        mov     [es:0], al              ; write complement
        mov     ch, [cs:0]              ; guard read
        mov     cl, [es:0]              ; readback
        mov     [es:0], ah              ; restore
        sti
        mov     al, bh                  ; 16K block id
        out     080h, al
        out     0E9h, al
        mov     al, ah
        not     al
        cmp     cl, al                  ; writable?
        mov     al, 0
        jne     .twr
        mov     al, 1
.twr:
        out     080h, al
        out     0E9h, al
        add     bx, 0400h
        jmp     .tloop
.tdone:
        pop     es
        pop     cx
        pop     bx
        pop     ax
%endif
        test    ax, ax
        jz      .low

        ; --- copy the base-0 engine blob -> UMB:0 (no relocation: offset 0) ---
        push    ds
        mov     bx, cs
        mov     ds, bx
        mov     si, blob
        mov     es, ax                  ; UMB segment
        xor     di, di
        mov     cx, blob_size
        cld
        rep     movsb
        pop     ds
%ifdef LHTRACE
        mov     al, 068h                ; stage: blob copied to UMB
        out     080h, al
        out     0E9h, al
%endif

        ; --- eng_entry -> UMB:0 ---
        mov     ax, [cs:umb_seg]
        mov     word [cs:eng_entry], 0
        mov     [cs:eng_entry+2], ax
%ifdef LHTRACE
        mov     al, 069h                ; stage: eng_entry repointed
        out     080h, al
        out     0E9h, al
%endif

        ; --- hand the engine its UMB region = the claimed run minus the engine slice
        ;     (es = UMB segment; boot header at engine offset 4/6) (#74) ---
        mov     ax, [cs:umb_run_para]
        sub     ax, ENG_PARA            ; paragraphs left after the engine
        jbe     .noumbrem               ; none -> leave boot_umb = 0 (from the copy)
        mov     [es:6], ax              ; boot_umb_para
        mov     ax, [cs:umb_seg]
        add     ax, ENG_PARA
        mov     [es:4], ax              ; boot_umb_seg = remainder start
.noumbrem:
%ifdef LHTRACE
        mov     al, 075h                ; #74: UMB-remainder seed -> seg hi, para hi
        out     0E9h, al
        mov     al, [es:5]
        out     0E9h, al
        mov     al, [es:7]
        out     0E9h, al
%endif

        call    hook_2f
%ifdef LHTRACE
        mov     al, 06Ah                ; stage: INT 2Fh hooked
        out     080h, al
        out     0E9h, al
%endif

        ; --- resident-end = init_base: DOS reclaims _ITEXT (engine now in UMA) ---
        les     bx, [rh_off]
        mov     word [es:bx+14], init_base
        mov     word [es:bx+16], cs
%ifdef LHTRACE
        mov     al, 06Bh                ; stage: resident-end set, returning
        out     080h, al
        out     0E9h, al
%endif
        ret
%endif

;----------------------------------------------------------------------------
; Low path (default): relocate the engine in place (patch reloc += blob offset),
; run it low, keep it resident (no conventional saving -- honest degrade). Also
; the no-UMA fallback when -dLOADHIGH finds no claimable UMA window.
;----------------------------------------------------------------------------
.low:
        mov     bx, cs
        mov     es, bx
        mov     si, reloc
        mov     cx, reloc_count
        mov     dx, blob                ; the engine's offset in this segment
.pf:
        mov     di, [cs:si]
        add     di, dx
        add     [es:di], dx             ; 0-based ref -> (blob)-based
        add     si, 2
        loop    .pf
        mov     word [cs:eng_entry], blob
        mov     [cs:eng_entry+2], cs
%ifdef UMBSEED_TEST
        ; TEST (#74): seed a fake UMB region into the (low) engine's boot header so
        ; the stub->engine handoff + xms_umb_init + Request-UMB dispatch can be
        ; verified on QEMU without free UMA. Use CGA RAM B800 (real + writable) so a
        ; client actually receives a usable UMB. Engine is at cs:blob -> hdr blob+4/6.
        mov     word [cs:blob+4], 0B800h
        mov     word [cs:blob+6], 0020h
%endif
        call    hook_2f
        ; keep the engine + its BSS resident (extent = blob + ENG_END)
        les     bx, [rh_off]
        mov     word [es:bx+14], blob + ENG_END
        mov     word [es:bx+16], cs
        ret

;----------------------------------------------------------------------------
; hook_2f: chain + install our INT 2Fh handler
;----------------------------------------------------------------------------
hook_2f:
        mov     ax, 352Fh
        int     21h
        mov     [cs:old_2f], bx
        mov     [cs:old_2f+2], es
        push    ds
        mov     ax, cs
        mov     ds, ax
        mov     dx, int2f_handler
        mov     ax, 252Fh
        int     21h
        pop     ds
        ret

%ifdef LOADHIGH
;----------------------------------------------------------------------------
; uma_find: scan UMA_LO..UMA_HI for ENG_PARA contiguous RAM paragraphs, verified
; by a write/read/restore probe (one byte per paragraph). Returns AX = run-start
; segment (0 if none) and stores it in umb_seg. ROM/unwritable paragraphs break
; the run. Each paragraph probe is bracketed CLI/STI so no interrupt observes the
; temporarily-overwritten byte; interrupts are NOT held off for the whole scan.
;
; NOTE (#67): this verify-and-claim is UNVALIDATED -- it needs a UMA-capable rig
; (the dev ami286 has no usable UMA). Conservative bounds (D000h-EFFFh) skip
; A000-CFFF (video / VGA option ROM) and F000+ (system ROM). Runtime overrides
; (/CLAIM= /EXCLUDE= /VERIFY) and a 55 AA ROM-signature pre-check are TODO.
;----------------------------------------------------------------------------
uma_find:
        push    bx
        push    cx
        push    dx
        push    es
        mov     word [cs:umb_seg], 0
        mov     bx, [cs:uma_lo]         ; paragraph under test (default; /CLAIM=)
        mov     dx, bx                  ; current run start
        xor     cx, cx                  ; contiguous good paragraphs
.scan:
        cmp     bx, [cs:uma_hi]
        jae     .none
        ; --- /EXCLUDE= / /ADAPTERRAM= / /ADAPTERROM= window: skip [excl_lo,excl_hi)
        ;     so we never claim a card window the user declared off-limits (#72). ---
        cmp     word [cs:excl_hi], 0
        je      .noexcl
        cmp     bx, [cs:excl_lo]
        jb      .noexcl
        cmp     bx, [cs:excl_hi]
        jae     .noexcl
        cmp     word [cs:umb_seg], 0    ; locked run ends at the excluded window (#74)
        jne     .lockrun
        mov     bx, [cs:excl_hi]        ; inside the excluded window -> skip past it
        mov     dx, bx
        xor     cx, cx
        jmp     .scan
.noexcl:
        ; --- option-ROM (55 AA) pre-check (#71): option ROMs sit on 2 KB
        ;     boundaries. A writable ROM *shadow* (BIOS-copied RAM) would pass the
        ;     RAM probe below yet be in use, so detect the header (a non-destructive
        ;     read) and skip the whole ROM -- we must never claim it. ---
        test    bx, 007Fh               ; 2 KB-aligned? (2 KB = 0x80 paragraphs)
        jnz     .probe
        mov     es, bx
        cmp     word [es:0], 0AA55h     ; 55h AAh option-ROM signature
        jne     .probe
%ifdef LHTRACE
        mov     al, 055h                ; trace: option ROM found + skipped ...
        out     080h, al
        out     0E9h, al
        mov     al, bh                  ; ... at this segment (hi byte)
        out     080h, al
        out     0E9h, al
%endif
        mov     al, [es:2]              ; ROM size in 512-byte blocks
        xor     ah, ah
        mov     cl, 5
        shl     ax, cl                  ; x 32 paragraphs (512/16) = ROM length
        jnz     .skiprom
        mov     ax, 0020h               ; bogus 0 size -> skip one 512B block
.skiprom:
        cmp     word [cs:umb_seg], 0    ; locked run ends at the ROM (#74)
        jne     .lockrun
        add     bx, ax                  ; advance past the ROM
        mov     dx, bx                  ; restart the run after it
        xor     cx, cx
        jmp     .scan
.probe:
        mov     es, bx
        cli                             ; no handler may observe the probed byte
        mov     al, [es:0]              ; save original
        mov     ah, al
        mov     byte [es:0], 055h
        cmp     byte [es:0], 055h
        jne     .bad
        mov     byte [es:0], 0AAh
        cmp     byte [es:0], 0AAh
        jne     .bad
        cmp     byte [cs:verify_flag], 0   ; /VERIFY: one extra write/read pass (#72)
        je      .vdone
        mov     byte [es:0], 055h
        cmp     byte [es:0], 055h
        jne     .bad
        mov     byte [es:0], 0AAh
        cmp     byte [es:0], 0AAh
        jne     .bad
.vdone:
        mov     [es:0], ah              ; restore
        sti
        ; good RAM paragraph; keep growing past ENG_PARA to size the UMB remainder (#74)
        inc     cx
        cmp     word [cs:umb_seg], 0    ; run start already locked (run reached ENG_PARA)?
        jne     .grow
        cmp     cx, ENG_PARA
        jb      .grow
        mov     [cs:umb_seg], dx        ; lock: this run is big enough for the engine
.grow:
        inc     bx
        jmp     .scan
.bad:
        mov     [es:0], ah              ; restore (best effort)
        sti
        cmp     word [cs:umb_seg], 0    ; locked run ends here -> record its extent (#74)
        jne     .lockrun
        inc     bx
        mov     dx, bx                  ; run restarts after the bad paragraph
        xor     cx, cx
        jmp     .scan
.lockrun:
        mov     [cs:umb_run_para], cx   ; full run length (engine slice + UMB remainder)
        mov     ax, [cs:umb_seg]
        jmp     .ret
.none:
        cmp     word [cs:umb_seg], 0    ; reached uma_hi with a locked run -> record it
        jne     .lockrun
        xor     ax, ax
.ret:
        pop     es
        pop     dx
        pop     cx
        pop     bx
        ret

umb_seg dw      0
umb_run_para dw 0               ; full length of the claimed run (engine + UMB remainder, #74)
uma_lo  dw      UMA_LO          ; scan floor (default; /CLAIM= overrides at runtime)
uma_hi  dw      UMA_HI          ; scan ceiling (default; /CLAIM= overrides)
excl_lo dw      0               ; one /EXCLUDE= / /ADAPTER* window; 0,0 = none
excl_hi dw      0
verify_flag db  0               ; /VERIFY: extra probe pass

;----------------------------------------------------------------------------
; parse_opts (#72): scan the DEVICE= command line (request packet +0x12 far ptr)
; for /CLAIM=lo-hi, /EXCLUDE=lo-hi, /ADAPTERRAM=lo-hi, /ADAPTERROM=lo-hi, /VERIFY.
; Segments are 4 hex digits. /ADAPTER* are aliases of /EXCLUDE for the claimer
; (a declared card window must not be claimed). 8086-safe; init-only.
;----------------------------------------------------------------------------
parse_opts:
        push    ds
        push    si
        les     bx, [cs:rh_off]         ; es:bx = request packet
        mov     si, [es:bx+012h]        ; command-line offset
        mov     ax, [es:bx+014h]        ; command-line segment
        mov     ds, ax                  ; ds:si = command line
.scan:
        lodsb
        test    al, al
        jz      .done
        cmp     al, 00Dh                ; CR ends the line
        je      .done
        cmp     al, '/'
        jne     .scan
        mov     di, kw_claim
        call    kw_try
        jc      .o_claim
        mov     di, kw_exclude
        call    kw_try
        jc      .o_excl
        mov     di, kw_adapterram
        call    kw_try
        jc      .o_excl
        mov     di, kw_adapterrom
        call    kw_try
        jc      .o_excl
        mov     di, kw_verify
        call    kw_try
        jc      .o_verify
        jmp     .scan
.o_claim:
        call    parse_range             ; cx=lo dx=hi, CF=ok
        jnc     .scan
        mov     [cs:uma_lo], cx
        mov     [cs:uma_hi], dx
        jmp     .scan
.o_excl:
        call    parse_range
        jnc     .scan
        mov     [cs:excl_lo], cx
        mov     [cs:excl_hi], dx
        jmp     .scan
.o_verify:
        mov     byte [cs:verify_flag], 1
        jmp     .scan
.done:
%ifdef LHTRACE
        mov     al, 050h                ; '/' marker: parsed options follow (QEMU E9h)
        out     0E9h, al
        mov     al, [cs:uma_lo+1]       ; window lo hi-byte
        out     0E9h, al
        mov     al, [cs:uma_hi+1]       ; window hi hi-byte
        out     0E9h, al
        mov     al, [cs:excl_lo+1]      ; exclude lo hi-byte
        out     0E9h, al
        mov     al, [cs:excl_hi+1]      ; exclude hi hi-byte
        out     0E9h, al
        mov     al, [cs:verify_flag]    ; /VERIFY flag
        out     0E9h, al
%endif
        pop     si
        pop     ds
        ret

; kw_try: ds:si = text, cs:di = uppercase NUL-terminated keyword. On match, si is
; advanced past the keyword and CF=1; on mismatch si is unchanged and CF=0.
kw_try:
        push    si
.kc:
        mov     al, [cs:di]
        test    al, al
        jz      .kyes                   ; keyword fully matched
        mov     ah, [si]
        cmp     ah, 'a'
        jb      .kup
        cmp     ah, 'z'
        ja      .kup
        sub     ah, 020h                ; uppercase the input char
.kup:
        cmp     al, ah
        jne     .kno
        inc     si
        inc     di
        jmp     .kc
.kyes:
        add     sp, 2                   ; drop saved si (keep it advanced)
        stc
        ret
.kno:
        pop     si                      ; restore si
        clc
        ret

; parse_range: ds:si -> "=HHHH-HHHH". Out cx=lo seg, dx=hi seg, CF=1 if ok.
parse_range:
        lodsb
        cmp     al, '='
        jne     .rno
        call    parse_hex4              ; bx = lo, CF=ok
        jnc     .rno
        mov     cx, bx
        lodsb
        cmp     al, '-'
        jne     .rno
        call    parse_hex4              ; bx = hi
        jnc     .rno
        mov     dx, bx
        stc
        ret
.rno:
        clc
        ret

; parse_hex4: ds:si -> exactly 4 hex digits -> bx, CF=1 if ok, si advanced.
; Preserves cx/dx.
parse_hex4:
        push    cx
        mov     cx, 4
        xor     bx, bx
.h4:
        mov     al, [si]
        call    hexval                  ; al = 0..15, CF=1 if hex
        jnc     .h4bad
        shl     bx, 1
        shl     bx, 1
        shl     bx, 1
        shl     bx, 1
        or      bl, al
        inc     si
        loop    .h4
        pop     cx
        stc
        ret
.h4bad:
        pop     cx
        clc
        ret

; hexval: al = char -> al = 0..15 + CF=1 if hex digit, else CF=0.
hexval:
        cmp     al, '0'
        jb      .hno
        cmp     al, '9'
        jbe     .h09
        cmp     al, 'a'
        jb      .hAF
        cmp     al, 'f'
        ja      .hno
        sub     al, 020h                ; lower -> upper
.hAF:
        cmp     al, 'A'
        jb      .hno
        cmp     al, 'F'
        ja      .hno
        sub     al, 'A'-10
        stc
        ret
.h09:
        sub     al, '0'
        stc
        ret
.hno:
        clc
        ret

kw_claim      db "CLAIM",0
kw_exclude    db "EXCLUDE",0
kw_adapterram db "ADAPTERRAM",0
kw_adapterrom db "ADAPTERROM",0
kw_verify     db "VERIFY",0
%endif

;--- the base-0 engine + reloc table (init-only; used during do_init) ---
        align   2
reloc:  incbin  "reloc.bin"
reloc_end:
reloc_count equ (reloc_end - reloc) / 2

        align   2
blob:   incbin  "xmmeng.bin"
blob_end:
blob_size equ blob_end - blob
