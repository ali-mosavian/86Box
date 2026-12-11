/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          CUBEENV.EXE OUTFILE [HOLD]: how a Direct3D 7 HAL takes cube
 *          maps, as known state for a register trace. It writes the HAL's
 *          texture and vertex-processing caps to OUTFILE, fills a 32x32
 *          cube map, and draws it in the cases below, writing each case,
 *          its tick and ValidateDevice's answer. Each case stays HOLD
 *          seconds (default 2). The clear colour and TEXTUREFACTOR carry
 *          the phase and case number (565: red = phase, green = case) so
 *          a trace can be cut per case. Cube texel (x, y) of face f (0
 *          +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z): red 40f + 15, green 8x,
 *          blue 8y, so a frame shows the face and the texel each pixel
 *          sampled.
 *            Phase 1: pre-transformed quads (XYZRHW) with three
 *                     coordinates in stage 0: a quad round each face's
 *                     axis, quads across face edges, the same directions
 *                     scaled, and a quad with perspective (rhw varied).
 *            Phase 2: untransformed quads through the transform and
 *                     lighting device, the coordinates from the TCL's
 *                     texture generation: camera-space normal and
 *                     camera-space reflection vector, normals varied per
 *                     corner.
 *            Phase 3: phase 1's edge quads with linear filtering.
 *          Windows 98 and XP; kernel32, user32 and gdi32 linked,
 *          ddraw.dll loaded. Based on BUMPENV.EXE (bumpenv.c), itself
 *          based on DDOVL.EXE and the shared compat tools' DDCAPS.EXE.
 *          Build:
 *            i686-w64-mingw32-gcc -Os -nostdlib -mwindows -e _start@0 cubeenv.c -ldxguid -lkernel32 -luser32 -lgdi32 -lgcc \
 *              -o CUBEENV.EXE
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

#define SIZE   32
#define FACES  6
#define FVF_XF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0))
#define FVF_TL (D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE3(0))

/* A pre-transformed vertex with three texture coordinates. */
typedef struct {
    float x, y, z, rhw;
    DWORD colour;
    float s, t, r;
} xvertex;

/* An untransformed vertex with a normal; its coordinates come from the TCL. */
typedef struct {
    float x, y, z;
    float nx, ny, nz;
    DWORD colour;
    float s, t, r;
} tvertex;

/* Four corner directions of a quad, in strip order: top left, top right, bottom left, bottom right. */
struct quad {
    const char *name;
    float       d[4][3];
};

static const struct quad faces[] = {
    { "+X",         { { 1, 0.5f, 0.5f }, { 1, 0.5f, -0.5f }, { 1, -0.5f, 0.5f }, { 1, -0.5f, -0.5f } }       },
    { "-X",         { { -1, 0.5f, -0.5f }, { -1, 0.5f, 0.5f }, { -1, -0.5f, -0.5f }, { -1, -0.5f, 0.5f } }   },
    { "+Y",         { { -0.5f, 1, -0.5f }, { 0.5f, 1, -0.5f }, { -0.5f, 1, 0.5f }, { 0.5f, 1, 0.5f } }       },
    { "-Y",         { { -0.5f, -1, 0.5f }, { 0.5f, -1, 0.5f }, { -0.5f, -1, -0.5f }, { 0.5f, -1, -0.5f } }   },
    { "+Z",         { { -0.5f, 0.5f, 1 }, { 0.5f, 0.5f, 1 }, { -0.5f, -0.5f, 1 }, { 0.5f, -0.5f, 1 } }       },
    { "-Z",         { { 0.5f, 0.5f, -1 }, { -0.5f, 0.5f, -1 }, { 0.5f, -0.5f, -1 }, { -0.5f, -0.5f, -1 } }   },
    { "+X into +Z", { { 1, 0.5f, -0.5f }, { -0.5f, 0.5f, 1 }, { 1, -0.5f, -0.5f }, { -0.5f, -0.5f, 1 } }     },
    { "+Z into -X", { { 0.5f, 0.5f, 1 }, { -1, 0.5f, 0.5f }, { 0.5f, -0.5f, 1 }, { -1, -0.5f, 0.5f } }       },
    { "+Y into +Z", { { -0.5f, 1, 0.5f }, { 0.5f, 1, 0.5f }, { -0.5f, 0.5f, 1 }, { 0.5f, 0.5f, 1 } }         },
    { "-Y into -Z", { { -0.5f, -1, -0.5f }, { 0.5f, -1, -0.5f }, { -0.5f, -0.5f, -1 }, { 0.5f, -0.5f, -1 } } },
    { "all faces",  { { -1, 1, 1 }, { 1, 1, 1 }, { -1, -1, -1 }, { 1, -1, -1 } }                             },
};

