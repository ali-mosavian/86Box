/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          nvreg's Linux front end: a static i386 binary with raw system
 *          calls and no C library, so one binary runs on every guest
 *          kernel. Run as root with no NVIDIA driver bound to the board
 *          (before nvidia.ko, an fbdev driver or nouveau load), or, for
 *          the cursor case, with nvidiafb or rivafb up:
 *
 *              greg RESOURCE0 RESOURCE1 [-o LOG] [-cursor on|off]
 *
 *          RESOURCE0/1 are the board's
 *          /sys/bus/pci/devices/<slot>/resource0 and resource1 (BAR0
 *          registers, BAR1 video memory). iopl(3) gives the VGA ports and
 *          port E9h (every log line also goes there, for the host's
 *          runner).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvreg.h"

#include <stdarg.h>

typedef unsigned long size_t;

/* ---- system calls ---- */

static long
sys3(long nr, long a, long b, long c)
{
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}

static long
sys6(long nr, long a, long b, long c, long d, long e, long f)
{
    long r;
    /* EBP holds the sixth argument; EBP and EBX are saved around the call. */
    long args[6] = { a, b, c, d, e, f };
    __asm__ volatile("push %%ebp\n\t"
                     "push %%ebx\n\t"
                     "mov 20(%%ebx), %%ebp\n\t"
                     "mov 16(%%ebx), %%edi\n\t"
                     "mov 12(%%ebx), %%esi\n\t"
                     "mov 8(%%ebx), %%edx\n\t"
                     "mov 4(%%ebx), %%ecx\n\t"
                     "mov 0(%%ebx), %%ebx\n\t"
                     "int $0x80\n\t"
                     "pop %%ebx\n\t"
                     "pop %%ebp"
                     : "=a"(r)
                     : "a"(nr), "b"(args)
                     : "ecx", "edx", "esi", "edi", "memory");
    return r;
}

enum { SYS_EXIT         = 1,
       SYS_WRITE        = 4,
       SYS_OPEN         = 5,
       SYS_CLOSE        = 6,
       SYS_GETTIMEOFDAY = 78,
       SYS_IOPL         = 110,
       SYS_FSYNC        = 118,
       SYS_MLOCK        = 150,
       SYS_PREAD64      = 180,
       SYS_PWRITE64     = 181,
       SYS_MMAP2        = 192 };

#define O_WRONLY      1
#define O_RDWR        2
#define O_CREAT       0100
#define O_TRUNC       01000
#define O_SYNC        010000
#define PROT_RW       3
#define MAP_SHARED    1
#define MAP_PRIVATE   2
#define MAP_ANONYMOUS 0x20

/* `length` bytes of `path` from `offset` (a multiple of 4 KiB). */
static volatile u8 *
map(const char *path, u32 offset, u32 length)
{
    long fd = sys3(SYS_OPEN, (long) path, O_RDWR | O_SYNC, 0);
    if (fd < 0)
        return 0;
    long r = sys6(SYS_MMAP2, 0, (long) length, PROT_RW, MAP_SHARED, fd, (long) (offset >> 12));
    return (r < 0 && r > -4096) ? 0 : (volatile u8 *) r;
}

/* gcc may emit these for structure copies. */
void *
memset(void *d, int c, size_t n)
{
    u8 *p = d;
    while (n--)
        *p++ = (u8) c;
    return d;
}

