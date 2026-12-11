/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          BUMPENV.EXE OUTFILE [HOLD]: how a Direct3D 7 HAL takes
 *          environment bump mapping, as known state for a register trace.
 *          It writes the HAL's texture-op caps, stage counts and every
 *          texture format it enumerates (bump ones marked) to OUTFILE,
 *          fills a 64x64 bump map in each bump format, and draws a
 *          full-screen quad through BUMPENVMAP and BUMPENVMAPLUMINANCE in
 *          each stage layout, matrix and luminance case below, writing
 *          each case, its tick and ValidateDevice's answer. Each case
 *          stays HOLD seconds (default 2). The clear colour and
 *          TEXTUREFACTOR carry the phase and case number (565: red =
 *          phase, green = case) so a trace can be cut per case. Bump
 *          texel (x, y): du = 4x - 128, dv = 4y - 128, luminance 255 -
 *          2(x + y). Environment texel: red 4x, green 4y, blue a checker
 *          of 8x8 blocks. Base texel: grey 128 or 192 in 4-texel stripes.
 *          Point sampling, wrap addressing. Windows 98 and XP; kernel32,
 *          user32 and gdi32 linked, ddraw.dll loaded. Based on DDOVL.EXE
 *          (ddovl.c), itself based on the shared compat tools'
 *          DDCAPS.EXE.
 *          Build:
 *            i686-w64-mingw32-gcc -Os -nostdlib -mwindows -e _start@0 bumpenv.c -ldxguid -lkernel32 -luser32 -lgdi32 -lgcc \
 *              -o BUMPENV.EXE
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
#define FVF    (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX3)

enum { T_NONE,
       T_BUMP,
       T_ENV,
       T_BASE };

typedef struct {
    float x, y, z, rhw;
    DWORD colour;
    float t[3][2];
} vertex;

/* One texture stage: its texture, colour op and arguments; op 0 is an unused stage. */
struct stage {
    int   tex;
    DWORD op, arg1, arg2;
};

struct layout {
    const char  *name;
    struct stage s[3];
};

/* The bump stage's BUMPENVMAT00, 01, 10, 11, LSCALE and LOFFSET. */
struct bump {
    float m[4], lscale, loffset;
};

static const struct layout layouts[] = {
    { "bump 0 > env 1",
     { { T_BUMP, D3DTOP_BUMPENVMAP, D3DTA_TEXTURE, D3DTA_DIFFUSE },
        { T_ENV, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_CURRENT } } },
    { "luminance 0 > env 1",
     { { T_BUMP, D3DTOP_BUMPENVMAPLUMINANCE, D3DTA_TEXTURE, D3DTA_DIFFUSE },
        { T_ENV, D3DTOP_SELECTARG1, D3DTA_TEXTURE, D3DTA_CURRENT } } },
    { "base 0, bump 1 > env 2 add",
     { { T_BASE, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE },
        { T_BUMP, D3DTOP_BUMPENVMAP, D3DTA_TEXTURE, D3DTA_CURRENT },
        { T_ENV, D3DTOP_ADD, D3DTA_TEXTURE, D3DTA_CURRENT } }        },
    { "base 0, luminance 1 > env 2 modulate",
     { { T_BASE, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_DIFFUSE },
        { T_BUMP, D3DTOP_BUMPENVMAPLUMINANCE, D3DTA_TEXTURE, D3DTA_CURRENT },
        { T_ENV, D3DTOP_MODULATE, D3DTA_TEXTURE, D3DTA_CURRENT } }   },
};

/* Consecutive cases differ in the matrix, so each lands in a changes-only trace. */
static const struct bump matrices[] = {
    { { 1, 0, 0, 1 },                 1, 0 },
    { { 0, 0, 0, 0 },                 1, 0 },
    { { 0.5f, 0, 0, 0 },              1, 0 },
    { { 0, 0.5f, 0, 0 },              1, 0 },
    { { 0, 0, 0.5f, 0 },              1, 0 },
    { { 0, 0, 0, 0.5f },              1, 0 },
    { { 1, 0, 0, 0 },                 1, 0 },
    { { 0.25f, 0, 0, 0 },             1, 0 },
    { { 0.125f, 0, 0, 0 },            1, 0 },
    { { 0.0625f, 0, 0, 0 },           1, 0 },
    { { 2, 0, 0, 0 },                 1, 0 },
    { { 4, 0, 0, 0 },                 1, 0 },
    { { 8, 0, 0, 0 },                 1, 0 },
    { { 16, 0, 0, 0 },                1, 0 },
    { { -1, 0, 0, 0 },                1, 0 },
    { { -0.5f, 0, 0, 0 },             1, 0 },
    { { 0.75f, 0, 0, 0 },             1, 0 },
    { { 1.5f, 0, 0, 0 },              1, 0 },
    { { 0.3f, 0, 0, 0 },              1, 0 },
    { { 0.001f, 0, 0, 0 },            1, 0 },
    { { 3.999f, 0, 0, 0 },            1, 0 },
    { { -8, 0, 0, 0 },                1, 0 },
    { { 0, -0.5f, 0, 0 },             1, 0 },
    { { 0, 0, -0.5f, 0 },             1, 0 },
    { { 0, 0, 0, -0.5f },             1, 0 },
    { { 1.5f, -1.5f, 0.75f, -0.75f }, 1, 0 },
    { { 0.3f, 0.6f, -0.9f, 1.2f },    1, 0 },
};

