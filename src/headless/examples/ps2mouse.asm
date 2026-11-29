; Reads the PS/2 mouse straight from the keyboard controller, interrupts off,
; and prints every packet to port 0xE9 as "P b0 b1 b2 b3" (hex). Puts the
; mouse in IntelliMouse Explorer mode with both wheels (four-byte packets,
; five buttons) at 20 reports a second, then prints "ID nn" and "READY".
; Used by selftest.py for the mouse command.
;   nasm -f bin ps2mouse.asm -o PS2MOUSE.COM
        org     0x100
        cpu     386
        cli
.flush: in      al, 0x64                ; drop what the controller holds
        test    al, 1
        jz      .cb
        in      al, 0x60
        jmp     .flush
.cb:    mov     al, 0x20                ; command byte: no IRQ 1 or 12,
        call    kbc_cmd                 ; mouse clock on
        call    kbc_read
        and     al, 0xdc
        mov     bl, al
        mov     al, 0x60
        call    kbc_cmd
        mov     al, bl
        call    kbc_data
        mov     al, 0xa8                ; enable the mouse port
        call    kbc_cmd
        mov     al, 0xff                ; reset: ACK, then BAT passed and ID 0
        call    aux_send
        call    aux_read
        call    aux_read
        mov     si, modes
.mode:  lodsb
        test    al, al
        jz      .id
        call    aux_send
        jmp     .mode
.id:    mov     al, 0xf2
        call    aux_send
        call    aux_read
        mov     bl, al
        mov     si, s_id
        call    puts
        mov     al, bl
        call    hex2
        mov     al, 10
        out     0xe9, al
        mov     al, 0xf4                ; start reporting
        call    aux_send
        mov     si, s_ready
        call    puts
.pkt:   call    aux_read
        test    al, 8                   ; a packet's first byte has bit 3 set
        jz      .pkt
        mov     bl, al
        mov     al, 'P'
        out     0xe9, al
        mov     al, bl
        mov     cx, 4
.byte:  push    ax
        mov     al, ' '
        out     0xe9, al
        pop     ax
        call    hex2
        dec     cx
        jz      .end
        call    aux_read
        jmp     .byte
.end:   mov     al, 10
        out     0xe9, al
        jmp     .pkt

kbc_wait:
        in      al, 0x64
        test    al, 2
        jnz     kbc_wait
        ret

kbc_cmd:
        push    ax
        call    kbc_wait
        pop     ax
        out     0x64, al
        ret

kbc_data:
        push    ax
        call    kbc_wait
        pop     ax
        out     0x60, al
        ret

kbc_read:
        in      al, 0x64
        test    al, 1
        jz      kbc_read
        in      al, 0x60
        ret

; A byte from the mouse; keyboard bytes are dropped.
aux_read:
        in      al, 0x64
        test    al, 1
        jz      aux_read
        test    al, 0x20
        jnz     .aux
        in      al, 0x60
        jmp     aux_read
.aux:   in      al, 0x60
        ret

; Sends al to the mouse and reads its ACK.
aux_send:
        push    ax
        mov     al, 0xd4
        call    kbc_cmd
        pop     ax
        call    kbc_data
        jmp     aux_read

puts:   lodsb
        test    al, al
        jz      .r
        out     0xe9, al
        jmp     puts
.r:     ret

hex2:   push    ax
        shr     al, 4
        call    .dig
        pop     ax
        and     al, 15
.dig:   add     al, '0'
        cmp     al, '9'
        jbe     .p
        add     al, 7
.p:     out     0xe9, al
        ret

modes:  db      0xf3, 200, 0xf3, 100, 0xf3, 80 ; IntelliMouse: a wheel
        db      0xf3, 200, 0xf3, 200, 0xf3, 80 ; Explorer: five buttons
        db      0xf3, 200, 0xf3, 80, 0xf3, 40  ; and a second wheel
        db      0xf3, 20                       ; 20 reports a second
        db      0
s_id:   db      'ID ', 0
s_ready: db     'READY', 10, 0
