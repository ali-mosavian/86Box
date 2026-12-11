/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          VBLEND.EXE OUTFILE [HOLD]: how a Direct3D 7 HAL takes vertex
 *          blending, as known state for a register trace. It writes the
 *          HAL's caps to OUTFILE, then draws the cases below through the
 *          transform and lighting device, writing each case, its tick and
 *          ValidateDevice's answer. Each case stays HOLD seconds (default
 *          2). The clear colour and TEXTUREFACTOR carry the phase and
 *          case number (565: red = phase, green = case) so a trace can be
 *          cut per case. Each case is one draw of 16 quads, one in each
 *          cell of a 4x4 grid (cell centres -0.75, -0.25, 0.25, 0.75 in x
 *          and y, quad k at column k % 4 and row k / 4 from the top),
 *          each quad 0.125 wide and high, its four corners carrying quad
 *          k's weights: so where a quad lands, and its shade when lit,
 *          shows the blend of its matrices.
 *            Phase 1: D3DVBLEND_1WEIGHT, weight k / 15, world 1 a
 *                     translation, a scale, a rotation, then world 0
 *                     moved too, then the view moved.
 *            Phase 2: D3DVBLEND_2WEIGHTS, weights in quarters, worlds 1
 *                     and 2 translations; the last quad extrapolates.
 *            Phase 3: D3DVBLEND_3WEIGHTS, weights in quarters, worlds 1-3
 *                     translations.
 *            Phase 4: D3DVBLEND_DISABLE with three weights in the
 *                     vertices: world 0 alone.
 *            Phase 5: D3DVBLEND_1WEIGHT lit: normals (1, 0, 0), world 1 a
 *                     quarter turn about z, a directional light along -x,
 *                     NORMALIZENORMALS off, then on.
 *          Projection and view identity (but where moved), so x and y are
 *          the screen's, z 0.5. Windows 98 and XP; kernel32, user32 and
 *          gdi32 linked, ddraw.dll loaded. Based on CUBEENV.EXE
 *          (cubeenv.c).
 *          Build:
 *            i686-w64-mingw32-gcc -Os -nostdlib -mwindows -e _start@0 vblend.c -ldxguid -lkernel32 -luser32 -lgdi32 -lgcc \
 *              -o VBLEND.EXE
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

#define QUADS 16

static HANDLE               out;
static IDirectDrawSurface7 *primary;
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

