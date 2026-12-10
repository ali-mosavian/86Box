/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Windows platform layer shared by the Windows 9x, NV3 and XP
 *          front ends: no C runtime (kernel32 only), so one binary runs
 *          on Windows 95, 98 and XP. Each front end defines fe_main().
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <windows.h>
#include "nvclass.h"

int fe_main(int argc, char **argv);

struct nvc_file {
    HANDLE h;
    int    used;
};

static nvc_file files[4];

nvc_file *
plat_create(const char *name)
{
    unsigned i;
    for (i = 0; i < 4; i++)
        if (!files[i].used) {
            files[i].h = CreateFileA(name, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                     NULL);
            if (files[i].h == INVALID_HANDLE_VALUE)
                return 0;
            files[i].used = 1;
            return &files[i];
        }
    return 0;
}

void
plat_write(nvc_file *f, const void *data, u32 size)
{
    DWORD done;
    if (f)
        WriteFile(f->h, data, size, &done, NULL);
}

void
plat_sync(nvc_file *f)
{
    if (f)
        FlushFileBuffers(f->h);
}

void
plat_close(nvc_file *f)
{
    if (!f)
        return;
    FlushFileBuffers(f->h);
    CloseHandle(f->h);
    f->used = 0;
}

void
plat_console(const char *text)
{
    (void) text;
}

u32
plat_ms(void)
{
    return GetTickCount();
}

void
plat_pause(void)
{
    Sleep(0);
}

volatile u8 *
plat_pages(u32 pages, u32 hole)
{
    u8 *mem = (u8 *) VirtualAlloc(NULL, pages * 4096, MEM_RESERVE, PAGE_NOACCESS);
    u32 i;
    if (!mem)
        return 0;
    for (i = 0; i < pages; i++)
        if (i != hole && !VirtualAlloc(mem + i * 4096, 4096, MEM_COMMIT, PAGE_READWRITE))
            return 0;
    return mem;
}

/* The compiler may emit these for structure copies and initialisers. */
void *
memset(void *d, int c, size_t n)
{
    nvc_fill(d, c, (u32) n);
    return d;
}

void *
memcpy(void *d, const void *s, size_t n)
{
    nvc_copy(d, s, (u32) n);
    return d;
}

/* Splits the command line at spaces; double quotes group. */
static int
split(char *s, char **argv, int max)
{
    int argc = 0;
    while (*s) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s)
            break;
        if (*s == '"') {
            argv[argc] = ++s;
            while (*s && *s != '"')
                s++;
        } else {
            argv[argc] = s;
            while (*s && *s != ' ' && *s != '\t')
                s++;
        }
        if (*s)
            *s++ = 0;
        if (++argc == max)
            break;
    }
    return argc;
}

/* A fault ends the program with a line in the log (the first file it opened) and exit status 3, not with the
   system's fault dialog, which would wait for a key. */
static LONG WINAPI
fault(EXCEPTION_POINTERS *e)
{
    char line[96];
    int  len = nvc_fmt(line, sizeof(line), "EXCEPTION %08X at %08X\r\n", (u32) e->ExceptionRecord->ExceptionCode,
                       (u32) (UINT_PTR) e->ExceptionRecord->ExceptionAddress);
    if (files[0].used) {
        plat_write(&files[0], line, (u32) len);
        plat_sync(&files[0]);
    }
    ExitProcess(3);
    return EXCEPTION_EXECUTE_HANDLER;
}

void
_start(void)
{
    static char  line[512];
    static char *argv[32];
    const char  *cmd = GetCommandLineA();
    int          argc;
    SetUnhandledExceptionFilter(fault);
    nvc_fmt(line, sizeof(line), "%s", cmd);
    argc = split(line, argv, 32);
    ExitProcess((UINT) fe_main(argc > 0 ? argc - 1 : 0, argv + 1));
}
