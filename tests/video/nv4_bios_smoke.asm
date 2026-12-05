; Boot-sector probes for NVIDIA RIVA TNT, GeForce and GeForce2.
bits 16
org 0x7c00

%ifdef TEST_NV15
%define TEST_NV10 1
%endif

%ifdef TEST_NV10
%ifdef TEST_NV15
%define PCI_DEVICE 0x0150
%define PCI_REVISION 0xa3
%define PCI_SUBSYSTEM 0x40161043
%define ROM_PCI_ID 0x015010de
%define VBE_MEMORY 512
%else
%define PCI_DEVICE 0x0100
%define PCI_REVISION 0x10
%define PCI_SUBSYSTEM 0x02011043
%define ROM_PCI_ID 0x010010de
%define VBE_MEMORY 64 ; The ASUS VBE handler calls the fixed size helper at 0bb2h.
%endif
%define PFB_REGISTER 0x10020c
%define PFB_MASK 0xfff00000
%define PFB_MEMORY 0x2000000
%define VRAM_SIZE 0x2000000
%define SURFACE_BANK 0x1000000
%elifdef TEST_NV5
%define PCI_DEVICE 0x0029
%define PCI_REVISION 0x11
%define PCI_SUBSYSTEM 0x02001043
%define ROM_PCI_ID 0x002810de
%define PFB_REGISTER 0x100000
%define PFB_MASK 7
%define PFB_MEMORY 4
%define VBE_MEMORY 512
%define VRAM_SIZE 0x2000000
%define SURFACE_BANK 0x1000000
%else
%define PCI_DEVICE 0x0020
%define PCI_REVISION 4
%define PCI_SUBSYSTEM 0x10151102
%define ROM_PCI_ID 0x002010de
%define PFB_REGISTER 0x100000
%define PFB_MASK 7
%define PFB_MEMORY 7
%define VBE_MEMORY 64 ; The Creative ROM reports a fixed 4 MiB here.
%define VRAM_SIZE 0x1000000
%define SURFACE_BANK 0
%endif

%ifdef TEST_NATIVE_IFC
%define IFC_CLASS TEST_NATIVE_IFC
%else
%define IFC_CLASS 0x61
%endif

%ifdef TEST_M2MF_BIND
%define TEST_GRAPH_STAGE 1
%elifdef TEST_CLIP
%define TEST_GRAPH_STAGE 1
%define TEST_CLIP_OBJECT 1
%elifdef TEST_NOTIFY
%define TEST_GRAPH_STAGE 1
%define TEST_CLIP_OBJECT 1
%elifdef TEST_PATTERN_FORMATS
%define TEST_GRAPH_STAGE 1
%elifdef TEST_PATTERN
%define TEST_GRAPH_STAGE 1
%elifdef TEST_CTX_INSTANCE
%define TEST_GRAPH_STAGE 1
%elifdef TEST_GRAPH_SOFTWARE
%define TEST_GRAPH_STAGE 1
%elifdef TEST_GRAPH_CONTEXT
%define TEST_GRAPH_STAGE 1
%elifdef TEST_CACHE_ERROR
%define TEST_GRAPH_STAGE 1
%elifdef TEST_CACHE_PULL_ENGINE
%define TEST_GRAPH_STAGE 1
%elifdef TEST_VBLANK_IRQ
%define TEST_GRAPH_STAGE 1
%elifdef TEST_SCANOUT_START
%define TEST_GRAPH_STAGE 1
%elifdef TEST_NV10_CURSOR
%define TEST_GRAPH_STAGE 1
%elifdef TEST_NV15_CURSOR32
%define TEST_GRAPH_STAGE 1
%elifdef TEST_GRAPH_SAVED_WORDS
%define TEST_GRAPH_STAGE 1
%elifdef TEST_PVIDEO
%define TEST_GRAPH_STAGE 1
%elifdef TEST_PVIDEO_IRQ
%define TEST_GRAPH_STAGE 1
%elifdef TEST_RASTER_STATUS
%define TEST_GRAPH_STAGE 1
%elifdef TEST_PIO
%define TEST_GRAPH_STAGE 1
%elifdef TEST_GDI_SETUP
%define TEST_GRAPH_STAGE 1
%elifdef TEST_2D_SETUP
%define TEST_GRAPH_STAGE 1
%elifdef TEST_NV10_LINE_SURFACE
%define TEST_GRAPH_STAGE 1
%elifdef TEST_ROP
%define TEST_GRAPH_STAGE 1
%elifdef TEST_SOLID_RECT
%define TEST_GRAPH_STAGE 1
%define TEST_DRAW_565 1
%elifdef TEST_CLIPPED_RECT
%define TEST_GRAPH_STAGE 1
%define TEST_DRAW_565 1
%elifdef TEST_GDI_MONO
%define TEST_GRAPH_STAGE 1
%define TEST_DRAW_565 1
%elifdef TEST_GDI_MASK
%define TEST_GRAPH_STAGE 1
%define TEST_DRAW_565 1
%elifdef TEST_BLIT
%define TEST_GRAPH_STAGE 1
%define TEST_DRAW_565 1
%elifdef TEST_PATTERN_FILL
%define TEST_GRAPH_STAGE 1
%define TEST_DRAW_565 1
%elifdef TEST_COLOR_PATTERN
%define TEST_GRAPH_STAGE 1
%define TEST_DRAW_565 1
%elifdef TEST_CPU_UPLOAD
%define TEST_GRAPH_STAGE 1
%define TEST_DRAW_565 1
%elifdef TEST_INDEXED_UPLOAD
%define TEST_GRAPH_STAGE 1
%define TEST_DRAW_565 1
%endif

%ifdef TEST_DAC_WIDTH
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_BAR1_APERTURE
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_AGP_CAP
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PFIFO_RESET_READY
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_BOARD_CONTROLS
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PBUS_PCI_LATENCY
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PBUS_MIRROR
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_GRAPH_SAVED_WORDS
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_FIFO_VRAM
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_FIFO_DMA_CONTEXT
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_FIFO_EMPTY_CONTEXT
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_NOTIFY_TIMESTAMP
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PTIMER_ALARM
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PTIMER_PMC_RESET
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PTIMER_WRITE
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PFB_TILE
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PFB_TILE_ADDRESS
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_DAC_ALIAS
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PVIDEO_IRQ
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_NV10_LINE_SURFACE
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_NV10_TRI_DRAW
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_PGRAPH_TIMING
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_M2MF_CONTEXT
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_CACHE_PULL_ENGINE
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_NATIVE_IFC
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_TILED_BLIT
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_BLIT_CHROMA
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_CELSIUS_LOCAL_LIGHT
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_CELSIUS_SOFTWARE
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_CELSIUS_PIPE
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_FIFO_RESET
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_GRAPH_RESET
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_XP_2D_FORMATS
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_CELSIUS_SETUP
%define EXTENDED_CHECKPOINT 1
%elifdef TEST_OBJECT_NOTIFY
%if TEST_OBJECT_NOTIFY == 0x57 || TEST_OBJECT_NOTIFY == 0x72
%define EXTENDED_CHECKPOINT 1
%endif
%endif

%ifdef EXTENDED_CHECKPOINT
    %macro checkpoint 1-2 0
        mov word [stage], (%1) | ((%2) << 8)
    %endmacro
%else
    %macro checkpoint 1
        mov byte [stage], %1
    %endmacro
%endif

; Enables PFIFO and PGRAPH. On the GeForce family it also sets PGRAPH DEBUG_3 bits 29 and 30, as NVIDIA's drivers
; and nouveau do: without them the context-object and operation methods raise ILLEGAL_MTHD (envytools hwtest).
%macro pgraph_enable 0
    mov dword [fs:esi+0x200], 0x1100
%ifdef TEST_NV10
    or dword [fs:esi+0x40008c], 0x60000000
%endif
%endmacro

%macro wait_dma 1
    push eax
    mov eax, %1
    call wait_dma_get
    pop eax
%endmacro

%macro submit_dma 1
    mov dword [fs:esi+0x800040], %1
    wait_dma %1
%endmacro

    cli
    xor ax, ax
    mov ss, ax
    mov sp, 0x7c00
    mov ds, ax
    mov es, ax
    sti
    mov al, 'S'
    out 0xe9, al

%ifdef TEST_DAC_WIDTH
    checkpoint '"', 'D'
    call flat_pci_bars
    mov dword [fs:esi+0x680600], 0x00100130
    mov dx, 0x3c8
    mov al, 1
    out dx, al
    inc dx
    mov al, 0x91
    out dx, al
    xor al, al
    out dx, al
    out dx, al
    mov dx, 0x3c7
    mov al, 1
    out dx, al
    mov dx, 0x3c9
    in al, dx
    cmp al, 0x91
    jne fail
%define TEST_FLAT_PCI 1
%elifdef TEST_BAR1_APERTURE
    checkpoint '"', 'B'
    mov ax, 0xb102
    mov dx, 0x10de
    mov cx, PCI_DEVICE
    xor si, si
    int 0x1a
    jc fail
    mov di, 0x14
    mov ax, 0xb10a
    int 0x1a
    jc fail
    push ecx
    mov ecx, 0xffffffff
    mov ax, 0xb10d
    int 0x1a
    jc fail
    mov ax, 0xb10a
    int 0x1a
    jc fail
    cmp ecx, 0xf8000008
    jne fail
    pop ecx
    mov ax, 0xb10d
    int 0x1a
    jc fail
%elifdef TEST_PFIFO_RESET_READY
    checkpoint '"', 'X'
    call flat_pci_bars
    or dword [fs:esi+0x0200], 0x100
    mov dword [fs:esi+0x2040], 0xffffffff
    cmp dword [fs:esi+0x2040], 0x000003ff
    jne fail
    mov dword [fs:esi+0x2044], 0xffffffff
    cmp dword [fs:esi+0x2044], 0x0101ffff
    jne fail
    mov dword [fs:esi+0x2048], 0xffffffff
    cmp dword [fs:esi+0x2048], 0x0101ffff
    jne fail
    mov dword [fs:esi+0x204c], 0x001fffff
    cmp dword [fs:esi+0x204c], 0x0003ffff
    jne fail
    and dword [fs:esi+0x0200], ~0x100
    or dword [fs:esi+0x0200], 0x100
    mov dword [fs:esi+0x3200], 0
    mov dword [fs:esi+0x3220], 0x100
    cmp dword [fs:esi+0x3230], 0x80000000
    jne fail
    mov dword [fs:esi+0x3204], 0x1f ; PIO channel with the pusher still stopped
    mov dword [fs:esi+0x3230], 0
    cmp dword [fs:esi+0x3230], 0x80000000
    jne fail
%define TEST_FLAT_PCI 1
%elifdef TEST_BOARD_CONTROLS
    checkpoint '"', '0'
    call flat_pci_bars
    mov dword [fs:esi+0x100210], 0
    test dword [fs:esi+0x100210], 0x80000000
    jnz fail
    push esi
    mov esi, 0x100210
    mov edi, 0x80000000
    call rma_write
    pop esi
    test dword [fs:esi+0x100210], 0x80000000
    jz fail
    checkpoint '"', '1'
    mov dword [fs:esi+0x680848], 0x20000022
    cmp dword [fs:esi+0x680848], 0x20000022
    jne fail
    mov dword [fs:esi+0x680880], 0
    push esi
    mov esi, 0x680880
    mov edi, 0x10000000
    call rma_write
    pop esi
    cmp dword [fs:esi+0x680880], 0x10000000
    jne fail
    mov dword [fs:esi+0x680880], 0x00001111
    mov esi, 0x680880
    mov al, 5
    call rma_select
    in eax, dx
    cmp eax, 0x00001111
    jne fail
%define TEST_FLAT_PCI 1
%define TEST_RMA 1
%elifdef TEST_PBUS_PCI_LATENCY
    checkpoint '"', 'u'
    call flat_pci_bars
    mov dword [fs:esi+0x180c], 0x0000f800
    mov ax, 0xb108
    mov di, 0x0d
    int 0x1a
    jc fail
    cmp cl, 0xf8
    jne fail
%define TEST_FLAT_PCI 1
; NVIDIA's drivers write COMMAND, the ROM BAR and PCI 50h only through the
; PBUS mirror, and read-modify-write the PBUS registers that POST programs.
%elifdef TEST_PBUS_MIRROR
    checkpoint '"', '6'
    call flat_pci_bars
    mov dword [fs:esi+0x1804], 0x00000003 ; bus mastering off
    mov ax, 0xb109
    mov di, 0x04
    int 0x1a
    jc fail
    and cx, 7
    cmp cx, 3
    jne fail
    mov dword [fs:esi+0x1804], 0x00000007
    mov ax, 0xb109
    mov di, 0x04
    int 0x1a
    jc fail
    and cx, 7
    cmp cx, 7
    jne fail
    mov dword [fs:esi+0x1830], 0 ; ROM window off
    mov ax, 0xb10a
    mov di, 0x30
    int 0x1a
    jc fail
    test cl, 1
    jnz fail
    mov dword [fs:esi+0x1850], 1 ; ROM shadow on
    mov ax, 0xb108
    mov di, 0x50
    int 0x1a
    jc fail
    cmp cl, 1
    jne fail
    mov ax, 0xb10b
    mov di, 0x50
    xor cl, cl
    int 0x1a
    jc fail
    test dword [fs:esi+0x1850], 1
    jnz fail
    checkpoint '"', '7'
    mov dword [fs:esi+0x1084], 0x00005768
    cmp dword [fs:esi+0x1084], 0x00005768
    jne fail
    mov dword [fs:esi+0x1088], 0x000011f1
    cmp dword [fs:esi+0x1088], 0x000011f1
    jne fail
    mov dword [fs:esi+0x108c], 0x000000f0
    cmp dword [fs:esi+0x108c], 0x000000f0
    jne fail
%define TEST_FLAT_PCI 1
%elifdef TEST_AGP_CAP
    checkpoint '"', 'A'
    call flat_pci_bars
%ifdef TEST_AGP_TRACE
    mov byte [fs:edi+0x170], 0xad
    cmp byte [fs:edi+0x170], 0xad
    jne fail
%endif
    test byte [fs:esi+0x1806], 0x10
    jz fail
    cmp byte [fs:esi+0x1834], 0x60
    jne fail
    cmp dword [fs:esi+0x1860], 0x00014401
    jne fail
    cmp dword [fs:esi+0x1844], 0x00200002
    jne fail
    cmp dword [fs:esi+0x1848], 0x1f000017
    jne fail
    mov dword [fs:esi+0x184c], 0x1f000314
    cmp dword [fs:esi+0x184c], 0x1f000114
    jne fail
    mov ax, 0xb10a
    mov di, 0x4c
    int 0x1a
    jc fail
    cmp ecx, 0x1f000114
    jne fail
%ifdef TEST_AGP_TRACE
    ; Map one 440BX aperture page and verify the traced write reaches RAM.
    mov dword [0xa000], 0x0000b001
    mov ebx, 0x0000a000
    call setup_440bx_agp
    mov ebx, 0xd0000000
    mov dword [fs:ebx], 0x12345678
    cmp dword [0xb000], 0x12345678
    jne fail
    cmp dword [fs:ebx], 0x12345678
    jne fail
%endif
%define TEST_FLAT_PCI 1
%elifdef TEST_PTIMER_ALARM
    checkpoint '"', 'i'
    call flat_pci_bars
    mov dword [fs:esi+0x9140], 0
    mov dword [fs:esi+0x9200], 1
    mov dword [fs:esi+0x9210], 1
    or dword [fs:esi+0x200], 0x10000
    mov eax, [fs:esi+0x9400]
    add eax, 0x00080000
    mov [fs:esi+0x9420], eax
    mov dword [fs:esi+0x9100], 1
    mov ecx, 0x20000
.wait:
    a32 loop .wait
    test dword [fs:esi+0x100], 0x100000
    jnz fail
    cmp dword [fs:esi+0x9100], 1
    jne fail
    mov dword [fs:esi+0x9140], 1
    test dword [fs:esi+0x100], 0x100000
    jz fail
    mov dword [fs:esi+0x9100], 1
    test dword [fs:esi+0x100], 0x100000
    jnz fail
%define TEST_FLAT_PCI 1
%elifdef TEST_PTIMER_PMC_RESET
    checkpoint '"', 'c'
    call flat_pci_bars
    mov dword [fs:esi+0x9200], 1
    mov dword [fs:esi+0x9210], 1
    mov dword [fs:esi+0x200], 0xffffffff
    mov dword [fs:esi+0x200], 0xfffefeff
    mov edx, [fs:esi+0x9400]
    mov ecx, 0x20000
.wait_reset:
    a32 loop .wait_reset
    mov eax, [fs:esi+0x9400]
    sub eax, edx
    cmp eax, 0x1000
    jb fail
%define TEST_FLAT_PCI 1
%elifdef TEST_PTIMER_WRITE
    checkpoint '"', 'w'
    call flat_pci_bars
    mov dword [fs:esi+0x9200], 0
    mov dword [fs:esi+0x9400], 0x13579bdf
    mov dword [fs:esi+0x9410], 0xf2345678
    cmp dword [fs:esi+0x9400], 0x13579bc0
    jne fail
    cmp dword [fs:esi+0x9410], 0x12345678
    jne fail
    cmp dword [fs:esi+0x9402], 0x00001357
    jne fail
%define TEST_FLAT_PCI 1
%elifdef TEST_CELSIUS_PIPE
    checkpoint '"', 'Y'
    call flat_pci_bars
%ifdef TEST_CELSIUS_PIPE_VERTEX_STATE
    mov dword [fs:esi+0x400f50], 0x1c
    mov dword [fs:esi+0x400f54], 0x2022
    mov dword [fs:esi+0x400f50], 0x4c
    cmp dword [fs:esi+0x400f54], 3
    jne fail
    mov dword [fs:esi+0x400f50], 0x40
    mov dword [fs:esi+0x400f54], 5
    mov dword [fs:esi+0x400f50], 0x40
    cmp dword [fs:esi+0x400f54], 5
    jne fail
%else
    mov dword [fs:esi+0x400f50], 0x6a80
    mov dword [fs:esi+0x400f54], 0x3e800000
    mov dword [fs:esi+0x400f54], 0x3f000000
    mov dword [fs:esi+0x400f54], 0x3f800000
    mov dword [fs:esi+0x400f50], 0x6a80
    cmp dword [fs:esi+0x400f54], 0x3e800000
    jne fail
    cmp dword [fs:esi+0x400f54], 0x3f000000
    jne fail
    cmp dword [fs:esi+0x400f54], 0x3f800000
    jne fail
%endif
%define TEST_FLAT_PCI 1
%elifdef TEST_PFB_TILE_ADDRESS
    checkpoint '"', 'U'
    call flat_pci_bars
    mov dword [fs:esi+0x100200], 0x08b11110
    mov dword [fs:edi+0x0300], 0x03000300
    mov dword [fs:edi+0x1000], 0x10001000
    mov dword [fs:edi+0x7000], 0x70007000
    mov dword [fs:edi+0x8000], 0x80008000
    mov dword [fs:esi+0x100248], 0x600
    mov dword [fs:esi+0x100244], 0x7fff
    mov dword [fs:esi+0x100240], 0x80000000
    cmp dword [fs:edi+0x0100], 0x10001000
    jne fail
    cmp dword [fs:edi+0x0600], 0x03000300
    jne fail
    cmp dword [fs:edi+0x6000], 0x70007000
    jne fail
    cmp dword [fs:edi+0x8000], 0x80008000
    jne fail
    mov dword [fs:edi+0x0600], 0x2468acef
    mov dword [fs:esi+0x100240], 0
    cmp dword [fs:edi+0x0300], 0x2468acef
    jne fail
    cmp dword [fs:edi+0x1000], 0x10001000
    jne fail
%define TEST_FLAT_PCI 1
%elifdef TEST_PFB_TILE
%ifdef TEST_PGRAPH_TILE
    checkpoint '"', 'G'
%else
    checkpoint '"', 't'
%endif
    call flat_pci_bars
%ifdef TEST_PGRAPH_TILE
    lea edi, [esi+0x400b00]
%else
    lea edi, [esi+0x100240]
%endif
    mov dword [fs:edi+8], 0x6ff
    mov dword [fs:edi+4], 0x000b3fff
    mov dword [fs:edi], 0x800001ff
    cmp dword [fs:edi], 0x80000000
    jne fail
    cmp dword [fs:edi+4], 0x000b0000
    jne fail
    cmp dword [fs:edi+8], 0x600
    jne fail
    cmp dword [fs:edi+12], 0x80000011
    jne fail
    mov dword [fs:edi+8], 0x300
    cmp dword [fs:edi+12], 0
    jne fail
%ifdef TEST_PGRAPH_TILE
    cmp dword [fs:esi+0x100240], 0
    jne fail
    or dword [fs:esi+0x200], 0x1000
    and dword [fs:esi+0x200], ~0x1000
    cmp dword [fs:edi], 0
    jne fail
%endif
%define TEST_FLAT_PCI 1
%elifdef TEST_DAC_ALIAS
    checkpoint '"', 'a'
    call flat_pci_bars
    mov byte [fs:esi+0x6813c6], 0x35
    mov dx, 0x3c6
    in al, dx
    cmp al, 0x35
    jne fail
    mov eax, [fs:esi+0x6813c4]
    shr eax, 16
    cmp al, 0x35
    jne fail
%define TEST_FLAT_PCI 1
%elifdef TEST_DDC
    call test_ddc
%define TEST_FLAT_PCI 1
%elifdef TEST_RAMIN
    call test_ramin
%define TEST_FLAT_PCI 1
%ifdef TEST_NV5
%define TEST_RMA 1
%endif
%elifdef TEST_FIFO
    call test_fifo
%define OMIT_PARTITION 1
%define TEST_FLAT_PCI 1
%define TEST_FIFO_SETUP 1
%elifdef TEST_RAMFC
    call test_ramfc
%define OMIT_PARTITION 1
%define TEST_FLAT_PCI 1
%define TEST_FIFO_SETUP 1
%elifdef TEST_GRAPH_STAGE
    checkpoint 'Z'
    mov ax, 0x0200 | ((probe_end - graphics_stage + 511) / 512)
    mov bx, graphics_stage
    mov cx, 2
    xor dh, dh
    int 0x13
    jc fail
    call graphics_stage
%define OMIT_PARTITION 1
%define TEST_FLAT_PCI 1
%define TEST_FIFO_SETUP 1
%elifndef TEST_PTIMER
    checkpoint 'P'
    mov ax, 0xb102
    mov dx, 0x10de
    mov cx, PCI_DEVICE
    xor si, si
    int 0x1a
    jc fail
    mov ax, 0xb10a
    mov di, 0x2c
    int 0x1a
    jc fail
    cmp ecx, PCI_SUBSYSTEM
    jne fail
    mov ax, 0xb108
    mov di, 8
    int 0x1a
    jc fail
    cmp cl, PCI_REVISION
    jne fail

    checkpoint 'R'
    mov ax, 0xc000
    mov es, ax
    cmp word [es:0], 0xaa55
    jne fail
    mov bx, [es:0x18]
    cmp dword [es:bx], 'PCIR'
    jne fail
    cmp dword [es:bx + 4], ROM_PCI_ID
    jne fail

    checkpoint 'I'
    cmp word [0x42], 0xc000
    jne fail
    mov ax, 0x0003
    int 0x10
    mov ah, 0x0f
    int 0x10
    cmp al, 3
    jne fail

    checkpoint 'T'
    mov dx, 0x3da
    mov ecx, 4000000
.wait_low:
    in al, dx
    test al, 8
    a32 loopnz .wait_low
    test al, 8
    jnz fail
    mov ecx, 4000000
.wait_high:
    in al, dx
    test al, 8
    a32 loopz .wait_high
    test al, 8
    jz fail

    checkpoint 'V'
    xor ax, ax
    mov es, ax
    mov di, 0x500
    mov dword [es:di], 'VBE2'
    mov ax, 0x4f00
    int 0x10
    cmp ax, 0x004f
    jne fail
    cmp dword [es:di], 'VESA'
    jne fail
    cmp word [es:di + 18], VBE_MEMORY
    jne fail

    checkpoint 'M'
    mov di, 0x600
    mov ax, 0x4f01
    mov cx, 0x0101
    int 0x10
    cmp ax, 0x004f
    jne fail
    cmp dword [es:di+18], (480 << 16) | 640
    jne fail
    cmp byte [es:di+25], 8
    jne fail
    mov ax, 0x4f02
    mov bx, 0x0101
    int 0x10
    cmp ax, 0x004f
    jne fail
    mov ax, 0x4f03
    int 0x10
    cmp ax, 0x004f
    jne fail
    cmp bx, 0x0101
    jne fail

    checkpoint 'A'
    mov dx, 0x3d4
    mov ax, 0x0338
    out dx, ax
    mov dx, 0x3d0
    mov eax, PFB_REGISTER
    out dx, eax
    mov dx, 0x3d4
    mov ax, 0x0538
    out dx, ax
    mov dx, 0x3d0
    in eax, dx
    and eax, PFB_MASK
    cmp eax, PFB_MEMORY
    jne fail
    mov dx, 0x3d4
    mov ax, 0x0038
    out dx, ax

    checkpoint 'F'
    mov ax, 0xa000
    mov es, ax
    mov dword [es:0x100], 0x5aa5f00f
    cmp dword [es:0x100], 0x5aa5f00f
    jne fail

%else
%define TEST_RMA 1
    checkpoint 'C'
    mov esi, 0x680500
    mov edi, 0x00017809
    call rma_write
    mov esi, 0x000200
    mov edi, 0x00010000
    call rma_write
    mov esi, 0x009200
    mov edi, 0x24
    call rma_write
    mov esi, 0x009210
    mov edi, 0x0d
    call rma_write
    mov esi, 0x009400
    mov al, 5
    call rma_select
    in eax, dx
    mov ebx, eax
    mov cx, 0xffff
.timer_tick:
    in eax, dx
    sub eax, ebx
    cmp eax, 0x4014            ; Detonator 3.68 waits for this delta.
    jae .timer_ready
    loop .timer_tick
    jmp fail
.timer_ready:

%endif
    mov al, 'K'
    out 0xe9, al
