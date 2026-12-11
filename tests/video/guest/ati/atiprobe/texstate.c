/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          TEXSTATE.EXE OUTFILE [HOLD]: the texture address modes,
 *          anisotropic filtering and table fog of a Direct3D 8 HAL,
 *          checked in the guest. It writes the HAL's caps to OUTFILE,
 *          then draws each case below into a lockable back buffer, reads
 *          the pixels back and compares them with a CPU reference,
 *          writing each case, its tick, ValidateDevice's and
 *          DrawPrimitive's answers and PASS or FAIL with the first wrong
 *          pixel. Each case stays HOLD seconds (default 1). The clear
 *          colour carries the phase and case number ((phase << 19) |
 *          (case << 10): 565 red = phase, green = case) so a register
 *          trace can be cut per case. Pre-transformed quads (RHW 1)
 *          placed half a pixel up and left, so Direct3D's pixel centres
 *          (whole numbers) fall where the reference puts them; no
 *          lighting, no dither, no culling, flat shading; X8R8G8B8 when
 *          the HAL takes it, else R5G6B5 with a wider tolerance. The
 *          outer pixel of each quad is not compared, so no edge rule
 *          decides a result.
 *            Phase 1: address modes. An 8x8 texture (texel (s, t): red
 *                     32s + 16, green 32t + 16, blue 80h), point sampled,
 *                     on a 96x96 quad with u and v from -1 to 2, so a
 *                     texel covers 4x4 pixels and no pixel centre lies on
 *                     a texel edge. WRAP, MIRROR, CLAMP, BORDER (border
 *                     colour FF20C040h) and MIRRORONCE, each on U and V.
 *            Phase 2: minification by 2. A 64x64 texture whose texels
 *                     alternate in red (s odd 240, even 16), green (t odd
 *                     240, even 16) and in blue by texel pairs, on a
 *                     32x32 quad: each pixel centre sits between four
 *                     texels, so LINEAR gives their average (red and
 *                     green 128). LINEAR, then ANISOTROPIC with
 *                     MAXANISOTROPY 2 and 4, which on this isotropic
 *                     footprint must give the same. Then a 64x64 texture
 *                     with a full mip chain, each level one colour, on a
 *                     64x16 quad (u 1 texel a pixel, v 4), mips POINT:
 *                     LINEAR takes the level of the longer axis (2),
 *                     ANISOTROPIC 2 and 4 the footprint's over the
 *                     anisotropy (levels 1 and 0), as
 *                     EXT_texture_filter_anisotropic gives it.
 *            Phase 3: table fog by depth. A white 256x64 quad, z from 0
 *                     at the left to 1 at the right, a 16-bit Z buffer
 *                     (ZFUNC ALWAYS), fog colour blue, identity
 *                     projection so fog is by z: LINEAR (start 0.25, end
 *                     0.75), EXP and EXP2 (density 2). Red and green must
 *                     be 255 f(z) at each pixel's z. Only when the caps
 *                     list table fog: ATI's XP 6.13.3276 driver lists it,
 *                     and loads its table (SetupFogTable), only under
 *                     registry defaults it sets for one chip family,
 *                     which no Radeon 7000 or 7200 cell here takes.
 *          Windows 98 (DirectX 8 or later) and XP; kernel32, user32 and
 *          gdi32 linked, d3d8.dll loaded. Based on TWEEN.EXE. Sources:
 *          the Direct3D 8 texture addressing, filtering and fog formulas;
 *          the R100 rows it checks are E60, E66, E70 and E71 of
 *          ../ati-matrix.tsv, whose register paths come from ATI's XP
 *          Direct3D driver.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#define WIN32_LEAN_AND_MEAN
#define CINTERFACE
#include <windows.h>
#include <d3d8.h>

#define W 640
#define H 480

static HANDLE            out;
static IDirect3DDevice8 *dev;
static DWORD             hold;
static int               wide; /* 32 bpp back buffer */
static int               failures;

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
    DWORD d;
    memcpy(&d, &f, 4);
    return d;
}

/* e^x for x <= 0: a Taylor series of e^(x/16), squared four times. */
static float
expo(float x)
{
    float t = x / 16, sum = 1, term = 1;
    int   i;

    for (i = 1; i < 12; i++) {
        term *= t / i;
        sum += term;
    }
    for (i = 0; i < 4; i++)
        sum *= sum;
    return sum;
}

static int
ifloor(float f)
{
    int i = (int) f;
    return (f < i) ? i - 1 : i;
}

typedef struct {
    float x, y, z, rhw;
    DWORD c;
    float u, v;
} vertex_t;
#define FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)

