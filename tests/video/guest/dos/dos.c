/* dos.c: the runtime's DOS, DPMI and PCI side (dos.h): the start after start.asm, the command line, files,
   physical mappings, the arena, configuration space and the time-stamp counter's rate. DOS/32A runs the program flat from linear 0, takes DOS's
   file calls with 32-bit pointers and passes DPMI's (int 31h) to its host. */
#include "dos.h"

#define ARGS        32
#define ARENA_BYTES (8u << 20)

/* MSVC's targets mark a program that uses floating point by this symbol. */
int _fltused;

static uint8_t arena[ARENA_BYTES] __attribute__((aligned(16)));
static size_t  arena_used;

/* The base of a selector's segment (DPMI 0006h), 0 when DPMI refuses. */
static uint32_t
segment_base(uint16_t selector)
{
    uint32_t cx;
    uint32_t dx;
    uint8_t  failed;

    __asm__ volatile("int $0x31; setc %2" : "=c"(cx), "=d"(dx), "=qm"(failed) : "a"(0x0006), "b"(selector) : "cc");
    return failed ? 0 : (((cx & 0xffff) << 16) | (dx & 0xffff));
}

/* Called by start.asm with the PSP's selector: the command tail (PSP 80h) split at blanks, then main. */
_Noreturn void
dos_start(uint32_t psp)
{
    static char  tail[128];
    static char *argv[ARGS + 1] = { "PROGRAM" };
    const char  *at             = (const char *) segment_base((uint16_t) psp) + 0x80;
    int          argc           = 1;
    unsigned int n              = (unsigned int) (uint8_t) at[0];

    if (n > sizeof(tail) - 1)
        n = sizeof(tail) - 1;
    memcpy(tail, at + 1, n);
    tail[n] = 0;
    for (char *p = tail; *p && (argc < ARGS);) {
        while ((*p == ' ') || (*p == '\t'))
            *p++ = 0;
        if (!*p || (*p == '\r'))
            break;
        argv[argc++] = p;
        while (*p && (*p != ' ') && (*p != '\t') && (*p != '\r'))
            p++;
        if (*p == '\r')
            *p = 0;
    }
    argv[argc] = NULL;
    dos_exit(main(argc, argv));
}

_Noreturn void
dos_exit(int code)
{
    __asm__ volatile("int $0x21" : : "a"(0x4c00 | (code & 0xff)));
    __builtin_unreachable();
}

/* A DOS call of ah with a name in DS:EDX: AX, or -1 when DOS sets the carry. */
static int
dos_name_call(uint32_t ax, uint32_t cx, const char *name)
{
    uint32_t result;
    uint8_t  failed;

    __asm__ volatile("int $0x21; setc %1" : "=a"(result), "=qm"(failed) : "a"(ax), "c"(cx), "d"(name) : "memory", "cc");
    return failed ? -1 : (int) (result & 0xffff);
}

int
dos_create(const char *name)
{
    return dos_name_call(0x3c00, 0, name);
}

int
dos_mkdir(const char *name)
{
    return (dos_name_call(0x3900, 0, name) < 0) ? -1 : 0;
}

int
dos_write(int handle, const void *p, unsigned int n)
{
    uint32_t written;
    uint8_t  failed;

    __asm__ volatile("int $0x21; setc %1"
                     : "=a"(written), "=qm"(failed)
                     : "a"(0x4000), "b"(handle), "c"(n), "d"(p)
                     : "memory", "cc");
    return failed ? -1 : (int) (written & 0xffff);
}

void
dos_close(int handle)
{
    __asm__ volatile("int $0x21" : : "a"(0x3e00), "b"(handle) : "cc");
}

void
dos_puts(const char *s)
{
    dos_write(1, s, (unsigned int) strlen(s));
}

uint32_t
pci_read(unsigned int fn, unsigned int reg, unsigned int bytes)
{
    const uint16_t data = (uint16_t) (0xcfc + (reg & 3));

    outl(0xcf8, 0x80000000u | (fn << 8) | (reg & 0xfc));
    return (bytes == 1) ? inb(data) : ((bytes == 2) ? inw(data) : inl(data));
}

void
pci_write(unsigned int fn, unsigned int reg, unsigned int bytes, uint32_t v)
{
    const uint16_t data = (uint16_t) (0xcfc + (reg & 3));

    outl(0xcf8, 0x80000000u | (fn << 8) | (reg & 0xfc));
    if (bytes == 1)
        outb(data, (uint8_t) v);
    else if (bytes == 2)
        outw(data, (uint16_t) v);
    else
        outl(data, v);
}

int
pci_find(uint16_t vendor, int (*match)(uint16_t device), int index, uint16_t *device)
{
    for (unsigned int fn = 0; fn < 0x10000; fn++) {
        const uint32_t id = pci_read(fn, 0, 4);

        if (((id & 0xffff) == vendor) && (!match || match((uint16_t) (id >> 16))) && (index-- == 0)) {
            *device = (uint16_t) (id >> 16);
            return (int) fn;
        }
        /* an empty slot has no other functions, and a single-function device may answer on all of them */
        if (((fn & 7) == 0) && ((id == 0xffffffff) || !(pci_read(fn, 0x0e, 1) & 0x80)))
            fn += 7;
    }
    return -1;
}

volatile void *
dos_map(uint32_t phys, uint32_t size)
{
    uint32_t bx = phys >> 16;
    uint32_t cx = phys & 0xffff;
    uint8_t  failed;

    __asm__ volatile("int $0x31; setc %2"
                     : "+b"(bx), "+c"(cx), "=qm"(failed)
                     : "a"(0x0800), "S"(size >> 16), "D"(size & 0xffff)
                     : "cc");
    return failed ? NULL : (volatile void *) (((bx & 0xffff) << 16) | (cx & 0xffff));
}

void *
dos_alloc(size_t n)
{
    const size_t at = arena_used;

    n = (n + 15) & ~(size_t) 15;
    if (n > ARENA_BYTES - at)
        return NULL;
    arena_used = at + n;
    return arena + at;
}

/* The time-stamp counter's rate in kHz against PIT channel 2, 1193182 Hz: counted down once from FFFFh in mode 0 for
   about 50 ms, the speaker's gate open and its output off (port 61h bits 0 and 1). In 32 bits, for a counter up to
   3.5 GHz. */
#define PIT_HZ    1193182u
#define PIT_TICKS 59659u /* 50 ms */

static uint16_t
pit2_count(void)
{
    uint8_t lo;

    outb(0x43, 0x80); /* latch channel 2 */
    lo = inb(0x42);
    return (uint16_t) (lo | (inb(0x42) << 8));
}

uint32_t
dos_tsc_khz(void)
{
    const uint8_t speaker = inb(0x61);
    uint16_t      count;
    uint32_t      cycles;
    uint32_t      ticks;
    uint64_t      start;

    outb(0x61, (uint8_t) ((speaker & ~0x02) | 0x01));
    outb(0x43, 0xb0); /* channel 2, low then high byte, mode 0 */
    outb(0x42, 0xff);
    outb(0x42, 0xff);
    while (pit2_count() == 0xffff) /* counting starts a PIT clock after the load */
        ;
    start = rdtsc();
    do
        count = pit2_count();
    while (0xfffeu - count < PIT_TICKS);
    cycles = (uint32_t) (rdtsc() - start);
    outb(0x61, speaker);
    ticks = 0xfffeu - count;
    return (cycles / ticks) * PIT_HZ / 1000u + (cycles % ticks) * (PIT_HZ / 1000u) / ticks;
}