%ifdef TEST_PVIDEO
    jmp pvideo_flip
%elifdef TEST_NV10_CURSOR
    jmp cursor_switch
%endif
stop:
    hlt
    jmp stop

%ifdef TEST_FLAT_PCI
%ifdef TEST_AGP_TRACE
%define TEST_440BX_AGP
%elifdef TEST_NV15_DMA_TEXTURE
%define TEST_440BX_AGP
%endif
%ifdef TEST_440BX_AGP
setup_440bx_agp:
    mov dx, 0xcf8
    mov eax, 0x800000b8
    out dx, eax
    mov dl, 0xfc
    mov eax, ebx
    out dx, eax
    mov dl, 0xf8
    mov eax, 0x80000010
    out dx, eax
    mov dl, 0xfc
    mov eax, 0xd0000000
    out dx, eax
    mov dl, 0xf8
    mov eax, 0x80000050
    out dx, eax
    mov dl, 0xfd
    in al, dx
    or al, 2
    out dx, al
    ret
%endif

flat_pci_bars:
    mov ax, 0xb102
    mov dx, 0x10de
    mov cx, PCI_DEVICE
    xor si, si
    int 0x1a
    jc fail
    mov ax, 0xb10a
    mov di, 0x10
    int 0x1a
    jc fail
    and ecx, 0xff000000
    jz fail
    mov esi, ecx
    mov ax, 0xb10a
    mov di, 0x14
    int 0x1a
    jc fail
    and ecx, 0xff000000
    jz fail
    mov edi, ecx
%ifdef TEST_FIFO_SETUP
    push edi
    mov ax, 0xb10b
    mov di, 4
    mov cl, 7
    int 0x1a
    jc fail
    pop edi
%endif

    ; Load a flat FS for the PCI aperture, then return to real mode.
    in al, 0x92
    and al, 0xfe
    or al, 2
    out 0x92, al
    cli
    lgdt [gdt_ptr]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp short .protected
.protected:
    mov ax, 8
    mov fs, ax
    mov eax, cr0
    and al, 0xfe
    mov cr0, eax
    jmp short .real
.real:
    ret

gdt:
    dq 0
    dq 0x00cf92000000ffff
gdt_ptr:
    dw gdt_ptr - gdt - 1
    dd gdt
%endif

%ifdef TEST_RAMIN
test_ramin:
    checkpoint 'H'
    call flat_pci_bars
    mov dword [fs:esi+0x717810], 0x00021002
    mov dword [fs:esi+0x717814], 0x00409fff
    cmp dword [fs:esi+0x717810], 0x00021002
    jne fail
    checkpoint 'J'
    cmp dword [fs:edi+VRAM_SIZE-0x1781c], 0x00409fff
    jne fail
    checkpoint 'L'
    mov dword [fs:edi+VRAM_SIZE-0x17830], 0x12345678
    cmp dword [fs:esi+0x717820], 0x12345678
    jne fail
%ifdef TEST_NV5
    ; RMA addresses begin 16 MiB above the corresponding BAR1 offsets.
    checkpoint '^'
    push edi
    mov esi, 0x82000000
    mov edi, 0x76543210
    call rma_write
    pop edi
    cmp dword [fs:edi+0x1000000], 0x76543210
    jne fail
    mov dword [fs:edi+0x1000000], 0xa5f0c33c
    mov al, 5
    call rma_select
    in eax, dx
    cmp eax, 0xa5f0c33c
    jne fail
%endif
    ret
%endif

%ifdef TEST_FIFO
test_fifo:
%ifdef TEST_FIFO_VRAM
    checkpoint 0x22, 'b'
    call flat_pci_bars
    mov dword [fs:edi+0x12000], 0x00040300
    mov dword [fs:edi+0x12004], 0x6b17edc3
    xor eax, eax
    call fifo_enable
    mov dword [fs:ebp], 0x00003002
    mov dword [fs:ebp+8], 0x00012027
    mov dword [fs:esi+0x3250], 0
    submit_dma 8
    cmp dword [fs:esi+0x3804], 0x6b17edc3
    jne fail
    mov eax, [fs:esi+0x323c]
    and eax, 0xfffff001
    cmp eax, 0x00012001
    jne fail
    mov dword [fs:esi+0x323c], 0
    cmp dword [fs:esi+0x323c], 0
    jne fail
%elifdef TEST_FIFO_EMPTY_CONTEXT
    checkpoint 0x22, 'E'
    call flat_pci_bars
    mov dword [fs:esi+0x717810], 0x0002903d
    mov dword [fs:esi+0x717814], 0x200
    or dword [fs:esi+0x0200], 0x100
    mov dword [fs:esi+0x2504], 0x40000000
    mov dword [fs:esi+0x3204], 0x11e
    mov dword [fs:esi+0x322c], 0x1781
    mov dword [fs:esi+0x3220], 1
    mov dword [fs:esi+0x3200], 1
    cmp dword [fs:esi+0x3230], 0x80021000
    jne fail
    cmp dword [fs:esi+0x3234], 0x200
    jne fail
    cmp dword [fs:esi+0x3244], 0
    jne fail
    cmp dword [fs:esi+0x2100], 0
    jne fail
%elifdef TEST_FIFO_DMA_CONTEXT
    checkpoint 0x22, 'v'
    call flat_pci_bars
    mov dword [0x9000], 0
    xor eax, eax
    call fifo_enable
    mov dword [fs:esi+0x3230], 0
    submit_dma 4
    test dword [fs:esi+0x3230], 0x80000000
    jz fail
    cmp dword [fs:esi+0x3234], 0x0fff
    jne fail
    mov dword [fs:esi+0x322c], 0
    test dword [fs:esi+0x3230], 0x80000000
    jnz fail
%elifdef TEST_FIFO_NONINC
    checkpoint ']'
    call flat_pci_bars
    mov dword [0x9000], 0x40080300
    mov dword [0x9004], 0x11223344
    mov dword [0x9008], 0x55667788
    xor eax, eax
    call fifo_enable
    mov dword [fs:esi+0x3250], 0
    submit_dma 12
    cmp dword [fs:esi+0x3800], 0x301
    jne fail
    cmp dword [fs:esi+0x3808], 0x301
    jne fail
    cmp dword [fs:esi+0x3804], 0x11223344
    jne fail
    cmp dword [fs:esi+0x380c], 0x55667788
    jne fail
%elifdef TEST_FIFO_REF
    checkpoint '['
    call flat_pci_bars
    mov dword [0x9000], 0x00040050
    mov dword [0x9004], 0x12345678
    xor eax, eax
    call fifo_enable
    submit_dma 8
    cmp dword [fs:esi+0x800048], 0x12345678
    jne fail
    cmp dword [fs:esi+0x3248], 0x12345678
    jne fail
    test dword [fs:esi+0x2100], 1
    jnz fail
%elifdef TEST_FIFO_ADJUST
    checkpoint 'q'
    call flat_pci_bars
    mov dword [0x9000], 0xffffffff
    mov dword [0x9020], 0
    xor eax, eax
    call fifo_enable
    mov dword [fs:ebp], 0x02021002
    submit_dma 4
    test dword [fs:esi+0x2100], 0x1000
    jnz fail
%else
    checkpoint 'Q'
    call flat_pci_bars
    mov dword [0x9000], 0x20000008
    mov dword [0x9004], 0xffffffff
    xor eax, eax
    mov dword [0x9008], eax
    call fifo_enable
    submit_dma 12

    ; A broken next PTE must signal and keep the first unfetched offset.
    mov dword [fs:ebp+4], 0x00001fff
    xor eax, eax
    mov [fs:ebp+12], eax
    mov [fs:edi+0x20], eax
    mov dword [fs:edi+0x44], 0x1000
    mov dword [fs:esi+0x800040], 0x1004
    inc eax
    mov [fs:edi+0x20], eax
    mov cx, 4096
.wait_fault:
    test dword [fs:esi+0x2100], 0x00010000
    jnz .faulted
    loop .wait_fault
    jmp fail
.faulted:
    cmp dword [fs:esi+0x800044], 0x1000
    jne fail
%endif
    ret
%endif

%ifdef TEST_RAMFC
test_ramfc:
    checkpoint 'Y'
    call flat_pci_bars
    xor eax, eax
    mov [0x9000], eax
    call fifo_enable
    mov dword [fs:esi+0x2214], 0x140
%ifdef TEST_NV10
    ; Submit from an inactive channel that only NV10 can address.
    mov dword [fs:esi+0x2504], 0x80000000
    mov dword [fs:esi+0x7143e8], 0x12345678
    mov dword [fs:esi+0x7143ec], 0x1781
    mov dword [fs:edi+4], 0x1f
    mov dword [fs:esi+0x9f0040], 4
    cmp dword [fs:esi+0x7143e0], 4
    jne fail
    mov dword [fs:esi+0x2500], 1
    mov cx, 4096
.wait_nv10:
    cmp dword [fs:esi+0x9f0044], 4
    je .done_nv10
    loop .wait_nv10
    jmp fail
.done_nv10:
    cmp dword [fs:esi+0x9f0048], 0x12345678
    jne fail
    cmp dword [fs:edi+4], 0x11f
    jne fail
%else
    mov dword [fs:esi+0x714008], 0x1781
    mov dword [fs:edi+4], 15
    mov dword [fs:edi+0x20], 0
    mov dword [fs:esi+0x800040], 4
    cmp dword [fs:esi+0x714000], 4
    jne fail
    cmp dword [fs:esi+0x800044], 0
    jne fail

    mov dword [fs:esi+0x2500], 1
    wait_dma 4
    cmp dword [fs:edi+4], 0x100
    jne fail
%endif
    ret
%endif

%ifdef TEST_FIFO_SETUP
wait_dma_get:
    push cx
    mov cx, 4096
.wait:
    cmp dword [fs:esi+0x800044], eax
    je .done
    loop .wait
    jmp fail
.done:
    pop cx
    ret

fifo_enable:
    lea ebp, [esi+0x717810]
    mov dword [fs:ebp], 0x00021002
    mov dword [fs:ebp+4], 0x00000fff
    mov dword [fs:ebp+8], 0x00009227
    mov dword [fs:esi+0x0200], 0x100
    inc eax
    mov [fs:esi+0x2504], eax
    lea edi, [esi+0x3200]
    mov dword [fs:edi+4], 0x100
    mov dword [fs:edi+0x2c], 0x1781
    mov [fs:edi+0x20], eax
    mov [fs:edi+0x50], eax
    mov [fs:edi], eax
    ret
%endif

%ifdef TEST_DDC
test_ddc:
    checkpoint 'B'
    call flat_pci_bars
    lea edi,[esi+0x6013d4]
    mov byte [fs:edi], 0x3e
    mov dx, 0x3d4
    in al, dx
    cmp al, 0x3e
    jne fail

    checkpoint 'D'
    mov byte [fs:edi], 0x3f
    mov byte [fs:edi + 1], 0x31
    mov byte [fs:edi], 0x3e
    mov al, [fs:edi + 1]
    and al, 0x0c
    cmp al, 0x0c
    jne fail

    mov byte [fs:edi], 0x3f
    mov byte [fs:edi + 1], 0x11
    mov byte [fs:edi], 0x3e
    mov al, [fs:edi + 1]
    and al, 0x0c
    cmp al, 0x08
    jne fail

    ; An EDID device at address 0x50 pulls SDA down on the ninth clock.
    mov byte [fs:edi], 0x3f
    mov byte [fs:edi + 1], 0x31
    mov byte [fs:edi + 1], 0x21
    mov bl, 0xa0
    mov cx, 8
.address_bit:
    mov al, 1
    shl bl, 1
    jnc .clock_bit
    or al, 0x10
.clock_bit:
    mov [fs:edi + 1], al
    or al, 0x20
    mov [fs:edi + 1], al
    loop .address_bit
    mov byte [fs:edi + 1], 0x11
    mov byte [fs:edi + 1], 0x31
    mov byte [fs:edi], 0x3e
    mov al, [fs:edi + 1]
    and al, 0x0c
    cmp al, 0x04
    jne fail
%ifdef TEST_UPPER_VRAM
    checkpoint '%'
    mov byte [fs:edi], 0x36
    mov al, [fs:edi + 1]
    and al, 0x0c
    cmp al, 0x0c
    jne fail
    mov byte [fs:edi], 0x37
    mov byte [fs:edi + 1], 0x11
    mov byte [fs:edi], 0x36
    mov al, [fs:edi + 1]
    and al, 0x0c
    cmp al, 0x08
    jne fail
    mov byte [fs:edi], 0x3e
    mov al, [fs:edi + 1]
    and al, 0x0c
    cmp al, 0x04
    jne fail
%endif
    ret
%endif

%ifdef TEST_RMA
rma_select:
    mov dx, 0x3d4
    push ax
    mov ax, 0x0338
    out dx, ax
    mov dx, 0x3d0
    mov eax, esi
    out dx, eax
    pop ax
    mov ah, al
    mov al, 0x38
    mov dx, 0x3d4
    out dx, ax
    mov dx, 0x3d0
    ret

rma_write:
    mov al, 7
    call rma_select
    mov eax, edi
    out dx, eax
    ret

%endif
fail:
    mov al, '!'
    out 0xe9, al
%ifdef EXTENDED_CHECKPOINT
    mov ax, [stage]
    out 0xe9, al
    test ah, ah
    jz stop
    mov al, ah
    out 0xe9, al
%else
    mov al, [stage]
    out 0xe9, al
%endif
    jmp stop

%ifdef EXTENDED_CHECKPOINT
stage: dw '?'
%else
stage: db '?'
%endif
%ifndef OMIT_PARTITION
times 446-($-$$) db 0
; One active partition so the system BIOS treats the image as bootable media.
db 0x80, 1, 1, 0, 0x06, 15, 63, 15
dd 63, 16 * 16 * 63 - 63
%endif
times 510-($-$$) db 0
dw 0xaa55

%ifdef TEST_CACHE_PULL_ENGINE
graphics_stage:
    checkpoint '"', 'P'
    call flat_pci_bars
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:esi+0x710010], 0x9010
    mov dword [fs:esi+0x710014], 0x8001147d
    mov dword [fs:esi+0x7147d0], 0x43
    mov dword [fs:esi+0x710190], 0x9020
    mov dword [fs:esi+0x710194], 0x80000000
    mov dword [0x9000], 0x0004c000
    mov dword [0x9004], 0x9010
    mov dword [0x9008], 0x0004c000
    mov dword [0x900c], 0x9020
    mov dword [0x9010], 0x0004c180
    mov dword [0x9014], 0x9010
    mov dword [0x9018], 0x0004c000
    mov dword [0x901c], 0x9010
    mov dword [0x9020], 0x0004e000
    mov dword [0x9024], 0x9020
    xor eax, eax
    call fifo_enable
    pgraph_enable
    mov dword [fs:esi+0x400144], 0x10010000
    mov [fs:esi+0x400720], eax
    submit_dma 16
    cmp dword [fs:esi+0x2100], 1
    jne fail
    cmp dword [fs:esi+0x2080], 0x10
    jne fail
    cmp dword [fs:esi+0x3250], 0x100
    jne fail
    cmp dword [fs:esi+0x3280], 0x01000000
    jne fail
    cmp dword [fs:esi+0x3254], 1
    jne fail
    cmp dword [fs:esi+0x3270], 4
    jne fail
    checkpoint '"', 'K'
    ; The interrupt handler binds the software subchannel and skips OBJECT.
    mov dword [fs:esi+0x3280], 0
    mov dword [fs:esi+0x3270], 8
    mov dword [fs:esi+0x2100], 1
    cmp dword [fs:esi+0x2080], 0
    jne fail
    mov dword [fs:esi+0x3250], 1
    submit_dma 24
    cmp dword [fs:esi+0x2100], 1
    jne fail
    cmp dword [fs:esi+0x3250], 0x100
    jne fail
    cmp dword [fs:esi+0x3254], 0
    jne fail
    cmp dword [fs:esi+0x3270], 8
    jne fail
    checkpoint '"', 'M'
    ; A fresh subchannel starts in software even after another used PGRAPH.
    mov dword [fs:esi+0x3270], 12
    mov dword [fs:esi+0x2100], 1
    mov dword [fs:esi+0x3250], 1
    submit_dma 40
    cmp dword [fs:esi+0x2100], 1
    jne fail
    cmp dword [fs:esi+0x3250], 0x100
    jne fail
    cmp dword [fs:esi+0x3280], 0x01000000
    jne fail
    cmp dword [fs:esi+0x3254], 0
    jne fail
    cmp dword [fs:esi+0x3270], 16
    jne fail
    ; Replace the trapped software OBJECT with REF before restarting CACHE1.
    mov dword [fs:esi+0x3220], 0
    mov dword [fs:esi+0x3200], 0
    mov dword [fs:esi+0x3820], 0xe050
    mov dword [fs:esi+0x3824], 0x186b0050
    cmp dword [fs:esi+0x3820], 0xe050
    jne fail
    cmp dword [fs:esi+0x3824], 0x186b0050
    jne fail
    cmp dword [fs:esi+0x3270], 16
    jne fail
    mov dword [fs:esi+0x2100], 1
    mov dword [fs:esi+0x3200], 1
    mov dword [fs:esi+0x3220], 1
    mov dword [fs:esi+0x3250], 1
    cmp dword [fs:esi+0x3248], 0x186b0050
    jne fail
    cmp dword [fs:esi+0x3270], 20
    jne fail
    cmp dword [fs:esi+0x2100], 0
    jne fail

    checkpoint '"', '1'
    ; Rewind after the pusher fills the slot freed by the first GET write.
    mov dword [0x9028], 0x42040050
    mov edi, 0x902c
    mov eax, 1
    mov cx, 129
.fill_cache:
    mov [edi], eax
    add edi, 4
    inc eax
    loop .fill_cache
    mov dword [fs:esi+0x3250], 0
    mov dword [fs:esi+0x800040], 560
    wait_dma 552
    mov dword [fs:esi+0x3270], 24
    cmp dword [fs:esi+0x3244], 556
    jne fail
    mov dword [fs:esi+0x3220], 0
    mov dword [fs:esi+0x3200], 0
    mov dword [fs:esi+0x3270], 20
    mov dword [fs:esi+0x3828], 0x50
    mov dword [fs:esi+0x382c], 0xcafe0011
    mov dword [fs:esi+0x3200], 1
    mov dword [fs:esi+0x3220], 1
    cmp dword [fs:esi+0x3244], 556
    jne fail
    cmp dword [fs:esi+0x382c], 0xcafe0011
    jne fail
    cmp dword [fs:esi+0x3214], 0x100
    jne fail
    mov dword [fs:esi+0x3250], 1
    wait_dma 560
    cmp dword [fs:esi+0x3248], 129
    jne fail
    cmp dword [fs:esi+0x3214], 0x10
    jne fail
    ret
%endif

%ifdef TEST_CACHE_ERROR
graphics_stage:
%ifndef TEST_CACHE_METHOD
%define CACHE_METHOD 0xc000
%define CACHE_HANDLE 0x9020
%define CACHE_RAMHT 0x710190
%define CACHE_CONTEXT 0x80000000
%else
%define CACHE_METHOD 0xc180
%define CACHE_HANDLE 0x9005
%define CACHE_RAMHT 0x7100b8
%define CACHE_CONTEXT 0x80001466
%endif
%ifdef TEST_FIFO_POST
    checkpoint '@'
%else
    checkpoint 'X'
%endif
    call flat_pci_bars
    mov dword [0x9000], 0x00040000 | CACHE_METHOD
    mov dword [0x9004], CACHE_HANDLE
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:esi+CACHE_RAMHT], CACHE_HANDLE
    mov dword [fs:esi+CACHE_RAMHT+4], CACHE_CONTEXT
    mov dword [fs:esi+0x2140], 1
    xor eax, eax
    call fifo_enable
%ifdef TEST_FIFO_POST
    mov dword [fs:esi+0x800040], 8
    test dword [fs:esi+0x100], 0x100
    jnz fail
    wait_dma 8
%else
    submit_dma 8
%endif
    test dword [fs:esi+0x2100], 1
    jz fail
    test dword [fs:esi+0x100], 0x100
    jz fail
    cmp dword [fs:esi+0x3800], CACHE_METHOD
    jne fail
    cmp dword [fs:esi+0x3804], CACHE_HANDLE
    jne fail
    mov dword [fs:esi+0x2100], 1
    test dword [fs:esi+0x100], 0x100
    jnz fail
    ret
%endif

%ifdef TEST_GRAPH_CONTEXT
%ifdef TEST_NV10
%define GRAPH_CTX_USER 0x400148
%define GRAPH_CTX_CURRENT_A 0x40014c
%define GRAPH_CTX_CURRENT_T 0x40015c
%else
%define GRAPH_CTX_USER 0x400174
%define GRAPH_CTX_CURRENT_A 0x400160
%endif
graphics_stage:
    checkpoint 'G'
    call flat_pci_bars
    mov dword [0x9000], 0x00042000
    mov dword [0x9004], 0x900a
%ifdef TEST_SURFACE2D
%ifdef TEST_NV10
%define SURFACE_CLASS 0x62
%define SURFACE_METHODS 0x9014
%define SURFACE_PITCH 0x20400280
    mov dword [0x9008], 0x00082184
    mov dword [0x900c], 0x9009
    mov dword [0x9010], 0x9009
    mov dword [fs:esi+0x7100d8], 0x9009
    mov dword [fs:esi+0x7100dc], 0x80001493
    mov dword [fs:esi+0x714930], 0x303d
    mov dword [fs:esi+0x714934], 0x01ffffff
    mov dword [fs:esi+0x714938], 3
%else
%define SURFACE_CLASS 0x42
%define SURFACE_METHODS 0x9008
%define SURFACE_PITCH 0x05000280
%endif
    mov dword [SURFACE_METHODS], 0x00102300
    mov dword [SURFACE_METHODS+4], 4
    mov dword [SURFACE_METHODS+8], SURFACE_PITCH
    mov dword [SURFACE_METHODS+12], SURFACE_BANK + 0x2000
    mov dword [SURFACE_METHODS+16], SURFACE_BANK + 0x4000
%else
%define SURFACE_CLASS 0x42
%endif
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:esi+0x7100c0], 0x900a
    mov dword [fs:esi+0x7100c4], 0x80011477
    mov dword [fs:esi+0x714770], SURFACE_CLASS
%ifdef TEST_NV10
    mov dword [fs:esi+0x71477c], 0x01234567
%endif
    xor eax, eax
    call fifo_enable
    pgraph_enable
    lea ebx, [esi+GRAPH_CTX_USER]
%ifdef TEST_SURFACE2D
    mov dword [fs:ebx-4], 0x10010000
    mov [fs:esi+0x400720], eax
    submit_dma SURFACE_METHODS+20-0x9000
    cmp word [fs:esi+0x400724], 0x55
    jne fail
    cmp word [fs:esi+0x400670], SURFACE_PITCH >> 16
    jne fail
    cmp word [fs:esi+0x400674], 0x0280
    jne fail
%ifdef TEST_NV10
    test byte [fs:esi+0x400714], 3
    jz fail
    cmp dword [fs:esi+0x400684], 0x01ffffff
    jne fail
    cmp dword [fs:esi+0x400688], 0x01ffffff
    jne fail
    mov dword [fs:esi+0x400658], 0x1003
    cmp dword [fs:esi+0x400658], 0x1000
    jne fail
    mov dword [fs:esi+0x400684], 0x2000
    cmp dword [fs:esi+0x400684], 0x200f
    jne fail
%endif
    checkpoint '&'
    cmp dword [fs:esi+0x400644], SURFACE_BANK + 0x2000
    jne fail
    cmp dword [fs:esi+0x400640], SURFACE_BANK + 0x4000
    jne fail
    mov dword [fs:esi+0x400640], SURFACE_BANK + 0x8008
    cmp dword [fs:esi+0x400640], SURFACE_BANK + 0x8000
    jne fail
%else
    mov dword [fs:ebx], 0x0f000000
    mov [fs:esi+0x400720], eax
    submit_dma 8
    test word [fs:esi+0x400100], 0x1000
    jz fail
%ifdef TEST_NV10
    cmp dword [fs:esi+0x400704], 0x00010000
    jne fail
%endif
    mov dword [fs:ebx], 0
    mov dword [fs:ebx-4], 0x10010000
    mov dword [fs:esi+0x400100], 0x1000
    mov dword [fs:esi+0x400720], 1
    cmp word [fs:esi+GRAPH_CTX_CURRENT_A], 0x42
    jne fail
%ifdef TEST_NV10
    cmp dword [fs:esi+GRAPH_CTX_CURRENT_T], 0x01234567
    jne fail
%endif
    cmp word [fs:edi+0x70], 4
    jne fail
%endif
    ret
%endif

%ifdef TEST_M2MF_BIND
graphics_stage:
%ifdef TEST_M2MF_CONTEXT
    checkpoint '"', 'm'
%elifdef TEST_M2MF_COPY
    checkpoint 'd'
%else
    checkpoint 'N'
%endif
    call flat_pci_bars
    mov edx, edi
    lea edi, [esi+0x710000]
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:edi+0xc8], 0x900b
    mov dword [fs:edi+0xcc], 0x80011478
    mov dword [fs:edi+0x80], 0x9002
    mov dword [fs:edi+0x84], 0x80001463
    mov dword [fs:edi+0xd0], 0x9008
    mov dword [fs:edi+0xd4], 0x8000146f
    mov dword [fs:edi+0xa0], 0x9006
    mov dword [fs:edi+0xa4], 0x8000146b
    mov dword [fs:edi+0x4780], 0x39
    mov dword [fs:edi+0x4630], 0x05021003
    mov dword [fs:edi+0x4634], 0x1f
    mov dword [fs:edi+0x46f0], 0x3002
    mov dword [fs:edi+0x46b0], 0x21003
%ifdef TEST_M2MF_COPY
    mov dword [fs:edi+0x4638], 0xb227
    mov dword [fs:edi+0x46f4], 0xfff
%ifdef TEST_M2MF_CONTEXT
    mov dword [fs:edi+0x46f4], 0x101