/* Consecutive cases differ in the luminance scale or offset. */
static const struct bump luminances[] = {
    { { 0.5f, 0, 0, 0.5f }, 1,     0     },
    { { 0.5f, 0, 0, 0.5f }, 0.5f,  0     },
    { { 0.5f, 0, 0, 0.5f }, 2,     0     },
    { { 0.5f, 0, 0, 0.5f }, 0.25f, 0     },
    { { 0.5f, 0, 0, 0.5f }, 4,     0     },
    { { 0.5f, 0, 0, 0.5f }, 0,     0     },
    { { 0.5f, 0, 0, 0.5f }, 0,     0.5f  },
    { { 0.5f, 0, 0, 0.5f }, 0,     0.25f },
    { { 0.5f, 0, 0, 0.5f }, 0,     1     },
    { { 0.5f, 0, 0, 0.5f }, 0,     -0.5f },
    { { 0.5f, 0, 0, 0.5f }, 1.5f,  0.25f },
    { { 0.5f, 0, 0, 0.5f }, -1,    0     },
    { { 0.5f, 0, 0, 0.5f }, 0.3f,  0.6f  },
};

static const struct bump identity = {
    { 1, 0, 0, 1 },
    1,
    0
};

static HANDLE               out;
static DDPIXELFORMAT        formats[MAXFMT];
static int                  nformats;
static IDirectDrawSurface7 *primary, *textures[4];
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

static DWORD
bits(float f)
{
    union {
        float f;
        DWORD d;
    } u;
    u.f = f;
    return u.d;
}

static long
milli(float f)
{
    return (long) (f * 1000.0f);
}

/* v (-128..127, or 0..255 for unsigned fields) in the field mask selects, keeping v's top bits. */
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

static int
bumpformat(const DDPIXELFORMAT *pf)
{
    return !!(pf->dwFlags & DDPF_BUMPDUDV);
}

static HRESULT CALLBACK
format(DDPIXELFORMAT *pf, void *context)
{
    (void) context;
    say("format %d: flags %08lx, fourcc %08lx, bits %lu, masks %08lx %08lx %08lx %08lx%s%s\r\n", nformats, pf->dwFlags,
        pf->dwFourCC, pf->dwRGBBitCount, pf->dwRBitMask, pf->dwGBitMask, pf->dwBBitMask, pf->dwRGBAlphaBitMask,
        bumpformat(pf) ? " bump du/dv" : "", pf->dwFlags & DDPF_BUMPLUMINANCE ? " + luminance" : "");
    if (nformats < MAXFMT)
        formats[nformats++] = *pf;
    return D3DENUMRET_OK;
}

/* Texel (x, y) of texture kind in pixel format pf. */
static DWORD
texel(int kind, const DDPIXELFORMAT *pf, int x, int y)
{
    int c;

    switch (kind) {
        case T_BUMP:
            return field(pf->dwBumpDuBitMask, x * 4 - 128) | field(pf->dwBumpDvBitMask, y * 4 - 128)
                | field(pf->dwBumpLuminanceBitMask, 255 - 2 * (x + y));
        case T_ENV:
            return field(pf->dwRBitMask, x * 4) | field(pf->dwGBitMask, y * 4)
                | field(pf->dwBBitMask, (((x >> 3) ^ (y >> 3)) & 1) * 255) | pf->dwRGBAlphaBitMask;
        default:
            c = (x >> 2) & 1 ? 192 : 128;
            return field(pf->dwRBitMask, c) | field(pf->dwGBitMask, c) | field(pf->dwBBitMask, c)
                | pf->dwRGBAlphaBitMask;
    }
}

