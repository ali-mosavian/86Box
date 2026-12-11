/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          TWEEN.EXE OUTFILE [HOLD]: how a Direct3D 8 HAL takes tweening
 *          (D3DVBF_TWEENING), with its own vertex blending for comparison
 *          with VBLEND.EXE's Direct3D 7, as known state for a register
 *          trace. It writes the HAL's caps to OUTFILE, then draws the
 *          cases below with hardware vertex processing, writing each
 *          case, its tick and ValidateDevice's and DrawPrimitive's
 *          answers. Each case stays HOLD seconds (default 2). The clear
 *          colour and TEXTUREFACTOR carry the phase and case number
 *          ((phase << 19) | (case << 10): 565 red = phase, green = case)
 *          so a trace can be cut per case. Each case is one draw of 16
 *          quads, one in each cell of a 4x4 grid (cell centres -0.75,
 *          -0.25, 0.25, 0.75 in x and y, quad k at column k % 4 and row k
 *          / 4 from the top), each quad 0.125 wide and high, colour k.
 *          Tweening takes the first position and normal from stream 0 and
 *          the second from stream 1: quad k's second position is its
 *          first moved by (k % 4, -(k / 4)) / 32 and half as large again
 *          about its centre; the first normal (1, 0, 0), the second (0,
 *          1, 0).
 *            Phase 1: tween factor 0, 0.25, 0.5, 1 and 1.5, world and
 *                     view identity.
 *            Phase 2: tween factor 0.5, world a move right by 0.125, view
 *                     a move up by 0.0625.
 *            Phase 3: lit by a white directional light along -x on a
 *                     white material, the world moved as in phase 2,
 *                     tween factor 0.25 with NORMALIZENORMALS off, then
 *                     0.5 with it on.
 *            Phase 4: D3DVBF_1WEIGHTS through a declaration with
 *                     BLENDWEIGHT, weight k / 15, world 1 a move right by
 *                     0.125.
 *          Projection identity, so x and y are the screen's, z 0.5.
 *          Windows 98 (DirectX 8 or later) and XP; kernel32, user32 and
 *          gdi32 linked, d3d8.dll loaded. Based on VBLEND.EXE.
 *          Build:
 *            i686-w64-mingw32-gcc -Os -nostdlib -mwindows -e _start@0 tween.c -lkernel32 -luser32 -lgdi32 -lgcc -o TWEEN.EXE
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#define WIN32_LEAN_AND_MEAN
#define CINTERFACE
#include <windows.h>
#include <d3d8.h>

#define QUADS 16

static HANDLE            out;
static IDirect3DDevice8 *dev;
static DWORD             hold;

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

static const D3DMATRIX identity = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
static const D3DMATRIX right    = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.125f, 0, 0, 1 };
static const D3DMATRIX up       = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0.0625f, 0, 1 };

/* Stream 0: position, normal, colour; stream 1: second position and normal. The blend case's one stream: position,
   weight, colour. */
typedef struct {
    float p[3], n[3];
    DWORD c;
} first_t;
typedef struct {
    float p[3], n[3];
} second_t;
typedef struct {
    float p[3], w;
    DWORD c;
} blended_t;

static const DWORD tween_decl[] = {
    D3DVSD_STREAM(0),
    D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3),
    D3DVSD_REG(D3DVSDE_NORMAL, D3DVSDT_FLOAT3),
    D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR),
    D3DVSD_STREAM(1),
    D3DVSD_REG(D3DVSDE_POSITION2, D3DVSDT_FLOAT3),
    D3DVSD_REG(D3DVSDE_NORMAL2, D3DVSDT_FLOAT3),
    D3DVSD_END()
};
static const DWORD blend_decl[] = {
    D3DVSD_STREAM(0),
    D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3),
    D3DVSD_REG(D3DVSDE_BLENDWEIGHT, D3DVSDT_FLOAT1),
    D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR),
    D3DVSD_END()
};

static IDirect3DVertexBuffer8 *vb0, *vb1, *vbb;
static DWORD                   tween_shader, blend_shader;

/* Corner i of quad k's two triangles: 0 top left, 1 top right, 2 bottom left, 3 bottom right. */
static void
corner(int k, int i, float scale, float dx, float dy, float *p)
{
    static const int order[6] = { 0, 1, 2, 1, 3, 2 };
    const int        c        = order[i];
    const float      cx = -0.75f + 0.5f * (k % 4) + dx, cy = 0.75f - 0.5f * (k / 4) + dy;

    p[0] = cx + scale * ((c & 1) ? 0.0625f : -0.0625f);
    p[1] = cy + scale * ((c & 2) ? -0.0625f : 0.0625f);
    p[2] = 0.5f;
}

static DWORD
color(int k)
{
    return 0xff000000 | ((DWORD) (k * 16) << 16) | ((DWORD) (255 - k * 16) << 8) | 0x80;
}