/* The matrices: identity, translations, a scale, a quarter turn about z (x to y). */
static const D3DMATRIX identity = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
static const D3DMATRIX right    = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.125f, 0, 0, 1 };
static const D3DMATRIX down     = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -0.125f, 0, 1 };
static const D3DMATRIX diagonal = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.125f, -0.125f, 0, 1 };
static const D3DMATRIX upleft   = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -0.125f, 0.125f, 0, 1 };
static const D3DMATRIX left     = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -0.0625f, 0, 0, 1 };
static const D3DMATRIX up       = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0.0625f, 0, 1 };
static const D3DMATRIX shrink   = { 0.75f, 0, 0, 0, 0, 0.75f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
static const D3DMATRIX turn     = { 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

/* Quad k's weights in each phase: 1WEIGHT k / 15; 2WEIGHTS and 3WEIGHTS in quarters, the last quad of 2WEIGHTS
   outside 0-1. */
static const float w2[QUADS][2] = {
    { 0,     0     },
    { 0.25f, 0     },
    { 0.5f,  0     },
    { 0.75f, 0     },
    { 1,     0     },
    { 0,     0.25f },
    { 0.25f, 0.25f },
    { 0.5f,  0.25f },
    { 0.75f, 0.25f },
    { 0,     0.5f  },
    { 0.25f, 0.5f  },
    { 0.5f,  0.5f  },
    { 0,     0.75f },
    { 0.25f, 0.75f },
    { 0,     1     },
    { 1.25f, -0.5f },
};
static const float w3[QUADS][3] = {
    { 0,     0,     0     },
    { 1,     0,     0     },
    { 0,     1,     0     },
    { 0,     0,     1     },
    { 0.25f, 0.25f, 0.25f },
    { 0.5f,  0.25f, 0     },
    { 0,     0.5f,  0.25f },
    { 0.25f, 0,     0.5f  },
    { 0.5f,  0.5f,  0     },
    { 0,     0.5f,  0.5f  },
    { 0.5f,  0,     0.5f  },
    { 0.25f, 0.5f,  0     },
    { 0.75f, 0,     0     },
    { 0,     0.75f, 0     },
    { 0,     0,     0.75f },
    { 0.25f, 0.25f, 0     },
};

/* A vertex of up to three weights, a normal and a colour, packed in the order the FVF lays them out. */
static DWORD vertices[QUADS * 6 * 10];

/* Quad k's six vertices, two triangles, with n weights from w, a normal when lit, else colour k. */
static DWORD *
quad(DWORD *v, int k, int n, const float *w, int lit)
{
    static const int corner[6] = { 0, 1, 2, 1, 3, 2 };
    const float      cx = -0.75f + 0.5f * (k % 4), cy = 0.75f - 0.5f * (k / 4);
    int              i, j;

    for (i = 0; i < 6; i++) {
        const int c      = corner[i];
        float     p[3]   = { cx + ((c & 1) ? 0.0625f : -0.0625f), cy + ((c & 2) ? -0.0625f : 0.0625f), 0.5f };
        float     nrm[3] = { 1, 0, 0 };

        for (j = 0; j < 3; j++)
            memcpy(v++, &p[j], 4);
        for (j = 0; j < n; j++)
            memcpy(v++, &w[j], 4);
        if (lit)
            for (j = 0; j < 3; j++)
                memcpy(v++, &nrm[j], 4);
        else
            *v++ = 0xff000000 | ((DWORD) (k * 16) << 16) | ((DWORD) (255 - k * 16) << 8) | 0x80;
    }
    return v;
}

/* Marks the case, validates, clears, draws the quads and holds them. */
static void
draw(int phase, int n, const char *name, int weights, DWORD blend, int lit, int normalize)
{
    static const DWORD fvfs[4] = { D3DFVF_XYZ, D3DFVF_XYZB1, D3DFVF_XYZB2, D3DFVF_XYZB3 };
    const DWORD        marker  = ((DWORD) phase << 19) | ((DWORD) n << 10);
    const DWORD        fvf     = fvfs[weights] | (lit ? D3DFVF_NORMAL : D3DFVF_DIFFUSE);
    DWORD             *v       = vertices;
    DWORD              i, passes = 0;
    HRESULT            r;

    for (i = 0; i < QUADS; i++) {
        float w[3] = { 0, 0, 0 };
        if (weights == 1)
            w[0] = (float) i / 15.0f;
        else if (weights == 2 && blend == D3DVBLEND_2WEIGHTS)
            w[0] = w2[i][0], w[1] = w2[i][1];
        else if (weights >= 2)
            w[0] = w3[i][0], w[1] = w3[i][1], w[2] = w3[i][2];
        v = quad(v, (int) i, weights, w, lit);
    }
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_VERTEXBLEND, blend);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, lit);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_NORMALIZENORMALS, normalize);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, 0xff000000 | marker);
    r = IDirect3DDevice7_ValidateDevice(dev, &passes);
    say("case %d.%d at %lu: %s; validate %08lx, %lu passes\r\n", phase, n, GetTickCount(), name, r, passes);
    IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET, marker, 1.0f, 0);
    IDirect3DDevice7_BeginScene(dev);
    r = IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, fvf, vertices, QUADS * 6, 0);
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