static const float scales[] = { 1, 0.25f, 4, -1 };

static HANDLE               out;
static IDirectDrawSurface7 *primary, *cube;
static IDirect3DDevice7    *dev;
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

static long
milli(float f)
{
    return (long) (f * 1000.0f);
}

/* v (0..255) in the field mask selects, keeping v's top bits. */
static DWORD
field(DWORD mask, int v)
{
    int shift = 0, width = 0;

    if (!mask)
        return 0;
    while (!((mask >> shift) & 1))
        shift++;
    while (shift + width < 32 && ((mask >> (shift + width)) & 1))
        width++;
    if (width < 8)
        v >>= 8 - width;
    return ((DWORD) v << shift) & mask;
}

static const DDPIXELFORMAT *rgbformat;
static DDPIXELFORMAT        widest;

static HRESULT CALLBACK
format(DDPIXELFORMAT *pf, void *context)
{
    (void) context;
    if ((pf->dwFlags & DDPF_RGB) && !(pf->dwFlags & (DDPF_BUMPDUDV | DDPF_PALETTEINDEXED8))
        && (!rgbformat || pf->dwRGBBitCount > widest.dwRGBBitCount)) {
        widest    = *pf;
        rgbformat = &widest;
    }
    return D3DENUMRET_OK;
}

/* Fills face f of the cube in pf. */
static int
fill(IDirectDrawSurface7 *s, int f, const DDPIXELFORMAT *pf)
{
    DDSURFACEDESC2 desc;
    HRESULT        r;
    int            x, y, b, size = pf->dwRGBBitCount / 8;

    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize = sizeof(desc);
    r           = IDirectDrawSurface7_Lock(s, NULL, &desc, DDLOCK_WAIT, NULL);
    if (r) {
        say("face %d: Lock %08lx\r\n", f, r);
        return 0;
    }
    for (y = 0; y < SIZE; y++)
        for (x = 0; x < SIZE; x++) {
            BYTE *t = (BYTE *) desc.lpSurface + y * desc.lPitch + x * size;
            DWORD v = field(pf->dwRBitMask, 40 * f + 15) | field(pf->dwGBitMask, x * 8) | field(pf->dwBBitMask, y * 8)
                | pf->dwRGBAlphaBitMask;
            for (b = 0; b < size; b++)
                t[b] = (BYTE) (v >> (8 * b));
        }
    IDirectDrawSurface7_Unlock(s, NULL);
    return 1;
}

