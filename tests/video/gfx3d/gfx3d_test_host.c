/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Host services the triangle pipeline's tests share in place of
 *          the emulator's platform layer: what src/thread.cpp calls, and
 *          the executable memory of the span compiler.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stddef.h>
#include <stdint.h>
#ifdef _WIN32
#    include <windows.h>
#else
#    include <sys/mman.h>
#endif
#include <86box/plat.h>

void *
plat_mmap(size_t size, uint8_t executable, uint8_t *large)
{
    (void) large;
#ifdef _WIN32
    return VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, executable ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE);
#else
    int   flags = MAP_PRIVATE | MAP_ANON;
    void *p;

#    if defined(__APPLE__) && defined(__aarch64__)
    if (executable)
        flags |= MAP_JIT;
#    endif
    p = mmap(NULL, size, PROT_READ | PROT_WRITE | (executable ? PROT_EXEC : 0), flags, -1, 0);
    return (p == MAP_FAILED) ? NULL : p;
#endif
}

void
plat_munmap(void *ptr, size_t size)
{
#ifdef _WIN32
    (void) size;
    VirtualFree(ptr, 0, MEM_RELEASE);
#else
    munmap(ptr, size);
#endif
}

void
plat_set_thread_name(void *thread, const char *name)
{
    (void) thread;
    (void) name;
}