/* The four world matrices and the view. */
static void
worlds(const D3DMATRIX *w0, const D3DMATRIX *w1, const D3DMATRIX *w2m, const D3DMATRIX *w3m,
       const D3DMATRIX *view)
{
    IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, (D3DMATRIX *) w0);
    IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD1, (D3DMATRIX *) w1);
    IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD2, (D3DMATRIX *) w2m);
    IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD3, (D3DMATRIX *) w3m);
    IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, (D3DMATRIX *) view);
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
    D3DLIGHT7            light;
    D3DMATERIAL7         material;
    HRESULT              r;
    HWND                 window;
    WNDCLASSA            cls;
    char                *cmd = GetCommandLineA(), path[128], *p = path;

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
    cls.lpszClassName = "vblend";
    RegisterClassA(&cls);
    window = CreateWindowExA(WS_EX_TOPMOST, "vblend", "vblend", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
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
    }
    if (r)
        goto done;
    ZeroMemory(&d7, sizeof(d7));
    r = IDirect3DDevice7_GetCaps(dev, &d7);
    say("GetCaps %08lx: dev caps %08lx, vertex processing caps %08lx, blend matrices %u, lights %lu\r\n", r,
        d7.dwDevCaps, d7.dwVertexProcessingCaps, d7.wMaxVertexBlendMatrices, d7.dwMaxActiveLights);
    if (d7.wMaxVertexBlendMatrices < 2)
        goto done;
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DITHERENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SPECULARENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_AMBIENT, 0);
    IDirect3DDevice7_SetTexture(dev, 0, NULL);
    IDirect3DDevice7_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice7_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice7_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    IDirect3DDevice7_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, (D3DMATRIX *) &identity);

    /* Phase 1: one weight. */
    worlds(&identity, &right, &identity, &identity, &identity);
    draw(1, 0, "1 weight, world 1 right", 1, D3DVBLEND_1WEIGHT, 0, 0);
    worlds(&identity, &shrink, &identity, &identity, &identity);
    draw(1, 1, "1 weight, world 1 a scale", 1, D3DVBLEND_1WEIGHT, 0, 0);
    worlds(&identity, &turn, &identity, &identity, &identity);
    draw(1, 2, "1 weight, world 1 a quarter turn", 1, D3DVBLEND_1WEIGHT, 0, 0);
    worlds(&left, &right, &identity, &identity, &identity);
    draw(1, 3, "1 weight, world 0 left, world 1 right", 1, D3DVBLEND_1WEIGHT, 0, 0);
    worlds(&identity, &right, &identity, &identity, &up);
    draw(1, 4, "1 weight, world 1 right, view up", 1, D3DVBLEND_1WEIGHT, 0, 0);
    /* Phase 2: two weights. */
    worlds(&identity, &right, &down, &identity, &identity);
    draw(2, 0, "2 weights, worlds 1 right and 2 down", 2, D3DVBLEND_2WEIGHTS, 0, 0);
    /* Phase 3: three weights. */
    worlds(&identity, &right, &down, &upleft, &identity);
    draw(3, 0, "3 weights, worlds 1 right, 2 down, 3 up-left", 3, D3DVBLEND_3WEIGHTS, 0, 0);
    worlds(&identity, &diagonal, &shrink, &turn, &identity);
    draw(3, 1, "3 weights, worlds 1 diagonal, 2 a scale, 3 a quarter turn", 3, D3DVBLEND_3WEIGHTS, 0, 0);
    /* Phase 4: blending off, weights in the vertices. */
    worlds(&identity, &right, &down, &upleft, &identity);
    draw(4, 0, "blend off, 3 weights in the vertices", 3, D3DVBLEND_DISABLE, 0, 0);
    /* Phase 5: lit, the normals blended. */
    ZeroMemory(&material, sizeof(material));
    material.dcvDiffuse.r = material.dcvDiffuse.g = material.dcvDiffuse.b = material.dcvDiffuse.a = 1;
    IDirect3DDevice7_SetMaterial(dev, &material);
    ZeroMemory(&light, sizeof(light));
    light.dltType      = D3DLIGHT_DIRECTIONAL;
    light.dcvDiffuse.r = light.dcvDiffuse.g = light.dcvDiffuse.b = light.dcvDiffuse.a = 1;
    light.dvDirection.x                                                               = -1;
    IDirect3DDevice7_SetLight(dev, 0, &light);
    IDirect3DDevice7_LightEnable(dev, 0, TRUE);
    worlds(&identity, &turn, &identity, &identity, &identity);
    draw(5, 0, "lit, 1 weight, world 1 a quarter turn", 1, D3DVBLEND_1WEIGHT, 1, 0);
    draw(5, 1, "lit, 1 weight, world 1 a quarter turn, normals normalized", 1, D3DVBLEND_1WEIGHT, 1, 1);

done:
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