/* A quad from (x, y), w x h pixels, u0..u1 and v0..v1 across it, z0 at the left and z1 at the right. */
static void
quad(vertex_t *q, float x, float y, float w, float h, float u0, float u1, float v0, float v1, float z0,
     float z1)
{
    static const int order[6] = { 0, 1, 2, 1, 3, 2 };
    int              i;

    for (i = 0; i < 6; i++) {
        const int c = order[i];

        q[i].x   = x - 0.5f + ((c & 1) ? w : 0);
        q[i].y   = y - 0.5f + ((c & 2) ? h : 0);
        q[i].z   = (c & 1) ? z1 : z0;
        q[i].rhw = 1;
        q[i].c   = 0xffffffff;
        q[i].u   = (c & 1) ? u1 : u0;
        q[i].v   = (c & 2) ? v1 : v0;
    }
}

/* What the case expects at pixel (x, y) of its quad, as 0xRRGGBB. */
typedef DWORD (*expect_t)(int x, int y);

static int   mode;    /* phase 1: the D3DTADDRESS mode */
static float density; /* phase 3 */
static int   fog;     /* phase 3: the D3DFOG mode */

static DWORD
texel8(int l, int s, int t)
{
    (void) l;
    return ((DWORD) (32 * s + 16) << 16) | ((DWORD) (32 * t + 16) << 8) | 0x80;
}

/* Texel index i of an 8-texel axis at texel coordinate c under the address mode, or -1 for the border. */
static int
address(float c)
{
    const int i = ifloor(c);

    switch (mode) {
        case D3DTADDRESS_WRAP:
            return i & 7;
        case D3DTADDRESS_MIRROR:
            return (ifloor(c / 8) & 1) ? 7 - (i & 7) : (i & 7);
        case D3DTADDRESS_CLAMP:
            return (i < 0) ? 0 : (i > 7) ? 7
                                         : i;
        case D3DTADDRESS_BORDER:
            return (i < 0 || i > 7) ? -1 : i;
        default: /* MIRRORONCE */
            {
                const int m = ifloor(c < 0 ? -c : c);
                return (m > 7) ? 7 : m;
            }
    }
}

static DWORD
expect_address(int x, int y)
{
    /* u from -1 to 2 over 96 pixels: texel coordinate 24 (x + 0.5) / 96 - 8. */
    const int s = address((x + 0.5f) / 4 - 8), t = address((y + 0.5f) / 4 - 8);

    return (s < 0 || t < 0) ? 0x20c040 : texel8(0, s, t);
}

static DWORD
texel64(int l, int s, int t)
{
    (void) l;
    return ((DWORD) ((s & 1) ? 240 : 16) << 16) | ((DWORD) ((t & 1) ? 240 : 16) << 8) | (((s >> 1) & 1) ? 200 : 40);
}

static DWORD
expect_linear(int x, int y)
{
    (void) y;
    return 0x808000 | (((x & 1) ? 200 : 40)); /* texels 2x, 2x + 1: one blue pair */
}

/* Each mip level one colour: red, green, blue, yellow, cyan, magenta, white. */
static const DWORD level_colours[7] = { 0xff0000, 0x00ff00, 0x0000ff, 0xffff00, 0x00ffff, 0xff00ff, 0xffffff };
static int         level; /* phase 2's mip cases: the level expected */

static DWORD
texel_level(int l, int s, int t)
{
    (void) s;
    (void) t;
    return level_colours[l];
}

static DWORD
expect_level(int x, int y)
{
    (void) x;
    (void) y;
    return level_colours[level];
}

static DWORD
expect_fog(int x, int y)
{
    const float z = (x + 0.5f) / 256;
    float       f;
    DWORD       l;

    (void) y;
    if (fog == D3DFOG_LINEAR)
        f = (0.75f - z) / 0.5f;
    else if (fog == D3DFOG_EXP)
        f = expo(-density * z);
    else
        f = expo(-(density * z) * (density * z));
    f = (f < 0) ? 0 : (f > 1) ? 1
                              : f;
    l = (DWORD) (f * 255 + 0.5f);
    return (l << 16) | (l << 8) | 0xff;
}

