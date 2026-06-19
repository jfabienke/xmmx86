; ============================================================================
; mmtsr.asm - Cold/hot resident-split skeleton for the rampage memory manager
;
; Demonstrates the architecture's resident footprint. Layout puts the RESIDENT
; (hot) section first - the runtime service API (INT 2Fh hook), the saved
; vector, and the JIT primitive buffer the cold path compiles into - followed
; by the COLD (init) section (detect / scan / JIT-compile / enable shadow or
; map pages / inject MCBs / hook the vector). The TSR keep (INT 21h/AH=31h)
; retains only through resident_end; DOS reclaims the entire cold section.
;
; The first two words after the entry jmp are the computed sizes, so the true
; resident size is readable straight from the .com image (no need to run it).
;
; Build: nasm -f bin mmtsr.asm -o mmtsr.com
; ============================================================================

bits 16
org 0x100

MM_MUX_ID   equ 0xC7            ; INT 2Fh multiplex id (install check / remap)

start:
    jmp     cold_init

; --- size readout (file offset 3 = keep paras, offset 5 = hot bytes) --------
keep_paras_val:     dw (0x100 + (resident_end - $$) + 15) >> 4  ; keep paras (incl PSP)
resident_code_val:  dw resident_end - $$                       ; hot bytes (excl PSP)

; ==================== RESIDENT (HOT) SECTION - kept =========================
old_int2f:  dd 0               ; saved INT 2Fh vector (for chaining)
mm_base:    dw 0x0218          ; resolved board/chipset base (set by cold path)

; JIT-compiled hot primitive(s): the cold path emits the map/commit sequence
; here (e.g. the verified 27-byte AST block). Near-called from the hook below.
map_code:   times 64 db 0

int2f_hook:
    cmp     ah, MM_MUX_ID
    jne     .chain
    or      al, al
    jnz     .remap
    mov     al, 0xFF           ; AL=0: installation check -> "installed"
    iret
.remap:                        ; AL=1: BL=window, CL=page -> run hot primitive
    call    map_code
    iret
.chain:
    jmp     far [cs:old_int2f]
resident_end:

; ==================== COLD (INIT) SECTION - discarded =======================
cold_init:
    ; Real manager would here: detect chipset/board, scan the UMA, JIT-compile
    ; the map/commit primitive into map_code, enable chipset shadow or map board
    ; pages, inject MCBs into the DOS chain, and set mm_base. Stubbed to the
    ; vector hook + TSR so the resident size is what gets measured.
    mov     dx, msg
    mov     ah, 0x09
    int     0x21

    mov     ax, 0x352F         ; get current INT 2Fh
    int     0x21
    mov     [old_int2f], bx
    mov     [old_int2f + 2], es
    mov     dx, int2f_hook     ; install our hook (DS=CS in .com)
    mov     ax, 0x252F
    int     0x21

    mov     ax, 0x3100         ; TSR, keep only the resident section
    mov     dx, (0x100 + (resident_end - $$) + 15) >> 4
    int     0x21

msg:        db 'rampage-mm resident',13,10,'$'