/* A managed SIZE x SIZE cube map in pf with each face filled; NULL if the HAL refuses it. */
static IDirectDrawSurface7 *
cubemap(IDirectDraw7 *dd, const DDPIXELFORMAT *pf)
{
    static const DWORD   face_caps[FACES] = { DDSCAPS2_CUBEMAP_POSITIVEX, DDSCAPS2_CUBEMAP_NEGATIVEX,
                                              DDSCAPS2_CUBEMAP_POSITIVEY, DDSCAPS2_CUBEMAP_NEGATIVEY,
                                              DDSCAPS2_CUBEMAP_POSITIVEZ, DDSCAPS2_CUBEMAP_NEGATIVEZ };
    IDirectDrawSurface7 *s                = NULL, *face;
    DDSURFACEDESC2       desc;
    DDSCAPS2             caps;
    HRESULT              r;
    int                  f;

    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize          = sizeof(desc);
    desc.dwFlags         = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    desc.ddsCaps.dwCaps  = DDSCAPS_TEXTURE | DDSCAPS_COMPLEX;
    desc.ddsCaps.dwCaps2 = DDSCAPS2_CUBEMAP | DDSCAPS2_CUBEMAP_ALLFACES | DDSCAPS2_TEXTUREMANAGE;
    desc.dwWidth = desc.dwHeight = SIZE;
    desc.ddpfPixelFormat         = *pf;
    r                            = IDirectDraw7_CreateSurface(dd, &desc, &s, NULL);
    say("cube map, %lu bits: CreateSurface %08lx\r\n", pf->dwRGBBitCount, r);
    if (r)
        return NULL;
    for (f = 0; f < FACES; f++) {
        if (!f) {
            fill(s, 0, pf); /* the root is +X */
            continue;
        }
        ZeroMemory(&caps, sizeof(caps));
        caps.dwCaps  = DDSCAPS_TEXTURE;
        caps.dwCaps2 = DDSCAPS2_CUBEMAP | face_caps[f];
        r            = IDirectDrawSurface7_GetAttachedSurface(s, &caps, &face);
        if (r) {
            say("face %d: GetAttachedSurface %08lx\r\n", f, r);
            continue;
        }
        fill(face, f, pf);
        IDirectDrawSurface7_Release(face);
    }
    return s;
}

static void
state(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value)
{
    IDirect3DDevice7_SetTextureStageState(dev, stage, type, value);
}

