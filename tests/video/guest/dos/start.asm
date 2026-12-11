; start.asm: the entry of a DOS guest program under DOS/32A, ahead of the runtime's dos_start (dos.c).
;
; DOS/32A loads the LE flat: CS, DS and SS cover the 4 GiB from 0, ES holds the PSP's selector, the stack is the
; one .stack declares and the image's uninitialised data is zeroed. The entry aligns the stack, hands the PSP's
; selector to dos_start and points ES at the flat data, as C expects. dos_start never returns.
;
; Assembled by JWasm as OMF; linked by JWlink as an LE behind DOS/32A's stub (build.sh).

.386
.model flat

extrn _dos_start:near

.stack 262144

.code
start:
                and     esp, -16
                mov     ax, es
                movzx   eax, ax
                push    ds
                pop     es
                push    eax
                call    _dos_start

end start
