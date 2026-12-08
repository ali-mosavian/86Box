/* SPDX-License-Identifier: GPL-2.0-or-later */
/* rreg's Linux front end: a static i386 binary with raw system calls and no C library, so one binary runs on every
   guest kernel. Run as root with no radeon driver bound to the board (radeon.ko blacklisted), after the video BIOS
   has POSTed it:

       rreg DEVICE [-fw R100_cp.bin] [-o LOG] [-only PREFIX] [-dump DIR]

   DEVICE is the board's /sys/bus/pci/devices/<slot>: its resource0 (BAR0, video memory) and resource2 (BAR2,
   registers) are mapped, and its device and revision files name the chip. iopl(3) gives port E9h, where every log
   line also goes for the host's runner. Based on nvreg_linux.c (tests/video/guest/nvreg). */
#include "rreg.h"
#include "rreg_regs.h"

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
       SYS_READ         = 3,
       SYS_WRITE        = 4,
       SYS_OPEN         = 5,
       SYS_CLOSE        = 6,
       SYS_GETTIMEOFDAY = 78,
       SYS_IOPL         = 110,
       SYS_LLSEEK       = 140,
       SYS_FSYNC        = 118,
       SYS_NANOSLEEP    = 162,
       SYS_MMAP2        = 192 };

#define O_RDONLY   0
#define O_WRONLY   1
#define O_RDWR     2
#define O_CREAT    0100
#define O_TRUNC    01000
#define O_SYNC     010000
#define PROT_RW    3
#define MAP_SHARED 1
#define MAP_SYSMEM 0xa022 /* MAP_PRIVATE | MAP_ANONYMOUS | MAP_LOCKED | MAP_POPULATE */

