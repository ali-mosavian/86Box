/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Win98 Direct3D 8 HAL pixel probe at the ForceWare submission boundary. */
#define COBJMACROS
#include <windows.h>
#include <d3d8.h>

typedef struct {
    float x, y, z, rhw;
    DWORD color;
} Vertex;

static const char *stage;

#define CHECK(operation) do { \
    stage = #operation; \
    result = (operation); \
    if (FAILED(result)) \
        goto done; \
} while (0)

static HRESULT draw(HWND window, DWORD pixels[2])
{
    const DWORD fvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;
    static Vertex vertices[25 * 3];
    IDirect3D8 *api = Direct3DCreate8(D3D_SDK_VERSION);
    IDirect3DDevice8 *device = NULL;
    IDirect3DSurface8 *target = NULL;
    D3DPRESENT_PARAMETERS mode = {0};
    D3DLOCKED_RECT lock;
    HRESULT result = E_FAIL;

    stage = "Direct3DCreate8";
    if (!api)
        goto done;

    mode.BackBufferWidth = 640;
    mode.BackBufferHeight = 480;
    mode.BackBufferFormat = D3DFMT_X8R8G8B8;
    mode.BackBufferCount = 1;
    mode.SwapEffect = D3DSWAPEFFECT_DISCARD;
    mode.hDeviceWindow = window;
    mode.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    mode.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    CHECK(IDirect3D8_CreateDevice(api, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
                                  D3DCREATE_SOFTWARE_VERTEXPROCESSING, &mode, &device));
    CHECK(IDirect3DDevice8_SetVertexShader(device, fvf));
    CHECK(IDirect3DDevice8_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE));
    CHECK(IDirect3DDevice8_Clear(device, 0, NULL, D3DCLEAR_TARGET, 0xffff0000, 1.0f, 0));
    CHECK(IDirect3DDevice8_BeginScene(device));
    for (unsigned sample = 0; sample < 2; sample++) {
        const unsigned count = 24 + sample;
        const float x = sample ? 80.0f : 8.0f;
        for (unsigned triangle = 0; triangle < count; triangle++) {
            Vertex *v = &vertices[triangle * 3];
            v[0] = (Vertex) {x,         8.0f, 0.5f, 1.0f, 0xff00ff00};
            v[1] = (Vertex) {x,        56.0f, 0.5f, 1.0f, 0xff00ff00};
            v[2] = (Vertex) {x + 48.0f, 8.0f, 0.5f, 1.0f, 0xff00ff00};
        }
        CHECK(IDirect3DDevice8_DrawPrimitiveUP(device, D3DPT_TRIANGLELIST, count, vertices, sizeof(Vertex)));
    }
    CHECK(IDirect3DDevice8_EndScene(device));
    CHECK(IDirect3DDevice8_GetBackBuffer(device, 0, D3DBACKBUFFER_TYPE_MONO, &target));
    CHECK(IDirect3DSurface8_LockRect(target, &lock, NULL, D3DLOCK_READONLY));
    const DWORD *row = (const DWORD *) ((const BYTE *) lock.pBits + 16 * lock.Pitch);
    pixels[0] = row[16] & 0xffffff;
    pixels[1] = row[88] & 0xffffff;
    CHECK(IDirect3DSurface8_UnlockRect(target));
    stage = "completed";

done:
    if (target)
        IDirect3DSurface8_Release(target);
    if (device)
        IDirect3DDevice8_Release(device);
    if (api)
        IDirect3D8_Release(api);
    return result;
}

void WINAPI entry(void)
{
    HWND window = CreateWindowExA(0, "STATIC", "NV10 Direct3D 8 batch probe", WS_VISIBLE | WS_POPUP,
                                  0, 0, 640, 480, NULL, NULL, GetModuleHandleA(NULL), NULL);
    HANDLE report = CreateFileA("C:\\DRAWS.TXT", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                                CREATE_ALWAYS, 0, NULL);
    DWORD pixels[2] = {0};
    DWORD written;
    char line[255];

    if (!window || report == INVALID_HANDLE_VALUE)
        ExitProcess(1);
    const HRESULT result = draw(window, pixels);
    const BOOL passed = SUCCEEDED(result) && pixels[0] == 0x00ff00 && pixels[1] == 0x00ff00;
    const int length = wsprintfA(line, "%s %s %08lX\r\n24 triangles %06lX\r\n25 triangles %06lX\r\n",
                                 passed ? "PASS" : "FAIL", stage, (unsigned long) result,
                                 (unsigned long) pixels[0], (unsigned long) pixels[1]);
    WriteFile(report, line, length, &written, NULL);
    CloseHandle(report);
    DestroyWindow(window);
    ExitProcess(passed ? 0 : 1);
}
