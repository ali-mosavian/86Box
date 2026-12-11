/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          DDOVL.EXE OUTFILE [HOLD]: which overlay rectangles a
 *          DirectDraw HAL takes. It writes the HAL's overlay
 *          capabilities, alignment limits and the primary's size to
 *          OUTFILE, makes a 320x240 YUY2 (or UYVY) overlay of eight
 *          colour bars and calls UpdateOverlay with each source and
 *          destination in tries[], writing each result; a shown one stays
 *          HOLD seconds (default 5) before it is hidden. Windows 98 and
 *          XP; kernel32, user32, gdi32 and ddraw only. Based on the
 *          shared compat tools' DDCAPS.EXE, whose capability lines it
 *          keeps.
 *          Build:
 *            i686-w64-mingw32-gcc -Os -nostdlib -mwindows -e _start@0 ddovl.c -lkernel32 -luser32 -lgdi32 -o DDOVL.EXE
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#define WIN32_LEAN_AND_MEAN
#define CINTERFACE
#include <windows.h>
#include <ddraw.h>

static HANDLE out;

void *
memset(void *to, int value, size_t size)
{
    volatile BYTE *p = to;
    while (size--)
        *p++ = (BYTE) value;
    return to;
}

static void
say(const char *fmt, ...)
{
    char    line[256];
    DWORD   n;
    va_list ap;

    va_start(ap, fmt);
    n = wvsprintfA(line, fmt, ap);
    va_end(ap);
    WriteFile(out, line, n, &n, NULL);
}

