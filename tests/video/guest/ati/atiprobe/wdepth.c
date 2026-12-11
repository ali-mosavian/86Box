/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          WDEPTH.EXE OUTFILE [HOLD]: how a Direct3D 6 HAL sets up W
 *          buffering (D3DRENDERSTATE_ZENABLE D3DZB_USEW), as known state
 *          for a register trace. For every depth format the HAL
 *          enumerates (IDirect3D3::EnumZBufferFormats), it attaches that
 *          depth buffer, makes a HAL device and draws two quads under
 *          ZFUNC LESS: A red over x 0 to 400, then B green over x 240 to
 *          640, both over y 0 to 448. The overlap shows which won. Each
 *          phase is one depth format (phase 5 the first); each case:
 *            .0  W buffer, W far 100 (projection near 1, far 100): A at z
 *                0.2 and W 80, B at z 0.8 and W 5. W picks B (green); a Z
 *                buffer would pick A (red).
 *            .1  The same draws under a Z buffer (ZENABLE TRUE): A (red).
 *            .2  W buffer, W far 1000: A at W 950, B at W 900 (z as .0):
 *                B (green). A 16-bit W holds W below 512 only, so this
 *                needs the HAL's W scaling.
 *          It writes the HAL's caps, each format and each case, its tick
 *          and each call's answer to OUTFILE. Each case stays HOLD
 *          seconds (default 2). The clear colour carries the phase and
 *          case number ((phase << 19) | (case << 10): 565 red = phase,
 *          green = case), depth 1.0; the quads leave the bottom 32 lines
 *          to it. Vertices are pre-transformed, at whole pixels,
 *          untextured; no dither, lighting or culling. Windows 98 and XP;
 *          kernel32, user32 and gdi32 linked, ddraw.dll loaded. Based on
 *          RSTATE.EXE (rstate.c).
 *          Build:
 *            i686-w64-mingw32-gcc -Os -nostdlib -mwindows -e _start@0 wdepth.c -ldxguid -lkernel32 -luser32 -lgdi32 -lgcc \
 *              -o WDEPTH.EXE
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

#define MAXFMT 16
#define FVF    (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)
#define RED    0xffff0000
#define GREEN  0xff00ff00
#define PHASE0 5 /* the first depth format's phase; rstate uses 1 to 4 */

typedef struct {
    float x, y, z, rhw;
    DWORD diffuse;
} vertex;

static HANDLE               out;
static DDPIXELFORMAT        depths[MAXFMT];
static int                  ndepths;
static IDirectDrawSurface4 *primary;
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
depth(DDPIXELFORMAT *pf, void *context)
{
    (void) context;
    if ((pf->dwFlags & DDPF_ZBUFFER) && (ndepths < MAXFMT))
        depths[ndepths++] = *pf;
    return D3DENUMRET_OK;
}

static HRESULT
rs(D3DRENDERSTATETYPE type, DWORD value)
{
    return IDirect3DDevice3_SetRenderState(dev, type, value);
}

/* A perspective projection whose W runs from wn to wf (the runtime's W range). */
static HRESULT
project(float wn, float wf)
{
    D3DMATRIX m;

    ZeroMemory(&m, sizeof(m));
    m._11 = m._22 = 1;
    m._33         = wf / (wf - wn);
    m._34         = 1;
    m._43         = -wn * wf / (wf - wn);
    return IDirect3DDevice3_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &m);
}

/* A quad from x0 to x1 over y 0 to 448 at depth z and W w. */
static HRESULT
quad(float x0, float x1, float z, float w, DWORD colour)
{
    vertex v[4];
    int    i;

    for (i = 0; i < 4; i++) {
        v[i].x = (i & 1) ? x1 : x0, v[i].y = (i & 2) ? 448.0f : 0.0f;
        v[i].z = z, v[i].rhw = 1.0f / w, v[i].diffuse = colour;
    }
    return IDirect3DDevice3_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, FVF, v, 4, 0);
}

/* Case phase.n: A at W wa, then B at W wb, under ZENABLE zenable. */
static void
draw(int phase, int n, const char *name, DWORD zenable, float wa, float wb)
{
    D3DRECT r = { 0, 0, 640, 480 };
    HRESULT s, d0, d1;
    DWORD   i;

    s = rs(D3DRENDERSTATE_ZENABLE, zenable);
    IDirect3DViewport3_Clear2(viewport, 1, &r, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER,
                              ((DWORD) phase << 19) | ((DWORD) n << 10), 1.0f, 0);
    IDirect3DDevice3_BeginScene(dev);
    d0 = quad(0, 400, 0.2f, wa, RED);
    d1 = quad(240, 640, 0.8f, wb, GREEN);
    IDirect3DDevice3_EndScene(dev);
    say("case %d.%d at %lu: %s; state %08lx; draws %08lx %08lx\r\n", phase, n, GetTickCount(), name, s, d0, d1);
    IDirectDrawSurface4_Flip(primary, NULL, DDFLIP_WAIT);
    for (i = 0; i < hold * 10; i++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(100);
    }
}

