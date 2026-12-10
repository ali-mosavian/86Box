/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Win98 Direct3D 2 system-memory texture upload probe. */
#define COBJMACROS
#define INITGUID
#define DIRECTDRAW_VERSION 0x0500
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>

static const DDPIXELFORMAT rgb565 = {
    .dwSize = sizeof(DDPIXELFORMAT),
    .dwFlags = DDPF_RGB,
    .dwRGBBitCount = 16,
    .dwRBitMask = 0xf800,
    .dwGBitMask = 0x07e0,
    .dwBBitMask = 0x001f,
};
static const char *stage;

#define CHECK(operation) do { \
    stage = #operation; \
    result = (operation); \
    if (FAILED(result)) \
        goto done; \
} while (0)

static HRESULT upload(IDirectDraw *draw, BOOL application_memory, WORD *pixel)
{
    DDSURFACEDESC desc = {0};
    DDSURFACEDESC lock = {0};
    IDirectDrawSurface *source = NULL;
    IDirectDrawSurface *target = NULL;
    IDirectDrawSurface3 *surface3 = NULL;
    IDirect3DTexture2 *source_texture = NULL;
    IDirect3DTexture2 *target_texture = NULL;
    static WORD pixels[64];
    HRESULT result;

    desc.dwSize = sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    desc.dwWidth = desc.dwHeight = 8;
    desc.ddpfPixelFormat = rgb565;
    desc.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY;
    CHECK(IDirectDraw_CreateSurface(draw, &desc, &target, NULL));
    desc.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    CHECK(IDirectDraw_CreateSurface(draw, &desc, &source, NULL));
    CHECK(IDirectDrawSurface_QueryInterface(source, &IID_IDirectDrawSurface3, (void **)&surface3));

    if (application_memory) {
        for (unsigned i = 0; i < 64; i++)
            pixels[i] = 0x07e0;
        desc.dwFlags = DDSD_LPSURFACE;
        desc.lpSurface = pixels;
        CHECK(IDirectDrawSurface3_SetSurfaceDesc(surface3, &desc, 0));
    } else {
        lock.dwSize = sizeof(lock);
        CHECK(IDirectDrawSurface_Lock(source, NULL, &lock, DDLOCK_WAIT, NULL));
        for (unsigned y = 0; y < 8; y++) {
            WORD *row = (WORD *)((BYTE *)lock.lpSurface + y * lock.lPitch);
            for (unsigned x = 0; x < 8; x++)
                row[x] = 0x07e0;
        }
        CHECK(IDirectDrawSurface_Unlock(source, NULL));
    }

    CHECK(IDirectDrawSurface_QueryInterface(source, &IID_IDirect3DTexture2, (void **)&source_texture));
    CHECK(IDirectDrawSurface_QueryInterface(target, &IID_IDirect3DTexture2, (void **)&target_texture));
    CHECK(IDirectDrawSurface3_PageLock(surface3, 0));
    stage = "Texture2::Load";
    result = IDirect3DTexture2_Load(target_texture, source_texture);
    IDirectDrawSurface3_PageUnlock(surface3, 0);
    if (FAILED(result))
        goto done;
    lock.dwSize = sizeof(lock);
    CHECK(IDirectDrawSurface_Lock(target, NULL, &lock, DDLOCK_WAIT, NULL));
    *pixel = *(const WORD *)lock.lpSurface;
    CHECK(IDirectDrawSurface_Unlock(target, NULL));
    stage = "completed";

done:
    if (target_texture)
        IDirect3DTexture2_Release(target_texture);
    if (source_texture)
        IDirect3DTexture2_Release(source_texture);
    if (surface3)
        IDirectDrawSurface3_Release(surface3);
    if (source)
        IDirectDrawSurface_Release(source);
    if (target)
        IDirectDrawSurface_Release(target);
    return result;
}

void WINAPI entry(void)
{
    HWND window = CreateWindowExA(0, "STATIC", "NV10 texture upload probe", WS_VISIBLE | WS_POPUP,
                                  0, 0, 640, 480, NULL, NULL, GetModuleHandleA(NULL), NULL);
    HANDLE report = CreateFileA("C:\\UPLOAD.TXT", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                                CREATE_ALWAYS, 0, NULL);
    IDirectDraw *draw = NULL;
    HRESULT result;
    DWORD written;
    char line[240];
    WORD allocated_pixel = 0;
    WORD supplied_pixel = 0;
    int length;
    int passed = 0;

    if (!window || report == INVALID_HANDLE_VALUE)
        ExitProcess(1);
    CHECK(DirectDrawCreate(NULL, &draw, NULL));
    CHECK(IDirectDraw_SetCooperativeLevel(draw, window, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    CHECK(IDirectDraw_SetDisplayMode(draw, 640, 480, 16));
    result = upload(draw, FALSE, &allocated_pixel);
    length = wsprintfA(line, "DirectDraw-owned source: %s %08lX pixel %04X\r\n",
                       stage, (unsigned long)result, allocated_pixel);
    WriteFile(report, line, length, &written, NULL);
    const int allocated_ok = SUCCEEDED(result) && allocated_pixel == 0x07e0;
    result = upload(draw, TRUE, &supplied_pixel);
    length = wsprintfA(line, "Application-owned source: %s %08lX pixel %04X\r\n",
                       stage, (unsigned long)result, supplied_pixel);
    WriteFile(report, line, length, &written, NULL);
    IDirectDraw_RestoreDisplayMode(draw);
    passed = allocated_ok && SUCCEEDED(result) && supplied_pixel == 0x07e0;
    stage = passed ? "PASS" : "FAIL";

done:
    length = wsprintfA(line, "%s %08lX\r\n", stage, (unsigned long)result);
    WriteFile(report, line, length, &written, NULL);
    CloseHandle(report);
    if (draw)
        IDirectDraw_Release(draw);
    DestroyWindow(window);
    ExitProcess(passed ? 0 : 1);
}