/* Reads the quad at (qx, qy), w x h, back and counts the pixels off by more than the tolerance in a channel. */
static void
check(int qx, int qy, int w, int h, expect_t expect, int tolerance)
{
    IDirect3DSurface8 *back = NULL;
    D3DLOCKED_RECT     lr;
    int                x, y, bad = 0, fx = 0, fy = 0;
    DWORD              got = 0, want = 0;

    if (!wide)
        tolerance += 8;
    if (IDirect3DDevice8_GetBackBuffer(dev, 0, D3DBACKBUFFER_TYPE_MONO, &back)
        || IDirect3DSurface8_LockRect(back, &lr, NULL, D3DLOCK_READONLY)) {
        say("; check: no lock\r\n");
        failures++;
        if (back)
            IDirect3DSurface8_Release(back);
        return;
    }
    for (y = 1; y < h - 1; y++)
        for (x = 1; x < w - 1; x++) {
            const BYTE *row = (const BYTE *) lr.pBits + (qy + y) * lr.Pitch;
            DWORD       g, e   = expect(x, y);
            int         c, off = 0;

            if (wide)
                g = ((const DWORD *) row)[qx + x] & 0xffffff;
            else {
                const WORD p = ((const WORD *) row)[qx + x];
                g            = ((DWORD) ((p >> 11) * 255 / 31) << 16) | ((DWORD) (((p >> 5) & 63) * 255 / 63) << 8)
                    | ((p & 31) * 255 / 31);
            }
            for (c = 0; c < 24; c += 8) {
                const int d = (int) ((g >> c) & 255) - (int) ((e >> c) & 255);
                off |= (d > tolerance) || (d < -tolerance);
            }
            if (off && !bad++) {
                fx = x, fy = y, got = g, want = e;
            }
        }
    IDirect3DSurface8_UnlockRect(back);
    IDirect3DSurface8_Release(back);
    if (bad) {
        failures++;
        say("; FAIL %d of %d pixels, first (%d, %d) %06lx, want %06lx\r\n", bad, (w - 2) * (h - 2), fx, fy, got, want);
    } else
        say("; PASS %d pixels\r\n", (w - 2) * (h - 2));
}

/* Marks, validates, clears, draws the quad, checks it and holds it. */
static void
draw(int phase, int n, const char *name, const vertex_t *q, int qx, int qy, int w, int h,
     expect_t expect, int tolerance)
{
    const DWORD marker = ((DWORD) phase << 19) | ((DWORD) n << 10);
    DWORD       i, passes = 0;
    HRESULT     r;

    r = IDirect3DDevice8_ValidateDevice(dev, &passes);
    say("case %d.%d at %lu: %s; validate %08lx, %lu passes", phase, n, GetTickCount(), name, r, passes);
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, marker, 1.0f, 0);
    IDirect3DDevice8_BeginScene(dev);
    r = IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, q, sizeof(vertex_t));
    IDirect3DDevice8_EndScene(dev);
    say("; draw %08lx", r);
    check(qx, qy, w, h, expect, tolerance);
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    for (i = 0; i < hold * 10; i++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(100);
    }
}

/* A size x size texture of the given number of levels, texel (s, t) of level l as texel(l, s, t). */
static IDirect3DTexture8 *
make_texture(int size, int levels, DWORD (*texel)(int, int, int))
{
    IDirect3DTexture8 *t = NULL;
    D3DLOCKED_RECT     lr;
    D3DFORMAT          f = D3DFMT_A8R8G8B8;
    int                l, s, u;

    if (IDirect3DDevice8_CreateTexture(dev, size, size, levels, 0, f, D3DPOOL_MANAGED, &t)) {
        f = D3DFMT_X8R8G8B8;
        if (IDirect3DDevice8_CreateTexture(dev, size, size, levels, 0, f, D3DPOOL_MANAGED, &t))
            return NULL;
    }
    for (l = 0; l < levels; l++, size = (size > 1) ? size / 2 : 1) {
        IDirect3DTexture8_LockRect(t, l, &lr, NULL, 0);
        for (u = 0; u < size; u++)
            for (s = 0; s < size; s++)
                ((DWORD *) ((BYTE *) lr.pBits + u * lr.Pitch))[s] = 0xff000000 | texel(l, s, u);
        IDirect3DTexture8_UnlockRect(t, l);
    }
    return t;
}

static void
stage(DWORD filter, DWORD mip_filter, DWORD address_mode)
{
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MINFILTER, filter);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MAGFILTER, filter == D3DTEXF_ANISOTROPIC ? D3DTEXF_LINEAR : filter);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MIPFILTER, mip_filter);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ADDRESSU, address_mode);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ADDRESSV, address_mode);
}