static HRESULT
fill(void)
{
    first_t   *a;
    second_t  *b;
    blended_t *c;
    HRESULT    r;
    int        k, i;

    r = IDirect3DDevice8_CreateVertexBuffer(dev, QUADS * 6 * sizeof(first_t), D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT,
                                            &vb0);
    if (!r)
        r = IDirect3DDevice8_CreateVertexBuffer(dev, QUADS * 6 * sizeof(second_t), D3DUSAGE_WRITEONLY, 0,
                                                D3DPOOL_DEFAULT, &vb1);
    if (!r)
        r = IDirect3DDevice8_CreateVertexBuffer(dev, QUADS * 6 * sizeof(blended_t), D3DUSAGE_WRITEONLY, 0,
                                                D3DPOOL_DEFAULT, &vbb);
    if (r)
        return r;
    IDirect3DVertexBuffer8_Lock(vb0, 0, 0, (BYTE **) &a, 0);
    IDirect3DVertexBuffer8_Lock(vb1, 0, 0, (BYTE **) &b, 0);
    IDirect3DVertexBuffer8_Lock(vbb, 0, 0, (BYTE **) &c, 0);
    for (k = 0; k < QUADS; k++)
        for (i = 0; i < 6; i++, a++, b++, c++) {
            corner(k, i, 1.0f, 0, 0, a->p);
            a->n[0] = 1, a->n[1] = 0, a->n[2] = 0;
            a->c = color(k);
            corner(k, i, 1.5f, (k % 4) / 32.0f, -(k / 4) / 32.0f, b->p);
            b->n[0] = 0, b->n[1] = 1, b->n[2] = 0;
            corner(k, i, 1.0f, 0, 0, c->p);
            c->w = k / 15.0f;
            c->c = color(k);
        }
    IDirect3DVertexBuffer8_Unlock(vb0);
    IDirect3DVertexBuffer8_Unlock(vb1);
    IDirect3DVertexBuffer8_Unlock(vbb);
    r = IDirect3DDevice8_CreateVertexShader(dev, tween_decl, NULL, &tween_shader, 0);
    say("tween declaration %08lx\r\n", r);
    if (!r) {
        r = IDirect3DDevice8_CreateVertexShader(dev, blend_decl, NULL, &blend_shader, 0);
        say("blend declaration %08lx\r\n", r);
    }
    return r;
}

/* Marks the case, validates, clears, draws the quads and holds them. */
static void
draw(int phase, int n, const char *name, DWORD blend, float tween, int lit, int normalize)
{
    const DWORD marker = ((DWORD) phase << 19) | ((DWORD) n << 10);
    DWORD       i, passes = 0;
    HRESULT     r;

    if (blend == D3DVBF_TWEENING) {
        IDirect3DDevice8_SetVertexShader(dev, tween_shader);
        IDirect3DDevice8_SetStreamSource(dev, 0, vb0, sizeof(first_t));
        IDirect3DDevice8_SetStreamSource(dev, 1, vb1, sizeof(second_t));
    } else {
        IDirect3DDevice8_SetVertexShader(dev, blend_shader);
        IDirect3DDevice8_SetStreamSource(dev, 0, vbb, sizeof(blended_t));
        IDirect3DDevice8_SetStreamSource(dev, 1, NULL, 0);
    }
    IDirect3DDevice8_SetRenderState(dev, D3DRS_VERTEXBLEND, blend);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_TWEENFACTOR, bits(tween));
    IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, lit);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_NORMALIZENORMALS, normalize);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_TEXTUREFACTOR, 0xff000000 | marker);
    r = IDirect3DDevice8_ValidateDevice(dev, &passes);
    say("case %d.%d at %lu: %s; validate %08lx, %lu passes", phase, n, GetTickCount(), name, r, passes);
    IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET, marker, 1.0f, 0);
    IDirect3DDevice8_BeginScene(dev);
    r = IDirect3DDevice8_DrawPrimitive(dev, D3DPT_TRIANGLELIST, 0, QUADS * 2);
    IDirect3DDevice8_EndScene(dev);
    say("; draw %08lx\r\n", r);
    IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL);
    for (i = 0; i < hold * 10; i++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(100);
    }
}

static void
worlds(const D3DMATRIX *w0, const D3DMATRIX *w1, const D3DMATRIX *view)
{
    IDirect3DDevice8_SetTransform(dev, D3DTS_WORLD, (D3DMATRIX *) w0);
    IDirect3DDevice8_SetTransform(dev, D3DTS_WORLD1, (D3DMATRIX *) w1);
    IDirect3DDevice8_SetTransform(dev, D3DTS_VIEW, (D3DMATRIX *) view);
}

