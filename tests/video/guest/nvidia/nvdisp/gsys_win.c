/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The nvdisp programs' Windows layer (gsys.h): entry point, log,
 *          the full-screen window, the step marker, monochrome pointers
 *          and the host's F9. Formatting is user32's wvsprintfA, so there
 *          is no C runtime and the same binary runs on 98 and XP.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include "gsys.h"

HWND gsys_wnd;
int  gsys_w, gsys_h;

static HANDLE   log_file = INVALID_HANDLE_VALUE;
static COLORREF background;
static void (*painter)(HDC dc);
static HCURSOR      pointer;
static int          marker[3]; /* program, step, action */
static int          painting = 1;
static volatile int key_seen;

static const COLORREF colours[8] = {
    RGB(0, 0, 0),
    RGB(255, 0, 0),
    RGB(0, 255, 0),
    RGB(0, 0, 255),
    RGB(255, 255, 0),
    RGB(0, 255, 255),
    RGB(255, 0, 255),
    RGB(255, 255, 255),
};

/* The compiler may emit these for structure copies and initialisers. */
void *
memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char) c;
    return d;
}

void *
memcpy(void *d, const void *s, unsigned n)
{
    unsigned char       *p = d;
    const unsigned char *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

COLORREF
gsys_colour(int index)
{
    return colours[index & 7];
}

void
gsys_log(const char *fmt, ...)
{
    char    line[1100];
    int     len;
    DWORD   done;
    va_list ap;
    va_start(ap, fmt);
    len = wsprintfA(line, "%8lu ", GetTickCount());
    len += wvsprintfA(line + len, fmt, ap);
    va_end(ap);
    line[len++] = '\r';
    line[len++] = '\n';
    if (log_file != INVALID_HANDLE_VALUE) {
        WriteFile(log_file, line, (DWORD) len, &done, NULL);
        FlushFileBuffers(log_file);
    }
}

void *
gsys_proc(const char *dll, const char *name)
{
    HMODULE m = LoadLibraryA(dll);
    return m ? (void *) GetProcAddress(m, name) : NULL;
}

void
gsys_log_mode(const char *what, const DEVMODEA *m)
{
    gsys_log("%s: %lux%lu, %lu bits, %lu Hz, flags %08lX", what, m->dmPelsWidth, m->dmPelsHeight, m->dmBitsPerPel,
             m->dmDisplayFrequency, m->dmDisplayFlags);
}

/* The first listed mode of that size and depth, or 0. */
static int
listed(DWORD w, DWORD h, DWORD bpp, DEVMODEA *found)
{
    DEVMODEA m;
    DWORD    i;
    for (i = 0;; i++) {
        memset(&m, 0, sizeof(m));
        m.dmSize = sizeof(m);
        if (!EnumDisplaySettingsA(NULL, i, &m))
            return 0;
        if (m.dmPelsWidth == w && m.dmPelsHeight == h && m.dmBitsPerPel == bpp) {
            *found = m;
            return 1;
        }
    }
}

int
gsys_set_mode(DWORD w, DWORD h, DWORD bpp)
{
    DEVMODEA m;
    LONG     r;
    if (!listed(w, h, bpp, &m)) {
        gsys_log("%lux%lu, %lu bits: not listed", w, h, bpp);
        return 0;
    }
    m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
    r          = ChangeDisplaySettingsA(&m, CDS_FULLSCREEN);
    gsys_log_mode("set", &m);
    gsys_log("ChangeDisplaySettings: %ld", (long) r);
    if (r != DISP_CHANGE_SUCCESSFUL)
        return 0;
    gsys_resize();
    return 1;
}

void
gsys_set_background(COLORREF c)
{
    background = c;
}

void
gsys_set_painter(void (*paint)(HDC dc))
{
    painter = paint;
}

void
gsys_set_cursor(HCURSOR c)
{
    pointer = c;
    SetCursor(c);
}

HCURSOR
gsys_pointer(const char *left, const char *right)
{
    static BYTE and_mask[32 * 4], xor_mask[32 * 4];
    int         row, b;
    for (row = 0; row < 32; row++)
        for (b = 0; b < 4; b++) {
            const char kind       = (b < 2 ? left : right)[row];
            and_mask[row * 4 + b] = (kind == 'i' || kind == '.') ? 0xff : 0x00;
            xor_mask[row * 4 + b] = (kind == 'i' || kind == 'w') ? 0xff : 0x00;
        }
    return CreateCursor(GetModuleHandleA(NULL), 0, 0, 32, 32, and_mask, xor_mask);
}

void
gsys_set_painting(int on)
{
    painting = on;
}

static void
paint_squares(HDC dc, const int *digits)
{
    int i;
    for (i = 0; i < 4; i++) {
        RECT   m = { 16 * i, 0, 16 * i + 16, 16 };
        HBRUSH c = CreateSolidBrush(colours[i ? digits[i - 1] : GSYS_MAGENTA]);
        FillRect(dc, &m, c);
        DeleteObject(c);
    }
}

void
gsys_paint_marker(HDC dc, int step, int action)
{
    const int digits[3] = { gsys_program, step, action };
    paint_squares(dc, digits);
}

static void
paint(HDC dc)
{
    RECT   r = { 0, 0, gsys_w, gsys_h };
    HBRUSH b = CreateSolidBrush(background);
    FillRect(dc, &r, b);
    DeleteObject(b);
    if (painter)
        painter(dc);
    paint_squares(dc, marker);
}

static LRESULT CALLBACK
wndproc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
        case WM_PAINT:
            {
                PAINTSTRUCT ps;
                HDC         dc = BeginPaint(w, &ps);
                if (painting)
                    paint(dc);
                EndPaint(w, &ps);
                return 0;
            }
        case WM_ERASEBKGND:
            return 1;
        case WM_SETCURSOR:
            if (pointer) {
                SetCursor(pointer);
                return TRUE;
            }
            break;
        case WM_KEYDOWN:
            if (wp == VK_F9)
                key_seen = 1;
            return 0;
        case WM_CLOSE:
            return 0;
        default:
            break;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

void
gsys_pump(DWORD ms)
{
    DWORD start = GetTickCount();
    do {
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        Sleep(10);
    } while (GetTickCount() - start < ms);
}

void
gsys_resize(void)
{
    gsys_w = GetSystemMetrics(SM_CXSCREEN);
    gsys_h = GetSystemMetrics(SM_CYSCREEN);
    MoveWindow(gsys_wnd, 0, 0, gsys_w, gsys_h, TRUE);
    gsys_repaint();
}

void
gsys_repaint(void)
{
    InvalidateRect(gsys_wnd, NULL, FALSE);
    UpdateWindow(gsys_wnd);
    GdiFlush();
}

/* F9 from the host: the window's own key message, or the key's state for when another window has the focus. */
void
gsys_wait_key(void)
{
    key_seen = 0;
    GetAsyncKeyState(VK_F9);
    for (;;) {
        gsys_pump(0);
        if (key_seen || (GetAsyncKeyState(VK_F9) & 0x8001))
            break;
    }
    while (GetAsyncKeyState(VK_F9) & 0x8000)
        gsys_pump(0);
    gsys_pump(50);
}

void
gsys_step(int step, int action, const char *what)
{
    marker[0] = gsys_program;
    marker[1] = step;
    marker[2] = action;
    gsys_repaint();
    gsys_log("STEP %d.%d.%d %s", gsys_program, step, action, what);
    gsys_wait_key();
}

/* -o DIR: the log goes to DIR<name>.log. */
static void
open_log(int argc, char **argv)
{
    char path[MAX_PATH];
    int  i;
    lstrcpyA(path, "");
    for (i = 0; i + 1 < argc; i++)
        if (!lstrcmpA(argv[i], "-o"))
            lstrcpynA(path, argv[i + 1], MAX_PATH - 32);
    lstrcatA(path, gsys_name);
    lstrcatA(path, ".log");
    log_file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static int
split(char *s, char **argv, int max)
{
    int argc = 0;
    while (*s && argc < max) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s)
            break;
        if (*s == '"') {
            argv[argc++] = ++s;
            while (*s && *s != '"')
                s++;
        } else {
            argv[argc++] = s;
            while (*s && *s != ' ' && *s != '\t')
                s++;
        }
        if (*s)
            *s++ = 0;
    }
    return argc;
}

