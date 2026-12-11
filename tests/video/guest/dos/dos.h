/* dos.h: the runtime of the DOS guest programs, freestanding C under DOS/32A built by clang and JWlink (build.sh).
   It gives a program what a register-level test needs and no more: the command line, DOS files, port I/O, PCI
   configuration space, physical memory mapped through DPMI, the time-stamp counter's rate, a bump allocator,
   formatted text and a log that also goes to the emulator's debug port E9h. A program defines main; start.asm and
   dos_start call it. */
#ifndef GUEST_DOS_H
#define GUEST_DOS_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/* The program's entry, called with the words of the command tail; its result is the exit code. */
int main(int argc, char **argv);

_Noreturn void dos_exit(int code);

/* DOS files: a handle, or -1. */
int  dos_create(const char *name);
int  dos_write(int handle, const void *p, unsigned int n);
void dos_close(int handle);
int  dos_mkdir(const char *name);

/* Standard output, through DOS. */
void dos_puts(const char *s);

static inline uint8_t
inb(uint16_t port)
{
    uint8_t v;

    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline uint16_t
inw(uint16_t port)
{
    uint16_t v;

    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline uint32_t
inl(uint16_t port)
{
    uint32_t v;

    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void
outb(uint16_t port, uint8_t v)
{
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline void
outw(uint16_t port, uint16_t v)
{
    __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port));
}

static inline void
outl(uint16_t port, uint32_t v)
{
    __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port));
}

/* PCI configuration space by mechanism #1, bytes 1, 2 or 4 wide at reg: a function is
   (bus << 8) | (device << 3) | function. */
uint32_t pci_read(unsigned int fn, unsigned int reg, unsigned int bytes);
void     pci_write(unsigned int fn, unsigned int reg, unsigned int bytes, uint32_t v);
/* The index-th function of vendor whose device ID passes match (NULL: any), or -1; its device ID in *device. */
int pci_find(uint16_t vendor, int (*match)(uint16_t device), int index, uint16_t *device);

/* size bytes of physical memory from phys, mapped by DPMI 0800h: a pointer, or NULL. */
volatile void *dos_map(uint32_t phys, uint32_t size);

/* n zeroed bytes, aligned to 16, from a fixed arena; never freed. NULL once the arena is spent. */
void *dos_alloc(size_t n);

/* A read of the time-stamp counter, for logging how long a case took. */
static inline uint64_t
rdtsc(void)
{
    uint32_t lo;
    uint32_t hi;

    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t) hi << 32) | lo;
}

/* The time-stamp counter's rate in kHz, measured against the PIT. */
uint32_t dos_tsc_khz(void);

/* Text: %d %i %u %x %X %c %s %%, with '-', '0', a width and, for %s, a precision. */
int fmt(char *buf, size_t n, const char *f, ...) __attribute__((format(printf, 3, 4)));
int vfmt(char *buf, size_t n, const char *f, va_list ap);

void  *memset(void *p, int c, size_t n);
void  *memcpy(void *d, const void *s, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t n);

/* The log: each line to the file (when one is open), to standard output, and to port E9h behind prefix. */
void log_open(const char *path, const char *prefix);
void log_line(const char *f, ...) __attribute__((format(printf, 1, 2)));
void log_close(void);

#endif
