/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          gsys-flip: page flips through DirectDraw (matrix rows of the
 *          display and PCRTC areas). In an exclusive full-screen
 *          640x480x16 mode the program flips a chain of three buffers,
 *          each its own colour and carrying the step marker. NVIDIA's
 *          drivers point the CRTC at the new buffer for the next frame:
 *          PCRTC START 600800h on the TNT and later (XP 29.57
 *          nvFlipPrimary, VBlankUpdateFlip), with CONFIG 600804h bit 1
 *          latching it at horizontal sync instead of vertical sync (45.23
 *          and 71.89 Direct3D flips), and CR0C/CR0D/CR19 on the RIVA 128
 *          (NT4 nv3_mini fbUpdateCrtcStart). Each shot must show one
 *          buffer whole.
 *
 *          Steps (marker program 6, GSYS_SHOT):
 *            1  the front buffer, red
 *            2  after a flip: the second buffer, green
 *            3  after a flip: the third, blue
 *            4  after a flip: the first again, still red (only its marker
 *               repainted)
 *            5  after a flip with DDFLIP_NOVSYNC (the driver may refuse
 *               it: then DDFLIP_WAIT), the second again, green
 *            7  no flip chain (the log says why)
 *
 *          Before it frees the chain the program flips back to the first
 *          buffer, the one GDI draws on. Left to DirectDraw, the release
 *          queues that flip for the next vblank and frees the flip object
 *          before it: Windows 98 5.32's RM then drops the flip, and the
 *          display stays on a freed back buffer. Each flip waits for two
 *          vertical blanks after its flip status: 5.32's status reports a
 *          vsync flip done at once.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#define COBJMACROS
#include <ddraw.h>
#include "gsys.h"

const char gsys_name[]  = "gsys-flip";
const int  gsys_program = 6;

static const GUID iid_ddraw4 = {
    0x9c59509a, 0x39bd, 0x11d1, { 0x8c, 0x4a, 0x00, 0xc0, 0x4f, 0xd9, 0x30, 0xc5 }
};

/* Fills s with colour (unless it is CLR_INVALID) and paints the marker of (step, GSYS_SHOT) on it. */
static void
paint(IDirectDrawSurface4 *s, COLORREF colour, int step)
{
    HDC     dc;
    HRESULT hr = IDirectDrawSurface4_GetDC(s, &dc);
    if (FAILED(hr)) {
        gsys_log("GetDC: %08lX", (DWORD) hr);
        return;
    }
    if (colour != CLR_INVALID) {
        RECT   r = { 0, 0, gsys_w, gsys_h };
        HBRUSH b = CreateSolidBrush(colour);
        FillRect(dc, &r, b);
        DeleteObject(b);
    }
    gsys_paint_marker(dc, step, GSYS_SHOT);
    IDirectDrawSurface4_ReleaseDC(s, dc);
}

/* Flips and waits until the flip is made: for the flip status, then for two vertical blanks, since 5.32 reports a
   flip done before the vblank that makes it. */
static HRESULT
flip(IDirectDraw4 *dd, IDirectDrawSurface4 *front, DWORD flags)
{
    HRESULT hr = IDirectDrawSurface4_Flip(front, NULL, flags);
    gsys_log("Flip %08lX: %08lX", flags, (DWORD) hr);
    while (IDirectDrawSurface4_GetFlipStatus(front, DDGFS_ISFLIPDONE) == DDERR_WASSTILLDRAWING)
        gsys_pump(1);
    for (int i = 0; i < 2; i++) {
        HRESULT vb = IDirectDraw4_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL);
        if (FAILED(vb))
            gsys_log("WaitForVerticalBlank: %08lX", (DWORD) vb);
    }
    return hr;
}