%endif
    mov dword [fs:edi+0x46f8], 3
    mov dword [fs:edi+0x46b4], 0xfff
    mov dword [fs:edi+0x46b8], 0xa227
    mov word [fs:edx+0x100], 0x1234
    mov word [fs:edx+0x104], 0x5678
    mov dword [0xa020], 0xa5a5a5a5
    mov dword [0xa024], 0xa5a5a5a5
    mov word [0xb05e], 0x1234
    mov word [0xb06e], 0xffff
    mov dword [0x9018], 0x001cc30c
    mov dword [0x901c], 0x100
    mov dword [0x9020], 0x20
    mov dword [0x9024], 4
    mov dword [0x9028], 5
    mov dword [0x902c], 2
    mov dword [0x9030], 2
    mov dword [0x9034], 0x101
    mov dword [0x9038], 0x0004c328
    mov dword [0x903c], 0
%endif

    mov word [0x9000], 0xc000
    mov word [0x9002], 4
    mov word [0x9004], 0x900b
    mov word [0x9008], 0xc180
    mov word [0x900a], 12
    mov word [0x900c], 0x9002
    mov word [0x9010], 0x9008
    mov word [0x9014], 0x9006
    xor eax, eax
    call fifo_enable
    pgraph_enable
%ifdef TEST_NV10
    mov dword [fs:esi+0x400144], 0x10010000
%else
    mov dword [fs:esi+0x400170], 0x10010000
%endif
    mov [fs:esi+0x400720], eax
    submit_dma 24
    cmp word [fs:edi+0x70], 16
    jne fail
%ifdef TEST_NV10
    cmp dword [fs:esi+0x400150], 0x14630000
    jne fail
    cmp dword [fs:esi+0x400154], 0x146b146f
%else
    cmp dword [fs:esi+0x400164], 0x14630000
    jne fail
    cmp dword [fs:esi+0x400168], 0x146b146f
%endif
    jne fail
    cmp dword [fs:esi+0x714788], 0x146b146f
    jne fail
%ifdef TEST_M2MF_COPY
    submit_dma 56
    cmp dword [0xa020], 0xa5a5a5a5
    jne fail
    cmp word [0xb06e], 0xffff
    jne fail
%ifdef TEST_M2MF_CONTEXT
    cmp dword [fs:esi+0x401000], 0x100
    jne fail
    cmp dword [fs:esi+0x401004], 0x20
    jne fail
    cmp dword [fs:esi+0x401008], 2
    jne fail
    cmp dword [fs:esi+0x40100c], 0x00110002
    jne fail
%ifdef TEST_NV10
    cmp dword [fs:esi+0x400770], 0x00050004
%else
    cmp dword [fs:esi+0x400760], 0x00050004
%endif
    jne fail
    mov dword [fs:esi+0x40100c], 0x00110001
%endif
%ifdef TEST_M2MF_PROTECTION
    mov dword [fs:esi+0x7146f4], 0x100
%endif
    submit_dma 64
%ifdef TEST_M2MF_PROTECTION
    cmp dword [0xa020], 0xa5a5a5a5
    jne fail
    cmp word [0xb06e], 0x4000
%else
    cmp dword [0xa020], 0xa5a51234
    jne fail
%ifdef TEST_M2MF_CONTEXT
    cmp dword [0xa024], 0xa5a5a5a5
%else
    cmp dword [0xa024], 0xa55678a5
%endif
    jne fail
    cmp word [0xb05e], 0x1234
    jne fail
    cmp word [0xb06e], 0
%endif
    jne fail
%endif
    ret
%endif

%ifdef TEST_CLIP_OBJECT
graphics_stage:
%ifdef TEST_NOTIFY_TIMESTAMP
    checkpoint 0x22, 'n'
%elifdef TEST_NOTIFY
    checkpoint 'W'
%else
    checkpoint 'U'
%endif
    call flat_pci_bars
    lea edi, [esi+0x710000]
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:edi+0xf8], 0x900d
    mov dword [fs:edi+0xfc], 0x8001147a
    mov dword [fs:edi+0x98], 0x9001
    mov dword [fs:edi+0x9c], 0x80001462
    mov dword [fs:edi+0x47a0], 0x19
    mov dword [fs:edi+0x4624], 0xf
%ifdef TEST_NOTIFY
    mov dword [fs:edi+0x4620], 0x05021003
    mov dword [fs:edi+0x4628], 0x0000a227
    mov word [0xa00e], 0x1234
    mov word [0xa05e], 0xffff
%else
    mov dword [fs:edi+0x4620], 0x21003
%endif

    mov dword [0x9000], 0x00046000
    mov dword [0x9004], 0x900d
    mov dword [0x9008], 0x00046180
    mov dword [0x900c], 0x9001
%ifdef TEST_NOTIFY
    mov dword [0x9010], 0x00046104
%ifdef TEST_NOTIFY_EVENT
    mov dword [0x9014], 1
%else
    mov dword [0x9014], 0
%endif
%ifdef TEST_NOTIFY_METHOD
    mov dword [0x9018], 0x00046300
    mov dword [0x901c], 0x00020001
%else
    mov dword [0x9018], 0x00046100
    mov dword [0x901c], 0
%endif
%else
    mov dword [0x9010], 0x00046300
    mov dword [0x9014], 0xffff0004
    mov dword [0x9018], 0x00046304
    mov dword [0x901c], 0x00030006
%endif
    xor eax, eax
    call fifo_enable
    pgraph_enable
%ifdef TEST_NOTIFY_TIMESTAMP
    mov dword [fs:esi+0x9200], 0
    mov dword [fs:esi+0x9400], 0x13579bc0
    mov dword [fs:esi+0x9410], 0x12345678
%endif
%ifdef TEST_NV10
    mov dword [fs:esi+0x400144], 0x10010000
%define NOTIFY_REGISTER 0x400718
%else
    mov dword [fs:esi+0x400170], 0x10010000
%define NOTIFY_REGISTER 0x400714
%endif
    mov [fs:esi+0x400720], eax
%ifdef TEST_NOTIFY
    submit_dma 24
    cmp word [0xa05e], 0xffff
    jne fail
    test dword [fs:esi+NOTIFY_REGISTER], 0x10000
    jz fail
    submit_dma 32
    cmp word [0xa05e], 0
    jne fail
    cmp word [0xa00e], 0x1234
    jne fail
%ifdef TEST_NOTIFY_EVENT
    cmp dword [fs:esi+NOTIFY_REGISTER], 0x100000
%else
    cmp dword [fs:esi+NOTIFY_REGISTER], 0
%endif
    jne fail
%ifdef TEST_NOTIFY_EVENT
    test dword [fs:esi+0x400100], 1
    jz fail
    cmp dword [fs:esi+0x400108], 1
    jne fail
%ifdef TEST_NOTIFY_METHOD
    cmp dword [fs:esi+0x400544], 1
    jne fail
%ifdef TEST_NV10
    cmp dword [fs:esi+0x400704], 0x00030300
%else
    cmp dword [fs:esi+0x400704], 0x00006300
%endif
    jne fail
    cmp dword [fs:esi+0x400708], 0x00020001
%else
%ifdef TEST_NV10
    cmp dword [fs:esi+0x400704], 0x00030100
%else
    cmp dword [fs:esi+0x400704], 0x00006100
%endif
    jne fail
    cmp dword [fs:esi+0x400708], 0
%endif
    jne fail
    mov dword [fs:esi+0x400100], 1
    cmp dword [fs:esi+0x400108], 0
    jne fail
%endif
    test dword [fs:esi+0x400100], 1
    jnz fail
%ifdef TEST_NOTIFY_TIMESTAMP
    cmp dword [0xa050], 0x13579bc0
    jne fail
    cmp dword [0xa054], 0x12345678
    jne fail
%endif
%else
    submit_dma 24
    test dword [fs:esi+0x400508], 0x10000000
    jz fail
    submit_dma 32
    test dword [fs:esi+0x400508], 0x10000000
    jnz fail
    cmp word [fs:edi+0x70], 16
    jne fail
    cmp dword [fs:esi+0x400164], 0x14620000
    jne fail
    lea ebx, [esi+0x40053c]
    cmp dword [fs:ebx], 4
    jne fail
    cmp dword [fs:ebx+4], 0xffff
    jne fail
    cmp dword [fs:ebx+8], 10
    jne fail
    cmp dword [fs:ebx+12], 2
    jne fail
%endif
    ret
%endif

%ifdef TEST_PATTERN_FORMATS
graphics_stage:
    checkpoint 'E'
    call flat_pci_bars
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:esi+0x7100e0], 0x900e
    mov dword [fs:esi+0x7100e4], 0x8001147b
    mov dword [fs:esi+0x7147b0], 0x44
    mov dword [0x9000], 0x00044000
    mov dword [0x9004], 0x900e
    mov dword [0x9008], 0x0004443c ; Y8 cells 60–63
    mov dword [0x900c], 0x71352906
    mov dword [0x9010], 0x00044500 ; R5G6B5 cells 0–1
    mov dword [0x9014], 0x001ff800
    mov dword [0x9018], 0x00044670 ; X1R5G5B5 cells 56–57
    mov dword [0x901c], 0x83e0fc00
    mov dword [0x9020], 0x000447d8 ; X8R8G8B8 cell 54
    mov dword [0x9024], 0xab123456
    xor eax, eax
    call fifo_enable
    pgraph_enable
    mov dword [fs:esi+0x400144], 0x10010000
    mov [fs:esi+0x400720], eax
    submit_dma 40
    cmp dword [fs:esi+0x4009f0], 0x00060606
    jne fail
    cmp dword [fs:esi+0x4009fc], 0x00717171
    jne fail
    cmp dword [fs:esi+0x400900], 0x00ff0000
    jne fail
    cmp dword [fs:esi+0x400904], 0x000000ff
    jne fail
    cmp dword [fs:esi+0x4009e0], 0x00ff0000
    jne fail
    cmp dword [fs:esi+0x4009e4], 0x0000ff00
    jne fail
    cmp dword [fs:esi+0x4009d8], 0x00123456
    jne fail
    ret
%endif

%ifdef TEST_PATTERN
graphics_stage:
    checkpoint 'E'
    call flat_pci_bars
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:esi+0x7100e0], 0x900e
    mov dword [fs:esi+0x7100e4], 0x8001147b
    mov dword [fs:esi+0x7147b0], 0x44
    mov dword [0x9000], 0x00044000
    mov dword [0x9004], 0x900e
    mov dword [0x9008], 0x00204300
    mov dword [0x900c], 1
    mov dword [0x9010], 1
    mov dword [0x9014], 2
    mov dword [0x9018], 2
    mov dword [0x901c], 0x10203040
    mov dword [0x9020], 0x50607080
    mov dword [0x9024], 0x01408010
    mov dword [0x9028], 0xaa553366
    xor eax, eax
    call fifo_enable
    pgraph_enable
    mov dword [fs:esi+0x400170], 0x10010000
    mov [fs:esi+0x400720], eax
    submit_dma 44
    cmp word [fs:edi+0x70], 36
    jne fail
    cmp word [fs:esi+0x7147b4], 0x0b01
    jne fail
    mov eax, [fs:esi+0x400710]
    and eax, 0x700000
    cmp eax, 0x700000
    jne fail
    cmp dword [fs:esi+0x400830], 0x000b0b00
    jne fail
    cmp dword [fs:esi+0x400810], 0x12
    jne fail
    cmp dword [fs:esi+0x400800], 0x10203040
    jne fail
    cmp dword [fs:esi+0x400804], 0x50607080
    jne fail
    cmp dword [fs:esi+0x400808], 0x80020108
    jne fail
    cmp dword [fs:esi+0x40080c], 0x55aacc66
    jne fail
    ret
%endif

%ifdef TEST_CTX_INSTANCE
graphics_stage:
    checkpoint 'O'
    call flat_pci_bars
    mov dword [fs:esi+0x4001fc], 0xffff1477
    cmp dword [fs:esi+0x4001fc], 0x1477
    jne fail
    mov dword [fs:esi+0x40016c], 0xffff1477
    cmp dword [fs:esi+0x40016c], 0x1477
    jne fail
    ret
%endif

%ifdef TEST_GRAPH_SOFTWARE
; PGRAPH's error for an invalid method: INTR bit 0 and NSTATUS PROTECTION_FAULT at bit 14 on the TNT family, INTR bit
; 20 and NSTATUS bit 26 on the GeForce family (envytools' nv04_pgraph_blowup).
%ifdef TEST_NV10
%define GRAPH_ERROR_INTR 0x100000
%define GRAPH_ERROR_STATUS 0x4000000
%else
%define GRAPH_ERROR_INTR 1
%define GRAPH_ERROR_STATUS 0x4000
%endif
graphics_stage:
%ifdef TEST_CELSIUS_SOFTWARE
    checkpoint '"', 'W'
%else
    checkpoint 'S'
%endif
    call flat_pci_bars
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:esi+0x710010], 0x9010
    mov dword [fs:esi+0x710014], 0x8001147d
    mov dword [fs:esi+0x7100f8], 0x900d
    mov dword [fs:esi+0x7100fc], 0x8001147a
%ifdef TEST_CELSIUS_SOFTWARE
    mov dword [fs:esi+0x7147d0], 0x56
%else
    mov dword [fs:esi+0x7147d0], 0x5f
%endif
    mov dword [fs:esi+0x7147a0], 0x19
    mov dword [0x9000], 0x0004a000
    mov dword [0x9004], 0x9010
%ifdef TEST_CELSIUS_SOFTWARE
    mov dword [0x9008], (0x0004a000 | TEST_CELSIUS_SOFTWARE)
    mov dword [0x900c], 0x3f800000
%else
    mov dword [0x9008], 0x0004a188
    mov dword [0x900c], 0x900d
%endif
    mov dword [0x9010], 0x0004a100
    mov dword [0x9014], 0
    xor eax, eax
    call fifo_enable
    ; DEBUG_3 stays at its reset value, so on the GeForce family 5Fh's clip bind is an invalid method, as on the TNT.
    mov dword [fs:esi+0x200], 0x1100
%ifdef TEST_NV10
    mov dword [fs:esi+0x400144], 0x10010000
%else
    mov dword [fs:esi+0x400170], 0x10010000
%endif
    mov [fs:esi+0x400720], eax
    mov dword [fs:esi+0x400140], GRAPH_ERROR_INTR
    submit_dma 24
    cmp dword [fs:esi+0x400100], GRAPH_ERROR_INTR
    jne fail
    cmp dword [fs:esi+0x400104], GRAPH_ERROR_STATUS
    jne fail
    cmp dword [fs:esi+0x400108], 0x40
    jne fail
%ifdef TEST_CELSIUS_SOFTWARE
    cmp dword [fs:esi+0x400704], (0x50000 | TEST_CELSIUS_SOFTWARE)
    jne fail
    cmp dword [fs:esi+0x400708], 0x3f800000
    jne fail
    cmp dword [fs:esi+0x400158], 0x147d
%elifdef TEST_NV10
    cmp dword [fs:esi+0x400704], 0x50188
    jne fail
    cmp dword [fs:esi+0x400708], 0x147a
    jne fail
    cmp dword [fs:esi+0x400158], 0x147d
%else
    cmp dword [fs:esi+0x400704], 0xa188
    jne fail
    cmp dword [fs:esi+0x400708], 0x147a
    jne fail
    cmp dword [fs:esi+0x40016c], 0x147d
%endif
    jne fail
    cmp word [fs:edi+0x70], 8
    jne fail
    test word [fs:esi+0x100], 0x1000
    jz fail
    mov dword [fs:esi+0x400100], GRAPH_ERROR_INTR
    cmp dword [fs:esi+0x400108], 0
    jne fail
    cmp word [fs:edi+0x70], 8
    jne fail
    mov dword [fs:esi+0x400720], 1
    cmp word [fs:edi+0x70], 12
    jne fail
    ret
%endif

%ifdef TEST_GDI_SETUP
graphics_stage:
    checkpoint 'k'
    call flat_pci_bars
    lea edi, [esi+0x710000]
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:edi+0x18], 0x9011
    mov dword [fs:edi+0x1c], 0x8001147e
    mov dword [fs:edi+0xd8], 0x9009
    mov dword [fs:edi+0xdc], 0x80001473
    mov dword [fs:edi+0x47e0], 0x4a
    mov dword [fs:edi+0x47e8], 0x43210000
    mov dword [fs:edi+0x4730], 0x303d
    mov dword [0x9000], 0x00048000
    mov dword [0x9004], 0x9011
    mov dword [0x9008], 0x00048184
    mov dword [0x900c], 0x9009
    mov dword [0x9010], 0x00088300
    mov dword [0x9014], 1
    mov dword [0x9018], 2
    mov dword [0x901c], 0x000482fc
    mov dword [0x9020], 1
    xor eax, eax
    call fifo_enable
    pgraph_enable
    mov dword [fs:esi+0x400170], 0x10010000
    mov [fs:esi+0x400720], eax
    submit_dma 28
    cmp word [fs:edi+0x70], 16
    jne fail
    cmp dword [fs:esi+0x7147e8], 0x43211473
    jne fail
    cmp dword [fs:esi+0x400168], 0x43211473
    jne fail
    cmp dword [fs:esi+0x400164], 0x0c02
    jne fail
    submit_dma 36
    cmp dword [fs:esi+0x400108], 0x40
    jne fail
    cmp dword [fs:esi+0x400704], 0x82fc
    jne fail
    cmp dword [fs:esi+0x400708], 1
    jne fail
    ret
%endif

%ifdef TEST_NV10_LINE_SURFACE
graphics_stage:
%ifdef TEST_NV10_TRI_SETUP
    checkpoint '"', 'T'
%else
    checkpoint '"', 'L'
%endif
    call flat_pci_bars
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:esi+0x7100c8], 0x900b
    mov dword [fs:esi+0x7100cc], 0x80011478
    mov dword [fs:esi+0x7100f8], 0x900d
    mov dword [fs:esi+0x7100fc], 0x8001147a
    mov dword [fs:esi+0x7147a0], 0x62
    mov dword [0x9000], 0x0004c000
    mov dword [0x9004], 0x900b
    mov dword [0x9008], 0x0004c198
    mov dword [0x900c], 0x900d
%ifdef TEST_NV10_TRI_SETUP
    mov dword [fs:esi+0x714780], 0x5d
    mov dword [fs:esi+0x710018], 0x9011
    mov dword [fs:esi+0x71001c], 0x8001147e
    mov dword [fs:esi+0x7147e0], 0x19
    mov dword [0x9010], 0x0004c184
    mov dword [0x9014], 0x9011
    mov dword [0x9018], 0x0008c2fc
    mov dword [0x901c], 1
    mov dword [0x9020], 3
%else
    mov dword [fs:esi+0x714780], 0x5c
%endif
    xor eax, eax
    call fifo_enable
    pgraph_enable
    mov dword [fs:esi+0x400144], 0x10010000
    mov [fs:esi+0x400720], eax
%ifdef TEST_NV10_TRI_SETUP
    submit_dma 36
    cmp dword [fs:esi+0x714780], 0x0200a05d
    jne fail
    cmp dword [fs:esi+0x714784], 0xe00
%else
    submit_dma 16
    cmp dword [fs:esi+0x714780], 0x0200005c
%endif
    jne fail
    test dword [fs:esi+0x400100], 1
    jnz fail
    ret
%endif

%ifdef TEST_2D_SETUP
%if TEST_2D_SETUP == 0x57
    %define COLOR_METHOD 0x300
%elif TEST_2D_SETUP == 0x5c
    %define CLIP_METHOD 0x184
    %define COLOR_METHOD 0x300
    %define COLOR_FORMAT 0x900
%elif TEST_2D_SETUP == 0x5e
    %define CLIP_METHOD 0x198
    %define COLOR_METHOD 0x300
    %define COLOR_FORMAT 0x900
%elif TEST_2D_SETUP == 0x60
    %define CLIP_METHOD 0x18c
    %define COLOR_METHOD 0x3e8
    %define COLOR_FORMAT 0x600
%elif TEST_2D_SETUP == 0x61 || TEST_2D_SETUP == 0x76 || TEST_2D_SETUP == 0x77
    %define CLIP_METHOD 0x188
    %define COLOR_METHOD 0x300
    %if TEST_2D_SETUP == 0x77
        %define COLOR_FORMAT 0x700
    %else
        %define COLOR_FORMAT 0x600
    %endif
%endif
graphics_stage:
    checkpoint 'r'
    call flat_pci_bars
    lea edi, [esi+0x710000]
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:edi+0xc8], 0x900b
    mov dword [fs:edi+0xcc], 0x80011478
    mov dword [fs:edi+0xf8], 0x900d
    mov dword [fs:edi+0xfc], 0x8001147a
    mov dword [fs:edi+0x4780], TEST_2D_SETUP
%if TEST_2D_SETUP == 0x76 || TEST_2D_SETUP == 0x77
    mov dword [fs:edi+0x47a0], 0x44
%elif TEST_2D_SETUP == 0x5e
    mov dword [fs:edi+0x47a0], 0x42
%else
    mov dword [fs:edi+0x47a0], 0x19
%endif
    mov dword [0x9000], 0x0004c000
    mov dword [0x9004], 0x900b
%if TEST_2D_SETUP == 0x57
    mov dword [0x9008], 0x0008c300
    mov dword [0x900c], 1
    mov dword [0x9010], 0x12345678
%else
    mov dword [0x9008], 0x0004c000 | CLIP_METHOD
    mov dword [0x900c], 0x900d
    mov dword [0x9010], 0x0004c000 | COLOR_METHOD
    mov dword [0x9014], 2
%if TEST_2D_SETUP == 0x60 || TEST_2D_SETUP == 0x77
    mov dword [fs:edi+0xd0], 0x9008
    mov dword [fs:edi+0xd4], 0x8000146f
    mov dword [fs:edi+0x46f0], 0x3002
    mov dword [0x9018], 0x0004c184
    mov dword [0x901c], 0x9008
%endif
%if TEST_2D_SETUP == 0x60
    mov dword [0x9020], 0x0004c3e0
    mov dword [0x9024], 1
%elif TEST_2D_SETUP == 0x76
    mov dword [0x9018], 0x0004c2f8
    mov dword [0x901c], 1
%elif TEST_2D_SETUP == 0x77
    mov dword [0x9020], 0x0004c2fc
    mov dword [0x9024], 1
%elif TEST_2D_SETUP == 0x5e
    mov dword [0x9018], 0x0004c2fc
    mov dword [0x901c], 3
%endif
%endif
    xor eax, eax
    call fifo_enable
    pgraph_enable
    mov dword [fs:esi+0x400170], 0x10010000
    mov [fs:esi+0x400720], eax
%if TEST_2D_SETUP == 0x57
    submit_dma 20
    cmp dword [fs:esi+0x400164], 0x00000b00
    jne fail
    cmp dword [fs:esi+0x400830], 0x0b000000
    jne fail
    cmp dword [fs:esi+0x400814], 0x12345678
    jne fail
%else
    submit_dma 24
    cmp dword [fs:esi+0x400108], 0x40
    jne fail
    cmp dword [fs:esi+0x400704], 0xc000 | CLIP_METHOD
    jne fail
    mov dword [fs:esi+0x400100], 1
    mov dword [fs:esi+0x400720], 1
    cmp word [fs:edi+0x70], 12
    jne fail
    cmp dword [fs:esi+0x400164], COLOR_FORMAT
    jne fail
%if TEST_2D_SETUP == 0x5e
    submit_dma 32
    cmp dword [fs:esi+0x400108], 0x40
    jne fail
    cmp dword [fs:esi+0x400704], 0xc2fc
    jne fail
%endif
%if TEST_2D_SETUP == 0x60
    submit_dma 32
    cmp word [fs:esi+0x400168], 0x146f
    jne fail
    submit_dma 40
    cmp dword [fs:esi+0x400108], 0x40
    jne fail
    cmp dword [fs:esi+0x400704], 0xc3e0
    jne fail
%endif
%endif
    ret
%endif

%ifdef TEST_ROP
graphics_stage:
    checkpoint 'p'
    call flat_pci_bars
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:esi+0x7100e8], 0x900f
    mov dword [fs:esi+0x7100ec], 0x8001147c
    mov dword [fs:esi+0x7147c0], 0x43
    mov dword [0x9000], 0x00040000
    mov dword [0x9004], 0x900f
    mov dword [0x9008], 0x00040300
    mov dword [0x900c], 0x123400cc
    xor eax, eax
    call fifo_enable
    pgraph_enable
    mov dword [fs:esi+0x400170], 0x10010000
    mov [fs:esi+0x400720], eax
    submit_dma 16
    cmp word [fs:edi+0x70], 8
    jne fail
    cmp dword [fs:esi+0x400604], 0xcc
    jne fail
    ret
%endif

%ifdef TEST_NV10
%ifdef TEST_CPU_UPLOAD
%define TEST_NV10_UPLOAD 1
%elifdef TEST_INDEXED_UPLOAD
%define TEST_NV10_UPLOAD 1
%endif
%endif

%ifdef TEST_NV10
%ifdef TEST_BLIT
%define BLIT_LINK 0
%define BLIT_POSITION 0x9038
%else
%define BLIT_POSITION 0x9030
%endif
%else
%define BLIT_LINK 0x01000000
%define BLIT_POSITION 0x9030
%endif

%ifdef TEST_DRAW_565
graphics_stage:
%ifdef TEST_CPU_UPLOAD
%if IFC_CLASS == 0x8a
    checkpoint '"', 'H'
%elifdef TEST_NATIVE_IFC
    checkpoint '"', 'I'
%elifdef TEST_CPU_UPLOAD_ROP
    checkpoint 'h'
%else
    checkpoint 'i'
%endif
%elifdef TEST_INDEXED_UPLOAD
    checkpoint 'l'
%elifdef TEST_CLIPPED_RECT
    checkpoint 'b'
%elifdef TEST_GDI_MONO
    checkpoint 'm'
%elifdef TEST_GDI_MASK
%ifdef TEST_GDI_PATTERN_MASK
    checkpoint 'g'
%else
    checkpoint 'e'
%endif
%elifdef TEST_BLIT
%ifdef TEST_TILED_BLIT
    checkpoint '"', 'V'
