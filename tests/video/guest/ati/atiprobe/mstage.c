/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MSTAGE.EXE OUTFILE [HOLD]: how a Direct3D 7 HAL takes three
 *          texture blend stages, as known state for a register trace. It
 *          writes the HAL's texture-op caps and stage counts to OUTFILE,
 *          fills three 64x64 textures and draws a quad through each stage
 *          layout below, writing each case, its tick and ValidateDevice's
 *          and DrawPrimitive's answers. Each case stays HOLD seconds
 *          (default 2). The clear colour and TEXTUREFACTOR carry the
 *          phase and case number ((phase << 19) | (case << 10): 565 red =
 *          phase, green = case; TEXTUREFACTOR's alpha 80h) so a trace can
 *          be cut per case; the quad leaves the bottom 32 lines to the
 *          clear colour. The quad: x 0 to 640, y 0 to 448,
 *          pre-transformed, diffuse C0A06040h, specular 00204060h; set i
 *          of stage i, each (x + 0.5) / 640 and (y + 0.5) / 448 at pixel
 *          (x, y), so a texel is 10 x 7 pixels and no pixel centre lies
 *          on a texel's edge. Texel (x, y) of texture 0: red 4x, green
 *          4y, blue 255 - 4x, alpha 4y; texture 1: red 4y, green 255 -
 *          4x, blue 4x, alpha 4x; texture 2: red 255 or 64 in a checker
 *          of 8x8 blocks, green 128, blue 4y, alpha 255 - 4y. ARGB8888
 *          when the HAL has it. Point sampling, wrap addressing, no
 *          dither, no depth, no lighting.
 *            Phase 1: three stages, stage 2's colour op and arguments
 *                     each case, its alpha op SELECTARG1 CURRENT.
 *            Phase 2: stage 2 without a texture, reading DIFFUSE,
 *                     SPECULAR and TFACTOR.
 *            Phase 3: stage 2's alpha op, the quad blended over the clear
 *                     colour by its alpha (SRCALPHA, INVSRCALPHA).
 *            Phase 4: two stages, then one, as references.
 *            Phase 5: chains no two stages of the chip's A * B + C fold
 *                     into one, so the driver needs a third stage; four
 *                     stages.
 *          Windows 98 and XP; kernel32, user32 and gdi32 linked,
 *          ddraw.dll loaded. Based on BUMPENV.EXE (bumpenv.c).
 *          Build:
 *            i686-w64-mingw32-gcc -Os -nostdlib -mwindows -e _start@0 mstage.c -ldxguid -lkernel32 -luser32 -lgdi32 -lgcc \
 *              -o MSTAGE.EXE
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
#define FVF    (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX3)

typedef struct {
    float x, y, z, rhw;
    DWORD diffuse, specular;
    float t[3][2];
} vertex;

/* One texture stage: its texture (-1 none), colour op and arguments, alpha op and arguments; op 0 ends the
   stages. */
struct stage {
    int   tex;
    DWORD cop, c1, c2, aop, a1, a2;
};

struct layout {
    int          phase, n;
    const char  *name;
    int          blend; /* the quad blended over the clear colour by its alpha */
    struct stage s[4];
};

#define T  D3DTA_TEXTURE
#define C  D3DTA_CURRENT
#define D  D3DTA_DIFFUSE
#define S  D3DTA_SPECULAR
#define F  D3DTA_TFACTOR
#define AC D3DTA_ALPHAREPLICATE
#define CM D3DTA_COMPLEMENT
#define S0                                              \
    {                                                   \
        0, D3DTOP_MODULATE, T, D, D3DTOP_MODULATE, T, D \
    }
#define S1                                           \
    {                                                \
        1, D3DTOP_ADD, T, C, D3DTOP_SELECTARG1, T, C \
    }
#define PASS(op, a, b)                       \
    {                                        \
        2, op, a, b, D3DTOP_SELECTARG1, C, C \
    }

static const struct layout layouts[] = {
    { 1, 0,  "modulate, add, modulate",                            0, { S0, S1, PASS(D3DTOP_MODULATE, T, C) }                                                                                                                                                                 },
    { 1, 1,  "stage 2 add",                                        0, { S0, S1, PASS(D3DTOP_ADD, T, C) }                                                                                                                                                                      },
    { 1, 2,  "stage 2 select texture",                             0, { S0, S1, PASS(D3DTOP_SELECTARG1, T, C) }                                                                                                                                                               },
    { 1, 3,  "stage 2 select current",                             0, { S0, S1, PASS(D3DTOP_SELECTARG2, T, C) }                                                                                                                                                               },
    { 1, 4,  "stage 2 modulate2x",                                 0, { S0, S1, PASS(D3DTOP_MODULATE2X, T, C) }                                                                                                                                                               },
    { 1, 5,  "stage 2 modulate4x",                                 0, { S0, S1, PASS(D3DTOP_MODULATE4X, T, C) }                                                                                                                                                               },
    { 1, 6,  "stage 2 addsigned",                                  0, { S0, S1, PASS(D3DTOP_ADDSIGNED, T, C) }                                                                                                                                                                },
    { 1, 7,  "stage 2 addsigned2x",                                0, { S0, S1, PASS(D3DTOP_ADDSIGNED2X, T, C) }                                                                                                                                                              },
    { 1, 8,  "stage 2 subtract",                                   0, { S0, S1, PASS(D3DTOP_SUBTRACT, T, C) }                                                                                                                                                                 },
    { 1, 9,  "stage 2 addsmooth",                                  0, { S0, S1, PASS(D3DTOP_ADDSMOOTH, T, C) }                                                                                                                                                                },
    { 1, 10, "stage 2 blend current alpha",                        0, { S0, S1, PASS(D3DTOP_BLENDCURRENTALPHA, T, C) }                                                                                                                                                        },
    { 1, 11, "stage 2 blend texture alpha",                        0, { S0, S1, PASS(D3DTOP_BLENDTEXTUREALPHA, T, C) }                                                                                                                                                        },
    { 1, 12, "stage 2 blend diffuse alpha",                        0, { S0, S1, PASS(D3DTOP_BLENDDIFFUSEALPHA, T, C) }                                                                                                                                                        },
    { 1, 13, "stage 2 blend factor alpha",                         0, { S0, S1, PASS(D3DTOP_BLENDFACTORALPHA, T, C) }                                                                                                                                                         },
    { 1, 14, "stage 2 dotproduct3",                                0, { S0, S1, PASS(D3DTOP_DOTPRODUCT3, T, C) }                                                                                                                                                              },
    { 1, 15, "stage 2 modulate complement texture",                0, { S0, S1, PASS(D3DTOP_MODULATE, T | CM, C) }                                                                                                                                                            },
    { 1, 16, "stage 2 modulate texture alpha",                     0, { S0, S1, PASS(D3DTOP_MODULATE, T | AC, C) }                                                                                                                                                            },
    { 1, 17, "stage 1 modulate, stage 2 add, all textures",        0, { S0, { 1, D3DTOP_MODULATE, T, C, D3DTOP_SELECTARG1, T, C }, PASS(D3DTOP_ADD, T, C) }                                                                                                                   },
    { 2, 0,  "stage 2 modulate diffuse, no texture",               0, { S0, S1, { -1, D3DTOP_MODULATE, D, C, D3DTOP_SELECTARG1, C, C } }                                                                                                                                      },
    { 2, 1,  "stage 2 add specular, no texture",                   0, { S0, S1, { -1, D3DTOP_ADD, S, C, D3DTOP_SELECTARG1, C, C } }                                                                                                                                           },
    { 2, 2,  "stage 2 modulate tfactor, no texture",               0, { S0, S1, { -1, D3DTOP_MODULATE, F, C, D3DTOP_SELECTARG1, C, C } }                                                                                                                                      },
    { 2, 3,  "stage 2 add tfactor, texture",                       0, { S0, S1, PASS(D3DTOP_ADD, T, F) }                                                                                                                                                                      },
    { 3, 0,  "stage 2 alpha select texture",                       1, { S0, S1, { 2, D3DTOP_SELECTARG2, T, C, D3DTOP_SELECTARG1, T, C } }                                                                                                                                     },
    { 3, 1,  "stage 2 alpha modulate",                             1, { S0, S1, { 2, D3DTOP_SELECTARG2, T, C, D3DTOP_MODULATE, T, C } }                                                                                                                                       },
    { 3, 2,  "stage 2 alpha add",                                  1, { S0, S1, { 2, D3DTOP_SELECTARG2, T, C, D3DTOP_ADD, T, C } }                                                                                                                                            },
    { 3, 3,  "stage 2 alpha select diffuse",                       1, { S0, S1, { 2, D3DTOP_SELECTARG2, T, C, D3DTOP_SELECTARG1, D, C } }                                                                                                                                     },
    { 3, 4,  "stage 2 alpha select tfactor",                       1, { S0, S1, { 2, D3DTOP_SELECTARG2, T, C, D3DTOP_SELECTARG1, F, C } }                                                                                                                                     },
    { 4, 0,  "two stages",                                         0, { S0, S1 }                                                                                                                                                                                              },
    { 4, 1,  "one stage",                                          0, { S0 }                                                                                                                                                                                                  },
    { 5, 0,  "addsigned, modulate, addsigned",                     0, { { 0, D3DTOP_ADDSIGNED, T, D, D3DTOP_SELECTARG1, T, D }, { 1, D3DTOP_MODULATE, T, C, D3DTOP_SELECTARG1, T, C }, PASS(D3DTOP_ADDSIGNED, T, C) }                                                         },
    { 5, 1,  "subtract, modulate2x, addsigned",                    0, { { 0, D3DTOP_SUBTRACT, T, D, D3DTOP_SELECTARG1, T, D }, { 1, D3DTOP_MODULATE2X, T, C, D3DTOP_SELECTARG1, T, C }, PASS(D3DTOP_ADDSIGNED, T, C) }                                                        },
    { 5, 2,  "blend texture alpha, blend current alpha, modulate", 0, { { 0, D3DTOP_BLENDTEXTUREALPHA, T, D, D3DTOP_SELECTARG1, T, D }, { 1, D3DTOP_BLENDCURRENTALPHA, T, C, D3DTOP_SELECTARG1, T, C }, PASS(D3DTOP_MODULATE, T, C) }                                         },
    { 5, 3,  "dotproduct3, addsigned, subtract",                   0, { { 0, D3DTOP_DOTPRODUCT3, T, D, D3DTOP_SELECTARG1, T, D }, { 1, D3DTOP_ADDSIGNED, T, C, D3DTOP_SELECTARG1, T, C }, PASS(D3DTOP_SUBTRACT, T, C) }                                                       },
    { 5, 4,  "addsigned, modulate, addsigned, modulate diffuse",   0, { { 0, D3DTOP_ADDSIGNED, T, D, D3DTOP_SELECTARG1, T, D }, { 1, D3DTOP_MODULATE, T, C, D3DTOP_SELECTARG1, T, C }, PASS(D3DTOP_ADDSIGNED, T, C), { -1, D3DTOP_MODULATE, D, C, D3DTOP_SELECTARG1, C, C } } },
};

static HANDLE               out;
static DDPIXELFORMAT        formats[MAXFMT];
static int                  nformats;
static IDirectDrawSurface7 *primary, *textures[3];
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

static HRESULT CALLBACK
format(DDPIXELFORMAT *pf, void *context)
{
    (void) context;
    if (nformats < MAXFMT)
        formats[nformats++] = *pf;
    return D3DENUMRET_OK;
}

/* Texel (x, y) of texture k in pixel format pf. */
static DWORD
texel(int k, const DDPIXELFORMAT *pf, int x, int y)
{
    int r, g, b, a;

    switch (k) {
        case 0:
            r = 4 * x, g = 4 * y, b = 255 - 4 * x, a = 4 * y;
            break;
        case 1:
            r = 4 * y, g = 255 - 4 * x, b = 4 * x, a = 4 * x;
            break;
        default:
            r = (((x >> 3) ^ (y >> 3)) & 1) ? 255 : 64, g = 128, b = 4 * y, a = 255 - 4 * y;
            break;
    }
    return field(pf->dwRBitMask, r) | field(pf->dwGBitMask, g) | field(pf->dwBBitMask, b)
        | field(pf->dwRGBAlphaBitMask, a);
}

/* A managed SIZE x SIZE texture k in pf, filled; NULL if the HAL refuses it. */
static IDirectDrawSurface7 *
texture(IDirectDraw7 *dd, int k, const DDPIXELFORMAT *pf)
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
        say("texture %d: CreateSurface %08lx\r\n", k, r);
        return NULL;
    }
    ZeroMemory(&desc, sizeof(desc));
    desc.dwSize = sizeof(desc);
    r           = IDirectDrawSurface7_Lock(s, NULL, &desc, DDLOCK_WAIT, NULL);
    if (r) {
        say("texture %d: Lock %08lx\r\n", k, r);
        IDirectDrawSurface7_Release(s);
        return NULL;
    }
    for (y = 0; y < SIZE; y++)
        for (x = 0; x < SIZE; x++) {
            BYTE *t = (BYTE *) desc.lpSurface + y * desc.lPitch + x * size;
            DWORD v = texel(k, pf, x, y);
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

/* Sets up layout l, draws it and holds it. */
static void
run(const struct layout *l)
{
    static vertex quad[4] = {
        { 0,   0,   0.5f, 1, 0xc0a06040, 0x00204060, { { 0.5f / 640, 0.5f / 448 }, { 0.5f / 640, 0.5f / 448 }, { 0.5f / 640, 0.5f / 448 } }             },
        { 640, 0,   0.5f, 1, 0xc0a06040, 0x00204060, { { 640.5f / 640, 0.5f / 448 }, { 640.5f / 640, 0.5f / 448 }, { 640.5f / 640, 0.5f / 448 } }       },
        { 0,   448, 0.5f, 1, 0xc0a06040, 0x00204060, { { 0.5f / 640, 448.5f / 448 }, { 0.5f / 640, 448.5f / 448 }, { 0.5f / 640, 448.5f / 448 } }       },
        { 640, 448, 0.5f, 1, 0xc0a06040, 0x00204060, { { 640.5f / 640, 448.5f / 448 }, { 640.5f / 640, 448.5f / 448 }, { 640.5f / 640, 448.5f / 448 } } },
    };
    const DWORD marker = ((DWORD) l->phase << 19) | ((DWORD) l->n << 10);
    DWORD       i, passes = 0;
    HRESULT     r, d;

    for (i = 0; i < 4; i++) {
        const struct stage *s = &l->s[i];
        IDirect3DDevice7_SetTexture(dev, i, (s->cop && s->tex >= 0) ? textures[s->tex] : NULL);
        state(i, D3DTSS_COLOROP, s->cop ? s->cop : D3DTOP_DISABLE);
        state(i, D3DTSS_COLORARG1, s->c1);
        state(i, D3DTSS_COLORARG2, s->c2);
        state(i, D3DTSS_ALPHAOP, s->cop ? s->aop : D3DTOP_DISABLE);
        state(i, D3DTSS_ALPHAARG1, s->a1);
        state(i, D3DTSS_ALPHAARG2, s->a2);
        state(i, D3DTSS_TEXCOORDINDEX, i < 3 ? i : 0);
        state(i, D3DTSS_ADDRESS, D3DTADDRESS_WRAP);
        state(i, D3DTSS_MAGFILTER, D3DTFG_POINT);
        state(i, D3DTSS_MINFILTER, D3DTFN_POINT);
        state(i, D3DTSS_MIPFILTER, D3DTFP_NONE);
    }
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_TEXTUREFACTOR, 0x80000000 | marker);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, l->blend);
    r = IDirect3DDevice7_ValidateDevice(dev, &passes);
    IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET, marker, 1.0f, 0);
    IDirect3DDevice7_BeginScene(dev);
    d = IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, FVF, quad, 4, 0);
    IDirect3DDevice7_EndScene(dev);
    say("case %d.%d at %lu: %s; validate %08lx, %lu passes; draw %08lx\r\n", l->phase, l->n, GetTickCount(), l->name, r,
        passes, d);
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
    const DDPIXELFORMAT *argb = NULL;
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
    cls.lpszClassName = "mstage";
    RegisterClassA(&cls);
    window = CreateWindowExA(WS_EX_TOPMOST, "mstage", "mstage", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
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
    say("GetCaps %08lx: texture op caps %08lx, blend stages %u, textures %u, blend caps %08lx %08lx\r\n", r,
        d7.dwTextureOpCaps, d7.wMaxTextureBlendStages, d7.wMaxSimultaneousTextures, d7.dpcTriCaps.dwSrcBlendCaps,
        d7.dpcTriCaps.dwDestBlendCaps);
    r = IDirect3DDevice7_EnumTextureFormats(dev, format, NULL);

    /* ARGB8888, else the widest format with alpha. */
    for (i = 0; i < nformats; i++)
        if ((formats[i].dwFlags & DDPF_RGB) && (formats[i].dwFlags & DDPF_ALPHAPIXELS)
            && (!argb || formats[i].dwRGBBitCount > argb->dwRGBBitCount))
            argb = &formats[i];
    if (!argb)
        goto done;
    say("texture format: %lu bits, masks %08lx %08lx %08lx %08lx\r\n", argb->dwRGBBitCount, argb->dwRBitMask,
        argb->dwGBitMask, argb->dwBBitMask, argb->dwRGBAlphaBitMask);
    for (i = 0; i < 3; i++)
        textures[i] = texture(dd, i, argb);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DITHERENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SPECULARENABLE, FALSE);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    for (i = 0; i < (int) (sizeof(layouts) / sizeof(layouts[0])); i++)
        run(&layouts[i]);

done:
    for (i = 0; i < 3; i++)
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