static void
cases(int phase)
{
    HRESULT p;

    rs(D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
    rs(D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    p = project(1, 100);
    say("projection 1 to 100 %08lx\r\n", p);
    draw(phase, 0, "W buffer, far 100", D3DZB_USEW, 80, 5);
    draw(phase, 1, "Z buffer", D3DZB_TRUE, 80, 5);
    p = project(1, 1000);
    say("projection 1 to 1000 %08lx\r\n", p);
    draw(phase, 2, "W buffer, far 1000", D3DZB_USEW, 950, 900);
}

/* The HAL device on back with depth format k attached, its viewport and its fixed states; 0 or an error. */
static HRESULT
device(IDirectDraw4 *dd, IDirect3D3 *d3d, IDirectDrawSurface4 *back, IDirectDrawSurface4 **z, int k)
{
    DDSURFACEDESC2 desc;
    D3DVIEWPORT2   vp;
    HRESULT        r;

    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize          = sizeof(desc);
    desc.dwFlags         = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    desc.ddsCaps.dwCaps  = DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY;
    desc.dwWidth         = 640;
    desc.dwHeight        = 480;
    desc.ddpfPixelFormat = depths[k];
    r                    = IDirectDraw4_CreateSurface(dd, &desc, z, NULL);
    if (!r)
        r = IDirectDrawSurface4_AddAttachedSurface(back, *z);
    if (!r)
        r = IDirect3D3_CreateDevice(d3d, &IID_IDirect3DHALDevice, back, &dev, NULL);
    if (!r)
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
    if (r)
        return r;
    rs(D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    rs(D3DRENDERSTATE_DITHERENABLE, FALSE);
    rs(D3DRENDERSTATE_LIGHTING, FALSE);
    rs(D3DRENDERSTATE_SPECULARENABLE, FALSE);
    rs(D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice3_SetTexture(dev, 0, NULL);
    IDirect3DDevice3_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice3_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice3_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice3_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    return 0;
}

/* Lets go of the device, its viewport and depth buffer z. */
static void
release(IDirectDrawSurface4 *back, IDirectDrawSurface4 *z)
{
    if (viewport)
        IDirect3DViewport3_Release(viewport);
    if (dev)
        IDirect3DDevice3_Release(dev);
    if (z) {
        IDirectDrawSurface4_DeleteAttachedSurface(back, 0, z);
        IDirectDrawSurface4_Release(z);
    }
    viewport = NULL, dev = NULL;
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
    HRESULT              r;
    HWND                 window;
    WNDCLASSA            cls;
    char                *cmd = GetCommandLineA(), path[128], *p = path;
    int                  k;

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
    cls.lpszClassName = "wdepth";
    RegisterClassA(&cls);
    window = CreateWindowExA(WS_EX_TOPMOST, "wdepth", "wdepth", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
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
        r = IDirect3D3_EnumZBufferFormats(d3d, &IID_IDirect3DHALDevice, depth, NULL);
    say("depth formats %08lx: %d\r\n", r, ndepths);
    if (r)
        goto done;
    for (k = 0; k < ndepths; k++) {
        IDirectDrawSurface4 *z = NULL;

        say("format %d: depth %lu bits, mask %08lx; stencil %lu bits, mask %08lx\r\n", PHASE0 + k,
            depths[k].dwZBufferBitDepth, depths[k].dwZBitMask, depths[k].dwStencilBitDepth,
            depths[k].dwStencilBitMask);
        r = device(dd, d3d, back, &z, k);
        if (!r) {
            D3DDEVICEDESC hal, hel;

            ZeroMemory(&hal, sizeof(hal));
            ZeroMemory(&hel, sizeof(hel));
            hal.dwSize = hel.dwSize = sizeof(hal);
            r                       = IDirect3DDevice3_GetCaps(dev, &hal, &hel);
            say("GetCaps %08lx: triangle raster %08lx Z compare %08lx\r\n", r, hal.dpcTriCaps.dwRasterCaps,
                hal.dpcTriCaps.dwZCmpCaps);
            cases(PHASE0 + k);
        } else
            say("device %08lx\r\n", r);
        release(back, z);
    }

done:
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