static volatile u8 *
map(const char *path, u32 length)
{
    long fd = sys3(SYS_OPEN, (long) path, O_RDWR | O_SYNC, 0);
    if (fd < 0)
        return 0;
    long r = sys6(SYS_MMAP2, 0, (long) length, PROT_RW, MAP_SHARED, fd, 0);
    sys3(SYS_CLOSE, fd, 0, 0);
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

static unsigned
length(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static void
e9(const char *s)
{
    while (*s)
        plat_outb(0xe9, (u8) *s++);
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
    e9("rreg ");
    e9(text);
    plat_outb(0xe9, '\n');
}

u32
plat_ms(void)
{
    long tv[2];
    sys3(SYS_GETTIMEOFDAY, (long) tv, 0, 0);
    return (u32) tv[0] * 1000u + (u32) tv[1] / 1000u;
}

/* The runner (vmrun.py) pauses the machine on the line and saves the screen; the hold covers the line's trip, as
   the Linux jobs' shot() does. */
void
plat_shot(const char *what)
{
    long ts[2] = { 2, 0 };
    e9("SHOT ");
    e9(what);
    plat_outb(0xe9, '\n');
    sys3(SYS_NANOSLEEP, (long) ts, 0, 0);
}

int
plat_write_file(const char *path, const void *data, u32 len)
{
    long fd = sys3(SYS_OPEN, (long) path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    long w = sys3(SYS_WRITE, fd, (long) data, (long) len);
    sys3(SYS_CLOSE, fd, 0, 0);
    return w == (long) len ? 0 : -1;
}

/* Reads up to size bytes of path into buf; the count, or -1. */
static long
read_file(const char *path, void *buf, u32 size)
{
    long fd = sys3(SYS_OPEN, (long) path, O_RDONLY, 0);
    if (fd < 0)
        return -1;
    long total = 0;
    for (;;) {
        long got = sys3(SYS_READ, fd, (long) ((u8 *) buf + total), (long) (size - total));
        if (got <= 0)
            break;
        total += got;
        if ((u32) total == size)
            break;
    }
    sys3(SYS_CLOSE, fd, 0, 0);
    return total;
}

/* ---- entry ---- */

static int
same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* A sysfs number file ("0x5159\n") as a value. */
static u32
sysfs_hex(const char *dir, const char *name)
{
    char path[256], text[32];
    rr_sprintf(path, sizeof(path), "%s/%s", dir, name);
    long n = read_file(path, text, sizeof(text) - 1);
    if (n <= 0)
        return 0;
    text[n] = 0;
    u32 v   = 0;
    for (const char *p = text[0] == '0' && text[1] == 'x' ? text + 2 : text; *p; p++) {
        u32 d = (*p >= '0' && *p <= '9') ? (u32) (*p - '0')
            : (*p >= 'a' && *p <= 'f')   ? (u32) (*p - 'a' + 10)
            : (*p >= 'A' && *p <= 'F')   ? (u32) (*p - 'A' + 10)
                                         : 16;
        if (d > 15)
            break;
        v = v * 16 + d;
    }
    return v;
}

/* The R100's ids are 5144h-5147h (QD-QG), the RV100's 5159h-515Ah (QY, QZ); Linux radeon_family.h, pci ids. */
static int
has_tcl(u32 device)
{
    return device >= 0x5144 && device <= 0x5147;
}

static int
run(int argc, char **argv)
{
    static rr   board;
    rr         *r   = &board;
    const char *dev = 0, *out = 0;
    for (int i = 1; i < argc; i++) {
        if (same(argv[i], "-o") && i + 1 < argc)
            out = argv[++i];
        else if (same(argv[i], "-fw") && i + 1 < argc)
            r->fw = argv[++i];
        else if (same(argv[i], "-only") && i + 1 < argc)
            r->only = argv[++i];
        else if (same(argv[i], "-dump") && i + 1 < argc)
            r->dump = argv[++i];
        else
            dev = argv[i];
    }
    if (out)
        log_fd = sys3(SYS_OPEN, (long) out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (sys3(SYS_IOPL, 3, 0, 0) < 0) {
        plat_log("FATAL iopl(3) refused: run as root");
        return 1;
    }
    if (!dev) {
        plat_log("FATAL usage: rreg DEVICE [-fw R100_cp.bin] [-o LOG] [-only PREFIX] [-dump DIR]");
        return 1;
    }
    char path[256];
    rr_sprintf(path, sizeof(path), "%s/resource2", dev);
    r->mmio = map(path, 0x10000);
    if (!r->mmio) {
        rr_logf("FATAL cannot map BAR2 %s", path);
        return 1;
    }
    r->device    = sysfs_hex(dev, "device");
    r->revision  = sysfs_hex(dev, "revision");
    r->tcl       = has_tcl(r->device);
    r->vram_size = rd(r, CONFIG_MEMSIZE);
    r->fb_mc     = (rd(r, MC_FB_LOCATION) & 0xffff) << 16;
    rr_sprintf(path, sizeof(path), "%s/resource0", dev);
    r->vram = r->vram_size ? map(path, r->vram_size) : 0;
    rr_logf("BOARD device %04x revision %02x tcl %d vram %x fb_mc %08x", r->device, r->revision, r->tcl,
            r->vram_size, r->fb_mc);
    if (!r->vram) {
        rr_logf("FATAL cannot map BAR0 %s for %x bytes", path, r->vram_size);
        return 1;
    }
    /* The cases keep the first 4 MB (the screen and the ring); the rest is the heap. */
    r->heap_base = r->heap = 4u << 20;
    for (const rr_block *b = rr_blocks; b->name; b++) {
        rr_logf("BLOCK %s", b->name);
        b->run(r);
    }
    rr_cp_stop(r);
    rr_logf("SUMMARY pass %d fail %d info %d skip %d stuck %d", r->pass, r->fail, r->info, r->skip, r->stuck);
    if (log_fd >= 0)
        sys3(SYS_FSYNC, log_fd, 0, 0);
    return 0;
}

/* Locked, populated pages for the chip to reach as a bus master, and each page's bus address from
   /proc/self/pagemap (bits 54:0 the page frame, 63 present; Linux Documentation/vm/pagemap.txt). The 440BX has no
   IOMMU, so the physical address is the bus address. */
volatile u8 *
plat_sysmem(u32 bytes, u32 *bus, u32 pages)
{
    long r = sys6(SYS_MMAP2, 0, (long) bytes, PROT_RW, MAP_SYSMEM, -1, 0);
    if (r < 0 && r > -4096)
        return 0;
    volatile u8 *mem = (volatile u8 *) r;
    for (u32 i = 0; i < pages; i++)
        mem[i << 12] = 0;
    long fd = sys3(SYS_OPEN, (long) "/proc/self/pagemap", O_RDONLY, 0);
    if (fd < 0)
        return 0;
    u32       first = (u32) r >> 12;
    long long at    = (long long) first * 8;
    long long result;
    sys6(SYS_LLSEEK, fd, (long) (at >> 32), (long) (u32) at, (long) &result, 0, 0);
    static u32 entry[2 * 1024];
    long       got = sys3(SYS_READ, fd, (long) entry, (long) (pages * 8));
    sys3(SYS_CLOSE, fd, 0, 0);
    if (got != (long) (pages * 8))
        return 0;
    for (u32 i = 0; i < pages; i++)
        bus[i] = (entry[2 * i + 1] & 0x80000000u) ? entry[2 * i] << 12 : 0;
    return mem;
}

/* The microcode file for rr_cp_start: 2048 bytes, 256 big-endian (DATAH, DATAL) pairs. */
long
plat_read_fw(const char *path, u8 *buf, u32 size)
{
    return read_file(path, buf, size);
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