%elifdef TEST_BLIT_CHROMA
    checkpoint '"', 'k'
%elifdef TEST_BLIT_XOR
    checkpoint 'x'
%elifdef TEST_BLIT_Y16
    checkpoint 'o'
%else
    checkpoint 'v'
%endif
%elifdef TEST_PATTERN_FILL
    checkpoint 't'
%elifdef TEST_COLOR_PATTERN
    checkpoint 'a'
%elifdef TEST_CLEAR_DEPTH
%ifdef TEST_PGRAPH_TIMING
    checkpoint '"', 'z'
%else
    checkpoint '7'
%endif
%elifdef TEST_FILL_Y32
    checkpoint '9'
%elifdef TEST_DRAW_RECT
    checkpoint '6'
%elifdef TEST_GDI_CLEAR_32
    checkpoint '-'
%elifdef TEST_NV10_TRI_DRAW
    checkpoint '"', 'R'
%else
    checkpoint 'f'
%endif
    call flat_pci_bars
    mov edx, edi
    lea edi, [esi+0x710000]
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:edi+0xc0], 0x900a
    mov dword [fs:edi+0xc4], 0x80011477
    mov dword [fs:edi+0xd8], 0x9009
    mov dword [fs:edi+0xdc], 0x80001473
    mov dword [fs:edi+0x18], 0x9011
    mov dword [fs:edi+0x1c], 0x8001147e
%ifdef TEST_NV10_SOLID_RECT
    mov dword [fs:edi+0x4770], 0x62
%elifdef TEST_NV10_TRI_DRAW
    mov dword [fs:edi+0x4770], 0x62
%elifdef TEST_NV10_DEPTH_CLEAR
    mov dword [fs:edi+0x4770], 0x62
%elifdef TEST_IFC_Y32
    mov dword [fs:edi+0x4770], 0x62
%elifdef TEST_GDI_CLEAR_DEPTH
    mov dword [fs:edi+0x4770], 0x62
%elifdef TEST_GDI_RGB888_TO_565
    mov dword [fs:edi+0x4770], 0x62
%else
    mov dword [fs:edi+0x4770], 0x42
%endif
    mov dword [fs:edi+0x4730], 0x303d
%ifdef TEST_GDI_TILED_DEPTH
    mov dword [fs:edi+0x4734], 0x3fff
%else
    mov dword [fs:edi+0x4734], 0xfff
%endif
    mov dword [fs:edi+0x4738], 3
%ifdef TEST_CPU_UPLOAD
%ifdef TEST_NATIVE_IFC
%ifdef TEST_IFC_PREMULT
    mov dword [fs:edi+0x47e0], (0x40000000 | IFC_CLASS)
    mov dword [fs:esi+0x40060c], 0xff80ff40
%else
    mov dword [fs:edi+0x47e0], IFC_CLASS
%endif
%elifdef TEST_NV10_UPLOAD
    mov dword [fs:edi+0x47e0], 0x00008061
%else
    mov dword [fs:edi+0x47e0], 0x01008061
%endif
%ifndef TEST_NATIVE_IFC
    mov dword [fs:edi+0x47e4], 0x0a00
%endif
%elifdef TEST_INDEXED_UPLOAD
%ifdef TEST_NV10
    mov dword [fs:edi+0x47e0], 0x00008064
%else
    mov dword [fs:edi+0x47e0], 0x01008060
%endif
    mov dword [fs:edi+0x47e4], 0x0e00
    mov dword [fs:edi+0x47e8], 0x1473
    mov dword [fs:edx+0x100], 0x00ff0000
    mov dword [fs:edx+0x104], 0x0000ff00
    mov dword [fs:edx+0x108], 0x000000ff
    mov dword [fs:edx+0x10c], 0x00ffffff
    mov dword [fs:edx+0x28], 0xa5a5a5a5
%ifdef TEST_INDEX4
    mov dword [fs:edx+0x30], 0xa5a5a5a5
%endif
%elifdef TEST_BLIT
%ifdef TEST_TILED_BLIT
    mov dword [fs:edi+0x47e0], 0x0000805f
%elifdef TEST_BLIT_CHROMA
    mov dword [fs:edi+0x47e0], (BLIT_LINK | 0x0000905f)
%elifdef TEST_BLIT_Y16
    mov dword [fs:edi+0x47e0], (BLIT_LINK | 0x0001a05f)
%else
    mov dword [fs:edi+0x47e0], (BLIT_LINK | 0x0000a05f)
%endif
%elifdef TEST_NV10_TRI_DRAW
    mov dword [fs:edi+0x47e0], 0x0001805d
    mov dword [fs:edi+0x47e4], 0x0c00
%elifdef TEST_DRAW_RECT
%ifdef TEST_FILL_Y32_ROP
%ifdef TEST_NV10_DEPTH_CLEAR
    mov dword [fs:edi+0x47e0], 0x0000805e
%else
    mov dword [fs:edi+0x47e0], 0x0100805e
%endif
%elifdef TEST_NV10_DEPTH_CLEAR
    mov dword [fs:edi+0x47e0], 0x0001805e
%else
    mov dword [fs:edi+0x47e0], 0x0101805e
%endif
%elifdef TEST_GDI_CLEAR_32
    mov dword [fs:edi+0x47e0], 0x0100804a
    mov dword [fs:edi+0x47e4], 0x0e01
%elifdef TEST_GDI_CLEAR_DEPTH
    mov dword [fs:edi+0x47e0], 0x0201804a
    mov dword [fs:edi+0x47e4], 0x0c01
%elifdef TEST_GDI_RGB888_TO_565
    mov dword [fs:edi+0x47e0], 0x0201804a
    mov dword [fs:edi+0x47e4], 0x0e01
%else
%ifdef TEST_NV10_SOLID_RECT
    mov dword [fs:edi+0x47e0], 0x0000804a
%else
    mov dword [fs:edi+0x47e0], 0x0100804a
%endif
    mov dword [fs:edi+0x47e4], 0x0c01
%endif

    mov dword [fs:edx+0x20], 0xa5a5a5a5
    mov dword [fs:edx+0x24], 0xa5a5a5a5
    mov dword [fs:edx+0x40], 0xa5a5a5a5
    mov dword [fs:edx+0x44], 0xa5a5a5a5
%ifdef TEST_FILL_Y32
    mov dword [fs:edx+0x48], 0xa5a5a5a5
%endif
%ifdef TEST_BLIT
    mov dword [fs:edx], 0x00020001
    mov dword [fs:edx+4], 0x00040003
    mov dword [fs:edx+0x20], 0x00060005
    mov dword [fs:edx+0x24], 0x00080007
    mov dword [fs:esi+0x400544], 3
    mov dword [fs:esi+0x400548], 3
%endif
    mov dword [0x9000], 0x00042000
    mov dword [0x9004], 0x900a
    mov dword [0x9008], 0x00082184
    mov dword [0x900c], 0x9009
    mov dword [0x9010], 0x9009
    mov dword [0x9014], 0x00102300
%ifdef TEST_CLEAR_DEPTH
    mov dword [0x9018], 5
%elifdef TEST_BLIT_Y16
    mov dword [0x9018], 5
%elifdef TEST_GDI_CLEAR_DEPTH
    mov dword [0x9018], 5
%elifdef TEST_FILL_Y32
    mov dword [0x9018], 0xb
%elifdef TEST_IFC_Y32
%ifdef TEST_IFC_PREMULT
    mov dword [0x9018], 0xa
%else
    mov dword [0x9018], 0xb
%endif
%elifdef TEST_GDI_CLEAR_32
    mov dword [0x9018], 6
%else
    mov dword [0x9018], 4
%endif
%ifdef TEST_NV10_SOLID_RECT
    mov dword [0x901c], 0x00400040
    mov dword [fs:edx+0x80], 0xa5a5a5a5
    mov dword [fs:edx+0x84], 0xa5a5a5a5
%elifdef TEST_NV10_TRI_DRAW
    mov dword [0x901c], 0x00400040
    mov dword [fs:edx+0x48], 0xa5a5a5a5
    mov dword [fs:edx+0x80], 0xa5a5a5a5
    mov dword [fs:edx+0x84], 0xa5a5a5a5
    mov dword [fs:edx+0xc0], 0xa5a5a5a5
    mov dword [fs:edx+0x100], 0xa5a5a5a5
%elifdef TEST_GDI_TILED_DEPTH
    mov dword [0x901c], 0x06000600
%elifdef TEST_GDI_CLEAR_DEPTH
    mov dword [0x901c], 0x00400040
    mov dword [fs:edx+0x84], 0xa5a5a5a5
%elifdef TEST_GDI_RGB888_TO_565
    mov dword [0x901c], 0x00400040
    mov dword [fs:edx+0x84], 0xa5a5a5a5
%elifdef TEST_IFC_Y32
    mov dword [0x901c], 0x00400040
%ifdef TEST_IFC_PREMULT
    mov dword [fs:edx+0x44], 0x00402010
%endif
    mov dword [fs:edx+0x48], 0xa5a5a5a5
%elifdef TEST_NV10_DEPTH_CLEAR
    mov dword [0x901c], 0x00400040
    mov dword [fs:edx+0x80], 0xa5a5a5a5
    mov dword [fs:edx+0x84], 0xa5a5a5a5
%else
    mov dword [0x901c], 0x00200020
%endif
    mov dword [0x9020], 0
    mov dword [0x9024], 0
    mov dword [0x9028], 0x00048000
    mov dword [0x902c], 0x9011
%ifdef TEST_NV10_SOLID_RECT
    mov dword [0x9030], 0x00048198
    mov dword [0x9034], 0x900a
    mov dword [0x9038], 0x000c83fc
    mov dword [0x903c], 0x1234
    mov dword [0x9040], 0x00010001
    mov dword [0x9044], 0x00020001
%elifdef TEST_NV10_TRI_DRAW
    mov dword [0x9030], 0x00048198
    mov dword [0x9034], 0x900a
    mov dword [0x9038], 0x00048304
    mov dword [0x903c], 0x1234
    mov dword [0x9040], 0x000c8310
    mov dword [0x9044], 0x00010001
    mov dword [0x9048], 0x00010004
    mov dword [0x904c], 0x00040001
%ifdef TEST_NV10_TRI_MESH
    mov dword [0x9050], 0x00048400
    mov dword [0x9054], 0x00040004
    mov word [fs:edx+0xc6], 0xa5a5
%endif
%elifdef TEST_CPU_UPLOAD
%ifdef TEST_NATIVE_IFC
%define UPLOAD_START 0x9050
    mov dword [0x9030], 0x00048180
    mov dword [0x9034], 0x9009
    mov dword [0x9038], 0x0004819c
    mov dword [0x903c], 0x900a
    mov dword [0x9040], 0x000c82f8
    mov dword [0x9044], 1
%ifdef TEST_IFC_PREMULT
    mov dword [0x9048], 5
%else
    mov dword [0x9048], 1
%endif
%ifdef TEST_IFC_Y32
    mov dword [0x904c], 4
%else
    mov dword [0x904c], 1
%endif
%elifdef TEST_NV10_UPLOAD
%define UPLOAD_START 0x9040
    mov dword [0x9030], 0x0004819c
    mov dword [0x9034], 0x900a
%else
%define UPLOAD_START 0x9038
%endif
%ifndef TEST_NATIVE_IFC
    mov dword [UPLOAD_START - 8], 0x00048180
    mov dword [UPLOAD_START - 4], 0x9009
%endif
    mov dword [UPLOAD_START + 0], 0x000c8304
    mov dword [UPLOAD_START + 4], 0x00010001
%ifdef TEST_IFC_Y32
    mov dword [UPLOAD_START + 8], 0x00010001
    mov dword [UPLOAD_START + 12], 0x00010001
%ifdef TEST_IFC_PREMULT
    mov dword [UPLOAD_START + 16], 0x00088400
    mov dword [UPLOAD_START + 20], 0x80402010
    mov dword [UPLOAD_START + 24], 0xffffffff
%else
    mov dword [UPLOAD_START + 16], 0x00048400
    mov dword [UPLOAD_START + 20], 0x81234567
%endif
%else
    mov dword [UPLOAD_START + 8], 0x00020002
    mov dword [UPLOAD_START + 12], 0x00020002
    mov dword [UPLOAD_START + 16], 0x00088400
    mov dword [UPLOAD_START + 20], 0x23451234
    mov dword [UPLOAD_START + 24], 0x45673456
%endif
%elifdef TEST_INDEXED_UPLOAD
%ifdef TEST_NV10_UPLOAD
%define UPLOAD_START 0x9038
    mov dword [0x9030], 0x000481a0
    mov dword [0x9034], 0x900a
%else
%define UPLOAD_START 0x9030
%endif
    mov dword [UPLOAD_START + 0], 0x001483ec
    mov dword [UPLOAD_START + 8], 0x100
    mov dword [UPLOAD_START + 12], 0x00010001
    mov dword [UPLOAD_START + 24], 0x00048400
%ifdef TEST_INDEX4
    checkpoint 'n'
    mov dword [UPLOAD_START + 4], 1
    mov dword [UPLOAD_START + 16], 0x00010008
    mov dword [UPLOAD_START + 20], 0x00010008
    mov dword [UPLOAD_START + 28], 0x10321032
%else
    mov dword [UPLOAD_START + 4], 0
    mov dword [UPLOAD_START + 16], 0x00010004
    mov dword [UPLOAD_START + 20], 0x00010004
    mov dword [UPLOAD_START + 28], 0x00010203
%endif
%elifdef TEST_CLIPPED_RECT
    mov dword [0x9030], 0x001485f4
%ifdef TEST_GDI_TILED_DEPTH
    mov dword [0x9034], 0x0000007f
    mov dword [0x9038], 0x00010081
    mov dword [0x903c], 0x1234
    mov dword [0x9040], 0x0000007e
    mov dword [0x9044], 0x00010082
%else
    mov dword [0x9034], 0x00010002
%ifdef TEST_GDI_RGB888_TO_565
    mov dword [0x9038], 0x00020003
    mov dword [0x903c], 0x00f88408
%else
%ifdef TEST_GDI_CLEAR_DEPTH
    mov dword [0x9038], 0x00020003
%else
    mov dword [0x9038], 0x00030003
%endif
    mov dword [0x903c], 0x1234
%endif
    mov dword [0x9040], 0x00010001
    mov dword [0x9044], 0x00030004
%endif
%elifdef TEST_GDI_MONO
    mov dword [0x9030], 0x000c8ff4
    mov dword [0x9034], 0x00000000
    mov dword [0x9038], 0x00040004
    mov dword [0x903c], 0x1234
    mov dword [0x9040], 0x000887f8
    mov dword [0x9044], 0x00020002
    mov dword [0x9048], 0x00010001
    mov dword [0x904c], 0x00048800
    mov dword [0x9050], 0x00000090
%elifdef TEST_GDI_MASK
    mov dword [0x9030], 0x001c8be4
    mov dword [0x9034], 0
    mov dword [0x9038], 0x00040004
    mov dword [0x903c], 0
    mov dword [0x9040], 0xffff
    mov dword [0x9044], 0x00010002
    mov dword [0x9048], 0x00010002
    mov dword [0x904c], 0x00010001
    mov dword [0x9050], 0x00048c00
    mov dword [0x9054], 0x80
%elifdef TEST_BLIT
%ifdef TEST_NV10
    mov dword [0x9030], 0x0004819c
    mov dword [0x9034], 0x900a
%endif
    mov dword [BLIT_POSITION], 0x000c8300
    mov dword [BLIT_POSITION + 4], 0
%ifdef TEST_TILED_BLIT
    mov dword [BLIT_POSITION + 8], 0
    mov dword [BLIT_POSITION + 12], 0x00010012
    mov dword [0x901c], 0x06000600
    mov dword [0x9020], 0x00e0
    mov dword [0x9024], 0x05e0
    mov dword [fs:edx+0x00e0], 0x23451234
    mov dword [fs:edx+0x1000], 0x45673456
    mov dword [fs:edx+0x52e0], 0x55555555
    mov dword [fs:edx+0x0300], 0x55555555
    mov dword [fs:edx+0x0304], 0x55555555
    mov dword [fs:esi+0x100200], 0x08b11110
    mov dword [fs:esi+0x400b08], 0x600
    mov dword [fs:esi+0x400b04], 0x7fff
    mov dword [fs:esi+0x400b00], 0x80000000
%elifdef TEST_BLIT_CHROMA
    mov dword [BLIT_POSITION + 8], 0x00010000
    mov dword [BLIT_POSITION + 12], 0x00010002
    mov dword [fs:esi+0x400814], 0xff000001
    mov dword [fs:esi+0x400830], 0x0b000000
%else
    mov dword [BLIT_POSITION + 8], 0x00010001
    mov dword [BLIT_POSITION + 12], 0x00020003
%endif
%elifdef TEST_DRAW_RECT
%ifdef TEST_NV10_DEPTH_CLEAR
%define RECT_START 0x9038
    mov dword [0x9030], 0x00048198
    mov dword [0x9034], 0x900a
%else
%define RECT_START 0x9030
%endif
    mov dword [RECT_START + 0], 0x00088300
%ifdef TEST_FILL_Y32_ROP
    mov dword [RECT_START + 4], 1
%elifdef TEST_FILL_Y32
    mov dword [RECT_START + 4], 3
%else
    mov dword [RECT_START + 4], 1
%endif
    mov dword [RECT_START + 8], 0x1234
%ifdef TEST_FILL_Y32_PATTERN_ROP
    mov dword [RECT_START + 8], 0
%endif
    mov dword [RECT_START + 12], 0x00088400
%ifdef TEST_FILL_Y32_ROP
%ifdef TEST_NV10_DEPTH_CLEAR
    mov dword [RECT_START + 16], 0x00010001
%else
    mov dword [RECT_START + 16], 0x00020001
%endif
    mov dword [RECT_START + 20], 0x00010001
%else
    mov dword [RECT_START + 16], 0x00020001
%ifdef TEST_FILL_Y32
    mov dword [RECT_START + 20], 0x00010001
    mov dword [RECT_START + 24], 0x00048304
    mov dword [RECT_START + 28], 0x00002c80
    mov dword [RECT_START + 32], 0x00088400
    mov dword [RECT_START + 36], 8
    mov dword [RECT_START + 40], 0x00010001
%else
    mov dword [RECT_START + 20], 0x00010002
%endif
%endif
%ifdef TEST_PGRAPH_TIMING
    mov dword [RECT_START + 16], 0
    mov dword [RECT_START + 20], 0x00200020
    mov dword [fs:esi+0x680500], 0x0001a009
    mov dword [fs:esi+0x680504], 0x00007b0a
%endif
%else
    mov dword [0x9030], 0x000c83fc
    mov dword [0x9034], 0x1234
    mov dword [0x9038], 0x00010001
    mov dword [0x903c], 0x00020002
%endif
%ifdef TEST_COLOR_PATTERN
    mov dword [fs:edi+0xe0], 0x900e
    mov dword [fs:edi+0xe4], 0x8001147b
    mov dword [fs:edi+0x47b0], 0x44
    mov dword [0x9030], 0x00044000
    mov dword [0x9034], 0x900e
    mov dword [0x9038], 0x0004430c
    mov dword [0x903c], 2
    mov dword [0x9040], 0x00084510
    mov dword [0x9044], 0x001f0000
    mov dword [0x9048], 0x0000f800
    mov dword [0x904c], 0x00084520
    mov dword [0x9050], 0x07e00000
    mov dword [0x9054], 0x0000ffff
    mov dword [0x9058], 0x000c83fc
    mov dword [0x905c], 0
    mov dword [0x9060], 0x00010001
    mov dword [0x9064], 0x00020002
%endif
    xor eax, eax
    call fifo_enable
    pgraph_enable
%ifdef TEST_NV10
    mov dword [fs:esi+0x400144], 0x10010000
%else
    mov dword [fs:esi+0x400170], 0x10010000
%endif
    mov [fs:esi+0x400720], eax
%ifdef TEST_PATTERN_FILL
    mov dword [fs:esi+0x400604], 0xf0
    mov dword [fs:esi+0x400800], 0x1234
    mov dword [fs:esi+0x400804], 0x5678
    mov dword [fs:esi+0x400808], 0x00000204
%elifdef TEST_COLOR_PATTERN
    mov dword [fs:esi+0x400604], 0xf0
%elifdef TEST_GDI_MASK
%ifdef TEST_GDI_PATTERN_MASK
    mov dword [fs:esi+0x400604], 0xb8
    mov dword [fs:esi+0x400800], 0x1234
    mov dword [fs:esi+0x400804], 0x1234
%else
    mov dword [fs:esi+0x400604], 0x88
%endif
%elifdef TEST_BLIT_XOR
    mov dword [fs:esi+0x400604], 0x66
%elifdef TEST_CPU_UPLOAD_ROP
    mov dword [fs:esi+0x400604], 0x88
%elifdef TEST_GDI_CLEAR_32
    mov dword [fs:esi+0x400604], 0
    mov dword [fs:edx+0x28], 0xa5a5a5a5
    mov dword [fs:edx+0x48], 0xa5a5a5a5
    mov dword [fs:edx+0x2c], 0xa5a5a5a5
%elifdef TEST_FILL_Y32_ROP
%ifdef TEST_FILL_Y32_PATTERN_ROP
    mov dword [fs:esi+0x400604], 0xca
    mov dword [fs:esi+0x400800], 0x00ff00ff
%else
    mov dword [fs:esi+0x400604], 0
%endif
%else
    mov dword [fs:esi+0x400604], 0xcc
%endif
%ifdef TEST_CPU_UPLOAD
%if IFC_CLASS == 0x8a
    submit_dma UPLOAD_START + 24 - 0x9000
    cmp dword [fs:edx+0x20], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x24], 0xa5a5a5a5
    jne fail
%endif
%ifdef TEST_IFC_Y32
%ifdef TEST_IFC_PREMULT
    cmp dword [fs:edx+0x44], 0x00402010
    jne fail
    submit_dma UPLOAD_START + 28 - 0x9000
%else
    submit_dma UPLOAD_START + 24 - 0x9000
%endif
    cmp dword [fs:esi+0x7147e4], 0x14730d00
    jne fail
    cmp dword [fs:edx+0x40], 0xa5a5a5a5
    jne fail
%ifdef TEST_IFC_PREMULT
    cmp dword [fs:edx+0x44], 0x8040300c
%else
    cmp dword [fs:edx+0x44], 0x81234567
%endif
    jne fail
    cmp dword [fs:edx+0x48], 0xa5a5a5a5
    jne fail
%else
    submit_dma UPLOAD_START + 28 - 0x9000
    cmp dword [fs:esi+0x7147e4], 0x14730a00
    jne fail
%ifdef TEST_CPU_UPLOAD_ROP
    cmp dword [fs:edx+0x20], 0x0024a5a5
    jne fail
    cmp dword [fs:edx+0x24], 0xa5a52105
    jne fail
    cmp dword [fs:edx+0x40], 0x2404a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a50525
    jne fail
%else
    cmp dword [fs:edx+0x20], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x24], 0xa5a52345
    jne fail
    cmp dword [fs:edx+0x40], 0x3456a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a54567
    jne fail
%endif
%endif
%elifdef TEST_INDEXED_UPLOAD
    submit_dma UPLOAD_START + 32 - 0x9000
    cmp dword [fs:edx+0x20], 0xffffa5a5
    jne fail
    cmp dword [fs:edx+0x24], 0x07e0001f
    jne fail
%ifdef TEST_INDEX4
    cmp dword [fs:edx+0x28], 0xfffff800
    jne fail
    cmp dword [fs:edx+0x2c], 0x07e0001f
    jne fail
    cmp dword [fs:edx+0x30], 0xa5a5f800
    jne fail
%else
    cmp dword [fs:edx+0x28], 0xa5a5f800
    jne fail
%endif
    cmp dword [fs:edx+0x40], 0xa5a5a5a5
    jne fail
%elifdef TEST_CLIPPED_RECT
%ifdef TEST_GDI_TILED_DEPTH
    mov dword [fs:esi+0x100200], 0x08b11110
    mov dword [fs:esi+0x400b08], 0x600
    mov dword [fs:esi+0x400b04], 0x3fff
    mov dword [fs:esi+0x400b00], 0x80000000
    mov dword [fs:edx+0xfc], 0xa5a5a5a5
    mov dword [fs:edx+0x1000], 0xa5a5a5a5
%endif
    submit_dma 72
%ifdef TEST_GDI_TILED_DEPTH
    cmp dword [fs:edx+0xfc], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x1000], 0xa5a51234
%elifdef TEST_GDI_RGB888_TO_565
    cmp dword [fs:edx+0x40], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a5fc21
    jne fail
    cmp dword [fs:edx+0x84], 0xa5a5a5a5
%elifdef TEST_GDI_CLEAR_DEPTH
    cmp dword [fs:edx+0x40], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a51234
    jne fail
    cmp dword [fs:edx+0x84], 0xa5a5a5a5
%else
    cmp dword [fs:edx+0x20], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x24], 0xa5a51234
    jne fail
    cmp dword [fs:edx+0x40], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a51234
%endif
    jne fail
%elifdef TEST_GDI_MONO
    submit_dma 84
    cmp dword [fs:edx+0x20], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x24], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x40], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a51234
    jne fail
%elifdef TEST_GDI_MASK
    submit_dma 88
    cmp dword [fs:edx+0x20], 0xa5a5a5a5
    jne fail
%ifdef TEST_GDI_PATTERN_MASK
    cmp dword [fs:edx+0x24], 0xa5a51234
%else
    cmp dword [fs:edx+0x24], 0xa5a50000
%endif
    jne fail
    cmp dword [fs:edx+0x40], 0xa5a5a5a5
    jne fail
%elifdef TEST_BLIT
    submit_dma BLIT_POSITION + 16 - 0x9000
%ifdef TEST_TILED_BLIT
    cmp dword [fs:edx+0x52e0], 0x23451234
    jne fail
    cmp dword [fs:edx+0x0300], 0x45673456
    jne fail
    cmp dword [fs:edx+0x0304], 0x55555555
    jne fail