/* Stage 0 samples the cube with filter, stage 1 off; the coordinates from the vertex or from texture generation. */
static void
stages(DWORD filter, DWORD coords, DWORD transform)
{
    IDirect3DDevice7_SetTexture(dev, 0, cube);
    IDirect3DDevice7_SetTexture(dev, 1, NULL);
    state(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    state(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    state(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    state(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    state(0, D3DTSS_TEXCOORDINDEX, coords);
    state(0, D3DTSS_TEXTURETRANSFORMFLAGS, transform);
    state(0, D3DTSS_ADDRESS, D3DTADDRESS_CLAMP);
    state(0, D3DTSS_MAGFILTER, filter == D3DTFN_LINEAR ? D3DTFG_LINEAR : D3DTFG_POINT);
    state(0, D3DTSS_MINFILTER, filter);
    state(0, D3DTSS_MIPFILTER, D3DTFP_NONE);
    state(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    state(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
}

/* Marks the case, validates, clears, draws the strip and holds it. */
static void
draw(int phase, int n, const char *name, DWORD fvf, void *strip)
{
    const DWORD marker = ((DWORD) phase << 19) | ((DWORD) n << 10);
    DWORD       i, passes = 0;
    HRESULT     r;

    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, 0xff000000 | marker);
    r = IDirect3DDevice7_ValidateDevice(dev, &passes);
    say("case %d.%d at %lu: %s; validate %08lx, %lu passes\r\n", phase, n, GetTickCount(), name, r, passes);
    IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET, marker, 1.0f, 0);
    IDirect3DDevice7_BeginScene(dev);
    r = IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, fvf, strip, 4, 0);
    IDirect3DDevice7_EndScene(dev);
    if (r)
        say("DrawPrimitive %08lx\r\n", r);
    IDirectDrawSurface7_Flip(primary, NULL, DDFLIP_WAIT);
    for (i = 0; i < hold * 10; i++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(100);
    }
}

/* A full-screen pre-transformed quad with q's directions times scale; rhw 1, or 1, 0.5, 0.25, 0.125 by corner. */
static void
quad_xf(int phase, int n, const struct quad *q, float scale, int perspective)
{
    static const float xs[4] = { 0, 640, 0, 640 }, ys[4] = { 0, 0, 480, 480 }, ws[4] = { 1, 0.5f, 0.25f, 0.125f };
    xvertex            v[4];
    char               name[96];
    int                i;

    for (i = 0; i < 4; i++) {
        const float w = perspective ? ws[i] : 1;
        v[i].x        = xs[i];
        v[i].y        = ys[i];
        v[i].z        = 0.5f;
        v[i].rhw      = w;
        v[i].colour   = 0xffffffff;
        v[i].s        = q->d[i][0] * scale;
        v[i].t        = q->d[i][1] * scale;
        v[i].r        = q->d[i][2] * scale;
    }
    wsprintfA(name, "%s, scale %ld/1000%s", q->name, milli(scale), perspective ? ", perspective" : "");
    draw(phase, n, name, FVF_XF, v);
}

/* A quad at z 2 filling the 90-degree view, its corner normals from q, the coordinates from texture generation. */
static void
quad_tl(int phase, int n, const struct quad *q, DWORD coords, const char *how)
{
    static const float xs[4] = { -2.7f, 2.7f, -2.7f, 2.7f }, ys[4] = { 2, 2, -2, -2 };
    tvertex            v[4];
    char               name[96];
    int                i;

    for (i = 0; i < 4; i++) {
        v[i].x      = xs[i];
        v[i].y      = ys[i];
        v[i].z      = 2;
        v[i].nx     = q->d[i][0];
        v[i].ny     = q->d[i][1];
        v[i].nz     = q->d[i][2];
        v[i].colour = 0xffffffff;
        v[i].s = v[i].t = v[i].r = 0;
    }
    stages(D3DTFN_POINT, coords, D3DTTFF_COUNT3);
    wsprintfA(name, "%s from %s", how, q->name);
    draw(phase, n, name, FVF_TL, v);
}

void __stdcall start(void)
{
    static const GUID iid_dd7 = {
        0x15e65ec0, 0x3b9c, 0x11d2, { 0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b }
    };
    static const D3DMATRIX identity = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    /* 90 degrees vertically, 4:3, near 1, far 10 */
    static const D3DMATRIX projection = { 0.75f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 10.0f / 9.0f, 1, 0, 0, -10.0f / 9.0f, 0 };
    HRESULT(WINAPI * create)
    (GUID *, void **, const GUID *, IUnknown *);
    IDirectDraw7        *dd   = NULL;
    IDirect3D7          *d3d  = NULL;
    IDirectDrawSurface7 *back = NULL;
    DDSURFACEDESC2       desc;
    DDSCAPS2             caps;
    D3DDEVICEDESC7       d7;
    HRESULT              r;
    HWND                 window;
    WNDCLASSA            cls;
    char                *cmd = GetCommandLineA(), path[128], *p = path;
    int                  i, j, n, tnl = 1;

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
    cls.lpszClassName = "cubeenv";
    RegisterClassA(&cls);
    window = CreateWindowExA(WS_EX_TOPMOST, "cubeenv", "cubeenv", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
                             GetModuleHandleA(NULL), NULL);

    create = (void *) GetProcAddress(LoadLibraryA("ddraw.dll"), "DirectDrawCreateEx");
    r      = create ? create(NULL, (void **) &dd, &iid_dd7, NULL) : 1;
    say("DirectDrawCreateEx %08lx\r\n", r);
    if (r)
        ExitProcess(1);
    r = IDirectDraw7_SetCooperativeLevel(dd, window, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    say("SetCooperativeLevel %08lx\r\n", r);
    r = IDirectDraw7_SetDisplayMode(dd, 640, 480, 16, 0, 0);
    say("SetDisplayMode 640x480x16 %08lx\r\n", r);
    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize            = sizeof(desc);
    desc.dwFlags           = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    desc.ddsCaps.dwCaps    = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    desc.dwBackBufferCount = 1;
    r                      = IDirectDraw7_CreateSurface(dd, &desc, &primary, NULL);
    say("flip chain %08lx\r\n", r);
    if (r)
        goto done;
    ZeroMemory(&caps, sizeof(caps));
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    r           = IDirectDrawSurface7_GetAttachedSurface(primary, &caps, &back);
    if (!r)
        r = IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **) &d3d);
    if (!r) {
        r = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DTnLHalDevice, back, &dev);
        say("TnL HAL device %08lx\r\n", r);
        if (r) {
            tnl = 0;
            r   = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, back, &dev);
            say("HAL device %08lx\r\n", r);
        }
    }
    if (r)
        goto done;
    ZeroMemory(&d7, sizeof(d7));
    r = IDirect3DDevice7_GetCaps(dev, &d7);
    say("GetCaps %08lx: dev caps %08lx, texture caps %08lx (CUBEMAP %d), vertex processing caps %08lx "
        "(TEXGEN %d), blend stages %u, textures %u, filter caps %08lx\r\n",
        r, d7.dwDevCaps, d7.dpcTriCaps.dwTextureCaps, !!(d7.dpcTriCaps.dwTextureCaps & D3DPTEXTURECAPS_CUBEMAP),
        d7.dwVertexProcessingCaps,
        !!(d7.dwVertexProcessingCaps & D3DVTXPCAPS_TEXGEN), d7.wMaxTextureBlendStages, d7.wMaxSimultaneousTextures,
        d7.dpcTriCaps.dwTextureFilterCaps);
    r = IDirect3DDevice7_EnumTextureFormats(dev, format, NULL);
    say("EnumTextureFormats %08lx\r\n", r);
    if (!rgbformat || !(d7.dpcTriCaps.dwTextureCaps & D3DPTEXTURECAPS_CUBEMAP))
        goto done;
    cube = cubemap(dd, rgbformat);
    if (!cube)
        goto done;
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DITHERENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_NORMALIZENORMALS, TRUE);

    /* Phase 1: each quad at each scale, then each with perspective. */
    stages(D3DTFN_POINT, 0, D3DTTFF_DISABLE);
    for (i = n = 0; i < (int) (sizeof(faces) / sizeof(faces[0])); i++)
        for (j = 0; j < (int) (sizeof(scales) / sizeof(scales[0])); j++)
            quad_xf(1, n++, &faces[i], scales[j], 0);
    for (i = 0; i < (int) (sizeof(faces) / sizeof(faces[0])); i++)
        quad_xf(1, n++, &faces[i], 1, 1);
    /* Phase 2: texture generation through the transform and lighting device. */
    if (tnl) {
        IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, (D3DMATRIX *) &identity);
        IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, (D3DMATRIX *) &identity);
        IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, (D3DMATRIX *) &projection);
        for (i = n = 0; i < (int) (sizeof(faces) / sizeof(faces[0])); i++)
            quad_tl(2, n++, &faces[i], D3DTSS_TCI_CAMERASPACENORMAL, "camera-space normal");
        for (i = 0; i < (int) (sizeof(faces) / sizeof(faces[0])); i++)
            quad_tl(2, n++, &faces[i], D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR, "camera-space reflection");
    }
    /* Phase 3: the edge quads, filtered. */
    stages(D3DTFN_LINEAR, 0, D3DTTFF_DISABLE);
    for (i = 6, n = 0; i < (int) (sizeof(faces) / sizeof(faces[0])); i++)
        quad_xf(3, n++, &faces[i], 1, 0);

done:
    if (cube)
        IDirectDrawSurface7_Release(cube);
    if (dev)
        IDirect3DDevice7_Release(dev);
    if (d3d)
        IDirect3D7_Release(d3d);
    if (primary)
        IDirectDrawSurface7_Release(primary);
    IDirectDraw7_RestoreDisplayMode(dd);
    IDirectDraw7_SetCooperativeLevel(dd, window, DDSCL_NORMAL);
    IDirectDraw7_Release(dd);
    say("done\r\n");
    CloseHandle(out);
    ExitProcess(0);
}
