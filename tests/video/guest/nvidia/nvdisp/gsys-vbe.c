/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          gsys-vbe: a DOS program that gsys-desk runs in a full-screen
 *          DOS box, so that NVIDIA's video BIOS, not the program,
 *          programs the chip: a .COM built with gcc -m16, no C library,
 *          BIOS and DOS calls only. It asks VBE for mode 101h (640x480, 8
 *          bits), a logical line of 1024 pixels (4F06h) and the display
 *          start (3, 2) (4F07h): the BIOS writes the CRTC start address
 *          (CR0C, CR0D, CR19) and the pixel pan (AR13), which the chip
 *          applies to extended scanout as whole bytes (matrix rows
 *          VGA007, DSP010). It paints the nvdisp step marker (program 7,
 *          step 3, shot) at the panned origin and red in the columns and
 *          lines the pan hides, waits for a key (the host's F9 after its
 *          screenshot) and goes back to text mode 3. Each call's AX goes
 *          to GSYS-VBE.LOG in the directory its command line names.
 *          Windows takes the box from the desktop into VGA modes and back
 *          (rows DSP019, DSP020).
 *
 *          Sources: VESA BIOS Extension 2.0 (functions 4F00h-4F07h), the
 *          IBM VGA BIOS (INT 10h 00h, 1010h), DOS INT 21h (3Ch, 40h, 3Eh,
 *          4Ch, 68h), INT 16h 00h.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned long  u32;

enum { PX   = 3,
       PY   = 2,
       LINE = 1024,
       ROWS = 480 };

/* The entry at 100h: a 16-bit stack pointer and frame for the 32-bit addressing gcc -m16 emits, then DOS exit with
   main's return code. */
__asm__(".globl _start\n"
        "_start:\n"
        "  movzwl %sp, %esp\n"
        "  xorl %ebp, %ebp\n"
        "  calll vbe_main\n"
        "  movb $0x4c, %ah\n"
        "  int $0x21\n");

static u16
int10(u16 ax, u16 bx, u16 cx, u16 dx, u16 di, u16 *bx_out, u16 *cx_out, u16 *dx_out)
{
    __asm__ volatile("int $0x10" : "+a"(ax), "+b"(bx), "+c"(cx), "+d"(dx), "+D"(di) : : "si", "memory", "cc");
    if (bx_out)
        *bx_out = bx;
    if (cx_out)
        *cx_out = cx;
    if (dx_out)
        *dx_out = dx;
    return ax;
}

/* An INT 21h call; AX, or 0 with *failed set when the carry flag comes back set. */
static u16
dos(u16 ax, u16 bx, u16 cx, u16 dx, int *failed)
{
    u8 carry;
    __asm__ volatile("int $0x21\n\tsetc %4" : "+a"(ax), "+b"(bx), "+c"(cx), "+d"(dx), "=qm"(carry) : : "si", "di",
                                                                                                       "memory", "cc");
    *failed = carry;
    return ax;
}

static u16 log_file;

static void
log_text(const char *s)
{
    int failed;
    u16 n = 0;
    while (s[n])
        n++;
    if (log_file) {
        dos(0x4000, log_file, n, (u16) (u32) s, &failed);
        dos(0x6800, log_file, 0, 0, &failed); /* commit: the log survives a run that ends in the DOS box */
    }
}

static void
log_hex(const char *what, u16 v)
{
    static const char digits[] = "0123456789ABCDEF";
    char              t[8];
    int               i;
    log_text(what);
    for (i = 0; i < 4; i++)
        t[i] = digits[(v >> (12 - 4 * i)) & 15];
    t[4] = ' ';
    t[5] = 0;
    log_text(t);
}

/* GSYS-VBE.LOG in the directory of the command tail (PSP 80h). */
static void
open_log(void)
{
    static char path[160];
    const u8   *tail;
    u16         i = 0, n = 0;
    int         failed;
    __asm__("" : "=r"(tail) : "0"((u32) 0x80)); /* the PSP's command tail, at an address gcc may not reason about */
    while (i < tail[0] && tail[1 + i] == ' ')
        i++;
    while (i < tail[0] && tail[1 + i] != ' ' && tail[1 + i] != '\r' && n < 128)
        path[n++] = (char) tail[1 + i++];
    for (i = 0; "GSYS-VBE.LOG"[i]; i++)
        path[n++] = "GSYS-VBE.LOG"[i];
    path[n]  = 0;
    log_file = dos(0x3C00, 0, 0, (u16) (u32) path, &failed);
    if (failed)
        log_file = 0;
}