%elifdef TEST_BLIT_XOR
    cmp dword [fs:edx+0x20], 0x00070005
    jne fail
    cmp dword [fs:edx+0x24], 0x00080005
    jne fail
    cmp dword [fs:edx+0x40], 0xa5a0a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a5a5a3
    jne fail
%elifdef TEST_BLIT_CHROMA
    cmp dword [fs:edx+0x20], 0x00020005
    jne fail
    mov word [fs:edx], 0
    mov dword [fs:esi+0x400814], 0
    mov dword [fs:esi+0x400830], 0
    mov dword [BLIT_POSITION + 16], 0x00048308
    mov dword [BLIT_POSITION + 20], 0x00010001
    submit_dma BLIT_POSITION + 24 - 0x9000
    cmp word [fs:edx+0x20], 0
    jne fail
%else
    cmp dword [fs:edx+0x20], 0x00010005
    jne fail
    cmp dword [fs:edx+0x24], 0x00080002
    jne fail
    cmp dword [fs:edx+0x40], 0x0005a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a50006
    jne fail
%endif
%elifdef TEST_PATTERN_FILL
    submit_dma 64
    cmp dword [fs:edx+0x20], 0x5678a5a5
    jne fail
    cmp dword [fs:edx+0x24], 0xa5a51234
    jne fail
    cmp dword [fs:edx+0x40], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a51234
    jne fail
%elifdef TEST_COLOR_PATTERN
    submit_dma 104
    cmp dword [fs:esi+0x400924], 0x000000ff
    jne fail
    cmp dword [fs:edx+0x20], 0x001fa5a5
    jne fail
    cmp dword [fs:edx+0x24], 0xa5a5f800
    jne fail
    cmp dword [fs:edx+0x40], 0x07e0a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a5ffff
    jne fail
%elifdef TEST_DRAW_RECT
%ifdef TEST_PGRAPH_TIMING
    submit_dma RECT_START + 24 - 0x9000
    test byte [fs:esi+0x400700], 1
    jz fail
    mov ecx, 0x10000
.wait_pgraph:
    test byte [fs:esi+0x400700], 1
    jz .pgraph_idle
    a32 loop .wait_pgraph
    jmp fail
.pgraph_idle:
    cmp dword [fs:edx+0x40], 0x12341234
    jne fail
%elifdef TEST_FILL_Y32_ROP
    submit_dma RECT_START + 24 - 0x9000
    cmp dword [fs:edx+0x40], 0xa5a5a5a5
    jne fail
%ifdef TEST_FILL_Y32_PATTERN_ROP
    cmp dword [fs:edx+0x44], 0xa500a500
%else
    cmp dword [fs:edx+0x44], 0
%endif
    jne fail
    cmp dword [fs:edx+0x48], 0xa5a5a5a5
    jne fail
%else
%ifdef TEST_FILL_Y32
    submit_dma RECT_START + 24 - 0x9000
    cmp dword [fs:edx+0x44], 0x00001234
    jne fail
    submit_dma RECT_START + 44 - 0x9000
    cmp dword [fs:edx+0x20], 0x00002c80
    jne fail
%else
    submit_dma RECT_START + 24 - 0x9000
    cmp dword [fs:edx+0x20], 0xa5a5a5a5
    jne fail
%endif
    cmp dword [fs:edx+0x24], 0xa5a5a5a5
    jne fail
%ifdef TEST_FILL_Y32
    cmp dword [fs:edx+0x40], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0x00001234
    jne fail
    cmp dword [fs:edx+0x48], 0xa5a5a5a5
    jne fail
%elifdef TEST_NV10_DEPTH_CLEAR
    cmp dword [fs:edx+0x80], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x84], 0xa5a51234
    jne fail
%else
    cmp dword [fs:edx+0x40], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a51234
    jne fail
%endif
%endif
%elifdef TEST_GDI_CLEAR_32
    submit_dma 64
    cmp dword [fs:edx+0x20], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x24], 0
    jne fail
    cmp dword [fs:edx+0x28], 0
    jne fail
    cmp dword [fs:edx+0x2c], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0
    jne fail
    cmp dword [fs:edx+0x48], 0
    jne fail
%elifdef TEST_NV10_TRI_DRAW
    submit_dma 80
    cmp dword [fs:edx+0x40], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0x12341234
    jne fail
    cmp dword [fs:edx+0x48], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x80], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x84], 0xa5a51234
    jne fail
    cmp dword [fs:edx+0xc0], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x100], 0xa5a5a5a5
    jne fail
%ifdef TEST_NV10_TRI_MESH
    cmp word [fs:edx+0xc6], 0xa5a5
    jne fail
    submit_dma 88
    cmp word [fs:edx+0xc6], 0x1234
    jne fail
%endif
%elifdef TEST_NV10_SOLID_RECT
    submit_dma 72
    cmp dword [fs:esi+0x7147e0], 0x0200804a
    jne fail
    cmp dword [fs:edx+0x40], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a51234
    jne fail
    cmp dword [fs:edx+0x80], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edx+0x84], 0xa5a5a5a5
    jne fail
%else
    submit_dma 64
    cmp dword [fs:edx+0x20], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x24], 0xa5a51234
    jne fail
    cmp dword [fs:edx+0x40], 0x1234a5a5
    jne fail
    cmp dword [fs:edx+0x44], 0xa5a51234
    jne fail
%endif
    ret
%endif


%ifdef TEST_VBLANK_IRQ
graphics_stage:
    checkpoint 'y'
    call flat_pci_bars
    mov dword [fs:esi+0x200], 0x01000000
    mov dword [fs:esi+0x600140], 0
    mov dword [fs:esi+0x600100], 1
    pushf
    cli
    mov dword [fs:esi+0x140], 1
    mov ecx, 0x200000
.wait_vblank:
    test byte [fs:esi+0x600100], 1
    jnz .pending
    dec ecx
    jnz .wait_vblank
    jmp fail
.pending:
    test dword [fs:esi+0x100], 0x01000000
    jnz fail
    mov dword [fs:esi+0x600140], 1
    test dword [fs:esi+0x100], 0x01000000
    jz fail
    mov dword [fs:esi+0x600100], 1
    test dword [fs:esi+0x100], 0x01000000
    jnz fail
    test byte [fs:esi+0x600100], 1
    jnz fail
    mov dword [fs:esi+0x140], 0
    popf
    ret
%endif

%ifdef TEST_SCANOUT_START
graphics_stage:
%ifdef TEST_RGB555_SCANOUT
    checkpoint '+'
    mov ax, 0x4f02
    mov bx, 0x4111
    int 0x10
    cmp ax, 0x004f
    jne fail
    call flat_pci_bars
    mov dword [fs:esi+0x680600], 0x00100130
%ifdef TEST_TILED_SCANOUT
    mov dword [fs:esi+0x100200], 0x08b11110
    mov word [fs:edi+0x0280], 0
    mov word [fs:edi+0x2180], 0x03e0
    mov dword [fs:esi+0x100248], 0x600
    mov dword [fs:esi+0x100244], 0xb3fff
    mov dword [fs:esi+0x100240], 0x80000000
%else
    xor ebx, ebx
.fill_rgb555:
    mov dword [fs:edi+ebx], 0x7c007c00
    add ebx, 4
    cmp ebx, 640*480*2
    jb .fill_rgb555
%endif
    ret
%else
    checkpoint '+'
    mov ax, 0x4f02
    mov bx, 0x0101
    int 0x10
    cmp ax, 0x004f
    jne fail
    call flat_pci_bars
    mov dx, 0x3c8
    mov al, 1
    out dx, al
    inc dx
    mov al, 63
    out dx, al
    xor al, al
    out dx, al
    out dx, al
    out dx, al
    mov al, 63
    out dx, al
    xor al, al
    out dx, al
    xor ebx, ebx
.fill_pages:
    mov dword [fs:edi+ebx], 0x01010101
    mov dword [fs:edi+ebx+0x80000], 0x02020202
    add ebx, 4
    cmp ebx, 640*480
    jb .fill_pages
%ifdef TEST_SCANOUT_HSYNC
    mov dword [fs:esi+0x600804], 2
%else
    mov dword [fs:esi+0x600804], 1
%endif
    mov dword [fs:esi+0x600800], 0x80000
    ret
%endif
%endif

%ifdef TEST_NV10_CURSOR
graphics_stage:
    checkpoint '+'
    mov ax, 0x4f02
    mov bx, 0x4111
    int 0x10
    cmp ax, 0x004f
    jne fail
    call flat_pci_bars
    mov dword [fs:edi+640*2*30+20*2], 0x001f001f ; blue background
    mov dword [fs:edi+0x100000], 0x0000fc00 ; opaque red, transparent
    mov dword [fs:esi+0x680300], 0x001e0014 ; (20, 30)
    mov dword [fs:esi+0x600810], 0x02000100 ; 32-line VRAM cursor
    mov dword [fs:esi+0x60080c], 0x100000
    mov dx, 0x3d4
    mov ax, 0x0131
    out dx, ax                 ; Detonator enables through CRTC 31h
    ret

cursor_switch:
    xor ah, ah
    int 0x16
    mov dx, 0x3d4
    mov ax, 0x0031
    out dx, ax
    xor ah, ah
    int 0x16
    or dword [fs:esi+0x600810], 1 ; ForceWare enables through MMIO
    jmp stop
%endif

%ifdef TEST_GRAPH_SAVED_WORDS
; NVIDIA's resource manager reads these PGRAPH words when it saves a channel
; and writes them back when it restores one.
%macro restore_word 2
    mov dword [fs:esi+%1], %2
    cmp dword [fs:esi+%1], %2
    jne fail
%endmacro
graphics_stage:
    checkpoint '"', '8'
    call flat_pci_bars
    or dword [fs:esi+0x200], 0x1000
    restore_word 0x400550, 0x00000010 ; target clip X min
    restore_word 0x400554, 0x00000020 ; Y min
    restore_word 0x400558, 0x00000290 ; X max
    restore_word 0x40055c, 0x00000200 ; Y max
    checkpoint '"', '9'
    restore_word 0x400400, 0x00000123 ; ABS_X_RAM
    restore_word 0x4004fc, 0x00000456 ; ABS_Y_RAM
    restore_word 0x400500, 0x30000012 ; X_MISC
    restore_word 0x40050c, 0x0000f800 ; SOURCE_COLOR
    test dword [fs:esi+0x400508], 0x10000
    jz fail
    restore_word 0x400514, 0x0001ffff ; XY_LOGIC_MISC0
    restore_word 0x400524, 0x55555555 ; CLIPX_0
    restore_word 0x400538, 0x000001df ; ABS_ICLIP_YMAX
    restore_word 0x400578, 0x00000001 ; VALID2
    restore_word 0x40058c, 0x00000100 ; WDIMX_TEXTURE
    restore_word 0x400600, 0x00ffffff ; MONO_COLOR0
    restore_word 0x400608, 0x7f800000 ; BETA_AND
    restore_word 0x400774, 0x00000013 ; DVD_COLORFMT
    restore_word 0x400778, 0x01000000 ; SCALED_FORMAT
    ret
%endif

%ifdef TEST_NV15_CURSOR32
graphics_stage:
    checkpoint '+'
    mov ax, 0x4f02
    mov bx, 0x4111
    int 0x10
    cmp ax, 0x004f
    jne fail
    call flat_pci_bars
    mov dword [fs:edi+640*2*30+20*2], 0x001f001f ; blue background
    mov word [fs:edi+640*2*30+22*2], 0x001f
    mov dword [fs:edi+0x100000], 0xffff0000 ; opaque red
    mov dword [fs:edi+0x100004], 0x00000000 ; transparent
    mov dword [fs:edi+0x100008], 0x80800000 ; premultiplied half-alpha red
    mov dword [fs:esi+0x680300], 0x001e0014 ; (20, 30)
    mov dword [fs:esi+0x60080c], 0x100000
    mov dword [fs:esi+0x600810], 0x04011101 ; XP: 64x64 ARGB8888, enabled here
    ret
%endif

%ifdef TEST_PVIDEO
graphics_stage:
    checkpoint '+'
    mov ax, 0x4f02
    mov bx, 0x4111
    int 0x10
    cmp ax, 0x004f
    jne fail
    call flat_pci_bars
    or dword [fs:esi+0x0200], 0x10000000
    mov dword [fs:edi+0x100000], 0x801080eb ; YUYV white, black
    mov dword [fs:edi+0x100010], 0xeb801080 ; UYVY black, white
    mov dword [fs:edi+640*2*30+20*2], 0x0000f800 ; red key, black background
    xor eax, eax
    mov dword [fs:esi+0x8900], eax ; BASE
    mov dword [fs:esi+0x8904], eax
    mov dword [fs:esi+0x8908], 0x1ffffff ; LIMIT
    mov dword [fs:esi+0x890c], 0x1ffffff
    mov dword [fs:esi+0x8910], 0x1000 ; neutral contrast and saturation
    mov dword [fs:esi+0x8914], 0x1000
    mov dword [fs:esi+0x8918], 0x1000
    mov dword [fs:esi+0x891c], 0x1000
    mov dword [fs:esi+0x8920], 0x100000 ; OFFSET
    mov dword [fs:esi+0x8924], 0x100010
    mov dword [fs:esi+0x8928], 0x00010002 ; two input pixels, one line
    mov dword [fs:esi+0x892c], 0x00010002
    mov dword [fs:esi+0x8938], 0x80000 ; double horizontally
    mov dword [fs:esi+0x893c], 0x80000
    mov dword [fs:esi+0x8940], 0x100000
    mov dword [fs:esi+0x8944], 0x100000
    mov dword [fs:esi+0x8948], 0x001e0014 ; (20, 30)
    mov dword [fs:esi+0x894c], 0x001e001e ; (30, 30)
    mov dword [fs:esi+0x8950], 0x00010004 ; four output pixels, one line
    mov dword [fs:esi+0x8954], 0x00010004
    mov dword [fs:esi+0x8958], 0x00110010 ; red-keyed YUYV
    mov dword [fs:esi+0x895c], 0x00000010 ; unkeyed UYVY
    mov dword [fs:esi+0x8b00], 0x0000f800 ; the red key as a raw RGB565 pixel, as drivers give it
    mov dword [fs:esi+0x8700], 1
    ret

pvideo_flip:
    xor ah, ah
    int 0x16
    mov dword [fs:esi+0x8700], 0x10
    xor ah, ah
    int 0x16
    mov dword [fs:esi+0x8704], 0 ; the last frame has retired
    jmp stop
%endif

%ifdef TEST_PVIDEO_IRQ
graphics_stage:
    checkpoint '"', 'J'
    mov ax, 0x4f02
    mov bx, 0x4111
    int 0x10
    cmp ax, 0x004f
    jne fail
    call flat_pci_bars
    or dword [fs:esi+0x0200], 0x10000000
    mov dword [fs:esi+0x8954], 0x00010002
    mov dword [fs:esi+0x8700], 0x10
    mov edx, 0x3da
    call wait_retrace
    call wait_retrace
    cmp dword [fs:esi+0x8700], 0x10
    jne fail
    cmp dword [fs:esi+0x8100], 0x10
    jne fail
    test dword [fs:esi+0x0100], 0x10000
    jnz fail
    mov dword [fs:esi+0x8140], 0x10
    test dword [fs:esi+0x0100], 0x10000
    jz fail
    mov dword [fs:esi+0x8100], 0x10
    test dword [fs:esi+0x0100], 0x10000
    jnz fail
    mov dword [fs:esi+0x8950], 0x00010002
    mov dword [fs:esi+0x8700], 0x11
    call wait_retrace
    call wait_retrace
    cmp dword [fs:esi+0x8700], 1
    jne fail
    cmp dword [fs:esi+0x8100], 1
    jne fail
    mov dword [fs:esi+0x8704], 1
    cmp dword [fs:esi+0x8700], 0
    jne fail
    ret

wait_retrace:
    mov ecx, 4000000
.low:
    in al, dx
    test al, 8
    a32 loopnz .low
    jnz fail
    mov ecx, 4000000
.high:
    in al, dx
    test al, 8
    a32 loopz .high
    jz fail
    ret
%endif

%ifdef TEST_RASTER_STATUS
graphics_stage:
    checkpoint '*'
    mov ax, 0x4f02
    mov bx, 0x0101
    int 0x10
    cmp ax, 0x004f
    jne fail
    call flat_pci_bars
    mov ecx, 0x200000
.wait_active:
    test dword [fs:esi+0x600808], 0x10000
    a32 loopnz .wait_active
    jnz fail
    mov ecx, 0x200000
.wait_blank:
    mov eax, [fs:esi+0x600808]
    test eax, 0x10000
    a32 loopz .wait_blank
    jz fail
    and ax, 0x7ff
    cmp ax, 480
    jb fail
    mov ecx, 0x200000
.leave_blank:
    test dword [fs:esi+0x600808], 0x10000
    a32 loopnz .leave_blank
    jnz fail
    ret
%endif

%ifdef TEST_PIO
graphics_stage:
%ifdef TEST_FIFO_RESET
    checkpoint 0x22, 'f'
%elifdef TEST_GRAPH_RESET
    checkpoint 0x22, 'g'
%elifdef TEST_XP_2D_FORMATS
%ifdef TEST_NV15_BLIT
    checkpoint '"', 'O'
%elifdef TEST_SIFC_STRETCH
    checkpoint '"', 'S'
%elifdef TEST_XP_GDI_LINE32
    checkpoint '"', 'o'
%elifdef TEST_XP_GDI_LINE
    checkpoint '"', 'y'
%else
    checkpoint '"', 'x'
%endif
%elifdef TEST_DVD_DMA
    checkpoint 'j'
%elifdef TEST_SURFACE3D_DMA
    checkpoint 's'
%elifdef TEST_SURFACE3D_FORMAT
    checkpoint 'z'
%elifdef TEST_TEXTURED_DMA
    checkpoint '3'
%elifdef TEST_TEXTURED_TRIANGLE
%ifdef TEST_MULTITEX_TRIANGLE
    checkpoint 'K'
%else
    checkpoint 'c'
%endif
%elifdef TEST_SWIZZLED_DMA
    checkpoint '2'
%elifdef TEST_SURFACE3D_GEOMETRY
    checkpoint '4'
%elifdef TEST_SURFACE3D_CLIP
    checkpoint '0'
%elifdef TEST_SWIZZLED_FORMAT
    checkpoint '5'
%elifdef TEST_SWIZZLED_UPLOAD
    checkpoint '8'
%elifdef TEST_IMAGE_CONTEXT
%ifdef TEST_IMAGE_OPERATION
    checkpoint '('
%elif TEST_IMAGE_CONTEXT == 0x66
    checkpoint '<'
%else
    checkpoint '/'
%endif
%elifdef TEST_TFC_UPLOAD
%ifdef TEST_TFC_LINEAR
    checkpoint ','
%elifdef TEST_TFC_Y8
    checkpoint '#'
%else
    checkpoint ')'
%endif
%elifdef TEST_CELSIUS_SETUP
%ifdef TEST_CELSIUS_DEFERRED_FLIP
    mov ax, 0x4f02
    mov bx, 0x4111
    int 0x10
    cmp ax, 0x004f
    jne fail
%endif
%ifdef TEST_CELSIUS_LOCAL_LIGHT
    checkpoint '"', 'q'
%elifdef TEST_CELSIUS_LIGHT
    checkpoint '$'
%elifdef TEST_CELSIUS_ARRAY_LIMIT
    checkpoint '.'
%elifdef TEST_CELSIUS_PAGED_ARRAY
    checkpoint 0x22, 'p'
%elifdef TEST_CELSIUS_PIPE_ARRAY
    checkpoint '"', 'N'
%elifdef TEST_CELSIUS_ARRAY
    checkpoint '?'
%elifdef TEST_CELSIUS_COMBINER
    checkpoint '_'
%elifdef TEST_CELSIUS_POINT_SIZE
    checkpoint '='
%elifdef TEST_CELSIUS_INLINE
    checkpoint '{'
%elifdef TEST_CELSIUS_RASTER_CONTROL
    checkpoint '}'
%elifdef TEST_CELSIUS_XF_SYNC
    checkpoint '|'
%elifdef TEST_CELSIUS_STENCIL
    checkpoint '"', '2'
%elifdef TEST_CELSIUS_DEPTH24
    checkpoint '"', 'Q'
%elifdef TEST_CELSIUS_DEPTH16
    checkpoint ';'
%elifdef TEST_CELSIUS_DEPTH_DISABLED
    checkpoint '"', 'j'
%elifdef TEST_CELSIUS_EYE_POSITION
    checkpoint 0x5c
%elifdef TEST_CELSIUS_FOG_PLANE
    checkpoint '"', 'F'
%elifdef TEST_CELSIUS_CLIP
    checkpoint 0x27
%elifdef TEST_CELSIUS_XRGB_TARGET
    checkpoint 0x60
%elifdef TEST_CELSIUS_EYE_CLIP
    checkpoint 0x22, 'e'
%elifdef TEST_CELSIUS_LINE_STRIP
    checkpoint 0x22, 'l'
%elifdef TEST_CELSIUS_TILED
    checkpoint 0x22, 'Z'
%elifdef TEST_CELSIUS_PASSTHROUGH_DEPTH
    checkpoint 0x22, 'd'
%elifdef TEST_CELSIUS_LIGHT_SPECULAR_SETUP
    checkpoint 0x22, 's'
%elifdef TEST_CELSIUS_LIGHT_RANGE
    checkpoint 0x22, 'r'
%elifdef TEST_CELSIUS_LIGHT_HALF_VECTOR
    checkpoint 0x22, 'h'
%else
    checkpoint ':'
%endif
%elifdef TEST_OBJECT_NOTIFY
%if TEST_OBJECT_NOTIFY == 0x42
    checkpoint 'u'
%elif TEST_OBJECT_NOTIFY == 0x7b
    checkpoint '>'
%elif TEST_OBJECT_NOTIFY == 0x89
    checkpoint '~'
%elif TEST_OBJECT_NOTIFY == 0x57 || TEST_OBJECT_NOTIFY == 0x72
    checkpoint '"', 'C'
%else
    checkpoint '1'
%endif
%else
    checkpoint 'w'
%endif
%ifdef TEST_NV10
%ifdef TEST_FIFO_RESET
%define PIO_NV10_CONTEXT 1
%elifdef TEST_GRAPH_RESET
%define PIO_NV10_CONTEXT 1
%elifdef TEST_XP_2D_FORMATS
%define PIO_NV10_CONTEXT 1
%elifdef TEST_TEXTURED_TRIANGLE
%define PIO_CHANNEL 31
%define PIO_NV10_CONTEXT 1
%elifdef TEST_DVD_DMA
%define PIO_NV10_CONTEXT 1
%elifdef TEST_IMAGE_CONTEXT
%define PIO_NV10_CONTEXT 1
%elifdef TEST_SURFACE3D_PROBE
%define PIO_NV10_CONTEXT 1
%elifdef TEST_CELSIUS_SETUP
%define PIO_NV10_CONTEXT 1
%elifdef TEST_SWIZZLED_UPLOAD
%define PIO_NV10_CONTEXT 1
%elifdef TEST_TFC_UPLOAD
%define PIO_NV10_CONTEXT 1
%elifdef TEST_OBJECT_NOTIFY
%if TEST_OBJECT_NOTIFY == 0x42 || TEST_OBJECT_NOTIFY == 0x57 || TEST_OBJECT_NOTIFY == 0x72 || TEST_OBJECT_NOTIFY == 0x7b || TEST_OBJECT_NOTIFY == 0x89
%define PIO_NV10_CONTEXT 1
%endif
%endif
%endif
%ifndef PIO_CHANNEL
%define PIO_CHANNEL 2
%endif
%define PIO_SUBCHANNEL (0x804000 + (PIO_CHANNEL << 16))
%define PIO_RAMHT(slot) (0x710000 + (((slot) ^ ((PIO_CHANNEL & 15) << 7) ^ (2 << 7)) << 3))
%define PIO_CONTEXT_ID (0x80000000 | (PIO_CHANNEL << 24))
%ifdef TEST_NV10
%define SURFACE3D_CLASS 0x93
%define SURFACE3D_TYPE 0x400710
%define SURFACE3D_VALID 0x400714
%else
%define SURFACE3D_CLASS 0x53
%define SURFACE3D_TYPE 0x40070c
%define SURFACE3D_VALID 0x400710
%endif

    call flat_pci_bars
    mov dword [fs:esi+0x2210], 0x03020100
    mov dword [fs:esi+0x2214], 0x140
    mov dword [fs:esi+PIO_RAMHT(0x336)], 0x1234
    mov dword [fs:esi+PIO_RAMHT(0x336) + 4], (PIO_CONTEXT_ID | 0x1147c)
%ifdef TEST_DVD_DMA
%ifdef TEST_NV10
    mov dword [fs:esi+0x7147c0], 0x88
%else
    mov dword [fs:esi+0x7147c0], 0x38
%endif
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001463
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82001464
    mov dword [fs:esi+0x7119a8], 0x1237
    mov dword [fs:esi+0x7119ac], 0x82001465
    mov dword [fs:esi+0x7119d0], 0x1238
    mov dword [fs:esi+0x7119d4], 0x82001466
    mov dword [fs:esi+0x714630], 0x3003
    mov dword [fs:esi+0x714640], 0x3002
    mov dword [fs:esi+0x714650], 0x3002
    mov dword [fs:esi+0x714660], 0x3003
    mov dword [fs:esi+0x714664], 0xfff
    mov dword [fs:esi+0x714668], 0x2003
%elifdef TEST_SURFACE3D_DMA
    mov dword [fs:esi+0x7147c0], SURFACE3D_CLASS
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001463
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82001464
    mov dword [fs:esi+0x714630], 0x303d
    mov dword [fs:esi+0x714634], SURFACE_BANK + 0xfff
    mov dword [fs:esi+0x714638], SURFACE_BANK + 0x2003
    mov dword [fs:esi+0x714640], 0x303d
    mov dword [fs:esi+0x714644], 0x1fff
    mov dword [fs:esi+0x714648], 0x4003
%elifdef TEST_SURFACE3D_PROBE
    mov dword [fs:esi+0x7147c0], SURFACE3D_CLASS
%elifdef TEST_SWIZZLED_FORMAT
    mov dword [fs:esi+0x7147c0], 0x52