void __stdcall start(void)
{
    static const BYTE bar[8][3] = {
        { 235, 128, 128 },
        { 210, 16,  146 },
        { 170, 166, 16  },
        { 145, 54,  34  },
        { 106, 202, 222 },
        { 81,  90,  240 },
        { 41,  240, 110 },
        { 16,  128, 128 }
    };
    static const GUID iid_dd7 = {
        0x15e65ec0, 0x3b9c, 0x11d2, { 0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b }
    };
    HRESULT(WINAPI * create)
    (GUID *, void **, const GUID *, IUnknown *);
    IDirectDraw7        *dd      = NULL;
    IDirectDrawSurface7 *primary = NULL, *overlay = NULL;
    DDCAPS               caps;
    DDSURFACEDESC2       desc;
    DDOVERLAYFX          fx;
    DWORD                codes[32], count = 32, i, hold = 0;
    HRESULT              r;
    /* src (all zero: the whole surface), dst, flags */
    static const struct {
        RECT  src, dst;
        DWORD flags;
    } tries[] = {
        { { 0, 0, 0, 0 },     { 0, 0, 320, 240 },     DDOVER_SHOW                          },
        { { 0, 0, 0, 0 },     { 100, 100, 420, 340 }, DDOVER_SHOW                          },
        { { 0, 0, 320, 240 }, { 100, 100, 420, 340 }, DDOVER_SHOW                          },
        { { 0, 0, 0, 0 },     { 100, 100, 740, 580 }, DDOVER_SHOW                          },
        { { 0, 0, 0, 0 },     { 100, 100, 420, 340 }, DDOVER_SHOW | DDOVER_KEYDESTOVERRIDE },
        { { 0, 0, 0, 0 },     { 100, 100, 740, 580 }, DDOVER_SHOW | DDOVER_KEYDESTOVERRIDE },
        { { 0, 0, 160, 120 }, { 100, 100, 740, 580 }, DDOVER_SHOW | DDOVER_KEYDESTOVERRIDE },
    };
    DWORD t;
    char *cmd = GetCommandLineA(), path[128], *p = path;
    HWND  window;

    while (*cmd && *cmd != ' ')
        cmd++;
    while (*cmd == ' ')
        cmd++;
    while (*cmd && *cmd != ' ' && p < path + sizeof(path) - 1)
        *p++ = *cmd++;
    *p = 0;
    while (*cmd == ' ')
        cmd++;
    while (*cmd >= '0' && *cmd <= '9')
        hold = hold * 10 + *cmd++ - '0';
    out    = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    create = (void *) GetProcAddress(LoadLibraryA("ddraw.dll"), "DirectDrawCreateEx");
    r      = create ? create(NULL, (void **) &dd, &iid_dd7, NULL) : 1;
    say("DirectDrawCreateEx %08lx\r\n", r);
    if (r)
        ExitProcess(1);
    ZeroMemory(&caps, sizeof(caps));
    caps.dwSize = sizeof(caps);
    r           = IDirectDraw7_GetCaps(dd, &caps, NULL);
    say("GetCaps %08lx: caps %08lx, OVERLAY %d, OVERLAYFOURCC %d, OVERLAYSTRETCH %d, max visible overlays %lu, current %lu\r\n",
        r, caps.dwCaps, !!(caps.dwCaps & DDCAPS_OVERLAY), !!(caps.dwCaps & DDCAPS_OVERLAYFOURCC),
        !!(caps.dwCaps & DDCAPS_OVERLAYSTRETCH), caps.dwMaxVisibleOverlays, caps.dwCurrVisibleOverlays);
    say("caps2 %08lx, CKey caps %08lx, min stretch %lu, max stretch %lu\r\n", caps.dwCaps2, caps.dwCKeyCaps,
        caps.dwMinOverlayStretch, caps.dwMaxOverlayStretch);
    say("align: boundary src %lu, size src %lu, boundary dest %lu, size dest %lu, stride %lu (caps bits %lx)\r\n",
        caps.dwAlignBoundarySrc, caps.dwAlignSizeSrc, caps.dwAlignBoundaryDest, caps.dwAlignSizeDest,
        caps.dwAlignStrideAlign, caps.dwCaps & 0x3f);
    r = IDirectDraw7_GetFourCCCodes(dd, &count, codes);
    say("GetFourCCCodes %08lx: %lu:", r, count);
    for (i = 0; i < count && i < 32; i++)
        say(" %c%c%c%c", codes[i] & 255, (codes[i] >> 8) & 255, (codes[i] >> 16) & 255, codes[i] >> 24);
    say("\r\n");
    if (!hold)
        hold = 5;
    {
        WNDCLASSA cls;
        ZeroMemory(&cls, sizeof(cls));
        cls.lpfnWndProc   = DefWindowProcA;
        cls.hInstance     = GetModuleHandleA(NULL);
        cls.hbrBackground = GetStockObject(BLACK_BRUSH); /* the colour key */
        cls.lpszClassName = "ddcaps";
        RegisterClassA(&cls);
        window = CreateWindowExA(WS_EX_TOPMOST, "ddcaps", "ddcaps", WS_POPUP | WS_VISIBLE, 100, 100, 640, 480, NULL, NULL,
                                 GetModuleHandleA(NULL), NULL);
        r      = IDirectDraw7_SetCooperativeLevel(dd, window, DDSCL_NORMAL);
        ZeroMemory(&desc, sizeof(desc));
        desc.dwSize         = sizeof(desc);
        desc.dwFlags        = DDSD_CAPS;
        desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
        r                   = IDirectDraw7_CreateSurface(dd, &desc, &primary, NULL);
        say("primary %08lx\r\n", r);
        if (primary) {
            ZeroMemory(&desc, sizeof(desc));
            desc.dwSize = sizeof(desc);
            r           = IDirectDrawSurface7_GetSurfaceDesc(primary, &desc);
            say("primary desc %08lx: %lux%lu, %lu bpp, pitch %ld\r\n", r, desc.dwWidth, desc.dwHeight,
                desc.ddpfPixelFormat.dwRGBBitCount, desc.lPitch);
        }
        for (i = 0; i < 4 && !overlay && primary; i++) {
            ZeroMemory(&desc, sizeof(desc));
            desc.dwSize                   = sizeof(desc);
            desc.dwFlags                  = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
            desc.ddsCaps.dwCaps           = DDSCAPS_OVERLAY | (i & 2 ? 0 : DDSCAPS_VIDEOMEMORY);
            desc.dwWidth                  = 320;
            desc.dwHeight                 = 240;
            desc.ddpfPixelFormat.dwSize   = sizeof(desc.ddpfPixelFormat);
            desc.ddpfPixelFormat.dwFlags  = DDPF_FOURCC;
            desc.ddpfPixelFormat.dwFourCC = i & 1 ? MAKEFOURCC('U', 'Y', 'V', 'Y') : MAKEFOURCC('Y', 'U', 'Y', '2');
            r                             = IDirectDraw7_CreateSurface(dd, &desc, &overlay, NULL);
            say("overlay surface %s%s %08lx\r\n", i & 1 ? "UYVY" : "YUY2", i & 2 ? "" : " in video memory", r);
        }
        if (overlay) {
            const int uyvy = !(i & 1); /* i is one past the attempt that worked */
            ZeroMemory(&desc, sizeof(desc));
            desc.dwSize = sizeof(desc);
            r           = IDirectDrawSurface7_Lock(overlay, NULL, &desc, DDLOCK_WAIT, NULL);
            say("Lock %08lx, pitch %ld\r\n", r, desc.lPitch);
            if (!r) {
                DWORD x, y;
                for (y = 0; y < 240; y++)
                    for (x = 0; x < 320; x += 2) {
                        BYTE       *t = (BYTE *) desc.lpSurface + y * desc.lPitch + x * 2;
                        const BYTE *b = bar[x / 40];
                        t[uyvy] = t[2 + uyvy] = b[0];
                        t[1 - uyvy]           = b[1];
                        t[3 - uyvy]           = b[2];
                    }
                IDirectDrawSurface7_Unlock(overlay, NULL);
            }
            ZeroMemory(&fx, sizeof(fx));
            fx.dwSize                               = sizeof(fx);
            fx.dckDestColorkey.dwColorSpaceLowValue = fx.dckDestColorkey.dwColorSpaceHighValue = 0; /* the window's black */
            UpdateWindow(window);
            for (t = 0; t < sizeof(tries) / sizeof(tries[0]); t++) {
                RECT from = tries[t].src, to = tries[t].dst;
                r = IDirectDrawSurface7_UpdateOverlay(overlay, from.right ? &from : NULL, primary, &to, tries[t].flags,
                                                      &fx);
                say("UpdateOverlay %lu: src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld flags %lx: %08lx\r\n", t, from.left,
                    from.top, from.right, from.bottom, to.left, to.top, to.right, to.bottom, tries[t].flags, r);
                if (r)
                    continue;
                for (i = 0; i < hold * 10; i++) {
                    MSG msg;
                    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
                        DispatchMessageA(&msg);
                    Sleep(100);
                }
                r = IDirectDrawSurface7_UpdateOverlay(overlay, NULL, primary, NULL, DDOVER_HIDE, NULL);
                say("hide %08lx\r\n", r);
            }
            IDirectDrawSurface7_Release(overlay);
        }
        if (primary)
            IDirectDrawSurface7_Release(primary);
    }
    IDirectDraw7_Release(dd);
    say("done\r\n");
    CloseHandle(out);
    ExitProcess(0);
}