void __stdcall start(void)
{
    IDirect3D8 *(WINAPI * create)(UINT);
    IDirect3D8           *d3d = NULL;
    D3DCAPS8              caps;
    D3DPRESENT_PARAMETERS pp;
    D3DLIGHT8             light;
    D3DMATERIAL8          material;
    HRESULT               r;
    HWND                  window;
    WNDCLASSA             cls;
    char                 *cmd = GetCommandLineA(), path[128], *p = path;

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
    cls.lpszClassName = "tween";
    RegisterClassA(&cls);
    window = CreateWindowExA(WS_EX_TOPMOST, "tween", "tween", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL,
                             GetModuleHandleA(NULL), NULL);

    create = (void *) GetProcAddress(LoadLibraryA("d3d8.dll"), "Direct3DCreate8");
    d3d    = create ? create(D3D_SDK_VERSION) : NULL;
    say("Direct3DCreate8 %s\r\n", d3d ? "ok" : "failed");
    if (!d3d)
        ExitProcess(1);
    ZeroMemory(&caps, sizeof(caps));
    r = IDirect3D8_GetDeviceCaps(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps);
    say("GetDeviceCaps %08lx: dev caps %08lx, vertex processing caps %08lx (tweening %d), blend matrices %lu, "
        "blend index %lu, streams %lu, lights %lu\r\n",
        r, caps.DevCaps, caps.VertexProcessingCaps, !!(caps.VertexProcessingCaps & D3DVTXPCAPS_TWEENING),
        caps.MaxVertexBlendMatrices, caps.MaxVertexBlendMatrixIndex, caps.MaxStreams, caps.MaxActiveLights);

    ZeroMemory(&pp, sizeof(pp));
    pp.BackBufferWidth  = 640;
    pp.BackBufferHeight = 480;
    pp.BackBufferFormat = D3DFMT_R5G6B5;
    pp.BackBufferCount  = 1;
    pp.SwapEffect       = D3DSWAPEFFECT_FLIP;
    pp.hDeviceWindow    = window;
    pp.Windowed         = FALSE;
    r                   = IDirect3D8_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                                  &pp, &dev);
    say("CreateDevice 640x480 R5G6B5, hardware vertex processing %08lx\r\n", r);
    if (r || fill())
        goto done;
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_DITHERENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_SHADEMODE, D3DSHADE_FLAT);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_SPECULARENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_AMBIENT, 0);
    IDirect3DDevice8_SetTexture(dev, 0, NULL);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    IDirect3DDevice8_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetTransform(dev, D3DTS_PROJECTION, (D3DMATRIX *) &identity);

    /* Phase 1: the tween factor. */
    worlds(&identity, &identity, &identity);
    draw(1, 0, "tween 0", D3DVBF_TWEENING, 0.0f, 0, 0);
    draw(1, 1, "tween 0.25", D3DVBF_TWEENING, 0.25f, 0, 0);
    draw(1, 2, "tween 0.5", D3DVBF_TWEENING, 0.5f, 0, 0);
    draw(1, 3, "tween 1", D3DVBF_TWEENING, 1.0f, 0, 0);
    draw(1, 4, "tween 1.5", D3DVBF_TWEENING, 1.5f, 0, 0);
    /* Phase 2: with a world and a view. */
    worlds(&right, &identity, &up);
    draw(2, 0, "tween 0.5, world right, view up", D3DVBF_TWEENING, 0.5f, 0, 0);
    /* Phase 3: lit, the normals tweened. */
    ZeroMemory(&material, sizeof(material));
    material.Diffuse.r = material.Diffuse.g = material.Diffuse.b = material.Diffuse.a = 1;
    IDirect3DDevice8_SetMaterial(dev, &material);
    ZeroMemory(&light, sizeof(light));
    light.Type      = D3DLIGHT_DIRECTIONAL;
    light.Diffuse.r = light.Diffuse.g = light.Diffuse.b = light.Diffuse.a = 1;
    light.Direction.x                                                     = -1;
    IDirect3DDevice8_SetLight(dev, 0, &light);
    IDirect3DDevice8_LightEnable(dev, 0, TRUE);
    worlds(&right, &identity, &identity);
    draw(3, 0, "lit, tween 0.25, world right", D3DVBF_TWEENING, 0.25f, 1, 0);
    draw(3, 1, "lit, tween 0.5, world right, normals normalized", D3DVBF_TWEENING, 0.5f, 1, 1);
    /* Phase 4: Direct3D 8's own vertex blending. */
    worlds(&identity, &right, &identity);
    draw(4, 0, "1 weight, world 1 right", D3DVBF_1WEIGHTS, 0.0f, 0, 0);

done:
    say("done\r\n");
    if (dev)
        IDirect3DDevice8_Release(dev);
    IDirect3D8_Release(d3d);
    CloseHandle(out);
    ExitProcess(0);
}