%elifdef TEST_TEXTURED_TRIANGLE
    mov dword [fs:esi+0x7147c0], 0x53
    mov dword [fs:esi+PIO_RAMHT(0x337)], 0x1235
    mov dword [fs:esi+PIO_RAMHT(0x337) + 4], (PIO_CONTEXT_ID | 0x01463)
    mov dword [fs:esi+PIO_RAMHT(0x334)], 0x1236
    mov dword [fs:esi+PIO_RAMHT(0x334) + 4], (PIO_CONTEXT_ID | 0x11464)
    mov dword [fs:esi+0x714630], 0x303d
    mov dword [fs:esi+0x714634], 0xffff
    mov dword [fs:esi+0x714638], 3
%ifdef TEST_MULTITEX_TRIANGLE
    mov dword [fs:esi+0x714640], 0x55
    mov dword [fs:edi+0x1100], 0x07ff001f
    mov dword [fs:edi+0x1008], 0xffffffe0
%else
    mov dword [fs:esi+0x714640], 0x54
    mov dword [fs:edi+0x1008], 0xffff07e0
%endif
    mov dword [fs:edi+0x1000], 0xfffff800
    mov dword [fs:edi+0x1004], 0xffff001f
    mov word [fs:edi+0x0000], 0xa5a5
    mov word [fs:edi+0x0044], 0xa5a5
    mov word [fs:edi+0x0066], 0xa5a5
%elifdef TEST_TEXTURED_DMA
    mov dword [fs:esi+0x7147c0], 0x54
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001463
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82001464
    mov dword [fs:esi+0x7119a8], 0x1237
    mov dword [fs:esi+0x7119ac], 0x82011465
    mov dword [fs:esi+0x7119d0], 0x1238
    mov dword [fs:esi+0x7119d4], 0x82011466
    mov dword [fs:esi+0x714630], 0x3002
    mov dword [fs:esi+0x714634], 0xff
    mov dword [fs:esi+0x714640], 0x303d
    mov dword [fs:esi+0x714644], 0xffff
    mov dword [fs:esi+0x714650], 0x53
    mov dword [fs:esi+0x714660], 0x30
%elifdef TEST_SWIZZLED_UPLOAD
%ifdef TEST_SIFM_LINEAR_BILINEAR
    mov dword [fs:esi+0x7147c0], 0x62
    mov dword [fs:esi+0x714638], 3
%else
    mov dword [fs:esi+0x7147c0], 0x52
%endif
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001463
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82011464
    mov dword [fs:esi+0x7119a8], 0x1237
    mov dword [fs:esi+0x7119ac], 0x82001465
    mov dword [fs:esi+0x714630], 0x303d
    mov dword [fs:esi+0x714634], 0x7fff
%ifdef TEST_SIFM_NATIVE
    mov dword [fs:esi+0x714640], 0x00018089
%else
    mov dword [fs:esi+0x714640], 0x0101c077
%endif
    mov dword [fs:esi+0x714650], 0x8002103d
    mov dword [fs:esi+0x714654], 0xfff
    mov dword [fs:esi+0x714658], 0x8003
%ifdef TEST_NV10
    mov dword [0x8800], 0x01010203
    mov dword [0x8804], 0x7f040506
    mov dword [0x8808], 0xff070809
    mov dword [0x880c], 0x88090a0b
    mov dword [0x8810], 0xbbbbbbbb
    mov dword [0x8814], 0x11223344
    mov dword [0x8818], 0x22334455
    mov dword [0x881c], 0x33445566
    mov dword [0x8820], 0x44556677
    mov dword [fs:edi+0x120], 0xa5a5a5a5
%ifdef TEST_SIFM_NATIVE
    mov dword [fs:edi+0x108], 0xa5a5a5a5
%endif
%else
    mov dword [0x8800], 0x22221111
    mov dword [0x8804], 0x44443333
    mov dword [0x8808], 0xbbbbbbbb
    mov dword [0x880c], 0x66665555
    mov dword [0x8810], 0x88887777
    mov dword [fs:edi+0x110], 0xa5a5a5a5
%endif
%elifdef TEST_SWIZZLED_DMA
    mov dword [fs:esi+0x7147c0], 0x52
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001463
    mov dword [fs:esi+0x714630], 0x303d
    mov dword [fs:esi+0x714634], 0x7fff
    mov dword [fs:esi+0x714638], 0x2003
%elifdef TEST_TFC_UPLOAD
%ifdef TEST_TFC_LINEAR
    mov dword [fs:esi+0x7147c0], 0x62
%else
    mov dword [fs:esi+0x7147c0], 0x52
%endif
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001463
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82011464
    mov dword [fs:esi+0x714630], 0x303d
    mov dword [fs:esi+0x714634], 0x3fff
    mov dword [fs:esi+0x714638], 3
    mov dword [fs:esi+0x714640], 0x7b
    mov dword [fs:edi+0x100], 0xa5a5a5a5
    mov dword [fs:edi+0x104], 0xa5a5a5a5
    mov dword [fs:edi+0x108], 0xa5a5a5a5
%elifdef TEST_CELSIUS_SETUP
%ifdef TEST_NV15_CELSIUS_CLASS
    mov dword [fs:esi+0x7147c0], 0x96
%else
    mov dword [fs:esi+0x7147c0], 0x56
%endif
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001463
    mov dword [fs:esi+0x714630], 0x303d
    mov dword [fs:esi+0x714634], 0x3fff
    mov dword [fs:esi+0x714638], 0x2003
%elifdef TEST_IMAGE_CONTEXT
    mov dword [fs:esi+0x7147c0], TEST_IMAGE_CONTEXT
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001463
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82001464
    mov dword [fs:esi+0x714630], 0x44
    mov dword [fs:esi+0x714640], 0x30
%elifdef TEST_OBJECT_NOTIFY
    mov dword [fs:esi+0x7147c0], TEST_OBJECT_NOTIFY
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001463
    mov dword [fs:esi+0x714630], 0x63021003
%else
    mov dword [fs:esi+0x7147c0], 0x43
%endif
    pgraph_enable
    mov dword [fs:esi+0x2504], 3
%ifdef PIO_NV10_CONTEXT
    mov dword [fs:esi+0x3204], PIO_CHANNEL
%else
    mov dword [fs:esi+0x3204], 15
%endif
    mov dword [fs:esi+0x3200], 1
    mov dword [fs:esi+0x2500], 1
%ifdef PIO_NV10_CONTEXT
    mov dword [fs:esi+0x400144], 0x10010000
    mov dword [fs:esi+0x400148], PIO_CHANNEL << 24
%else
    mov dword [fs:esi+0x400170], 0x10010000
    mov dword [fs:esi+0x400174], PIO_CHANNEL << 24
%endif
    mov dword [fs:esi+0x400720], 1
%ifdef TEST_FIFO_RESET
    mov dword [fs:esi+0x3250], 0
    mov dword [fs:esi+0x824104], 0
    cmp dword [fs:esi+0x3210], 4
    jne fail
    mov dword [fs:esi+0x200], 0x1000
    mov dword [fs:esi+0x200], 0x1100
    cmp dword [fs:esi+0x3210], 0
    jne fail
    cmp dword [fs:esi+0x3214], 0x10
    jne fail
%elifdef TEST_GRAPH_RESET
    mov dword [fs:esi+0x40014c], 0x56
    mov dword [fs:esi+0x400160], 0x19
    cmp dword [fs:esi+0x40014c], 0x56
    jne fail
    cmp dword [fs:esi+0x400160], 0x19
    jne fail
    mov dword [fs:esi+0x200], 0x100
    mov dword [fs:esi+0x200], 0x1100
    cmp dword [fs:esi+0x40014c], 0
    jne fail
    cmp dword [fs:esi+0x400160], 0
    jne fail
%elifdef TEST_DVD_DMA
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824180], 0x1235
    mov dword [fs:esi+0x824184], 0x1236
    mov dword [fs:esi+0x824188], 0x1237
    mov dword [fs:esi+0x82418c], 0x1238
%ifdef TEST_NV10
    cmp dword [fs:esi+0x400150], 0x14630000
    jne fail
    cmp dword [fs:esi+0x400154], 0x14641465
    jne fail
%else
    cmp dword [fs:esi+0x400164], 0x14630000
    jne fail
    cmp dword [fs:esi+0x400168], 0x14641465
    jne fail
%endif
    cmp dword [fs:esi+0x400668], 0x2000
    jne fail
    cmp dword [fs:esi+0x400694], 0xfff
    jne fail
%elifdef TEST_SURFACE3D_DMA
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824184], 0x1235
    mov dword [fs:esi+0x824188], 0x1236
    cmp dword [fs:esi+0x400660], SURFACE_BANK + 0x2000
    jne fail
    cmp dword [fs:esi+0x400664], 0x4000
    jne fail
    cmp dword [fs:esi+0x40068c], SURFACE_BANK + 0xfff
    jne fail
    cmp dword [fs:esi+0x400690], 0x1fff
    jne fail
    mov al, [fs:esi+SURFACE3D_VALID]
    and al, 0x0c
    cmp al, 0x0c
    jne fail
%elifdef TEST_XP_2D_FORMATS
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x400640], 0x100
    mov dword [fs:esi+0x400644], 0x200
    mov dword [fs:esi+0x400670], 0x40
    mov dword [fs:esi+0x400674], 0x40
    mov dword [fs:esi+0x400684], 0xff0
    mov dword [fs:esi+0x400688], 0xff0
    mov dword [fs:esi+0x400714], 0x303
%macro XP_2D_OBJECT 2
    mov dword [fs:esi+0x7147c0], %1
    mov dword [fs:esi+0x7147c4], %2
    mov dword [fs:esi+0x824000], 0x1234
%endmacro
%ifdef TEST_NV15_BLIT
    mov dword [fs:esi+0x400724], 0x55
    mov dword [fs:esi+0x40053c], 1
    mov dword [fs:esi+0x400544], 3
    mov dword [fs:esi+0x400548], 1
    mov dword [fs:esi+0x7119b8], 0x1235
    mov dword [fs:esi+0x7119bc], 0x82001464
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82001465
    mov dword [fs:esi+0x714640], 0x19
    mov dword [fs:esi+0x714650], 0x62
    mov dword [fs:edi+0x100], 0x55555555
    mov dword [fs:edi+0x104], 0x55555555
    mov dword [fs:edi+0x200], 0xccccdddd
    mov dword [fs:edi+0x204], 0xaaaabbbb
    XP_2D_OBJECT 0x9f, 0
    ; The window-system swap advances the 2D write and display indices.
    mov dword [fs:esi+0x400710], 0x21121100
    mov dword [fs:esi+0x82412c], 0
    cmp dword [fs:esi+0x400710], 0x21121000
    jne fail
    mov dword [fs:esi+0x824134], 0
    cmp dword [fs:esi+0x400710], 0x21120000
    jne fail
    mov dword [fs:esi+0x824134], 0
    cmp dword [fs:esi+0x400710], 0x21121000
    jne fail
    mov dword [fs:esi+0x824130], 0
    mov dword [fs:esi+0x824188], 0x1235
    mov dword [fs:esi+0x82419c], 0x1236
    mov dword [fs:esi+0x8242fc], 3
    mov dword [fs:esi+0x824108], 0
    mov dword [fs:esi+0x824300], 0
    mov dword [fs:esi+0x824304], 0
    mov dword [fs:esi+0x824308], 0x00010004
    cmp dword [fs:edi+0x200], 0xccccdddd
    jne fail
    cmp dword [fs:edi+0x100], 0xcccc5555
    jne fail
    cmp dword [fs:edi+0x104], 0x5555bbbb
    jne fail
%elifdef TEST_SIFC_STRETCH
    mov dword [fs:esi+0x400724], 0x55
    mov dword [fs:esi+0x400604], 0xcc
    mov dword [fs:edi+0x100], 0x55555555
    mov dword [fs:edi+0x104], 0x55555555
    mov dword [fs:edi+0x140], 0x55555555
    mov dword [fs:edi+0x144], 0x55555555
    mov dword [fs:edi+0x180], 0x55555555
    XP_2D_OBJECT 0x02008066, 0xa00
    mov dword [fs:esi+0x824304], 0x00010002
    mov dword [fs:esi+0x824308], 0x200000
    mov dword [fs:esi+0x82430c], 0x200000
    mov dword [fs:esi+0x824310], 1
    mov dword [fs:esi+0x824314], 0x00020002
    mov dword [fs:esi+0x824318], 0
    mov dword [fs:esi+0x824400], 0x001ff800
    cmp dword [fs:edi+0x100], 0xf8005555
    jne fail
    cmp dword [fs:edi+0x104], 0x5555001f
    jne fail
    cmp dword [fs:edi+0x140], 0xf8005555
    jne fail
    cmp dword [fs:edi+0x144], 0x5555001f
    jne fail
    cmp dword [fs:edi+0x180], 0x55555555
    jne fail
%elifndef TEST_XP_GDI_LINE
    ; Convert XRGB8888 to RGB565 after comparing the enabled RGB565 key.
    mov dword [fs:esi+0x400724], 0x55
    mov dword [fs:esi+0x400604], 0xcc
    mov dword [fs:esi+0x400814], 0xff00001f
    mov dword [fs:esi+0x400830], 0x0b000000
    mov dword [fs:edi+0x100], 0xa5a5a5a5
    XP_2D_OBJECT 0x0200908a, 0xe00
    mov dword [fs:esi+0x824304], 0
    mov dword [fs:esi+0x824308], 0x00010002
    mov dword [fs:esi+0x82430c], 0x00010002
    mov dword [fs:esi+0x824400], 0xff
    mov dword [fs:esi+0x824404], 0x00ff0000
    cmp dword [fs:edi+0x100], 0xf800a5a5
    jne fail

    ; The paired Y8 upload must preserve all eight indices.
    mov dword [fs:esi+0x400724], 0x11
    XP_2D_OBJECT 0x0201808a, 0xe00
    mov dword [fs:esi+0x824304], 0
    mov dword [fs:esi+0x824308], 0x00010008
    mov dword [fs:esi+0x82430c], 0x00010008
    mov dword [fs:esi+0x824400], 0x44332211
    mov dword [fs:esi+0x824404], 0x88776655
    cmp dword [fs:edi+0x100], 0x44332211
    jne fail
    cmp dword [fs:edi+0x104], 0x88776655
    jne fail

    ; Indexed uploads use a DMA table of two-byte RGB565 entries.
    mov dword [fs:esi+0x400724], 0x55
    mov dword [fs:esi+0x714630], 0x3002
    mov dword [fs:esi+0x714634], 0xfff
    mov dword [fs:esi+0x714638], 1
    mov dword [fs:esi+0x7147c8], 0x1463
    mov dword [fs:edi+0x300], 0x07e0f800
    mov dword [fs:edi+0x304], 0xffff001f
    XP_2D_OBJECT 0x02000064, 0
    mov dword [fs:esi+0x8243e4], 3
    mov dword [fs:esi+0x8243e8], 1
    mov dword [fs:esi+0x8243ec], 0
    mov dword [fs:esi+0x8243f0], 0x300
    mov dword [fs:esi+0x8243f4], 0
    mov dword [fs:esi+0x8243f8], 0x00010004
    mov dword [fs:esi+0x8243fc], 0x00010004
    mov dword [fs:esi+0x824400], 0x03000102
    cmp dword [fs:edi+0x100], 0x07e0001f
    jne fail
    cmp dword [fs:edi+0x104], 0xfffff800
    jne fail

    ; Verify the blit's row width at both depths.
    mov dword [fs:edi+0x200], 0x11223344
    mov dword [fs:edi+0x204], 0x55667788
    mov dword [fs:esi+0x400724], 0x11
    XP_2D_OBJECT 0x0201805f, 0
    mov dword [fs:esi+0x824300], 0
    mov dword [fs:esi+0x824304], 0
    mov dword [fs:esi+0x824308], 0x00010004
    cmp dword [fs:edi+0x100], 0x11223344
    jne fail
    cmp dword [fs:edi+0x104], 0xfffff800
    jne fail
    mov dword [fs:esi+0x400724], 0xcc
    mov dword [fs:esi+0x824308], 0x00010002
    cmp dword [fs:edi+0x104], 0x55667788
    jne fail
    mov dword [fs:esi+0x400604], 0xf0
    mov dword [fs:esi+0x400800], 0x90abcdef
    XP_2D_OBJECT 0x0200805f, 0
    mov dword [fs:esi+0x824308], 0x00010001
    cmp dword [fs:edi+0x100], 0x90abcdef
    jne fail
    cmp dword [fs:edi+0x104], 0x55667788
    jne fail

    ; ForceWare uses the legacy class for an XRGB8888 ROP upload.
    mov dword [fs:esi+0x400724], 0x77
    mov dword [fs:esi+0x400604], 0x88
    mov dword [fs:edi+0x100], 0xf0ff00ff
    XP_2D_OBJECT 0x02008061, 0
    mov dword [fs:esi+0x824300], 5
    mov dword [fs:esi+0x824304], 0
    mov dword [fs:esi+0x824308], 0x00010001
    mov dword [fs:esi+0x82430c], 0x00010001
    mov dword [fs:esi+0x824400], 0xab123456
    mov eax, [fs:edi+0x100]
    and eax, 0x00ffffff
    cmp eax, 0x00120056
    jne fail
    cmp dword [fs:edi+0x104], 0x55667788
    jne fail

    ; ForceWare 66.94 sends an ARGB source word to a raw Y32 surface.
    mov dword [fs:esi+0x400724], 0xdd
    XP_2D_OBJECT 0x02018061, 0
    mov dword [fs:esi+0x824300], 4
    mov dword [fs:esi+0x824304], 0
    mov dword [fs:esi+0x824308], 0x00010001
    mov dword [fs:esi+0x82430c], 0x00010001
    mov dword [fs:esi+0x824400], 0x81234567
    cmp dword [fs:edi+0x100], 0x81234567
    jne fail
    cmp dword [fs:edi+0x104], 0x55667788
    jne fail

    ; Exercise raw 32-bit fills and transparent 32-bit and Y8 glyphs.
    XP_2D_OBJECT 0x0201804a, 0xe01
    mov dword [fs:esi+0x400724], 0xdd
    mov dword [fs:esi+0x8243fc], 0x12345678
    mov dword [fs:esi+0x824400], 0
    mov dword [fs:esi+0x824404], 0x00010001
    cmp dword [fs:edi+0x100], 0x12345678
    jne fail
    mov dword [fs:esi+0x400724], 0xcc
    mov dword [fs:esi+0x8247ec], 0
    mov dword [fs:esi+0x8247f0], 0x00010008
    mov dword [fs:esi+0x8247f4], 0xdeadbeef
    mov dword [fs:esi+0x8247f8], 0x00010002
    mov dword [fs:esi+0x8247fc], 0
    mov dword [fs:esi+0x824800], 0x80
    cmp dword [fs:edi+0x100], 0xdeadbeef
    jne fail
    cmp dword [fs:edi+0x104], 0x55667788
    jne fail
    mov dword [fs:esi+0x400724], 0x11
    mov dword [fs:esi+0x8243fc], 0x33
    mov dword [fs:esi+0x824400], 0
    mov dword [fs:esi+0x824404], 0x00020001
    cmp dword [fs:edi+0x100], 0xdead3333
    jne fail
    mov dword [fs:esi+0x8247f8], 0x00010002
    mov dword [fs:esi+0x824800], 0x80
    cmp dword [fs:edi+0x100], 0xdead33ef
    jne fail
%else
    ; A clipped GDI line excludes the end point.
    mov dword [fs:esi+0x400724], 0x77
    mov dword [fs:esi+0x400544], 4
    mov dword [fs:esi+0x400548], 4
    mov dword [fs:esi+0x40053c], 1
    mov dword [fs:edi+0x100], 0xa5a5a5a5
    mov dword [fs:edi+0x10c], 0xa5a5a5a5
    XP_2D_OBJECT 0x0201a05c, 0xe00
    mov dword [fs:esi+0x824304], 0x12345678
%ifdef TEST_XP_GDI_LINE32
    mov dword [fs:edi+0x144], 0xa5a5a5a5
    mov dword [fs:edi+0x188], 0xa5a5a5a5
    mov dword [fs:edi+0x1cc], 0xa5a5a5a5
    mov dword [fs:esi+0x824480], -65536
    mov dword [fs:esi+0x824484], -65536
    mov dword [fs:esi+0x824488], 3
    cmp dword [fs:edi+0x144], 0xa5a5a5a5
    jne fail
    mov dword [fs:esi+0x82448c], 3
    cmp dword [fs:edi+0x100], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edi+0x144], 0x12345678
    jne fail
    cmp dword [fs:edi+0x188], 0x12345678
    jne fail
    cmp dword [fs:edi+0x1cc], 0xa5a5a5a5
    jne fail
%else
    mov dword [fs:esi+0x824400], 0
    mov dword [fs:esi+0x824404], 3
    cmp dword [fs:edi+0x100], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edi+0x104], 0x12345678
    jne fail
    cmp dword [fs:edi+0x108], 0x12345678
    jne fail
    cmp dword [fs:edi+0x10c], 0xa5a5a5a5
    jne fail
%endif
%endif
%elifdef TEST_SURFACE3D_FORMAT
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x400724], 0x11
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824300], 0x0103
    cmp dword [fs:esi+0x400724], 0x511
    jne fail
    cmp dword [fs:esi+SURFACE3D_TYPE], 1
    jne fail
    mov dword [fs:esi+0x824300], 0x06040208
    cmp dword [fs:esi+0x400724], 0xc11
    jne fail
    cmp dword [fs:esi+SURFACE3D_TYPE], 2
    jne fail
    cmp dword [fs:esi+0x40069c], 0x06040000
    jne fail
%elifdef TEST_TEXTURED_TRIANGLE
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x000)], 0x1234
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x184)], 0x1235
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x300)], 0x103
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x304)], 0x00040004
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x308)], 0x00200020
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x30c)], 0
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x000)], 0x1236
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x184)], 0x1235
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x18c)], 0x1234
%ifdef TEST_MULTITEX_TRIANGLE
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x308)], 0x1000
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x30c)], 0x1100
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x310)], 0x111215a1
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x314)], 0x111115a1
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x318)], 0x11000000
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x31c)], 0x11000000
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x320)], 0x2404050c
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x324)], 0x2404140c
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x32c)], 0x24040510
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x330)], 0x24041810
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x338)], 0x02000180
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x33c)], 0x7c182000
    %define VERTEX_STRIDE 40
    %define DRAW_METHOD (PIO_SUBCHANNEL + 0x540)
%else
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x300)], 0
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x304)], 0x1000
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x308)], 0x111215a1
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x30c)], 0x11000000
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x310)], 0x02000187
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x314)], 0x40182000
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x318)], 0
    %define VERTEX_STRIDE 32
    %define DRAW_METHOD (PIO_SUBCHANNEL + 0x600)
%endif
%assign vertex 0
%rep 3
%assign sx 0
%assign sy 0
%if vertex == 1
%assign sx 0x40800000
%elif vertex == 2
%assign sy 0x40800000
%endif
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x400)+vertex*VERTEX_STRIDE], sx
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x404)+vertex*VERTEX_STRIDE], sy
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x408)+vertex*VERTEX_STRIDE], 0
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x40c)+vertex*VERTEX_STRIDE], 0x3f800000
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x410)+vertex*VERTEX_STRIDE], 0xffffffff
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x414)+vertex*VERTEX_STRIDE], 0
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x418)+vertex*VERTEX_STRIDE], 0x3f000000
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x41c)+vertex*VERTEX_STRIDE], 0
%ifdef TEST_MULTITEX_TRIANGLE
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x420)+vertex*VERTEX_STRIDE], 0x3f000000
    mov dword [fs:esi+(PIO_SUBCHANNEL + 0x424)+vertex*VERTEX_STRIDE], 0
%endif
%assign vertex vertex+1
%endrep
    mov dword [fs:esi+DRAW_METHOD], 0x210
    cmp word [fs:edi+0x0000], 0x07e0
    jne fail
    cmp word [fs:edi+0x0022], 0x07e0
    jne fail
    cmp word [fs:edi+0x0044], 0xa5a5
    jne fail
    cmp word [fs:edi+0x0066], 0xa5a5
    jne fail
%elifdef TEST_TEXTURED_DMA
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824184], 0x1235
    mov dword [fs:esi+0x824188], 0x1236
    mov dword [fs:esi+0x82418c], 0x1237
    cmp dword [fs:esi+0x400168], 0x14641463
    jne fail
    cmp dword [fs:esi+0x7147c0], 0x02000054
    jne fail
    mov dword [fs:esi+0x82418c], 0x1238
    cmp dword [fs:esi+0x400160], 0x54
    jne fail
%elifdef TEST_SWIZZLED_DMA
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824184], 0x1235
    cmp dword [fs:esi+0x40066c], 0x2000
    jne fail
    cmp dword [fs:esi+0x400698], 0x7fff
    jne fail
    test byte [fs:esi+0x400710], 0x20
    jz fail
%elifdef TEST_SURFACE3D_GEOMETRY
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824300], 0x08090103
    cmp dword [fs:esi+0x400724], 0x500
    jne fail
    cmp dword [fs:esi+0x40069c], 0x08090000
    jne fail
    mov dword [fs:esi+0x824304], 0x01e00280
%ifdef TEST_NV10
    mov dword [fs:esi+0x824308], 0x48002400
%else
    mov dword [fs:esi+0x824308], 0x0a000500
%endif
    mov dword [fs:esi+0x82430c], SURFACE_BANK + 0x00400000
    mov dword [fs:esi+0x824310], 0x00e8a000
    cmp dword [fs:esi+0x400544], 0x280
    jne fail
    cmp dword [fs:esi+0x400548], 0x1e0
    jne fail
%ifdef TEST_NV10
    cmp dword [fs:esi+0x400678], 0x2400
    jne fail
    cmp dword [fs:esi+0x40067c], 0x4800
%else
    cmp dword [fs:esi+0x400678], 0x500
    jne fail
    cmp dword [fs:esi+0x40067c], 0xa00
    jne fail
%endif
    cmp dword [fs:esi+0x400648], SURFACE_BANK + 0x400000
    jne fail
    cmp dword [fs:esi+0x40064c], 0xe8a000
    jne fail