int
gsys_main(int argc, char **argv)
{
    HRESULT(WINAPI * create)
    (GUID *, LPDIRECTDRAW *, IUnknown *);
    IDirectDraw         *dd1   = NULL;
    IDirectDraw4        *dd    = NULL;
    IDirectDrawSurface4 *front = NULL, *back = NULL;
    DDSURFACEDESC2       d;
    DDSCAPS2             caps;
    HRESULT              hr;
    (void) argc;
    (void) argv;
    ShowCursor(FALSE);
    create = (HRESULT(WINAPI *)(GUID *, LPDIRECTDRAW *, IUnknown *)) gsys_proc("ddraw.dll", "DirectDrawCreate");
    if (!create || FAILED(hr = create(NULL, &dd1, NULL))) {
        gsys_log("DirectDrawCreate failed");
        goto fail;
    }
    if (FAILED(hr = IDirectDraw_QueryInterface(dd1, &iid_ddraw4, (void **) &dd))) {
        gsys_log("no IDirectDraw4: %08lX", (DWORD) hr);
        goto fail;
    }
    gsys_set_painting(0);
    hr = IDirectDraw4_SetCooperativeLevel(dd, gsys_wnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    gsys_log("SetCooperativeLevel exclusive: %08lX", (DWORD) hr);
    if (FAILED(hr))
        goto fail;
    hr = IDirectDraw4_SetDisplayMode(dd, 640, 480, 16, 0, 0);
    gsys_log("SetDisplayMode 640x480x16: %08lX", (DWORD) hr);
    if (FAILED(hr))
        goto fail;
    gsys_w = 640;
    gsys_h = 480;
    memset(&d, 0, sizeof(d));
    d.dwSize            = sizeof(d);
    d.dwFlags           = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps    = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    d.dwBackBufferCount = 2;
    hr                  = IDirectDraw4_CreateSurface(dd, &d, &front, NULL);
    gsys_log("primary with two back buffers: %08lX", (DWORD) hr);
    if (FAILED(hr))
        goto fail;
    memset(&caps, 0, sizeof(caps));
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    hr          = IDirectDrawSurface4_GetAttachedSurface(front, &caps, &back);
    gsys_log("back buffer: %08lX", (DWORD) hr);
    if (FAILED(hr))
        goto fail;

    paint(front, RGB(255, 0, 0), 1);
    gsys_step(1, GSYS_SHOT, "front buffer: red");
    paint(back, RGB(0, 255, 0), 2);
    flip(dd, front, DDFLIP_WAIT);
    gsys_step(2, GSYS_SHOT, "flipped: green");
    paint(back, RGB(0, 0, 255), 3);
    flip(dd, front, DDFLIP_WAIT);
    gsys_step(3, GSYS_SHOT, "flipped: blue");
    paint(back, CLR_INVALID, 4);
    flip(dd, front, DDFLIP_WAIT);
    gsys_step(4, GSYS_SHOT, "flipped: the first buffer, red");
    paint(back, CLR_INVALID, 5);
    if (FAILED(flip(dd, front, DDFLIP_NOVSYNC)))
        flip(dd, front, DDFLIP_WAIT);
    gsys_step(5, GSYS_SHOT, "flipped without vsync: the second buffer, green");

    flip(dd, front, DDFLIP_WAIT);
    flip(dd, front, DDFLIP_WAIT);
    IDirectDrawSurface4_Release(back);
    IDirectDrawSurface4_Release(front);
    IDirectDraw4_RestoreDisplayMode(dd);
    IDirectDraw4_SetCooperativeLevel(dd, gsys_wnd, DDSCL_NORMAL);
    IDirectDraw4_Release(dd);
    IDirectDraw_Release(dd1);
    gsys_set_painting(1);
    gsys_resize();
    ShowCursor(TRUE);
    return 0;
fail:
    if (dd) {
        IDirectDraw4_RestoreDisplayMode(dd);
        IDirectDraw4_SetCooperativeLevel(dd, gsys_wnd, DDSCL_NORMAL);
    }
    gsys_set_painting(1);
    gsys_resize();
    gsys_step(7, GSYS_SHOT, "no flip chain");
    ShowCursor(TRUE);
    return 1;
}
