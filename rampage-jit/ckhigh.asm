;============================================================================
; ckhigh.asm - "am I running relocated inside the HMA?" probe
;
;   int running_high(void)  -> 1 if CS >= 0xF800 (HMA-resident, FFFF:xxxx), else 0
;
; When the engine is relocated into the HMA (CS=0xFFFF), A20 must stay enabled
; because dropping A20 would unmap our own code. When relocated into a UMB
; (e.g. D000:0000, below 1 MB), A20 is NOT required for code fetch and XMS
; Local/Global Disable MUST be honored so MS-DOS DOS=HIGH A20 probes succeed.
;============================================================================
        bits 16
        cpu 8086
        segment _TEXT public class=CODE use16
        group DGROUP _TEXT
        global running_high_

running_high_:
        mov     ax, cs
        cmp     ax, 0FF00h
        jb      .low
        mov     ax, 1
        ret
.low:
        xor     ax, ax
        ret