/* A managed SIZE x SIZE texture of kind in pf, filled; NULL if the HAL refuses it. */
static IDirectDrawSurface7 *
texture(IDirectDraw7 *dd, int kind, const DDPIXELFORMAT *pf)
{
    IDirectDrawSurface7 *s = NULL;
    DDSURFACEDESC2       desc;
    HRESULT              r;
    int                  x, y, b, size = pf->dwRGBBitCount / 8;

    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize          = sizeof(desc);
    desc.dwFlags         = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    desc.ddsCaps.dwCaps  = DDSCAPS_TEXTURE;
    desc.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
    desc.dwWidth = desc.dwHeight = SIZE;
    desc.ddpfPixelFormat         = *pf;
    r                            = IDirectDraw7_CreateSurface(dd, &desc, &s, NULL);
    if (r) {
        say("texture %d, %lu bits: CreateSurface %08lx\r\n", kind, pf->dwRGBBitCount, r);
        return NULL;
    }
    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize = sizeof(desc);
    r           = IDirectDrawSurface7_Lock(s, NULL, &desc, DDLOCK_WAIT, NULL);
    if (r) {
        say("texture %d: Lock %08lx\r\n", kind, r);
        IDirectDrawSurface7_Release(s);
        return NULL;
    }
    for (y = 0; y < SIZE; y++)
        for (x = 0; x < SIZE; x++) {
            BYTE *t = (BYTE *) desc.lpSurface + y * desc.lPitch + x * size;
            DWORD v = texel(kind, pf, x, y);
            for (b = 0; b < size; b++)
                t[b] = (BYTE) (v >> (8 * b));
        }
    IDirectDrawSurface7_Unlock(s, NULL);
    return s;
}

static void
state(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value)
{
    IDirect3DDevice7_SetTextureStageState(dev, stage, type, value);
}

/* Sets up layout l with bump state c on its bump stage, draws it and holds it; phase and n mark the case. */
static void
run(int phase, int n, const struct layout *l, const struct bump *c)
{
    static vertex quad[4] = {
        { 0,   0,   0.5f, 1, 0xffffffff, { { 0, 0 }, { 0, 0 }, { 0, 0 } } },
        { 640, 0,   0.5f, 1, 0xffffffff, { { 1, 0 }, { 1, 0 }, { 1, 0 } } },
        { 0,   480, 0.5f, 1, 0xffffffff, { { 0, 1 }, { 0, 1 }, { 0, 1 } } },
        { 640, 480, 0.5f, 1, 0xffffffff, { { 1, 1 }, { 1, 1 }, { 1, 1 } } },
    };
    const DWORD marker = ((DWORD) phase << 19) | ((DWORD) n << 10);
    DWORD       i, passes = 0;
    HRESULT     r;

    for (i = 0; i < 3; i++) {
        const struct stage *s = &l->s[i];
        IDirect3DDevice7_SetTexture(dev, i, s->op ? textures[s->tex] : NULL);
        state(i, D3DTSS_COLOROP, s->op ? s->op : D3DTOP_DISABLE);
        state(i, D3DTSS_COLORARG1, s->arg1);
        state(i, D3DTSS_COLORARG2, s->arg2);
        state(i, D3DTSS_ALPHAOP, s->op ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE);
        state(i, D3DTSS_ALPHAARG1, i ? D3DTA_CURRENT : D3DTA_DIFFUSE);
        state(i, D3DTSS_TEXCOORDINDEX, i);
        state(i, D3DTSS_ADDRESS, D3DTADDRESS_WRAP);
        state(i, D3DTSS_MAGFILTER, D3DTFG_POINT);
        state(i, D3DTSS_MINFILTER, D3DTFN_POINT);
        state(i, D3DTSS_MIPFILTER, D3DTFP_NONE);
        if (s->op == D3DTOP_BUMPENVMAP || s->op == D3DTOP_BUMPENVMAPLUMINANCE) {
            state(i, D3DTSS_BUMPENVMAT00, bits(c->m[0]));
            state(i, D3DTSS_BUMPENVMAT01, bits(c->m[1]));
            state(i, D3DTSS_BUMPENVMAT10, bits(c->m[2]));
            state(i, D3DTSS_BUMPENVMAT11, bits(c->m[3]));
            state(i, D3DTSS_BUMPENVLSCALE, bits(c->lscale));
            state(i, D3DTSS_BUMPENVLOFFSET, bits(c->loffset));
        }
    }
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, 0xff000000 | marker);
    r = IDirect3DDevice7_ValidateDevice(dev, &passes);
    say("case %d.%d at %lu: %s; m %ld %ld %ld %ld (%08lx %08lx %08lx %08lx), l %ld %ld (%08lx %08lx); validate %08lx, "
        "%lu passes\r\n",
        phase, n, GetTickCount(), l->name, milli(c->m[0]), milli(c->m[1]), milli(c->m[2]), milli(c->m[3]),
        bits(c->m[0]), bits(c->m[1]), bits(c->m[2]), bits(c->m[3]), milli(c->lscale), milli(c->loffset),
        bits(c->lscale), bits(c->loffset), r, passes);
    IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET, marker, 1.0f, 0);
    IDirect3DDevice7_BeginScene(dev);
    r = IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, FVF, quad, 4, 0);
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