%ifdef TEST_NV10
    ; Driver context restore must preserve the full pitch field.
    mov dword [fs:esi+0x400678], 0xa43f
    cmp dword [fs:esi+0x400678], 0xa430
    jne fail
    ; Native method offsets require 64-byte alignment.
    mov dword [fs:esi+0x824310], 0x00e8a020
    cmp dword [fs:esi+0x40064c], 0x00e8a000
    jne fail
%endif
%elifdef TEST_SURFACE3D_CLIP
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
%ifdef TEST_NV10
    ; The GeForce family runs the clip methods (envytools' MthdClipHv): X and width, then Y and height, set the clip.
    mov dword [fs:esi+0x8242f8], 0x01000010
    mov dword [fs:esi+0x8242fc], 0x00800020
    cmp dword [fs:esi+0x400100], 0
    jne fail
    cmp dword [fs:esi+0x40053c], 0x10
    jne fail
    cmp dword [fs:esi+0x400540], 0x20
    jne fail
    cmp dword [fs:esi+0x400544], 0x110
    jne fail
    cmp dword [fs:esi+0x400548], 0xa0
    jne fail
%else
    ; With DEBUG_3 bit 25 clear the TNT family has no clip methods: each raises ILLEGAL_MTHD, for the driver to run.
    mov dword [fs:esi+0x8242f8], 0x02800000
    mov dword [fs:esi+0x8242fc], 0x01e00000
    cmp dword [fs:esi+0x400108], 0x40
    jne fail
    cmp dword [fs:esi+0x400704], 0x020042f8
    jne fail
    cmp dword [fs:esi+0x400708], 0x02800000
    jne fail
    mov dword [fs:esi+0x400100], 1
    mov dword [fs:esi+0x400720], 1
    cmp dword [fs:esi+0x400108], 0x40
    jne fail
    cmp dword [fs:esi+0x400704], 0x020042fc
    jne fail
    cmp dword [fs:esi+0x400708], 0x01e00000
    jne fail
%endif
%elifdef TEST_SWIZZLED_FORMAT
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824300], 0x06060004
    mov dword [fs:esi+0x824304], SURFACE_BANK + 0x00800200
    cmp dword [fs:esi+0x400724], 0x500000
    jne fail
    cmp dword [fs:esi+0x4006a0], 0x06060000
    jne fail
    cmp dword [fs:esi+0x400654], SURFACE_BANK + 0x800200
    jne fail
%elifdef TEST_SWIZZLED_UPLOAD
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824184], 0x1235
%ifdef TEST_SIFM_LINEAR_BILINEAR
    mov dword [fs:esi+0x824188], 0x1235
    mov dword [fs:esi+0x824300], 0xa
    mov dword [fs:esi+0x824304], 0x00400040
    mov dword [fs:esi+0x82430c], 0x100
%elifdef TEST_SIFM_CENTER
    mov dword [fs:esi+0x824300], 0x01020004
%elifdef TEST_NV10
    mov dword [fs:esi+0x824300], 0x0102000a
%else
    mov dword [fs:esi+0x824300], 0x01020004
%endif
%ifndef TEST_SIFM_LINEAR_BILINEAR
    mov dword [fs:esi+0x824304], 0x100
%endif
    mov dword [fs:esi+0x824000], 0x1236
    mov dword [fs:esi+0x824184], 0x1237
%ifdef TEST_SIFM_NATIVE
    mov dword [fs:esi+0x824198], 0x1234
%define SIFM_SIZE 0x00010002
%else
%define SIFM_SIZE 0x00020004
%endif
%ifdef TEST_SIFM_CENTER
    mov dword [fs:esi+0x824300], 7
%elifdef TEST_NV10
    mov dword [fs:esi+0x824300], 3
%else
    mov dword [fs:esi+0x824300], 7
%endif
    mov dword [fs:esi+0x824308], 0
    mov dword [fs:esi+0x82430c], SIFM_SIZE
    mov dword [fs:esi+0x824310], 0
    mov dword [fs:esi+0x824314], SIFM_SIZE
    mov dword [fs:esi+0x824318], 0x100000
    mov dword [fs:esi+0x82431c], 0x100000
%ifdef TEST_SIFM_LINEAR_BILINEAR
    mov dword [fs:esi+0x824400], SIFM_SIZE
    mov dword [fs:esi+0x824404], 0x01020014
%elifdef TEST_SIFM_OVERLAP_PITCH
    mov dword [fs:esi+0x824400], 0x00010003
    mov dword [fs:esi+0x824404], 0x00010004
%elifdef TEST_SIFM_CENTER
    mov dword [fs:esi+0x824400], SIFM_SIZE
    mov dword [fs:esi+0x824404], 0x00010014
%elifdef TEST_NV10
    mov dword [fs:esi+0x824400], SIFM_SIZE
    mov dword [fs:esi+0x824404], 0x00020014
%else
    mov dword [fs:esi+0x824400], SIFM_SIZE
    mov dword [fs:esi+0x824404], 0x0002000c
%endif
    mov dword [fs:esi+0x824408], 0
%ifdef TEST_SIFM_LINEAR_BILINEAR
    mov dword [fs:esi+0x82440c], 0x00080010
%elifdef TEST_SIFM_OVERLAP_PITCH
    mov dword [fs:esi+0x82440c], 0x10
%else
    mov dword [fs:esi+0x82440c], 0
%endif
%ifdef TEST_SIFM_LINEAR_BILINEAR
    cmp dword [fs:edi+0x100], 0x40030405
    jne fail
    cmp dword [fs:edi+0x104], 0x7f040506
    jne fail
    cmp dword [fs:edi+0x108], 0xa5a5a5a5
    jne fail
%elifdef TEST_SIFM_CENTER
%ifdef TEST_SIFM_OVERLAP_PITCH
    cmp dword [fs:edi+0x100], 0x05060101
%else
    cmp dword [fs:edi+0x100], 0x01010203
%endif
    jne fail
    cmp dword [fs:edi+0x108], 0xa5a5a5a5
    jne fail
%elifdef TEST_NV10
    cmp dword [fs:edi+0x100], 0x01010203
    jne fail
    cmp dword [fs:edi+0x104], 0x7f040506
    jne fail
%ifdef TEST_SIFM_NATIVE
    cmp dword [fs:edi+0x108], 0xa5a5a5a5
    jne fail
%else
    cmp dword [fs:edi+0x108], 0x11223344
    jne fail
    cmp dword [fs:edi+0x10c], 0x22334455
    jne fail
    cmp dword [fs:edi+0x110], 0xff070809
    jne fail
    cmp dword [fs:edi+0x114], 0x88090a0b
    jne fail
    cmp dword [fs:edi+0x118], 0x33445566
    jne fail
    cmp dword [fs:edi+0x11c], 0x44556677
    jne fail
    cmp dword [fs:edi+0x120], 0xa5a5a5a5
    jne fail
%endif
%else
    cmp dword [fs:edi+0x100], 0x22221111
    jne fail
    cmp dword [fs:edi+0x104], 0x66665555
    jne fail
    cmp dword [fs:edi+0x108], 0x44443333
    jne fail
    cmp dword [fs:edi+0x10c], 0x88887777
    jne fail
    cmp dword [fs:edi+0x110], 0xa5a5a5a5
    jne fail
%endif
%elifdef TEST_TFC_UPLOAD
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824184], 0x1235
%ifdef TEST_TFC_LINEAR
    mov dword [fs:esi+0x824188], 0x1235
    mov dword [fs:esi+0x824300], 1
    mov dword [fs:esi+0x824304], 0x00400040
    mov dword [fs:esi+0x82430c], 0x100
%else
%ifdef TEST_TFC_Y8
    mov dword [fs:esi+0x824300], 0x01020001
%else
    mov dword [fs:esi+0x824300], 0x01020004
%endif
    mov dword [fs:esi+0x824304], 0x100
%endif
    mov dword [fs:esi+0x824000], 0x1236
    mov dword [fs:esi+0x824184], 0x1234
    mov dword [fs:esi+0x824300], 1
    mov dword [fs:esi+0x824304], 0
    mov dword [fs:esi+0x824308], 0x00010004
    mov dword [fs:esi+0x82430c], 0x00020001
    mov dword [fs:esi+0x824310], 0x00010000
    mov dword [fs:esi+0x824400], 0x22221111
    cmp dword [fs:edi+0x100], 0xa5a5a5a5
    jne fail
    mov dword [fs:esi+0x824404], 0x44443333
%ifdef TEST_TFC_LINEAR
    cmp dword [fs:edi+0x100], 0xa53322a5
    jne fail
    cmp dword [fs:edi+0x104], 0xa5a5a5a5
    jne fail
%elifdef TEST_TFC_Y8
    cmp dword [fs:edi+0x100], 0xa5a522a5
    jne fail
    cmp dword [fs:edi+0x104], 0xa5a5a533
    jne fail
%else
    cmp dword [fs:edi+0x100], 0x2222a5a5
    jne fail
    cmp dword [fs:edi+0x104], 0xa5a5a5a5
    jne fail
    cmp dword [fs:edi+0x108], 0xa5a53333
    jne fail
%endif
%elifdef TEST_CELSIUS_SETUP
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
%ifdef TEST_NV15_FLIP_INDEX
    checkpoint '"', '5'
    mov dword [fs:esi+0x400710], 0x21131400
    mov dword [fs:esi+0x824130], 0
    mov dword [fs:esi+0x824128], 3
    cmp dword [fs:esi+0x400710], 0x21131400
    jne fail
    mov dword [fs:esi+0x40071c], 2
    cmp dword [fs:esi+0x400710], 0x30131400
    jne fail
    mov dword [fs:esi+0x824120], 1
    mov dword [fs:esi+0x824124], 2
    cmp dword [fs:esi+0x400710], 0x31231400
    jne fail
    mov dword [fs:esi+0x82412c], 0
    cmp dword [fs:esi+0x400710], 0x31031400
    jne fail
    mov dword [fs:esi+0x82412c], 0
    cmp dword [fs:esi+0x400710], 0x31131400
    jne fail
%endif
    mov dword [fs:esi+0x824180], 0x1235
    mov dword [fs:esi+0x824184], 0x1235
    mov dword [fs:esi+0x824188], 0x1235
    mov dword [fs:esi+0x82418c], 0x1235
    mov dword [fs:esi+0x824190], 0x1235
%ifdef TEST_CELSIUS_ARRAY
    ; The driver saves both Celsius DMA instances before restoring a context.
    mov eax, [fs:esi+0x400f4c]
    cmp eax, 0x14631463
    jne fail
    mov dword [fs:esi+0x400f4c], 0
    cmp dword [fs:esi+0x400f4c], 0
    jne fail
    ; Restore a distinct state instance and draw using the saved vertex instance.
    or eax, 0x20000000
    mov [fs:esi+0x400f4c], eax
    cmp dword [fs:esi+0x400f4c], 0x34631463
    jne fail
    ; The active object can be restored before its subchannel cache.
    mov eax, [fs:esi+0x40014c]
    mov dword [fs:esi+0x400168], 0
    mov dword [fs:esi+0x400f4c], 0x34630000
    mov dword [fs:esi+0x82418c], 0x1235
    cmp dword [fs:esi+0x400f4c], 0x34631463
    jne fail
    cmp dword [fs:esi+0x400168], 0
    jne fail
    mov [fs:esi+0x400168], eax
    ; Restore the vertex DMA binding through PGRAPH with PFIFO pulling stopped.
    mov dword [fs:esi+0x3250], 0
    mov dword [fs:esi+0x400720], 0
    mov dword [fs:esi+0x400f4c], 0x34630000
    mov dword [fs:esi+0x400764], 0x2c02018c | (PIO_CHANNEL << 20)
    mov dword [fs:esi+0x400768], 0x1463
    cmp dword [fs:esi+0x400f4c], 0x34630000
    jne fail
    mov dword [fs:esi+0x400720], 1
    cmp dword [fs:esi+0x400f4c], 0x34631463
    jne fail
    test dword [fs:esi+0x400764], 1 << 26
    jnz fail
    mov dword [fs:esi+0x3250], 1
%endif
    mov dword [fs:esi+0x824194], 0x1235
    mov dword [fs:esi+0x824198], 0x1235
%ifdef TEST_CELSIUS_XRGB_TARGET
    mov dword [fs:esi+0x824208], 0x104
%elifdef TEST_CELSIUS_DEPTH16
    ; ForceWare restores the surface registers before drawing with Z16.
    mov dword [fs:esi+0x400710], 1
    mov dword [fs:esi+0x400724], 0x500
%else
    mov dword [fs:esi+0x824208], 0x103
%endif
%ifdef TEST_NV15_FLIP_INDEX
    cmp dword [fs:esi+0x400710], 0x31131401
    jne fail
%endif
    mov dword [fs:esi+0x82420c], 0x00800040
    mov dword [fs:esi+0x824210], 0x100
    mov dword [fs:esi+0x824214], 0x200
    cmp dword [fs:esi+0x400150], 0x14630000
    jne fail
    cmp dword [fs:esi+0x400154], 0x14631463
    jne fail
%ifdef TEST_CELSIUS_XRGB_TARGET
    cmp dword [fs:esi+0x400724], 0x700
%else
    cmp dword [fs:esi+0x400724], 0x500
%endif
    jne fail
    cmp dword [fs:esi+0x400678], 0x40
    jne fail
    cmp dword [fs:esi+0x40067c], 0x80
    jne fail
    cmp dword [fs:esi+0x400648], 0x100
    jne fail
    cmp dword [fs:esi+0x40064c], 0x200
    jne fail
%ifdef TEST_CELSIUS_VALIDATE
%ifdef TEST_CELSIUS_POINT_SIZE
    mov dword [fs:esi+0x8243ec], 8
%elifdef TEST_CELSIUS_RASTER_CONTROL
    mov dword [fs:esi+0x8243f0], 1
%elifdef TEST_CELSIUS_XF_SYNC
    mov dword [fs:esi+0x824cf8], 0
    mov dword [fs:esi+0x824cfc], 0
%elifdef TEST_CELSIUS_EYE_POSITION
    mov dword [fs:esi+0x824718], 0
    mov dword [fs:esi+0x82471c], 0
    mov dword [fs:esi+0x824720], 0
    mov dword [fs:esi+0x824724], 0x3f800000
%elifdef TEST_CELSIUS_PIPE_COMPONENTS
    mov dword [fs:esi+0x824d1c], 0x2022
    mov dword [fs:esi+0x400f50], 0x653c
    cmp dword [fs:esi+0x400f54], 0x2000
    jne fail
%elifdef TEST_CELSIUS_FOG_PLANE
    mov dword [fs:esi+0x82468c], 0x3e800000
    mov dword [fs:esi+0x824690], 0x3f000000
    mov dword [fs:esi+0x824694], 0x3f800000
    mov dword [fs:esi+0x824698], 0x40000000
    mov dword [fs:esi+0x400f50], 0x6780
    cmp dword [fs:esi+0x400f54], 0x3e800000
    jne fail
    cmp dword [fs:esi+0x400f54], 0x3f000000
    jne fail
    cmp dword [fs:esi+0x400f54], 0x3f800000
    jne fail
    cmp dword [fs:esi+0x400f54], 0x40000000
    jne fail
%elifdef TEST_CELSIUS_LIGHT_SPECULAR_SETUP
    mov dword [fs:esi+0x824818], 0
%elifdef TEST_CELSIUS_LIGHT_RANGE
    mov dword [fs:esi+0x824824], 0x7149f2ca
%elifdef TEST_CELSIUS_LIGHT_HALF_VECTOR
    mov dword [fs:esi+0x824830], 0x3f800000
%else
    mov dword [fs:esi+0x824d04], 0x0c32
    mov dword [fs:esi+0x824cf0], 0
    mov dword [fs:esi+0x824cf4], 0
%endif
    mov dword [fs:esi+0x824210], 0x300
    cmp dword [fs:esi+0x400648], 0x300
    jne fail
%endif
%ifdef TEST_CELSIUS_TRANSFORM
    mov dword [fs:edi+0x2100], 0x55555555
    mov dword [fs:edi+0x2184], 0x55555555
    mov dword [fs:edi+0x2188], 0x55555555
    mov word [fs:edi+0x2204], 0x5555
%ifdef TEST_CELSIUS_POINTS
    mov word [fs:edi+0x2142], 0x5555
    mov word [fs:edi+0x21c6], 0x5555
    mov dword [fs:esi+0x8243ec], 24
%endif
%ifdef TEST_CELSIUS_LINE_STRIP
    mov word [fs:edi+0x2206], 0x5555
    mov dword [fs:esi+0x824380], 0x108
%endif
%ifdef TEST_CELSIUS_LINE_LOOP
    mov dword [fs:esi+0x824380], 8
%endif
    mov dword [fs:esi+0x824200], 0x00080000
    mov dword [fs:esi+0x824204], 0x00080000
%ifdef TEST_CELSIUS_CLIP
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82011464
    mov dword [fs:esi+0x714640], 0x19
    mov dword [fs:esi+0x824000], 0x1236
    mov dword [fs:esi+0x824300], 0x00100010
    mov dword [fs:esi+0x824304], 0x00040004
    mov dword [fs:esi+0x824000], 0x1234
%endif
    mov dword [fs:esi+0x824358], 0x00010101
    mov dword [fs:esi+0x8243e8], 0
    mov dword [fs:esi+0x824500], 0x40000000
    mov dword [fs:esi+0x824514], 0x40000000
    mov dword [fs:esi+0x824528], 0x3f800000
    mov dword [fs:esi+0x82453c], 0x3f800000
%ifdef TEST_CELSIUS_EYE_CLIP
    ; W = input Z + 1, so only the third vertex is behind the eye.
    mov dword [fs:esi+0x824538], 0x3f800000
%endif
    ; The two-pixel viewport offset is stored with the Celsius screen bias.
    mov dword [fs:esi+0x8246e8], 0xc4ffc000
    mov dword [fs:esi+0x8246ec], 0xc4ffc000
%ifdef TEST_CELSIUS_DEPTH16
    mov dword [fs:edi+0x2284], 0xa5a5a5a5
    mov dword [fs:esi+0x824200], 0x00200000
    mov dword [fs:esi+0x82420c], 0x00400040
    mov dword [fs:esi+0x82430c], 1
    mov dword [fs:esi+0x824354], 0x207
    mov dword [fs:esi+0x82435c], 1
    mov dword [fs:esi+0x8246f0], 0x477fff00
%elifdef TEST_CELSIUS_DEPTH24
    ; First pixel passes LESS on the depth field, its neighbour fails.
    mov dword [fs:edi+0x218c], 0x55555555
    mov dword [fs:edi+0x2308], 0x9000007d
    mov dword [fs:edi+0x230c], 0x700000a5
    mov dword [fs:esi+0x82430c], 1
    mov dword [fs:esi+0x824354], 0x201
    mov dword [fs:esi+0x82435c], 1
    mov dword [fs:esi+0x8246f0], 0x4afffffe
%ifdef TEST_CELSIUS_STENCIL
    mov dword [fs:edi+0x230c], 0x7000005d
    mov dword [fs:edi+0x2388], 0x9000007c
    mov dword [fs:edi+0x21c8], 0x55555555
    mov dword [fs:esi+0x82432c], 1
    mov dword [fs:esi+0x824360], 0xf0
    mov dword [fs:esi+0x824364], 0x202
    mov dword [fs:esi+0x824368], 0x4d
    mov dword [fs:esi+0x82436c], 0x0f
    mov dword [fs:esi+0x824370], 0
    mov dword [fs:esi+0x824374], 0x150a
    mov dword [fs:esi+0x824378], 0x1e01
%endif
%elifdef TEST_CELSIUS_DEPTH_DISABLED
    mov dword [fs:edi+0x2284], 0xa5a5a5a5
    mov word [fs:edi+0x2504], 0x5555
    mov dword [fs:esi+0x824200], 0x00400000
    mov dword [fs:esi+0x82420c], 0x00400200
    mov dword [fs:esi+0x82430c], 0
    mov dword [fs:esi+0x82435c], 1
%endif
    mov dword [fs:esi+0x824c6c], 0xff00ff00
%ifdef TEST_CELSIUS_LIGHT
    mov dword [fs:esi+0x824314], 1
    mov dword [fs:esi+0x824400], 0x3f800000
    mov dword [fs:esi+0x8243b4], 0x3f800000
    mov dword [fs:esi+0x82480c], 0x3f800000
%ifdef TEST_CELSIUS_LOCAL_LIGHT
%define CELSIUS_COLOR 0x7800
    mov dword [fs:esi+0x8243bc], 2
    mov dword [fs:esi+0x824414], 0x3f800000
    mov dword [fs:esi+0x824428], 0x3f800000
    mov dword [fs:esi+0x82443c], 0x3f800000
    mov dword [fs:esi+0x8244a8], 0x3f800000
    mov dword [fs:esi+0x824c38], 0x3f800000
    mov dword [fs:esi+0x824824], 0x44000000
    mov dword [fs:esi+0x82485c], 0x3f800000
    mov dword [fs:esi+0x400f50], 0x6640
    cmp dword [fs:esi+0x400f54], 0
    jne fail
    mov dword [fs:esi+0x824860], 0
    mov dword [fs:esi+0x824864], 0x43800000
    mov dword [fs:esi+0x400f50], 0x6640
    cmp dword [fs:esi+0x400f54], 0x3f800000
    jne fail
    mov dword [fs:esi+0x824868], 0x40000000
    mov dword [fs:esi+0x400f50], 0x6c10
    mov dword [fs:esi+0x400f54], 0xbf800000
%else
%define CELSIUS_COLOR 0xf800
    mov dword [fs:esi+0x8243bc], 1
    mov dword [fs:esi+0x8244a0], 0x3f800000
    mov dword [fs:esi+0x82483c], 0x3f800000
    mov dword [fs:esi+0x824c30], 0x3f800000
%endif
%elifdef TEST_CELSIUS_COMBINER
%define CELSIUS_COLOR 0xf800
%ifdef TEST_CELSIUS_DMA_TEXTURE
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82001464
    mov dword [fs:esi+0x714644], 0x1fff
%ifdef TEST_NV15_DMA_TEXTURE
    ; The two pages in the AGP aperture map to noncontiguous RAM pages.
    mov dword [0xb000], 0x8001
    mov dword [0xb004], 0xa001
    mov ebx, 0xb000
    call setup_440bx_agp
    mov dword [fs:esi+0x714640], 0x00031002
    mov dword [fs:esi+0x714648], 0xd0000001
    mov dword [fs:esi+0x71464c], 0xd0001001
%else
    mov dword [fs:esi+0x714640], 0x00021002
    mov dword [fs:esi+0x714648], 0x8001
    mov dword [fs:esi+0x71464c], 0xa001
%endif
    mov dword [fs:esi+0x824184], 0x1236
    xor ebx, ebx
    mov cx, 32
.dma_texture:
    mov dword [ebx+0x8f80], 0x07e007e0
    mov dword [ebx+0xa000], 0xf800f800
    add ebx, 4
    loop .dma_texture
    mov dword [fs:esi+0x824218], 0xf80
    mov dword [fs:esi+0x824220], 0x11340281
%elifdef TEST_CELSIUS_XRGB1555_TEXTURE
    mov dword [fs:edi+0x2900], 0x001f7c00
    mov dword [fs:edi+0x2904], 0x7fff03e0
    mov dword [fs:esi+0x824220], 0x11110181
    mov dword [fs:esi+0x824218], 0x900
%else
    mov dword [fs:edi+0x2900], 0x001ff800
    mov dword [fs:edi+0x2904], 0xffff07e0
    mov dword [fs:esi+0x824220], 0x11110281
    mov dword [fs:esi+0x824218], 0x900
%endif
    mov dword [fs:esi+0x824228], 0x40000000
    mov dword [fs:esi+0x824248], 0x11000000
    mov dword [fs:esi+0x824268], 0x08010000
    mov dword [fs:esi+0x824270], 0xffffffff
    mov dword [fs:esi+0x824280], 0x000000c0
    mov dword [fs:esi+0x824284], 0x10000000
    mov dword [fs:esi+0x824288], 0x0000000c
    mov dword [fs:esi+0x82428c], 0x00001800
%ifdef TEST_CELSIUS_DMA_TEXTURE
    mov dword [fs:esi+0x824c90], 0x3f400000
    mov dword [fs:esi+0x824c94], 0x3f400000
%else
    mov dword [fs:esi+0x824c90], 0x3e800000
    mov dword [fs:esi+0x824c94], 0x3e800000
%endif
%elifdef TEST_CELSIUS_ARRAY_LIMIT
%define CELSIUS_COLOR 0x5555
%elifdef TEST_NV15_HOST_COMBINER
%define CELSIUS_COLOR 0xf81f
%elifdef TEST_CELSIUS_FOG
    ; All three vertices have factor 1/2 from (2 - distance) - 1.
%define CELSIUS_COLOR 0x03f0
    mov dword [fs:esi+0x82429c], 0x2601
    mov dword [fs:esi+0x8242a0], 0
    mov dword [fs:esi+0x8242a4], 1
    mov dword [fs:esi+0x8242a8], 0x00ff0000
    mov dword [fs:esi+0x824680], 0x40000000
    mov dword [fs:esi+0x824684], 0xbf800000
    mov dword [fs:esi+0x824ce0], 0x3f000000
%else
%define CELSIUS_COLOR 0x07e0
%endif
%ifdef TEST_CELSIUS_ARRAY
    ; Save the additive blend state and restore the opposite factors via MMIO.
    mov dword [fs:esi+0x824304], 1
    mov dword [fs:esi+0x824344], 0
    mov dword [fs:esi+0x824348], 1
    mov dword [fs:esi+0x824350], 0x8006
    cmp dword [fs:esi+0x400e80], 0x10a
    jne fail
    mov dword [fs:esi+0x400e80], 0x1a
    cmp dword [fs:esi+0x400e80], 0x1a
    jne fail
