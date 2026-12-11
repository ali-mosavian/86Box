/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          RSTATE.EXE OUTFILE [HOLD]: how a Direct3D 6 HAL takes the
 *          render states retired after Direct3D 6 and the colour key, as
 *          known state for a register trace: polygon stipple, line
 *          patterns, ROP2, the plane mask and texture colour keys.
 *          Direct3D 7 drops STIPPLEENABLE, ROP2 and PLANEMASK, so the
 *          probe talks to the HAL through IDirectDraw4, IDirect3D3 and
 *          IDirect3DDevice3. It writes the HAL's line and triangle caps
 *          to OUTFILE, then each case, its tick and each call's answer.
 *          Each case stays HOLD seconds (default 2). The clear colour
 *          carries the phase and case number ((phase << 19) | (case <<
 *          10): 565 red = phase, green = case); every draw leaves the
 *          bottom 32 lines to it. Vertices are pre-transformed, at whole
 *          pixels (Direct3D's pixel centres). Quads cover x 0 to 640 and
 *          y 0 to 448, their texture coordinates (x + 0.5) / 640 and (y +
 *          0.5) / 448 at pixel (x, y), so a texel is 10 x 7 pixels and no
 *          pixel centre lies on a texel's edge. Point sampling, no
 *          dither, no depth, no lighting, no culling. The textures are
 *          64x64 RGB565, so every texel reaches the frame buffer exactly:
 *          A's texel (x, y) red 4x, green 4y, blue 255 - 4x; B's red 255
 *          - 4y, green 4x, blue 255 or 64 in a checker of 8x8 blocks; K's
 *          F81Fh (its colour key) where x < 32, else red 4x, green 128,
 *          blue 4y.
 *            Phase 1: a white quad under STIPPLEENABLE, row r of the
 *                     pattern (1 << r), with F0000000h in rows 0 to 7;
 *                     then stippling off with the pattern kept.
 *            Phase 2: white lines under LINEPATTERN: eight horizontal
 *                     lines, y 24 to 192 every 24, from x 40, 37 + 11k
 *                     pixels long, the odd ones drawn right to left,
 *                     pattern 00F3h repeat 2; a strip of four segments;
 *                     the pattern FFFFh, and repeat 0, which both draw
 *                     solid lines.
 *            Phase 3: A drawn, then B over it under ROP2: XORPEN, NOT,
 *                     MERGEPEN, COPYPEN, and COPYPEN under PLANEMASK
 *                     07E0h.
 *            Phase 4: K with COLORKEYENABLE, then without.
 *          Windows 98 and XP; kernel32, user32 and gdi32 linked,
 *          ddraw.dll loaded. Based on MSTAGE.EXE (mstage.c).
 *          Build:
 *            i686-w64-mingw32-gcc -Os -nostdlib -mwindows -e _start@0 rstate.c -ldxguid -lkernel32 -luser32 -lgdi32 -lgcc \
 *              -o RSTATE.EXE
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#define WIN32_LEAN_AND_MEAN
#define CINTERFACE
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>

#define SIZE   64
#define MAXFMT 32
#define FVF    (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)
#define WHITE  0xffffffff
#define KEY    0xf81f /* K's colour key, magenta in 565 */

typedef struct {
    float x, y, z, rhw;
    DWORD diffuse;
    float u, v;
} vertex;

enum { TEX_A,
       TEX_B,
       TEX_K,
       TEXTURES };

static HANDLE               out;
static DDPIXELFORMAT        formats[MAXFMT];
static int                  nformats;
static IDirectDrawSurface4 *primary, *surfaces[TEXTURES];
static IDirect3DTexture2   *textures[TEXTURES];
static IDirect3DDevice3    *dev;
static IDirect3DViewport3  *viewport;
static DWORD                hold;

void *
memset(void *to, int value, size_t size)
{
    volatile BYTE *p = to;
    while (size--)
        *p++ = (BYTE) value;
    return to;
}

void *
memcpy(void *to, const void *from, size_t size)
{
    volatile BYTE *p = to;
    const BYTE    *q = from;
    while (size--)
        *p++ = *q++;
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

static HRESULT CALLBACK
format(DDPIXELFORMAT *pf, void *context)
{
    (void) context;
    if (nformats < MAXFMT)
        formats[nformats++] = *pf;
    return D3DENUMRET_OK;
}

/* Texel (x, y) of texture k in 565. */
static WORD
texel(int k, int x, int y)
{
    int r, g, b;

    switch (k) {
        case TEX_A:
            r = 4 * x, g = 4 * y, b = 255 - 4 * x;
            break;
        case TEX_B:
            r = 255 - 4 * y, g = 4 * x, b = (((x >> 3) ^ (y >> 3)) & 1) ? 255 : 64;
            break;
        default:
            if (x < 32)
                return KEY;
            r = 4 * x, g = 128, b = 4 * y;
            break;
    }
    return (WORD) (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* A managed SIZE x SIZE texture k in the 565 format pf, filled, K with its colour key. */
static void
texture(IDirectDraw4 *dd, int k, const DDPIXELFORMAT *pf)
{
    IDirectDrawSurface4 *s = NULL;
    DDSURFACEDESC2       desc;
    HRESULT              r;
    int                  x, y;

    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize          = sizeof(desc);
    desc.dwFlags         = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    desc.ddsCaps.dwCaps  = DDSCAPS_TEXTURE;
    desc.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
    desc.dwWidth = desc.dwHeight = SIZE;
    desc.ddpfPixelFormat         = *pf;
    if (k == TEX_K) {
        desc.dwFlags |= DDSD_CKSRCBLT;
        desc.ddckCKSrcBlt.dwColorSpaceLowValue = desc.ddckCKSrcBlt.dwColorSpaceHighValue = KEY;
    }
    r = IDirectDraw4_CreateSurface(dd, &desc, &s, NULL);
    if (r) {
        say("texture %d: CreateSurface %08lx\r\n", k, r);
        return;
    }
    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize = sizeof(desc);
    r           = IDirectDrawSurface4_Lock(s, NULL, &desc, DDLOCK_WAIT, NULL);
    if (r) {
        say("texture %d: Lock %08lx\r\n", k, r);
        IDirectDrawSurface4_Release(s);
        return;
    }
    for (y = 0; y < SIZE; y++)
        for (x = 0; x < SIZE; x++)
            ((WORD *) ((BYTE *) desc.lpSurface + y * desc.lPitch))[x] = texel(k, x, y);
    IDirectDrawSurface4_Unlock(s, NULL);
    r = IDirectDrawSurface4_QueryInterface(s, &IID_IDirect3DTexture2, (void **) &textures[k]);
    if (r)
        say("texture %d: QueryInterface %08lx\r\n", k, r);
    surfaces[k] = s;
}

static HRESULT
rs(D3DRENDERSTATETYPE type, DWORD value)
{
    return IDirect3DDevice3_SetRenderState(dev, type, value);
}

static void
stage(DWORD type, DWORD value)
{
    IDirect3DDevice3_SetTextureStageState(dev, 0, type, value);
}

/* Stage 0 reads texture k, or the diffuse colour for -1. */
static void
source(int k)
{
    IDirect3DDevice3_SetTexture(dev, 0, k >= 0 ? textures[k] : NULL);
    stage(D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    stage(D3DTSS_COLORARG1, k >= 0 ? D3DTA_TEXTURE : D3DTA_DIFFUSE);
    stage(D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    stage(D3DTSS_ALPHAARG1, k >= 0 ? D3DTA_TEXTURE : D3DTA_DIFFUSE);
}

static HRESULT
quad(int k)
{
    static vertex v[4] = {
        { 0,   0,   0.5f, 1, WHITE, 0.5f / 640,   0.5f / 448   },
        { 640, 0,   0.5f, 1, WHITE, 640.5f / 640, 0.5f / 448   },
        { 0,   448, 0.5f, 1, WHITE, 0.5f / 640,   448.5f / 448 },
        { 640, 448, 0.5f, 1, WHITE, 640.5f / 640, 448.5f / 448 },
    };

    source(k);
    return IDirect3DDevice3_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, FVF, v, 4, 0);
}

static void
at(vertex *v, float x, float y)
{
    v->x = x, v->y = y, v->z = 0.5f, v->rhw = 1, v->diffuse = WHITE, v->u = v->v = 0;
}

/* The eight horizontal lines as a line list. */
static HRESULT
lines(void)
{
    vertex v[16];
    int    k;

    for (k = 0; k < 8; k++) {
        const float y = 24.0f * (k + 1), x0 = 40, x1 = 40.0f + 37 + 11 * k;
        at(&v[2 * k], k & 1 ? x1 : x0, y);
        at(&v[2 * k + 1], k & 1 ? x0 : x1, y);
    }
    source(-1);
    return IDirect3DDevice3_DrawPrimitive(dev, D3DPT_LINELIST, FVF, v, 16, 0);
}

/* A strip: right, down, left, up. */
static HRESULT
strip(void)
{
    static const float xy[5][2] = {
        { 40,  300 },
        { 440, 300 },
        { 440, 420 },
        { 100, 420 },
        { 100, 330 }
    };
    vertex v[5];
    int    i;

    for (i = 0; i < 5; i++)
        at(&v[i], xy[i][0], xy[i][1]);
    source(-1);
    return IDirect3DDevice3_DrawPrimitive(dev, D3DPT_LINESTRIP, FVF, v, 5, 0);
}

/* Returns every state the cases change to its default. */
static void
defaults(void)
{
    rs(D3DRENDERSTATE_STIPPLEENABLE, FALSE);
    rs(D3DRENDERSTATE_LINEPATTERN, 0);
    rs(D3DRENDERSTATE_ROP2, R2_COPYPEN);
    rs(D3DRENDERSTATE_PLANEMASK, 0xffffffff);
    rs(D3DRENDERSTATE_COLORKEYENABLE, FALSE);
}

static void
begin(int phase, int n)
{
    D3DRECT r = { 0, 0, 640, 480 };

    IDirect3DViewport3_Clear2(viewport, 1, &r, D3DCLEAR_TARGET, ((DWORD) phase << 19) | ((DWORD) n << 10), 1.0f, 0);
    IDirect3DDevice3_BeginScene(dev);
}

/* Ends case phase.n, its draws' answers d0 and d1 and its state's s, and holds it. */
static void
end(int phase, int n, const char *name, HRESULT s, HRESULT d0, HRESULT d1)
{
    DWORD i;

    IDirect3DDevice3_EndScene(dev);
    say("case %d.%d at %lu: %s; state %08lx; draws %08lx %08lx\r\n", phase, n, GetTickCount(), name, s, d0, d1);
    IDirectDrawSurface4_Flip(primary, NULL, DDFLIP_WAIT);
    for (i = 0; i < hold * 10; i++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(100);
    }
    defaults();
}

static DWORD
pattern(WORD repeat, WORD bits)
{
    return (DWORD) repeat | ((DWORD) bits << 16); /* D3DLINEPATTERN: wRepeatFactor, then wLinePattern */
}

static void
cases(void)
{
    static const struct {
        DWORD       rop, mask;
        const char *name;
    } rops[] = {
        { R2_XORPEN,   0xffffffff, "B over A, XORPEN"                    },
        { R2_NOT,      0xffffffff, "B over A, NOT"                       },
        { R2_MERGEPEN, 0xffffffff, "B over A, MERGEPEN"                  },
        { R2_COPYPEN,  0xffffffff, "B over A, COPYPEN"                   },
        { R2_COPYPEN,  0x07e0,     "B over A, COPYPEN, plane mask 07E0h" },
    };
    HRESULT s, d0, d1;
    int     i;

    for (i = 0; i < 32; i++)
        rs((D3DRENDERSTATETYPE) (D3DRENDERSTATE_STIPPLEPATTERN00 + i), (1u << i) | (i < 8 ? 0xf0000000u : 0));
    begin(1, 0);
    s  = rs(D3DRENDERSTATE_STIPPLEENABLE, TRUE);
    d0 = quad(-1);
    end(1, 0, "stippled quad", s, d0, 0);
    begin(1, 1);
    d0 = quad(-1);
    end(1, 1, "quad, stipple off", 0, d0, 0);

    begin(2, 0);
    s  = rs(D3DRENDERSTATE_LINEPATTERN, pattern(2, 0x00f3));
    d0 = lines();
    end(2, 0, "line list, pattern 00F3h repeat 2", s, d0, 0);
    begin(2, 1);
    s  = rs(D3DRENDERSTATE_LINEPATTERN, pattern(2, 0x00f3));
    d0 = strip();
    end(2, 1, "line strip, pattern 00F3h repeat 2", s, d0, 0);
    begin(2, 2);
    s  = rs(D3DRENDERSTATE_LINEPATTERN, pattern(1, 0xffff));
    d0 = lines();
    end(2, 2, "line list, pattern FFFFh", s, d0, 0);
    begin(2, 3);
    s  = rs(D3DRENDERSTATE_LINEPATTERN, pattern(0, 0x00f3));
    d0 = lines();
    end(2, 3, "line list, repeat 0", s, d0, 0);

    for (i = 0; i < (int) (sizeof(rops) / sizeof(rops[0])); i++) {
        begin(3, i);
        d0 = quad(TEX_A);
        s  = rs(D3DRENDERSTATE_ROP2, rops[i].rop) | rs(D3DRENDERSTATE_PLANEMASK, rops[i].mask);
        d1 = quad(TEX_B);
        end(3, i, rops[i].name, s, d0, d1);
    }

    begin(4, 0);
    s  = rs(D3DRENDERSTATE_COLORKEYENABLE, TRUE);
    d0 = quad(TEX_K);
    end(4, 0, "K, colour key on", s, d0, 0);
    begin(4, 1);
    d0 = quad(TEX_K);
    end(4, 1, "K, colour key off", 0, d0, 0);
}

void __stdcall start(void)
{
    HRESULT(WINAPI * create)
    (GUID *, IDirectDraw **, IUnknown *);
    IDirectDraw         *dd1  = NULL;
    IDirectDraw4        *dd   = NULL;
    IDirect3D3          *d3d  = NULL;
    IDirectDrawSurface4 *back = NULL;
    DDSURFACEDESC2       desc;
    DDSCAPS2             caps;
    D3DDEVICEDESC        hal, hel;
    D3DVIEWPORT2         vp;
    const DDPIXELFORMAT *rgb565 = NULL;
    HRESULT              r;
    HWND                 window;
    WNDCLASSA            cls;
    char                *cmd = GetCommandLineA(), path[128], *p = path;
    int                  i;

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
    if (!hold)
        hold = 2;
    out = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_FLAG_WRITE_THROUGH, NULL);

    ZeroMemory(&cls, sizeof(cls));
    cls.lpfnWndProc   = DefWindowProcA;
    cls.hInstance     = GetModuleHandleA(NULL);
    cls.hbrBackground = GetStockObject(BLACK_BRUSH);
    cls.lpszClassName = "rstate";
    RegisterClassA(&cls);
    window = CreateWindowExA(WS_EX_TOPMOST, "rstate", "rstate", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
                             GetModuleHandleA(NULL), NULL);

    create = (void *) GetProcAddress(LoadLibraryA("ddraw.dll"), "DirectDrawCreate");
    r      = create ? create(NULL, &dd1, NULL) : 1;
    if (!r)
        r = IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw4, (void **) &dd);
    say("DirectDraw4 %08lx\r\n", r);
    if (r)
        ExitProcess(1);
    r = IDirectDraw4_SetCooperativeLevel(dd, window, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    say("SetCooperativeLevel %08lx\r\n", r);
    r = IDirectDraw4_SetDisplayMode(dd, 640, 480, 16, 0, 0);
    say("SetDisplayMode 640x480x16 %08lx\r\n", r);
    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize            = sizeof(desc);
    desc.dwFlags           = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    desc.ddsCaps.dwCaps    = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    desc.dwBackBufferCount = 1;
    r                      = IDirectDraw4_CreateSurface(dd, &desc, &primary, NULL);
    say("flip chain %08lx\r\n", r);
    if (r)
        goto done;
    ZeroMemory(&caps, sizeof(caps));
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    r           = IDirectDrawSurface4_GetAttachedSurface(primary, &caps, &back);
    if (!r)
        r = IDirectDraw4_QueryInterface(dd, &IID_IDirect3D3, (void **) &d3d);
    if (!r)
        r = IDirect3D3_CreateDevice(d3d, &IID_IDirect3DHALDevice, back, &dev, NULL);
    say("HAL device %08lx\r\n", r);
    if (r)
        goto done;
    ZeroMemory(&hal, sizeof(hal));
    ZeroMemory(&hel, sizeof(hel));
    hal.dwSize = hel.dwSize = sizeof(hal);
    r                       = IDirect3DDevice3_GetCaps(dev, &hal, &hel);
    say("GetCaps %08lx: line raster %08lx misc %08lx; triangle raster %08lx misc %08lx texture %08lx\r\n", r,
        hal.dpcLineCaps.dwRasterCaps, hal.dpcLineCaps.dwMiscCaps, hal.dpcTriCaps.dwRasterCaps,
        hal.dpcTriCaps.dwMiscCaps, hal.dpcTriCaps.dwTextureCaps);
    r = IDirect3D3_CreateViewport(d3d, &viewport, NULL);
    if (!r)
        r = IDirect3DDevice3_AddViewport(dev, viewport);
    ZeroMemory(&vp, sizeof(vp));
    vp.dwSize   = sizeof(vp);
    vp.dwWidth  = 640;
    vp.dwHeight = 480;
    vp.dvClipX = -1, vp.dvClipY = 1, vp.dvClipWidth = 2, vp.dvClipHeight = 2, vp.dvMaxZ = 1;
    if (!r)
        r = IDirect3DViewport3_SetViewport2(viewport, &vp);
    if (!r)
        r = IDirect3DDevice3_SetCurrentViewport(dev, viewport);
    say("viewport %08lx\r\n", r);
    if (r)
        goto done;
    IDirect3DDevice3_EnumTextureFormats(dev, format, NULL);
    for (i = 0; i < nformats; i++)
        if ((formats[i].dwFlags & DDPF_RGB) && !(formats[i].dwFlags & DDPF_ALPHAPIXELS) && formats[i].dwRGBBitCount == 16
            && formats[i].dwGBitMask == 0x07e0)
            rgb565 = &formats[i];
    say("RGB565 %s\r\n", rgb565 ? "found" : "missing");
    if (!rgb565)
        goto done;
    for (i = 0; i < TEXTURES; i++)
        texture(dd, i, rgb565);

    rs(D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
    rs(D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    rs(D3DRENDERSTATE_DITHERENABLE, FALSE);
    rs(D3DRENDERSTATE_LIGHTING, FALSE);
    rs(D3DRENDERSTATE_SPECULARENABLE, FALSE);
    rs(D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    stage(D3DTSS_ADDRESS, D3DTADDRESS_WRAP);
    stage(D3DTSS_MAGFILTER, D3DTFG_POINT);
    stage(D3DTSS_MINFILTER, D3DTFN_POINT);
    stage(D3DTSS_MIPFILTER, D3DTFP_NONE);
    IDirect3DDevice3_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice3_SetTextureStageState(dev, 1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    defaults();
    cases();

done:
    for (i = 0; i < TEXTURES; i++) {
        if (textures[i])
            IDirect3DTexture2_Release(textures[i]);
        if (surfaces[i])
            IDirectDrawSurface4_Release(surfaces[i]);
    }
    if (viewport)
        IDirect3DViewport3_Release(viewport);
    if (dev)
        IDirect3DDevice3_Release(dev);
    if (d3d)
        IDirect3D3_Release(d3d);
    if (primary)
        IDirectDrawSurface4_Release(primary);
    IDirectDraw4_RestoreDisplayMode(dd);
    IDirectDraw4_SetCooperativeLevel(dd, window, DDSCL_NORMAL);
    IDirectDraw4_Release(dd);
    IDirectDraw_Release(dd1);
    say("done\r\n");
    CloseHandle(out);
    ExitProcess(0);
}