void __stdcall start(void)
{
    static const GUID iid_dd7 = {
        0x15e65ec0, 0x3b9c, 0x11d2, { 0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b }
    };
    HRESULT(WINAPI * create)
    (GUID *, void **, const GUID *, IUnknown *);
    IDirectDraw7        *dd   = NULL;
    IDirect3D7          *d3d  = NULL;
    IDirectDrawSurface7 *back = NULL;
    DDSURFACEDESC2       desc;
    DDSCAPS2             caps;
    D3DDEVICEDESC7       d7;
    const DDPIXELFORMAT *rgb = NULL, *lum = NULL;
    HRESULT              r;
    HWND                 window;
    WNDCLASSA            cls;
    char                *cmd = GetCommandLineA(), path[128], *p = path;
    int                  i, n;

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
    cls.lpszClassName = "bumpenv";
    RegisterClassA(&cls);
    window = CreateWindowExA(WS_EX_TOPMOST, "bumpenv", "bumpenv", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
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
    if (!r)
        r = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, back, &dev);
    say("HAL device %08lx\r\n", r);
    if (r)
        goto done;
    ZeroMemory(&d7, sizeof(d7));
    r = IDirect3DDevice7_GetCaps(dev, &d7);
    say("GetCaps %08lx: dev caps %08lx, texture op caps %08lx (BUMPENVMAP %d, LUMINANCE %d), blend stages %u, "
        "textures %u, filter caps %08lx\r\n",
        r, d7.dwDevCaps, d7.dwTextureOpCaps, !!(d7.dwTextureOpCaps & D3DTEXOPCAPS_BUMPENVMAP),
        !!(d7.dwTextureOpCaps & D3DTEXOPCAPS_BUMPENVMAPLUMINANCE), d7.wMaxTextureBlendStages,
        d7.wMaxSimultaneousTextures, d7.dpcTriCaps.dwTextureFilterCaps);
    r = IDirect3DDevice7_EnumTextureFormats(dev, format, NULL);
    say("EnumTextureFormats %08lx: %d formats\r\n", r, nformats);

    /* The environment and base maps: the widest plain RGB format. */
    for (i = 0; i < nformats; i++)
        if ((formats[i].dwFlags & DDPF_RGB) && !bumpformat(&formats[i])
            && (!rgb || formats[i].dwRGBBitCount > rgb->dwRGBBitCount))
            rgb = &formats[i];
    if (!rgb)
        goto done;
    textures[T_ENV]  = texture(dd, T_ENV, rgb);
    textures[T_BASE] = texture(dd, T_BASE, rgb);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DITHERENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, FALSE);

    /* Phase 1: each bump format under the first layout. The last one with luminance stays for the sweeps. */
    for (i = n = 0; i < nformats; i++) {
        if (!bumpformat(&formats[i]))
            continue;
        if (textures[T_BUMP])
            IDirectDrawSurface7_Release(textures[T_BUMP]);
        textures[T_BUMP] = texture(dd, T_BUMP, &formats[i]);
        say("bump format %d\r\n", i);
        if (textures[T_BUMP])
            run(1, n++, &layouts[0], &identity);
        if (formats[i].dwFlags & DDPF_BUMPLUMINANCE)
            lum = &formats[i];
    }
    if (lum) {
        IDirectDrawSurface7_Release(textures[T_BUMP]);
        textures[T_BUMP] = texture(dd, T_BUMP, lum);
        say("bump format for the sweeps: %d\r\n", (int) (lum - formats));
    }
    if (!textures[T_BUMP])
        goto done;
    /* Phase 2: each layout. Phase 3: the matrix on stage 0 and on stage 1. Phase 4: the luminance. */
    for (i = 0; i < (int) (sizeof(layouts) / sizeof(layouts[0])); i++)
        run(2, i, &layouts[i], &luminances[i % 2 ? 1 : 0]);
    for (i = 0; i < (int) (sizeof(matrices) / sizeof(matrices[0])); i++)
        run(3, i, &layouts[0], &matrices[i]);
    for (i = 0; i < 4; i++)
        run(3, 32 + i, &layouts[2], &matrices[2 + i]);
    for (i = 0; i < (int) (sizeof(luminances) / sizeof(luminances[0])); i++)
        run(4, i, &layouts[1], &luminances[i]);
    for (i = 0; i < 4; i++)
        run(4, 32 + i, &layouts[3], &luminances[1 + i]);

done:
    for (i = 0; i < 4; i++)
        if (textures[i])
            IDirectDrawSurface7_Release(textures[i]);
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