static LONG WINAPI
fault(EXCEPTION_POINTERS *e)
{
    gsys_log("EXCEPTION %08lX at %08lX", e->ExceptionRecord->ExceptionCode,
             (DWORD) (UINT_PTR) e->ExceptionRecord->ExceptionAddress);
    ExitProcess(3);
    return EXCEPTION_EXECUTE_HANDLER;
}

void
_start(void)
{
    static char  line[512];
    static char *argv[16];
    WNDCLASSA    wc;
    int          argc, rc;
    SetUnhandledExceptionFilter(fault);
    lstrcpynA(line, GetCommandLineA(), sizeof(line));
    argc = split(line, argv, 16);
    open_log(argc, argv);
    gsys_w = GetSystemMetrics(SM_CXSCREEN);
    gsys_h = GetSystemMetrics(SM_CYSCREEN);
    {
        HDC dc = GetDC(NULL);
        gsys_log("%s: screen %dx%d, %d bits a pixel, Windows %08lX", gsys_name, gsys_w, gsys_h,
                 GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES), GetVersion());
        ReleaseDC(NULL, dc);
    }
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc   = wndproc;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.lpszClassName = "gsys";
    RegisterClassA(&wc);
    background = colours[GSYS_WHITE];
    gsys_wnd   = CreateWindowExA(WS_EX_TOPMOST, "gsys", gsys_name, WS_POPUP | WS_VISIBLE, 0, 0, gsys_w, gsys_h, NULL,
                                 NULL, wc.hInstance, NULL);
    SetForegroundWindow(gsys_wnd);
    SetFocus(gsys_wnd);
    gsys_pump(100);
    rc = gsys_main(argc > 0 ? argc - 1 : 0, argv + 1);
    gsys_log("end rc=%d", rc);
    if (log_file != INVALID_HANDLE_VALUE)
        CloseHandle(log_file);
    DestroyWindow(gsys_wnd);
    ExitProcess((UINT) rc);
}