%ifdef TEST_CELSIUS_PAGED_ARRAY
    mov dword [fs:esi+0x7119a0], 0x1236
    mov dword [fs:esi+0x7119a4], 0x82001464
    mov dword [fs:esi+0x714640], 0x10021002
    mov dword [fs:esi+0x714644], 0x1000
    mov dword [fs:esi+0x714648], 0x20267
    mov dword [fs:esi+0x71464c], 0x22267
    mov dword [fs:esi+0x82418c], 0x1236
    mov dword [fs:esi+0x824d00], 0xffc
    ; The first position crosses into a nonadjacent PCI page.
    mov ebx, 0x20ffc
    mov dword [fs:ebx], 0
    mov dword [fs:ebx+4], 0x7fc00000
    mov dword [fs:ebx+8], 0x7fc00000
    mov ebx, 0x21ffc
%else
    lea ebx, [edi+0x2800]
%ifdef TEST_CELSIUS_PIPE_ARRAY
    mov dword [fs:esi+0x400f50], 0
    mov dword [fs:esi+0x400f54], 0x800
    mov dword [fs:esi+0x400f54], 0x0c32
%else
    mov dword [fs:esi+0x824d00], 0x800
%endif
    mov dword [fs:ebx+0x00], 0
%endif
    mov dword [fs:ebx+0x04], 0
    mov dword [fs:ebx+0x08], 0
    mov dword [fs:ebx+0x0c], 0x40000000
    mov dword [fs:ebx+0x10], 0
    mov dword [fs:ebx+0x14], 0
    mov dword [fs:ebx+0x18], 0
    mov dword [fs:ebx+0x1c], 0x40000000
    mov dword [fs:ebx+0x20], 0
%ifndef TEST_CELSIUS_PIPE_ARRAY
    mov dword [fs:esi+0x824d04], 0x0c32
%endif
    mov dword [fs:esi+0x8253fc], 5
%ifdef TEST_CELSIUS_ARRAY_LIMIT
    mov dword [fs:esi+0x714634], 0x823
    mov dword [fs:esi+0x825400], 0x03000000
%else
    mov dword [fs:esi+0x825400], 0x02000000
    mov dword [fs:esi+0x8253fc], 0
%endif
%elifdef TEST_CELSIUS_INLINE
%ifdef TEST_NV15_HOST_TILED
    ; PGRAPH remaps the target while BAR1 remains linear for physical readback.
    mov dword [fs:esi+0x100200], 0x08b11110
    mov dword [fs:esi+0x400b08], 0x400
    mov dword [fs:esi+0x400b04], 0x7fff
    mov dword [fs:esi+0x400b00], 0x80000000
    mov dword [fs:edi+0x1800], 0x55555555
    mov dword [fs:edi+0x1884], 0x55555555
    mov dword [fs:edi+0x1888], 0x55555555
    mov word [fs:edi+0x2804], 0x5555
%endif
%ifdef TEST_NV15_HOST_TEXTURE
    ; Texel (2, 0) is at index 4 in compact 4x2 Morton order.
    mov dword [fs:edi+0x2900], 0x001f001f
    mov dword [fs:edi+0x2904], 0x001f001f
    mov dword [fs:edi+0x2908], 0x001fffff
    mov dword [fs:edi+0x290c], 0x001f001f
    mov dword [fs:esi+0x824218], 0x900
    mov dword [fs:esi+0x824220], 0x11120281
    mov dword [fs:esi+0x824228], 0x40000000
    mov dword [fs:esi+0x824248], 0x11000000
%endif
%ifdef TEST_NV15_HOST_COMBINER
    ; Only texture unit 1 is bound. The sum treats the missing unit as zero.
    mov dword [fs:esi+0x714634], 0x100ff
    mov word [fs:edi+0x12000], 0x07e0
    mov dword [fs:esi+0x82421c], 0x10000
    mov dword [fs:esi+0x824224], 0x11000281
    mov dword [fs:esi+0x82422c], 0x40000000
    mov dword [fs:esi+0x82424c], 0x11000000
    ; Save texture unit 1, overwrite it through methods, then restore via PGRAPH.
    cmp dword [fs:esi+0x400e04], 0x10000
    jne fail
    cmp dword [fs:esi+0x400e14], 0x11000280
    jne fail
    cmp dword [fs:esi+0x400e1c], 0x40000000
    jne fail
    cmp dword [fs:esi+0x400e3c], 0x11000000
    jne fail
    mov dword [fs:esi+0x82421c], 0
    mov dword [fs:esi+0x824224], 0x11000382
    mov dword [fs:esi+0x82422c], 0
    mov dword [fs:esi+0x82424c], 0x22000000
    mov dword [fs:esi+0x400e04], 0x10000
    mov dword [fs:esi+0x400e14], 0x11000280
    mov dword [fs:esi+0x400e1c], 0x40000000
    mov dword [fs:esi+0x400e3c], 0x11000000
    mov dword [fs:esi+0x824268], 0x08200920
    mov dword [fs:esi+0x824280], 0x00000c00
    mov dword [fs:esi+0x824284], 0x10000000
    ; The final stage inverts green to magenta.
    mov dword [fs:esi+0x824288], 0x0000002c
    mov dword [fs:esi+0x82428c], 0x00002000
    cmp dword [fs:esi+0x400e48], 0x08200920
    jne fail
    cmp dword [fs:esi+0x400e60], 0x00000c00
    jne fail
    cmp dword [fs:esi+0x400e64], 0x10000000
    jne fail
    cmp dword [fs:esi+0x400e68], 0x0000002c
    jne fail
    mov dword [fs:esi+0x824268], 0
    mov dword [fs:esi+0x824280], 0
    mov dword [fs:esi+0x824284], 0
    mov dword [fs:esi+0x824288], 0
    mov dword [fs:esi+0x400e48], 0x08200920
    mov dword [fs:esi+0x400e60], 0x00000c00
    mov dword [fs:esi+0x400e64], 0x10000000
    mov dword [fs:esi+0x400e68], 0x0000002c
%endif
    mov dword [fs:esi+0x824d04], 0x1832
    mov dword [fs:esi+0x824d0c], 0x0444
    mov dword [fs:esi+0x824d1c], 0x0822
    mov dword [fs:esi+0x824dfc], 6
%ifdef TEST_CELSIUS_INLINE_DMA
%ifdef TEST_CELSIUS_DEFERRED_FLIP
    mov dword [fs:esi+0x200], 0x01001100
%ifdef TEST_CELSIUS_HSYNC_FLIP
    mov dword [fs:esi+0x600804], 2
%else
    mov dword [fs:esi+0x600804], 1
%endif
    mov dword [fs:esi+0x714638], 0x100003
    mov dword [fs:esi+0x824194], 0x1235
    mov dword [fs:esi+0x824210], 0
    mov dword [fs:esi+0x82420c], 0x00800500
%endif
    ; Eight packed triangles span the 127 usable CACHE1 entries.
    ; The last triangle replaces red with green at the same coordinates.
    mov dword [0x9000], 0x42405800
    mov ebx, 0x9004
    mov cx, 8
.inline_triangle:
    mov eax, 0xffff0000
    cmp cx, 1
    jne .inline_color
    mov eax, 0xff00ff00
.inline_color:
    %assign vertex 0
    %rep 3
%ifdef TEST_CELSIUS_DMA_TEXTURE
        mov dword [ebx + vertex*24 + 0], 0x3f400000
        mov dword [ebx + vertex*24 + 4], 0x3f400000
%elifdef TEST_NV15_HOST_TEXTURE
        mov dword [ebx + vertex*24 + 0], 0x3f200000
        mov dword [ebx + vertex*24 + 4], 0x3e800000
%else
        mov dword [ebx + vertex*24 + 0], 0
        mov dword [ebx + vertex*24 + 4], 0
%endif
        mov dword [ebx + vertex*24 + 8], eax
        %if vertex == 1
            mov dword [ebx + vertex*24 + 12], 0x40000000
        %else
            mov dword [ebx + vertex*24 + 12], 0
        %endif
        %if vertex == 2
            mov dword [ebx + vertex*24 + 16], 0x40000000
        %else
            mov dword [ebx + vertex*24 + 16], 0
        %endif
        mov dword [ebx + vertex*24 + 20], 0
        %assign vertex vertex+1
    %endrep
    add ebx, 72
    dec cx
    jnz .inline_triangle
    mov dword [ebx], 0x00044dfc
    mov dword [ebx + 4], 0

    mov dword [fs:esi+0x717810], 0x00023002
    mov dword [fs:esi+0x717814], 0xfff
    mov dword [fs:esi+0x717818], 0x9001
    mov dword [fs:esi+0x2504], (1 << 2)
    mov dword [fs:esi+0x3204], 0x102
    mov dword [fs:esi+0x322c], 0x1781
    mov dword [fs:esi+0x3220], 1
    mov dword [fs:esi+0x3200], 1
    mov dword [fs:esi+0x820040], 0x24c
    mov cx, 0xffff
.inline_retired:
    cmp dword [fs:esi+0x3244], 0x24c
    je .inline_empty
    loop .inline_retired
    jmp fail
.inline_empty:
    cmp dword [fs:esi+0x3214], 0x10
    jne fail
%ifdef TEST_CELSIUS_DEFERRED_FLIP
    mov al, 'K'
    out 0xe9, al
    ; On each frame, select the back page on the side of vsync where this
    ; mode latches the address. Restore the front page on the other side.
    mov dx, 0x3da
.flip:
    mov dword [fs:esi+0x600100], 1
    mov ecx, 0x200000
.wait_blank:
    test byte [fs:esi+0x600100], 1
    a32 loopz .wait_blank
    jz fail
%ifdef TEST_CELSIUS_HSYNC_FLIP
    mov dword [fs:esi+0x600800], 0
%else
    mov dword [fs:esi+0x600800], 0x100000
%endif
    mov ecx, 0x200000
.wait_vsync:
    in al, dx
    test al, 8
    a32 loopz .wait_vsync
    jz fail
%ifdef TEST_CELSIUS_HSYNC_FLIP
    mov dword [fs:esi+0x600800], 0x100000
%else
    mov dword [fs:esi+0x600800], 0
%endif
    jmp .flip
%endif
%else
    %assign vertex 0
    %rep 3
        mov dword [fs:esi+0x825800], 0
        mov dword [fs:esi+0x825804], 0
        mov dword [fs:esi+0x825808], 0xff00ff00
        %if vertex == 1
            mov dword [fs:esi+0x82580c], 0x40000000
        %else
            mov dword [fs:esi+0x82580c], 0
        %endif
        %if vertex == 2
            mov dword [fs:esi+0x825810], 0x40000000
        %else
            mov dword [fs:esi+0x825810], 0
        %endif
        mov dword [fs:esi+0x825814], 0
        %assign vertex vertex+1
    %endrep
    mov dword [fs:esi+0x824dfc], 0
%endif
%elifdef TEST_CELSIUS_PASSTHROUGH_DEPTH
%ifdef TEST_CELSIUS_TILED
    mov dword [fs:esi+0x100200], 0x08b11110
    mov dword [fs:esi+0x400b08], 0x600
    mov dword [fs:esi+0x400b04], 0x7fff
    mov dword [fs:esi+0x400b00], 0x80000000
    mov dword [fs:edi+0x4184], 0xffffffff
    mov dword [fs:edi+0x4188], 0xffffffff
    mov dword [fs:edi+0x5104], 0xffffffff
%else
    mov dword [fs:edi+0x2284], 0xffffffff
    mov dword [fs:edi+0x2288], 0xffffffff
    mov dword [fs:edi+0x2304], 0xffffffff
%endif
    mov dword [fs:esi+0x82420c], 0x00400040
    mov dword [fs:esi+0x82430c], 1
    mov dword [fs:esi+0x824354], 0x203
    mov dword [fs:esi+0x82435c], 1
    mov dword [fs:esi+0x8243e8], 3
    %assign depth 0x3e800000
    %rep 2
        mov dword [fs:esi+0x824dfc], 5
        mov dword [fs:esi+0x824c00], 0x40000000
        mov dword [fs:esi+0x824c04], 0x40000000
        mov dword [fs:esi+0x824c08], depth
        mov dword [fs:esi+0x824c00], 0x40c00000
        mov dword [fs:esi+0x824c04], 0x40000000
        mov dword [fs:esi+0x824c08], depth
        mov dword [fs:esi+0x824c00], 0x40000000
        mov dword [fs:esi+0x824c04], 0x40c00000
        mov dword [fs:esi+0x824c08], depth
        mov dword [fs:esi+0x824dfc], 0
        mov dword [fs:esi+0x824c6c], 0xff0000ff
        %assign depth 0x3f400000
    %endrep
%ifdef TEST_CELSIUS_TILED
    cmp word [fs:edi+0x4184], 0x3fff
%else
    cmp word [fs:edi+0x2284], 0x3fff
%endif
    jne fail
%else
%ifdef TEST_CELSIUS_TIMING
    ; Reduce the core PLL so a single 4x4 triangle holds BUSY across the first read.
    mov dword [fs:esi+0x680500], 0x0004010a
    mov dword [fs:esi+0x680504], 0x00007b0a
%endif
%ifdef TEST_CELSIUS_POLYGONS
    %macro polygon_vertex 2
        mov dword [fs:esi+0x824c00], %1
        mov dword [fs:esi+0x824c04], %2
        mov dword [fs:esi+0x824c08], 0
    %endmacro
    %assign polygon_mode 8
    %rep 3
        mov word [fs:edi+0x2184], 0x5555
        mov word [fs:edi+0x2188], 0x5555
        mov word [fs:edi+0x2204], 0x5555
        mov word [fs:edi+0x2244], 0x5555
        mov word [fs:edi+0x224a], 0x5555
        mov dword [fs:esi+0x824dfc], polygon_mode
        polygon_vertex 0, 0
        polygon_vertex 0x40000000, 0
        %if polygon_mode == 9
            polygon_vertex 0, 0x3f800000
            polygon_vertex 0x40000000, 0x3f800000
            polygon_vertex 0, 0x40000000
            polygon_vertex 0x40000000, 0x40000000
        %else
            polygon_vertex 0x40000000, 0x40000000
            polygon_vertex 0, 0x40000000
        %endif
        mov dword [fs:esi+0x824dfc], 0
        cmp word [fs:edi+0x2184], CELSIUS_COLOR
        jne fail
        cmp word [fs:edi+0x2244], CELSIUS_COLOR
        jne fail
        cmp word [fs:edi+0x224a], CELSIUS_COLOR
        jne fail
        %assign polygon_mode polygon_mode + 1
    %endrep
    %unmacro polygon_vertex 2
%else
%ifdef TEST_CELSIUS_LINE_STRIP
    mov dword [fs:esi+0x8257fc], 4
%elifdef TEST_CELSIUS_LINE_LOOP
    mov dword [fs:esi+0x8257fc], 3
%elifdef TEST_CELSIUS_POINTS
    mov dword [fs:esi+0x824dfc], 1
%else
    mov dword [fs:esi+0x824dfc], 5
%endif
%ifdef TEST_CELSIUS_POINTS
    ; The transform places one sized point at the centre of pixel (2, 2).
    mov dword [fs:esi+0x824c00], 0x3e800000
    mov dword [fs:esi+0x824c04], 0x3e800000
    mov dword [fs:esi+0x824c08], 0
%else
    mov dword [fs:esi+0x824c00], 0
    mov dword [fs:esi+0x824c04], 0
    mov dword [fs:esi+0x824c08], 0
    mov dword [fs:esi+0x824c00], 0x40000000
    mov dword [fs:esi+0x824c04], 0
    mov dword [fs:esi+0x824c08], 0
    mov dword [fs:esi+0x824c00], 0
    mov dword [fs:esi+0x824c04], 0x40000000
%ifdef TEST_CELSIUS_TIMING
    mov word [fs:edi+0x200e], 0x8000
    mov dword [fs:esi+0x824104], 0
%endif
%ifdef TEST_CELSIUS_EYE_CLIP
    mov dword [fs:esi+0x824c08], 0xc0000000
%else
    mov dword [fs:esi+0x824c08], 0
%endif
%endif
%ifdef TEST_CELSIUS_LINE_STRIP
    mov dword [fs:esi+0x8257fc], 0
%elifdef TEST_CELSIUS_LINE_LOOP
    cmp word [fs:edi+0x2204], 0x5555
    jne fail
    mov dword [fs:esi+0x8257fc], 0
%else
    mov dword [fs:esi+0x824dfc], 0
%endif
%endif
%endif
%ifdef TEST_CELSIUS_TIMING
    test byte [fs:esi+0x400700], 1
    jz fail
    cmp word [fs:edi+0x200e], 0x8000
    jne fail
    mov ecx, 0x10000
.wait_celsius:
    test byte [fs:esi+0x400700], 1
    jz .celsius_idle
    a32 loop .wait_celsius
    jmp fail
.celsius_idle:
    cmp word [fs:edi+0x200e], 0
    jne fail
%endif
    cmp dword [fs:edi+0x2100], 0x55555555
    jne fail
%ifdef TEST_CELSIUS_XRGB_TARGET
%ifdef TEST_CELSIUS_DEPTH24
%ifdef TEST_CELSIUS_STENCIL
    cmp dword [fs:edi+0x2308], 0x7fffff4d
    jne fail
    cmp dword [fs:edi+0x230c], 0x700000ad
    jne fail
    cmp dword [fs:edi+0x2388], 0x9000000c
    jne fail
    cmp dword [fs:edi+0x21c8], 0x55555555
%else
    cmp dword [fs:edi+0x2308], 0x7fffff7d
    jne fail
    cmp dword [fs:edi+0x230c], 0x700000a5
%endif
    jne fail
    cmp dword [fs:edi+0x218c], 0x55555555
    jne fail
%endif
    cmp dword [fs:edi+0x2188], 0x5500ff00
    jne fail
    cmp dword [fs:edi+0x2184], 0x55555555
    jne fail
%elifdef TEST_NV15_HOST_TILED
    cmp word [fs:edi+0x1884], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x1888], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x2804], CELSIUS_COLOR
    jne fail
    cmp dword [fs:edi+0x1800], 0x55555555
    jne fail
    cmp dword [fs:edi+0x2184], 0x55555555
    jne fail
%elifdef TEST_CELSIUS_TILED
    cmp word [fs:edi+0x3084], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x3088], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x4104], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x2184], 0x5555
    jne fail
%elifdef TEST_CELSIUS_DEPTH_DISABLED
    cmp word [fs:edi+0x2504], CELSIUS_COLOR
    jne fail
    cmp dword [fs:edi+0x2284], 0xa5a5a5a5
    jne fail
%elifdef TEST_CELSIUS_POINTS
    cmp word [fs:edi+0x2142], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x2184], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x21c6], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x2188], 0x5555
    jne fail
    cmp word [fs:edi+0x2204], 0x5555
    jne fail
%else
    cmp word [fs:edi+0x2184], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x2188], CELSIUS_COLOR
    jne fail
%ifdef TEST_CELSIUS_LINE_STRIP
    cmp word [fs:edi+0x2206], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x2204], 0x5555
%else
    cmp word [fs:edi+0x2204], CELSIUS_COLOR
%endif
    jne fail
%ifdef TEST_CELSIUS_LINE_STRIP
    ; The same vertices as a line list draw one pair and leave the third vertex unused.
    mov word [fs:edi+0x2184], 0x5555
    mov word [fs:edi+0x2206], 0x5555
    mov dword [fs:esi+0x8257fc], 2
    mov dword [fs:esi+0x824c00], 0
    mov dword [fs:esi+0x824c04], 0
    mov dword [fs:esi+0x824c08], 0
    mov dword [fs:esi+0x824c00], 0x40000000
    mov dword [fs:esi+0x824c04], 0
    mov dword [fs:esi+0x824c08], 0
    mov dword [fs:esi+0x824c00], 0
    mov dword [fs:esi+0x824c04], 0x40000000
    mov dword [fs:esi+0x824c08], 0
    mov dword [fs:esi+0x8257fc], 0
    cmp word [fs:edi+0x2184], CELSIUS_COLOR
    jne fail
    cmp word [fs:edi+0x2206], 0x5555
    jne fail
%endif
%ifdef TEST_CELSIUS_FOG
    ; EXP and EXP2 each produce half fog at the same distance. The
    ; final combiner should then consume fog alpha without applying it twice.
    mov dword [fs:esi+0x824680], 0x3fc00000
    mov dword [fs:esi+0x824684], 0xbe000000
    mov dword [fs:esi+0x82429c], 0x0800
    %assign fog_pass 0
    %assign from_coord 0
    %assign to_coord 0x40000000
    %assign reciprocal_w 0x3f800000
    %assign vertex_z 0
    %rep 7
        %if fog_pass == 1
            mov dword [fs:esi+0x82429c], 0x0801
            mov dword [fs:esi+0x824684], 0xbeb504f3
            mov dword [fs:esi+0x824288], 0x13040300
            mov dword [fs:esi+0x82428c], 0x00001400
        %elif fog_pass == 2
            mov dword [fs:esi+0x8242a4], 0
        %elif fog_pass == 3
            ; Exponential W fog uses the reciprocal of the incoming RHW.
            ; A distance of 2 with slope -1/32 gives exp2(-1).
            mov dword [fs:esi+0x8243e8], 3
            mov dword [fs:esi+0x82429c], 0x0800
            mov dword [fs:esi+0x8242a0], 2
            mov dword [fs:esi+0x8242a4], 1
            mov dword [fs:esi+0x824680], 0xbd000000
            mov dword [fs:esi+0x824684], 0xbd000000
            mov dword [fs:esi+0x824688], 0xbd000000
            mov dword [fs:esi+0x824ce0], 0
            %assign from_coord 0x40000000
            %assign to_coord 0x40c00000
            %assign reciprocal_w 0x3f000000
        %elif fog_pass == 4
            ; Doubling the distance squares the visibility factor.
            %assign reciprocal_w 0x3e800000
        %elif fog_pass == 5
            ; In transformed mode, z=1/4 and a plane with Z=2 give distance 1/2.
            mov dword [fs:esi+0x8243e8], 0
            mov dword [fs:esi+0x82429c], 0x2601
            mov dword [fs:esi+0x824680], 0x40000000
            mov dword [fs:esi+0x824684], 0xbf800000
            mov dword [fs:esi+0x824688], 0
            mov dword [fs:esi+0x824400], 0x3f800000
            mov dword [fs:esi+0x824414], 0x3f800000
            mov dword [fs:esi+0x824428], 0x3f800000
            mov dword [fs:esi+0x82443c], 0x3f800000
            mov dword [fs:esi+0x82468c], 0
            mov dword [fs:esi+0x824690], 0
            mov dword [fs:esi+0x824694], 0x40000000
            mov dword [fs:esi+0x824698], 0
            %assign from_coord 0
            %assign to_coord 0x40000000
            %assign reciprocal_w 0x3f800000
            %assign vertex_z 0x3e800000
        %elif fog_pass == 6
            ; Absolute planar distance gives the same result with the plane reversed.
            mov dword [fs:esi+0x8242a0], 3
            mov dword [fs:esi+0x824694], 0xc0000000
        %endif
        mov word [fs:edi+0x2184], 0x5555
        mov dword [fs:esi+0x824dfc], 5
        mov dword [fs:esi+0x824c18], from_coord
        mov dword [fs:esi+0x824c1c], from_coord
        mov dword [fs:esi+0x824c20], vertex_z
        mov dword [fs:esi+0x824c24], reciprocal_w
        mov dword [fs:esi+0x824c18], to_coord
        mov dword [fs:esi+0x824c1c], from_coord
        mov dword [fs:esi+0x824c20], vertex_z
        mov dword [fs:esi+0x824c24], reciprocal_w
        mov dword [fs:esi+0x824c18], from_coord
        mov dword [fs:esi+0x824c1c], to_coord
        mov dword [fs:esi+0x824c20], vertex_z
        mov dword [fs:esi+0x824c24], reciprocal_w
        mov dword [fs:esi+0x824dfc], 0
        %if fog_pass == 2
            cmp word [fs:edi+0x2184], 0x07e0
        %elif fog_pass == 4
            cmp word [fs:edi+0x2184], 0x01f8
        %else
            cmp word [fs:edi+0x2184], CELSIUS_COLOR
        %endif
        jne fail
        %assign fog_pass fog_pass + 1
    %endrep
%endif
%endif
%ifdef TEST_CELSIUS_DEPTH16
    cmp dword [fs:edi+0x2284], 0xffffffff
    jne fail
%endif
%endif
%elifdef TEST_IMAGE_CONTEXT
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
%ifdef TEST_IMAGE_OPERATION
    mov dword [fs:esi+0x824304], 1
    cmp dword [fs:esi+0x7147c0], 0x00008089
    jne fail
%else
    mov dword [fs:esi+0x824188], 0x1235
    cmp dword [fs:esi+0x7147c0], (0x08000000 | TEST_IMAGE_CONTEXT)
    jne fail
    mov dword [fs:esi+0x824188], 0x1236
    cmp dword [fs:esi+0x7147c0], TEST_IMAGE_CONTEXT
    jne fail
%endif
%elifdef TEST_OBJECT_NOTIFY
    mov dword [fs:esi+0x3250], 1
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824180], 0x1235
%ifdef PIO_NV10_CONTEXT
    cmp dword [fs:esi+0x400150], 0x14630000
%else
    cmp dword [fs:esi+0x400164], 0x14630000
%endif
    jne fail
%if TEST_OBJECT_NOTIFY == 0x72
    mov dword [fs:esi+0x824300], 0xf080c040
    cmp dword [fs:esi+0x40060c], 0xf080c040
    jne fail
%endif
%else
    cmp word [fs:esi+0x82e010], 20
    jb fail
    movzx ecx, word [fs:esi+0x82e010]
    mov dword [fs:esi+0x824000], 0x1234
    mov dword [fs:esi+0x824300], 0xcc
    cmp dword [fs:esi+0x3204], 2
    jne fail
    sub ecx, 8
    cmp word [fs:esi+0x82e010], cx
    jne fail
    cmp byte [fs:esi+0x400604], 0
    jne fail
    mov dword [fs:esi+0x3250], 1
    cmp byte [fs:esi+0x400604], 0xcc
    jne fail
    add ecx, 8
    cmp word [fs:esi+0x824010], cx
    jne fail
%endif
    ret
%endif

probe_end:
