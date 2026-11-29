/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Win98 Direct3D 7 hardware T&L pixel probe. */
#define COBJMACROS
#define INITGUID
#define DIRECTDRAW_VERSION 0x0700
#define DIRECT3D_VERSION 0x0700
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>

typedef struct {
    float x, y, z, nx, ny, nz;
} TestVertex;

static const TestVertex vertices[] = {
    {-0.5f, -0.5f, 0.5f, 0.0f, 0.0f, 1.0f},
    { 0.5f, -0.5f, 0.5f, 0.0f, 0.0f, 1.0f},
    { 0.0f,  0.5f, 0.5f, 0.0f, 0.0f, 1.0f},
};
static const D3DMATRIX identity = {._11 = 1.0f, ._22 = 1.0f, ._33 = 1.0f, ._44 = 1.0f};
static const D3DVIEWPORT7 viewport = {0, 0, 64, 64, 0.0f, 1.0f};
static const char *last_step;
static HRESULT failure;

#define CHECK(expression) do { \
    failure = (expression); \
    if (FAILED(failure)) { last_step = #expression; goto done; } \
} while (0)

static int run_test(HWND window)
{
    IDirectDraw7 *ddraw = NULL;
    IDirect3D7 *d3d = NULL;
    IDirectDrawSurface7 *target = NULL;
    IDirect3DDevice7 *device = NULL;
    DDSURFACEDESC2 surface;
    D3DDEVICEDESC7 caps;
    D3DMATERIAL7 material;
    D3DLIGHT7 light;
    int passed = 0;
    ZeroMemory(&surface, sizeof(surface));
    ZeroMemory(&material, sizeof(material));
    ZeroMemory(&light, sizeof(light));

    CHECK(DirectDrawCreateEx(NULL, (void **)&ddraw, &IID_IDirectDraw7, NULL));
    CHECK(IDirectDraw7_SetCooperativeLevel(ddraw, window, DDSCL_NORMAL));
    CHECK(IDirectDraw7_QueryInterface(ddraw, &IID_IDirect3D7, (void **)&d3d));
    surface.dwSize = sizeof(surface);
    surface.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    surface.dwWidth = surface.dwHeight = 64;
    surface.ddsCaps.dwCaps = DDSCAPS_3DDEVICE | DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    CHECK(IDirectDraw7_CreateSurface(ddraw, &surface, &target, NULL));
    CHECK(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DTnLHalDevice, target, &device));
    CHECK(IDirect3DDevice7_GetCaps(device, &caps));
    if (!(caps.dwDevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT)) {
        last_step = "Hardware transform and lighting capability";
        goto done;
    }
    CHECK(IDirect3DDevice7_SetViewport(device, (D3DVIEWPORT7 *)&viewport));
    CHECK(IDirect3DDevice7_SetTransform(device, D3DTRANSFORMSTATE_WORLD, (D3DMATRIX *)&identity));
    CHECK(IDirect3DDevice7_SetTransform(device, D3DTRANSFORMSTATE_VIEW, (D3DMATRIX *)&identity));
    CHECK(IDirect3DDevice7_SetTransform(device, D3DTRANSFORMSTATE_PROJECTION, (D3DMATRIX *)&identity));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_ZENABLE, FALSE));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_COLORVERTEX, FALSE));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_LIGHTING, TRUE));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_AMBIENT, 0));
    material.diffuse.g = material.diffuse.a = 1.0f;
    light.dltType = D3DLIGHT_DIRECTIONAL;
    light.dcvDiffuse.r = light.dcvDiffuse.g = light.dcvDiffuse.b = 1.0f;
    light.dvDirection.z = -1.0f;
    CHECK(IDirect3DDevice7_SetMaterial(device, &material));
    CHECK(IDirect3DDevice7_SetLight(device, 0, &light));
    CHECK(IDirect3DDevice7_LightEnable(device, 0, TRUE));
    CHECK(IDirect3DDevice7_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0));
    CHECK(IDirect3DDevice7_BeginScene(device));
    CHECK(IDirect3DDevice7_DrawPrimitive(device, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_NORMAL,
                                         (void *)vertices, 3, 0));
    CHECK(IDirect3DDevice7_EndScene(device));
    surface.dwSize = sizeof(surface);
    CHECK(IDirectDrawSurface7_Lock(target, NULL, &surface, DDLOCK_WAIT | DDLOCK_READONLY, NULL));
    if (surface.ddpfPixelFormat.dwRGBBitCount == 16) {
        const unsigned char *pixels = surface.lpSurface;
        const unsigned short center = *(const unsigned short *)(pixels + 32 * surface.lPitch + 64);
        const unsigned short outside = *(const unsigned short *)(pixels + 2 * surface.lPitch + 4);
        passed = (center & 0x07e0) >= 0x0400 && !(center & 0xf81f) && outside == 0;
        last_step = "Projected lit RGB565 triangle";
        failure = center | ((DWORD)outside << 16);
    } else {
        last_step = "RGB565 render target";
        failure = (HRESULT)surface.ddpfPixelFormat.dwRGBBitCount;
    }
    IDirectDrawSurface7_Unlock(target, NULL);
done:
    if (device) IDirect3DDevice7_Release(device);
    if (target) IDirectDrawSurface7_Release(target);
    if (d3d) IDirect3D7_Release(d3d);
    if (ddraw) IDirectDraw7_Release(ddraw);
    return passed;
}

void entry(void)
{
    HWND window = CreateWindowExA(0, "STATIC", "NV10 Direct3D 7 T&L", WS_OVERLAPPEDWINDOW,
                                  CW_USEDEFAULT, CW_USEDEFAULT, 330, 170, NULL, NULL, GetModuleHandleA(NULL), NULL);
    char result[220];
    const int passed = window && run_test(window);
    if (passed)
        lstrcpyA(result, "PASS: hardware T&L projected and lit an RGB565 triangle");
    else
        wsprintfA(result, "FAIL (%08lX): %s", (DWORD)failure, last_step ? last_step : "CreateWindowEx");
    MessageBoxA(window, result, "NV10 Direct3D 7 T&L", MB_OK);
    ExitProcess(passed ? 0 : 1);
}

void *memset(void *destination, int value, size_t length)
{
    unsigned char *out = destination;
    while (length--)
        *out++ = (unsigned char)value;
    return destination;
}
