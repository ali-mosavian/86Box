; LAGTEST.COM, the guest side of Beigebox's lag meter (doc/lag-meter.md).
; Fills the screen black or white and turns it over at each key or mouse
; button press, so the meter sees when the guest answered the press. Esc
; quits. Runs under DOS and in a Windows 9x DOS box; the mouse needs a
; mouse driver, which Windows gives a DOS box.
;
; Build: nasm -f bin -o LAGTEST.COM lagtest.asm
;
; Authors: Ali Mosavian
;
;          Copyright 2026 Ali Mosavian.

        cpu     8086
        org     100h

start:  mov     ax, 0013h               ; 320x200, 256 colours
        int     10h
        call    paint
        xor     ax, ax                  ; is there a mouse driver?
        int     33h
        cmp     ax, 0FFFFh
        jne     keys
        mov     byte [mouse], 1
        mov     ax, 000Ch               ; call pressed on a left, right or
        mov     cx, 002Ah               ; middle button press
        push    cs
        pop     es
        mov     dx, pressed
        int     33h

keys:   xor     ah, ah                  ; wait for a key
        int     16h
        cmp     al, 1Bh                 ; Esc
        je      quit
        cli                             ; a mouse press waits until done
        call    turn
        sti
        jmp     keys

quit:   cmp     byte [mouse], 0
        je      text
        xor     ax, ax                  ; the reset drops the call
        int     33h
text:   mov     ax, 0003h
        int     10h
        ret

; The mouse driver calls this far, on a press
pressed:
        push    ax
        push    cx
        push    di
        push    ds
        push    es
        push    cs
        pop     ds
        call    turn
        pop     es
        pop     ds
        pop     di
        pop     cx
        pop     ax
        retf

; Turns the screen over: black to white, white to black
turn:   xor     byte [colour], 0Fh
paint:  push    ax
        push    cx
        push    di
        push    es
        mov     ax, 0A000h
        mov     es, ax
        xor     di, di
        mov     al, [colour]
        mov     ah, al
        mov     cx, 32000
        cld
        rep     stosw
        pop     es
        pop     di
        pop     cx
        pop     ax
        ret

colour: db      0
mouse:  db      0
