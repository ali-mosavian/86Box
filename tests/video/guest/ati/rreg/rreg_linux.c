/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's Linux front end: a static i386 binary with raw system
 *          calls and no C library, so one binary runs on every guest
 *          kernel. Run as root with no radeon driver bound to the board
 *          (radeon.ko blacklisted), after the video BIOS has POSTed it:
 *
 *              rreg DEVICE [-fw R100_cp.bin] [-o LOG] [-only PREFIX] [-dump DIR]
 *
 *          DEVICE is the board's /sys/bus/pci/devices/<slot>: its
 *          resource0 (BAR0, video memory) and resource2 (BAR2, registers)
 *          are mapped, and its device and revision files name the chip.
 *          iopl(3) gives port E9h, where every log line also goes for the
 *          host's runner, and the board's I/O BAR. Its config file gives
 *          the cases configuration space, its resource files the other
 *          BARs, and /dev/mem the expansion ROM and the VGA window. Based
 *          on nvreg_linux.c (tests/video/guest/nvreg).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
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
       SYS_MUNMAP       = 91,
       SYS_IOPL         = 110,
       SYS_LLSEEK       = 140,
       SYS_FSYNC        = 118,
       SYS_NANOSLEEP    = 162,
       SYS_PREAD64      = 180,
       SYS_PWRITE64     = 181,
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

/* length bytes of path from page pg, shared and (O_SYNC) uncached. */
static volatile u8 *
map_at(const char *path, u32 length, u32 pg)
{
    long fd = sys3(SYS_OPEN, (long) path, O_RDWR | O_SYNC, 0);
    if (fd < 0)
        return 0;
    long r = sys6(SYS_MMAP2, 0, (long) length, PROT_RW, MAP_SHARED, fd, (long) pg);
    sys3(SYS_CLOSE, fd, 0, 0);
    return (r < 0 && r > -4096) ? 0 : (volatile u8 *) r;
}

static volatile u8 *
map(const char *path, u32 length)
{
    return map_at(path, length, 0);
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

u16
plat_inw(u16 port)
{
    u16 v;
    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

u32
plat_inl(u16 port)
{
    u32 v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

void
plat_outw(u16 port, u16 value)
{
    __asm__ volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}

void
plat_outl(u16 port, u32 value)
{
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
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

u32
plat_us(void)
{
    long tv[2];
    sys3(SYS_GETTIMEOFDAY, (long) tv, 0, 0);
    return (u32) tv[0] * 1000000u + (u32) tv[1];
}

/* The runner (vmrun.py) saves the screen when it reads the line, up to 0.1 s of real time later. A sleeping guest's
   clock runs well ahead of real time (a 2 s sleep let later states into the shots), so the hold is busy: 3 s of
   guest time. Under a loaded host even that let later states in; an emulator run with HL_PAUSE_ON="SHOT " pauses at
   the line and the runner resumes it after the screenshot, so the shot is the state at the line. Callers wait for
   the screen to show their state first (rr_vga_retraces, or frames in extended modes). */
void
plat_shot(const char *what)
{
    e9("SHOT ");
    e9(what);
    plat_outb(0xe9, '\n');
    for (u32 t0 = plat_ms(); plat_ms() - t0 < 3000;)
        ;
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

/* A hex number ("0x5159", leading blanks skipped) as a value, its low 32 bits; *end past it. */
static u32
hex_at(const char *p, const char **end)
{
    while (*p == ' ')
        p++;
    if (p[0] == '0' && p[1] == 'x')
        p += 2;
    u32 v = 0;
    for (;; p++) {
        u32 d = (*p >= '0' && *p <= '9') ? (u32) (*p - '0')
            : (*p >= 'a' && *p <= 'f')   ? (u32) (*p - 'a' + 10)
            : (*p >= 'A' && *p <= 'F')   ? (u32) (*p - 'A' + 10)
                                         : 16;
        if (d > 15)
            break;
        v = v * 16 + d;
    }
    if (end)
        *end = p;
    return v;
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
    return hex_at(text, 0);
}

/* ---- the board's configuration space, BARs and physical memory ---- */

static const char *dev_dir; /* DEVICE, as run() got it */
static long        cfg_fd = -1;

static long
cfg_file(void)
{
    if (cfg_fd < 0 && dev_dir) {
        char path[256];
        rr_sprintf(path, sizeof(path), "%s/config", dev_dir);
        cfg_fd = sys3(SYS_OPEN, (long) path, O_RDWR, 0);
    }
    return cfg_fd;
}

/* pread64/pwrite64 take the 64-bit offset as two registers on i386. */
u32
plat_cfg_read(u32 off, u32 size)
{
    u32 v = 0;
    if (cfg_file() < 0 || sys6(SYS_PREAD64, cfg_fd, (long) &v, (long) size, (long) off, 0, 0) != (long) size)
        return 0xffffffffu;
    return v;
}

int
plat_cfg_write(u32 off, u32 size, u32 value)
{
    if (cfg_file() < 0)
        return -1;
    return sys6(SYS_PWRITE64, cfg_fd, (long) &value, (long) size, (long) off, 0, 0) == (long) size ? 0 : -1;
}

/* DEVICE/resource has one line a resource, "start end flags" in hex: BARs 0-5, then the ROM. */
int
plat_bar(int n, u32 *start, u32 *size)
{
    char path[256], text[1024];
    rr_sprintf(path, sizeof(path), "%s/resource", dev_dir);
    long len = read_file(path, text, sizeof(text) - 1);
    if (len <= 0)
        return -1;
    text[len]     = 0;
    const char *p = text;
    for (int line = 0; line < n; line++) {
        while (*p && *p != '\n')
            p++;
        if (!*p)
            return -1;
        p++;
    }
    u32 first = hex_at(p, &p), last = hex_at(p, &p);
    *start    = first;
    *size     = (first || last) && last >= first ? last - first + 1 : 0;
    return 0;
}

volatile u8 *
plat_map_bar(int n, u32 bytes)
{
    char path[256];
    rr_sprintf(path, sizeof(path), "%s/resource%d", dev_dir, n);
    return map(path, bytes);
}

/* /dev/mem lets root map what is not RAM, and the first megabyte (CONFIG_STRICT_DEVMEM). */
volatile u8 *
plat_map_phys(u32 phys, u32 bytes)
{
    return map_at("/dev/mem", bytes, phys >> 12);
}

void
plat_unmap(volatile u8 *p, u32 bytes)
{
    sys3(SYS_MUNMAP, (long) p, (long) bytes, 0);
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
    dev_dir = dev;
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
    r->heap_base = r->heap = RR_HEAP_OFF;
    rr_posted_read(r);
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