void *
memcpy(void *d, const void *s, size_t n)
{
    u8       *p = d;
    const u8 *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

/* ---- platform ---- */

static long log_fd = -1;

u8
plat_inb(u16 port)
{
    u8 v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

void
plat_outb(u16 port, u8 value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

u32
plat_inl(u16 port)
{
    u32 v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

void
plat_outl(u16 port, u32 value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

/* The legacy VGA window A0000h-BFFFFh through /dev/mem (the first megabyte stays open under STRICT_DEVMEM). */
volatile u8 *
plat_vga_window(void)
{
    static volatile u8 *window;
    if (!window) {
        long fd = sys3(SYS_OPEN, (long) "/dev/mem", O_RDWR | O_SYNC, 0);
        if (fd < 0)
            return 0;
        long r = sys6(SYS_MMAP2, 0, 0x20000, PROT_RW, MAP_SHARED, fd, 0xa0000 >> 12);
        window = (r < 0 && r > -4096) ? 0 : (volatile u8 *) r;
    }
    return window;
}

void
plat_cli(void)
{
    __asm__ volatile("cli" ::: "memory");
}
void
plat_sti(void)
{
    __asm__ volatile("sti" ::: "memory");
}

static unsigned
length(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

void
plat_log(const char *text)
{
    unsigned n = length(text);
    if (log_fd >= 0) {
        sys3(SYS_WRITE, log_fd, (long) text, n);
        sys3(SYS_WRITE, log_fd, (long) "\n", 1);
    }
    sys3(SYS_WRITE, 1, (long) text, n);
    sys3(SYS_WRITE, 1, (long) "\n", 1);
    for (const char *p = "greg "; *p; p++)
        plat_outb(0xe9, (u8) *p);
    for (unsigned i = 0; i < n; i++)
        plat_outb(0xe9, (u8) text[i]);
    plat_outb(0xe9, '\n');
}

/* The board's PCI configuration space through sysfs: the config file beside RESOURCE0. A read or write of 1, 2 or 4
   bytes at an aligned offset is one configuration cycle of that size. */
static long cfg_fd = -1;

static void
open_config(const char *res0)
{
    static char path[256];
    unsigned    n = length(res0);
    while (n && res0[n - 1] != '/')
        n--;
    if (n + 7 > sizeof(path))
        return;
    memcpy(path, res0, n);
    memcpy(path + n, "config", 7);
    cfg_fd = sys3(SYS_OPEN, (long) path, O_RDWR, 0);
}

u32
plat_cfg_rd(u32 off, unsigned size)
{
    u32 v = 0;
    if (cfg_fd < 0 || sys6(SYS_PREAD64, cfg_fd, (long) &v, size, off, 0, 0) != (long) size)
        return 0xffffffffu;
    return v;
}

int
plat_cfg_wr(u32 off, u32 value, unsigned size)
{
    return cfg_fd >= 0 && sys6(SYS_PWRITE64, cfg_fd, (long) &value, size, off, 0, 0) == (long) size;
}

/* A page of anonymous memory, locked, and its physical address from /proc/self/pagemap (bit 63 present, bits 54:0
   the page frame; Linux 2.6.25 and later). The page stays until the program exits. */
volatile u32 *
plat_dma_page(u32 *phys)
{
    long r = sys6(SYS_MMAP2, 0, 4096, PROT_RW, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (r < 0 && r > -4096)
        return 0;
    volatile u32 *p = (volatile u32 *) r;
    p[0]            = 0;
    sys3(SYS_MLOCK, r, 4096, 0);
    long fd = sys3(SYS_OPEN, (long) "/proc/self/pagemap", 0, 0);
    if (fd < 0)
        return 0;
    u32  entry[2] = { 0, 0 };
    long got      = sys6(SYS_PREAD64, fd, (long) entry, 8, (long) (((unsigned long) r >> 12) * 8), 0, 0);
    sys3(SYS_CLOSE, fd, 0, 0);
    if (got != 8 || !(entry[1] & 0x80000000u) || (entry[1] & 0x7fffffu) || entry[0] >= 0x100000u)
        return 0;
    *phys = entry[0] << 12;
    return p;
}

u32
plat_ms(void)
{
    long tv[2];
    sys3(SYS_GETTIMEOFDAY, (long) tv, 0, 0);
    return (u32) tv[0] * 1000u + (u32) tv[1] / 1000u;
}

/* ---- formatting ---- */

static char *
put_num(char *o, char *end, u32 v, unsigned base, int upper, int width, int zero, int negative)
{
    char digits[12];
    int  n = 0;
    do {
        u32 d       = v % base;
        digits[n++] = (char) (d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
        v /= base;
    } while (v);
    if (negative)
        digits[n++] = '-';
    while (width-- > n && o < end)
        *o++ = zero ? '0' : ' ';
    while (n && o < end)
        *o++ = digits[--n];
    return o;
}

void
nvr_logf(const char *fmt, ...)
{
    char    line[512];
    char   *o = line, *end = line + sizeof(line) - 1;
    va_list ap;
    va_start(ap, fmt);
    for (const char *f = fmt; *f && o < end; f++) {
        if (*f != '%') {
            *o++ = *f;
            continue;
        }
        f++;
        int zero = 0, width = 0;
        if (*f == '0') {
            zero = 1;
            f++;
        }
        while (*f >= '0' && *f <= '9')
            width = width * 10 + (*f++ - '0');
        switch (*f) {
            case 's':
                {
                    const char *s = va_arg(ap, const char *);
                    while (s && *s && o < end)
                        *o++ = *s++;
                    break;
                }
            case 'c':
                *o++ = (char) va_arg(ap, int);
                break;
            case 'd':
                {
                    int v = va_arg(ap, int);
                    o     = put_num(o, end, (u32) (v < 0 ? -v : v), 10, 0, width, zero, v < 0);
                    break;
                }
            case 'u':
                o = put_num(o, end, va_arg(ap, u32), 10, 0, width, zero, 0);
                break;
            case 'x':
                o = put_num(o, end, va_arg(ap, u32), 16, 0, width, zero, 0);
                break;
            case 'X':
                o = put_num(o, end, va_arg(ap, u32), 16, 1, width, zero, 0);
                break;
            default:
                *o++ = *f;
                break;
        }
    }
    va_end(ap);
    *o = 0;
    plat_log(line);
}

/* ---- entry ---- */

static int
same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* nouveau's decoding of BOOT_0 (nvkm/engine/device/base.c): NV10 and later carry the chipset in bits 28:20; NV4 and
   NV5 read 20004000h under mask FF00FFF0h, NV5 with bits 23:20 set; the RIVA 128 has architecture 3 in bits 19:16. */
static u32
chipset_of(u32 boot0)
{
    if (boot0 & 0x1f000000u)
        return (boot0 >> 20) & 0x1ff;
    if ((boot0 & 0xff00fff0u) == 0x20004000u)
        return (boot0 & 0x00f00000u) ? 5 : 4;
    if (((boot0 >> 16) & 0xf) == 3)
        return 3;
    return 0;
}

static int
run(int argc, char **argv)
{
    static nvr  board;
    nvr        *n    = &board;
    const char *res0 = 0, *res1 = 0, *out = 0;
    int         cursor = -1;
    for (int i = 1; i < argc; i++) {
        if (same(argv[i], "-o") && i + 1 < argc)
            out = argv[++i];
        else if (same(argv[i], "-cursor") && i + 1 < argc)
            cursor = same(argv[++i], "on");
        else if (!res0)
            res0 = argv[i];
        else
            res1 = argv[i];
    }
    if (out)
        log_fd = sys3(SYS_OPEN, (long) out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (sys3(SYS_IOPL, 3, 0, 0) < 0) {
        plat_log("FATAL iopl(3) refused: run as root");
        return 1;
    }
    if (!res0 || !res1) {
        plat_log("FATAL usage: greg RESOURCE0 RESOURCE1 [-o LOG] [-cursor on|off]");
        return 1;
    }
    open_config(res0);
    n->bar0 = map(res0, 0, 16u << 20);
    if (!n->bar0) {
        nvr_logf("FATAL cannot map BAR0 %s", res0);
        return 1;
    }
    n->boot0   = rd32(n, 0);
    n->chipset = chipset_of(n->boot0);
    /* NV10 and later give the installed size in 10020Ch (MEM_AMOUNT); the others are mapped as far as the BAR
       allows, from 32 MiB down. The RIVA 128's video memory is not sized (vram 0); its real mode cases reach 1 MiB
       of BAR1 and the legacy VGA window through /dev/mem (its first megabyte, open to root). */
    u32 want = n->chipset >= 0x10 ? (rd32(n, 0x10020c) & 0xfff00000u) : 0;
    if (!want)
        want = 32u << 20;
    /* The RIVA 128's BAR1 is 16 MiB whatever the memory: VRAM from 0, instance memory from C00000h (envytools
       bars.rst). Its cases reach RAMIN there; n->vram stays 0. */
    if (n->chipset == 3) {
        if ((n->bar1 = map(res1, 0, 16u << 20)))
            n->bar1_size = 16u << 20;
        n->vga = map("/dev/mem", 0xa0000, 0x20000);
    } else {
        for (u32 size = want; size >= (4u << 20) && !n->bar1; size >>= 1)
            if ((n->bar1 = map(res1, 0, size)))
                n->bar1_size = size;
        n->vram = n->bar1_size;
    }
    nvr_logf("BOARD boot0 %08x chipset %x bar1 %x vram %x vga %s", n->boot0, n->chipset, n->bar1_size, n->vram,
             n->vga ? "mapped" : "-");
    if (!n->chipset) {
        plat_log("FATAL unknown chip");
        return 1;
    }
    if (cursor >= 0)
        nvr_cursor(n, cursor);
    else
        nvr_run_registers(n);
    nvr_logf("SUMMARY pass %d fail %d info %d skip %d", n->pass, n->fail, n->info, n->skip);
    if (log_fd >= 0)
        sys3(SYS_FSYNC, log_fd, 0, 0);
    return 0;
}

__attribute__((noreturn, used)) static void
start_c(long *stack)
{
    int    argc = (int) stack[0];
    char **argv = (char **) (stack + 1);
    int    rc   = run(argc, argv);
    sys3(SYS_EXIT, rc, 0, 0);
    for (;;)
        ;
}

__asm__(".globl _start\n"
        "_start:\n\t"
        "xor %ebp, %ebp\n\t"
        "mov %esp, %eax\n\t"
        "and $-16, %esp\n\t"
        "sub $12, %esp\n\t"
        "push %eax\n\t"
        "call start_c\n\t"
        "hlt\n");