/* `n` bytes (n even, at most 65534) of colour from A000h:off. */
static void
vfill(u16 off, u8 colour, u16 n)
{
    __asm__ volatile("pushw %%es\n\t"
                     "mov %3, %%es\n\t"
                     "cld\n\t"
                     "rep stosb\n\t"
                     "popw %%es"
                     : "+D"(off), "+c"(n)
                     : "a"(colour), "r"((u16) 0xA000)
                     : "memory", "cc");
}

static u16 granules; /* window granules in 64 KiB */
static u16 bank = 0xFFFF;

static void
set_bank(u16 b)
{
    if (b != bank)
        int10(0x4F05, 0, 0, (u16) (b * granules), 0, 0, 0, 0);
    bank = b;
}

/* A box of the 1024-pixel virtual screen; rows never cross a 64 KiB bank. */
static void
box(u16 x, u16 y, u16 w, u16 h, u8 colour)
{
    u16 r;
    for (r = 0; r < h; r++) {
        u32 at = (u32) (y + r) * LINE + x;
        set_bank((u16) (at >> 16));
        vfill((u16) at, colour, w);
    }
}

/* The marker colours of gsys.h, as 6-bit DAC values. */
static const u8 dac[8][3] = {
    { 0,  0,  0  },
    { 63, 0,  0  },
    { 0,  63, 0  },
    { 0,  0,  63 },
    { 63, 63, 0  },
    { 0,  63, 63 },
    { 63, 0,  63 },
    { 63, 63, 63 }
};

int
vbe_main(void)
{
    static u8   info[512];
    u16         ax, bx, cx, dx, i;
    extern char __bss_start[], _end[];
    for (char *p = __bss_start; p < _end; p++)
        *p = 0;
    open_log();
    info[0] = 'V', info[1] = 'B', info[2] = 'E', info[3] = '2';
    ax = int10(0x4F00, 0, 0, 0, (u16) (u32) info, 0, 0, 0);
    log_hex("4F00 AX=", ax);
    log_hex("version=", (u16) (info[4] | info[5] << 8));
    ax = int10(0x4F01, 0, 0x101, 0, (u16) (u32) info, 0, 0, 0);
    log_hex("\r\n4F01 101h AX=", ax);
    log_hex("attributes=", (u16) (info[0] | info[1] << 8));
    log_hex("granularity KB=", (u16) (info[4] | info[5] << 8));
    log_hex("window A=", (u16) (info[8] | info[9] << 8));
    if (ax != 0x004F || !(info[4] | info[5] << 8))
        goto text;
    granules = (u16) (64 / (info[4] | info[5] << 8));
    ax       = int10(0x4F02, 0x0101, 0, 0, 0, 0, 0, 0);
    log_hex("\r\n4F02 101h AX=", ax);
    if (ax != 0x004F)
        goto text;
    ax = int10(0x4F06, 0, LINE, 0, 0, &bx, &cx, &dx);
    log_hex("\r\n4F06 1024 AX=", ax);
    log_hex("bytes=", bx);
    log_hex("pixels=", cx);
    log_hex("lines=", dx);
    if (ax != 0x004F || bx != LINE)
        goto text;
    for (i = 0; i < 8; i++)
        int10(0x1010, i, (u16) (dac[i][1] << 8 | dac[i][2]), (u16) (dac[i][0] << 8), 0, 0, 0, 0);
    for (i = 0; i < (PY + ROWS) / 64 + 1; i++) {
        set_bank(i);
        vfill(0, 0, 32768);
        vfill(32768, 0, 32766);
        vfill(65534, 0, 2);
    }
    box(0, 0, LINE, PY, 1);  /* the lines the pan hides */
    box(0, PY, PX, ROWS, 1); /* and the columns */
    box(PX, PY, 16, 16, 6);  /* the marker: magenta, program 7, step 3, action 1 */
    box(PX + 16, PY, 16, 16, 7);
    box(PX + 32, PY, 16, 16, 3);
    box(PX + 48, PY, 16, 16, 1);
    box(PX + 639, PY, 1, ROWS, 7); /* the last visible column, white */
    ax = int10(0x4F07, 0, PX, PY, 0, 0, 0, 0);
    log_hex("\r\n4F07 set 3,2 AX=", ax);
    ax = int10(0x4F07, 1, 0, 0, 0, &bx, &cx, &dx);
    log_hex("\r\n4F07 get AX=", ax);
    log_hex("pixel=", cx);
    log_hex("line=", dx);
    __asm__ volatile("int $0x16" : : "a"((u16) 0) : "bx", "cx", "dx", "si", "di", "memory", "cc");
    log_text("\r\nkey\r\n");
text:
    ax = int10(0x0003, 0, 0, 0, 0, 0, 0, 0);
    log_text("\r\nmode 3\r\n");
    if (log_file) {
        int failed;
        dos(0x3E00, log_file, 0, 0, &failed);
    }
    return 0;
}