void __stdcall start(void)
{
    static const struct {
        DWORD       mode, cap;
        const char *name;
    } modes[] = {
        { D3DTADDRESS_WRAP,       D3DPTADDRESSCAPS_WRAP,       "wrap"        },
        { D3DTADDRESS_MIRROR,     D3DPTADDRESSCAPS_MIRROR,     "mirror"      },
        { D3DTADDRESS_CLAMP,      D3DPTADDRESSCAPS_CLAMP,      "clamp"       },
        { D3DTADDRESS_BORDER,     D3DPTADDRESSCAPS_BORDER,     "border"      },
        { D3DTADDRESS_MIRRORONCE, D3DPTADDRESSCAPS_MIRRORONCE, "mirror once" },
    };
    static const struct {
        DWORD       mode;
        float       density;
        const char *name;
    } fogs[] = {
        { D3DFOG_LINEAR, 0, "table fog linear 0.25-0.75" },
        { D3DFOG_EXP,    2, "table fog exp, density 2"   },
        { D3DFOG_EXP2,   2, "table fog exp2, density 2"  },
    };
    static const D3DMATRIX identity = { { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } } };
    IDirect3D8 *(WINAPI * create)(UINT);
    IDirect3D8 *d3d = NULL;
    static const struct {
        DWORD       filter, aniso;
        int         level;
        const char *name;
    } mips[] = {
        { D3DTEXF_LINEAR,      1, 2, "linear, 4:1 footprint, level 2"        },
        { D3DTEXF_ANISOTROPIC, 2, 1, "anisotropic 2, 4:1 footprint, level 1" },
        { D3DTEXF_ANISOTROPIC, 4, 0, "anisotropic 4, 4:1 footprint, level 0" },
    };
    IDirect3DTexture8    *t8 = NULL, *t64 = NULL, *tmip = NULL;
    D3DCAPS8              caps;
    D3DPRESENT_PARAMETERS pp;
    vertex_t              q[6];
    HRESULT               r;
    HWND                  window;
    WNDCLASSA             cls;
    char                 *cmd = GetCommandLineA(), path[128], *p = path;
    int                   i;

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
        hold = 1;
    out = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_FLAG_WRITE_THROUGH, NULL);

    ZeroMemory(&cls, sizeof(cls));
    cls.lpfnWndProc   = DefWindowProcA;
    cls.hInstance     = GetModuleHandleA(NULL);
    cls.hbrBackground = GetStockObject(BLACK_BRUSH);
    cls.lpszClassName = "texstate";
    RegisterClassA(&cls);
    window = CreateWindowExA(WS_EX_TOPMOST, "texstate", "texstate", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL,
                             GetModuleHandleA(NULL), NULL);

    create = (void *) GetProcAddress(LoadLibraryA("d3d8.dll"), "Direct3DCreate8");
    d3d    = create ? create(D3D_SDK_VERSION) : NULL;
    say("Direct3DCreate8 %s\r\n", d3d ? "ok" : "failed");
    if (!d3d)
        ExitProcess(1);
    ZeroMemory(&caps, sizeof(caps));
    r = IDirect3D8_GetDeviceCaps(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps);
    say("GetDeviceCaps %08lx: raster caps %08lx (table fog %d, z fog %d, w fog %d, anisotropy %d), address caps "
        "%08lx, min filter caps %08lx, max anisotropy %lu\r\n",
        r, caps.RasterCaps, !!(caps.RasterCaps & D3DPRASTERCAPS_FOGTABLE), !!(caps.RasterCaps & D3DPRASTERCAPS_ZFOG),
        !!(caps.RasterCaps & D3DPRASTERCAPS_WFOG), !!(caps.RasterCaps & D3DPRASTERCAPS_ANISOTROPY),
        caps.TextureAddressCaps, caps.TextureFilterCaps, caps.MaxAnisotropy);

    ZeroMemory(&pp, sizeof(pp));
    pp.BackBufferWidth        = W;
    pp.BackBufferHeight       = H;
    pp.BackBufferCount        = 1;
    pp.SwapEffect             = D3DSWAPEFFECT_FLIP;
    pp.hDeviceWindow          = window;
    pp.Windowed               = FALSE;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D16;
    pp.Flags                  = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    wide                      = 1;
    pp.BackBufferFormat       = D3DFMT_X8R8G8B8;
    r                         = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_SOFTWARE_VERTEXPROCESSING,
                                                        &pp, &dev);
    if (r) {
        wide                = 0;
        pp.BackBufferFormat = D3DFMT_R5G6B5;
        r                   = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
                                                      D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev);
    }
    say("CreateDevice 640x480 %s, D16, lockable back buffer %08lx\r\n", wide ? "X8R8G8B8" : "R5G6B5", r);
    if (r)
        goto done;
    t8   = make_texture(8, 1, texel8);
    t64  = make_texture(64, 1, texel64);
    tmip = make_texture(64, 7, texel_level);
    say("textures %s\r\n", (t8 && t64 && tmip) ? "ok" : "failed");
    if (!t8 || !t64 || !tmip)
        goto done;
    IDirect3DDevice8_SetVertexShader(dev, FVF);
    IDirect3DDevice8_SetTransform(dev, D3DTS_PROJECTION, (D3DMATRIX *) &identity);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_TRUE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ZFUNC, D3DCMP_ALWAYS);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_DITHERENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_SHADEMODE, D3DSHADE_FLAT);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_SPECULARENABLE, FALSE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_BORDERCOLOR, 0xff20c040);
    IDirect3DDevice8_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);

    /* Phase 1: address modes. */
    IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *) t8);
    quad(q, 64, 64, 96, 96, -1, 2, -1, 2, 0.5f, 0.5f);
    for (i = 0; i < 5; i++) {
        if (!(caps.TextureAddressCaps & modes[i].cap)) {
            say("case 1.%d: %s not in the caps\r\n", i, modes[i].name);
            continue;
        }
        mode = (int) modes[i].mode;
        stage(D3DTEXF_POINT, D3DTEXF_NONE, modes[i].mode);
        draw(1, i, modes[i].name, q, 64, 64, 96, 96, expect_address, 2);
    }
    /* Phase 2: minification by 2, LINEAR and ANISOTROPIC. */
    IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *) t64);
    quad(q, 64, 64, 32, 32, 0, 1, 0, 1, 0.5f, 0.5f);
    stage(D3DTEXF_LINEAR, D3DTEXF_NONE, D3DTADDRESS_WRAP);
    draw(2, 0, "linear, minified by 2", q, 64, 64, 32, 32, expect_linear, 3);
    for (i = 2; i <= 4; i += 2) {
        if (!(caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC) || caps.MaxAnisotropy < (DWORD) i) {
            say("case 2.%d: anisotropy %d not in the caps\r\n", i / 2, i);
            continue;
        }
        stage(D3DTEXF_ANISOTROPIC, D3DTEXF_NONE, D3DTADDRESS_WRAP);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MAXANISOTROPY, i);
        draw(2, i / 2, i == 2 ? "anisotropic 2, minified by 2" : "anisotropic 4, minified by 2", q, 64, 64, 32, 32,
             expect_linear, 3);
    }
    IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *) tmip);
    quad(q, 64, 64, 64, 16, 0, 1, 0, 1, 0.5f, 0.5f);
    for (i = 0; i < 3; i++) {
        if (mips[i].filter == D3DTEXF_ANISOTROPIC
            && (!(caps.TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC) || caps.MaxAnisotropy < mips[i].aniso)) {
            say("case 2.%d: anisotropy %lu not in the caps\r\n", i + 3, mips[i].aniso);
            continue;
        }
        level = mips[i].level;
        stage(mips[i].filter, D3DTEXF_POINT, D3DTADDRESS_WRAP);
        IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MAXANISOTROPY, mips[i].aniso);
        draw(2, i + 3, mips[i].name, q, 64, 64, 64, 16, expect_level, 4);
    }
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MAXANISOTROPY, 1);
    /* Phase 3: table fog by z. */
    IDirect3DDevice8_SetTexture(dev, 0, NULL);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGENABLE, TRUE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGCOLOR, 0x000000ff);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGVERTEXMODE, D3DFOG_NONE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGSTART, bits(0.25f));
    IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGEND, bits(0.75f));
    quad(q, 64, 64, 256, 64, 0, 0, 0, 0, 0, 1);
    for (i = 0; i < 3; i++) {
        if (!(caps.RasterCaps & D3DPRASTERCAPS_FOGTABLE)) {
            say("case 3.%d: table fog not in the caps\r\n", i);
            continue;
        }
        fog     = (int) fogs[i].mode;
        density = fogs[i].density;
        IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGDENSITY, bits(density));
        IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGTABLEMODE, fogs[i].mode);
        draw(3, i, fogs[i].name, q, 64, 64, 256, 64, expect_fog, 4);
    }
    IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGENABLE, FALSE);

done:
    say("done, %d failed\r\n", failures);
    if (t8)
        IDirect3DTexture8_Release(t8);
    if (t64)
        IDirect3DTexture8_Release(t64);
    if (tmip)
        IDirect3DTexture8_Release(tmip);
    if (dev)
        IDirect3DDevice8_Release(dev);
    IDirect3D8_Release(d3d);
    CloseHandle(out);
    ExitProcess(failures != 0);
}
