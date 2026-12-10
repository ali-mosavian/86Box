/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          gsys-desk: the display paths that gsys-ovl and gsys-mode have
 *          no marker steps left for (matrix rows of the PVIDEO, VGA and
 *          display areas). A planar YV12 overlay: the GeForce's PVIDEO
 *          reads its chroma through UVPLANE_BASE, LIMIT and OFFSET_BUFF
 *          (8800h-880Ch, 29.57 videoKickOffOverlay_NV10); the TNT drivers
 *          offer YV12 too and convert it. An HD-sized YUY2 overlay: a
 *          driver that picks the ITU-R BT.709 matrix for HD video sets
 *          PVIDEO FORMAT bit 24. A 1600x1200 mode: its horizontal timings
 *          pass 255 characters, so the driver sets their bit 8 in CR2D
 *          (29.57 dacProgramCRTC). A full-screen DOS box: gsys-vbe.com
 *          asks the video BIOS's VBE for a mode wider than the screen and
 *          pans it (CRTC start address and AR13), the box takes the chip
 *          into VGA modes and Windows gives it back to the driver's mode
 *          when the box ends (Windows 98's display VxD, XP's NTVDM full
 *          screen).
 *
 *          Steps (marker program 7, GSYS_SHOT; a step the driver refuses
 *          is logged and left out):
 *            1  a YV12 overlay of gsys_yuv.c's picture at twice its size
 *               at (64,64), as gsys-ovl's step 1 without a pointer
 *            2  1600x1200, 16 bits: a white frame round a grey field
 *            3  gsys-vbe.com's own marker, in VBE mode 101h panned to
 *               (3,2) of a 1024-pixel line (see gsys-vbe.c)
 *            4  back on the desktop, in the driver's mode, after the DOS
 *               box
 *            5  a 1280x720 YUY2 overlay of the picture scaled up, shown
 *               at (64,64) at half size (640x360), or narrower to fit the
 *               screen (512x288 at 640x480)
 *          On the RIVA 128 (vendor 12D2h) steps 1 and 5 are skipped, and
 *          the log says so: its overlay is the TNT's (nvidia-nv3.md
 *          "Video overlay"), with neither the GeForce's UV plane nor its
 *          BT.709 bit, the two things they look for.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#define COBJMACROS
#include <ddraw.h>
#include "gsys.h"

const char gsys_name[]  = "gsys-desk";
const int  gsys_program = 7;

static const GUID iid_ddraw4 = {
    0x9c59509a, 0x39bd, 0x11d1, { 0x8c, 0x4a, 0x00, 0xc0, 0x4f, 0xd9, 0x30, 0xc5 }
};

enum { W    = GSYS_YUV_W,
       H    = GSYS_YUV_H,
       X0   = 64,
       Y0   = 64,
       HD_W = 1280,
       HD_H = 720 };

/* YV12: the Y plane at the surface's pitch, then the V plane and the U plane at half the pitch, each 2x2 block of
   the picture one chroma sample (the mean of its four texels). */
static void
fill_yv12(const DDSURFACEDESC2 *d)
{
    BYTE *v = (BYTE *) d->lpSurface + d->lPitch * H, *u = v + (d->lPitch / 2) * (H / 2);
    int   x, y;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            BYTE t[3];
            gsys_yuv_texel(x, y, t);
            ((BYTE *) d->lpSurface)[y * d->lPitch + x] = t[0];
        }
    for (y = 0; y < H; y += 2)
        for (x = 0; x < W; x += 2) {
            int  su = 0, sv = 0, i;
            BYTE t[3];
            for (i = 0; i < 4; i++) {
                gsys_yuv_texel(x + (i & 1), y + (i >> 1), t);
                su += t[1];
                sv += t[2];
            }
            v[(y / 2) * (d->lPitch / 2) + x / 2] = (BYTE) (sv / 4);
            u[(y / 2) * (d->lPitch / 2) + x / 2] = (BYTE) (su / 4);
        }
}

/* YUY2 at HD size: each texel of the picture repeated, Y0 U Y1 V per pixel pair. */
static void
fill_yuy2_hd(const DDSURFACEDESC2 *d)
{
    int x, y;
    for (y = 0; y < HD_H; y++) {
        BYTE *row = (BYTE *) d->lpSurface + y * d->lPitch;
        for (x = 0; x < HD_W; x += 2) {
            BYTE a[3], b[3];
            gsys_yuv_texel(x * W / HD_W, y * H / HD_H, a);
            gsys_yuv_texel((x + 1) * W / HD_W, y * H / HD_H, b);
            row[2 * x]     = a[0];
            row[2 * x + 1] = (BYTE) ((a[1] + b[1]) / 2);
            row[2 * x + 2] = b[0];
            row[2 * x + 3] = (BYTE) ((a[2] + b[2]) / 2);
        }
    }
}

/* Steps 1 and 5: an overlay of the FOURCC, filled, shown at the destination for the step's screenshot, then hidden. */
static void
overlay(DWORD fourcc, int w, int h, RECT dst, void (*fill)(const DDSURFACEDESC2 *), int step,
        const char *what)
{
    HRESULT(WINAPI * create)
    (GUID *, LPDIRECTDRAW *, IUnknown *);
    IDirectDraw         *dd1     = NULL;
    IDirectDraw4        *dd      = NULL;
    IDirectDrawSurface4 *primary = NULL, *ovl = NULL;
    DDSURFACEDESC2       d;
    RECT                 src = { 0, 0, w, h };
    HRESULT              hr;
    create = (HRESULT(WINAPI *)(GUID *, LPDIRECTDRAW *, IUnknown *)) gsys_proc("ddraw.dll", "DirectDrawCreate");
    if (!create || FAILED(create(NULL, &dd1, NULL))) {
        gsys_log("DirectDrawCreate failed");
        return;
    }
    if (FAILED(hr = IDirectDraw_QueryInterface(dd1, &iid_ddraw4, (void **) &dd))) {
        gsys_log("no IDirectDraw4: %08lX", (DWORD) hr);
        goto out;
    }
    IDirectDraw4_SetCooperativeLevel(dd, gsys_wnd, DDSCL_NORMAL);
    memset(&d, 0, sizeof(d));
    d.dwSize         = sizeof(d);
    d.dwFlags        = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (FAILED(hr = IDirectDraw4_CreateSurface(dd, &d, &primary, NULL))) {
        gsys_log("primary surface: %08lX", (DWORD) hr);
        goto out;
    }
    memset(&d, 0, sizeof(d));
    d.dwSize                   = sizeof(d);
    d.dwFlags                  = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.ddsCaps.dwCaps           = DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY;
    d.dwWidth                  = w;
    d.dwHeight                 = h;
    d.ddpfPixelFormat.dwSize   = sizeof(d.ddpfPixelFormat);
    d.ddpfPixelFormat.dwFlags  = DDPF_FOURCC;
    d.ddpfPixelFormat.dwFourCC = fourcc;
    hr                         = IDirectDraw4_CreateSurface(dd, &d, &ovl, NULL);
    gsys_log("%.4s overlay %dx%d: %08lX", (const char *) &fourcc, w, h, (DWORD) hr);
    if (FAILED(hr))
        goto out;
    memset(&d, 0, sizeof(d));
    d.dwSize = sizeof(d);
    hr       = IDirectDrawSurface4_Lock(ovl, NULL, &d, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
    gsys_log("locked %08lX: pitch %ld at %08lX", (DWORD) hr, d.lPitch, (DWORD) (UINT_PTR) d.lpSurface);
    if (FAILED(hr))
        goto out;
    fill(&d);
    IDirectDrawSurface4_Unlock(ovl, NULL);
    hr = IDirectDrawSurface4_UpdateOverlay(ovl, &src, primary, &dst, DDOVER_SHOW, NULL);
    gsys_log("UpdateOverlay src 0,0-%d,%d dst %d,%d-%d,%d: %08lX", w, h, dst.left, dst.top, dst.right, dst.bottom,
             (DWORD) hr);
    if (SUCCEEDED(hr)) {
        gsys_step(step, GSYS_SHOT, what);
        IDirectDrawSurface4_UpdateOverlay(ovl, NULL, primary, NULL, DDOVER_HIDE, NULL);
    }
out:
    if (ovl)
        IDirectDrawSurface4_Release(ovl);
    if (primary)
        IDirectDrawSurface4_Release(primary);
    if (dd)
        IDirectDraw4_Release(dd);
    IDirectDraw_Release(dd1);
}

/* The display adapter's PCI IDs from DirectDraw; whether it is a RIVA 128 or 128ZX, the chips with NVIDIA and
   SGS-Thomson's joint vendor ID 12D2h (every later chip has 10DEh). */
static int
riva128(void)
{
    HRESULT(WINAPI * create)
    (GUID *, LPDIRECTDRAW *, IUnknown *);
    IDirectDraw       *dd1 = NULL;
    IDirectDraw4      *dd  = NULL;
    DDDEVICEIDENTIFIER id;
    int                r = 0;
    create               = (HRESULT(WINAPI *)(GUID *, LPDIRECTDRAW *, IUnknown *)) gsys_proc("ddraw.dll", "DirectDrawCreate");
    if (!create || FAILED(create(NULL, &dd1, NULL)))
        return 0;
    if (SUCCEEDED(IDirectDraw_QueryInterface(dd1, &iid_ddraw4, (void **) &dd))) {
        memset(&id, 0, sizeof(id));
        if (SUCCEEDED(IDirectDraw4_GetDeviceIdentifier(dd, &id, 0))) {
            gsys_log("display adapter %04lX:%04lX", id.dwVendorId, id.dwDeviceId);
            r = id.dwVendorId == 0x12d2;
        }
        IDirectDraw4_Release(dd);
    }
    IDirectDraw_Release(dd1);
    return r;
}

/* Step 2: a frame 8 pixels in from each edge, so the screenshot shows the whole 1600x1200 picture. */
static void
paint_frame(HDC dc)
{
    RECT   outer = { 8, 24, gsys_w - 8, gsys_h - 8 }, inner = { 16, 32, gsys_w - 16, gsys_h - 16 };
    HBRUSH w = CreateSolidBrush(RGB(255, 255, 255)), g = CreateSolidBrush(RGB(128, 128, 128));
    FillRect(dc, &outer, w);
    FillRect(dc, &inner, g);
    DeleteObject(w);
    DeleteObject(g);
}

/* Step 3: gsys-vbe.com from this program's directory, its log next to ours; waits for it to end. */
static void
dos_box(const char *out)
{
    STARTUPINFOA        si;
    PROCESS_INFORMATION pi;
    char                cmd[MAX_PATH + 64], *slash = NULL, *p;
    DWORD               rc = 0;
    GetModuleFileNameA(NULL, cmd, MAX_PATH);
    for (p = cmd; *p; p++)
        if (*p == '\\')
            slash = p;
    lstrcpyA(slash ? slash + 1 : cmd, "GSYS-VBE.COM ");
    lstrcatA(cmd, out);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        gsys_log("CreateProcess %s: error %lu", cmd, GetLastError());
        return;
    }
    gsys_log("started %s", cmd);
    while (MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
        gsys_pump(0);
    GetExitCodeProcess(pi.hProcess, &rc);
    gsys_log("gsys-vbe ended: %lu", rc);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

int
gsys_main(int argc, char **argv)
{
    const char *out = "";
    int         i, nv3;
    for (i = 0; i + 1 < argc; i++)
        if (!lstrcmpA(argv[i], "-o"))
            out = argv[i + 1];
    ShowCursor(FALSE);
    gsys_set_background(gsys_colour(GSYS_BLUE));
    gsys_repaint();
    nv3 = riva128();
    if (nv3)
        gsys_log("step 1 skipped: the RIVA 128's overlay is the TNT's, with no UV plane for a YV12 buffer");
    else {
        RECT dst = { X0, Y0, X0 + 2 * W, Y0 + 2 * H };
        overlay(MAKEFOURCC('Y', 'V', '1', '2'), W, H, dst, fill_yv12, 1, "YV12 overlay 2x");
    }

    if (gsys_set_mode(1600, 1200, 16)) {
        gsys_set_background(gsys_colour(GSYS_BLACK));
        gsys_set_painter(paint_frame);
        gsys_repaint();
        gsys_step(2, GSYS_SHOT, "1600x1200, 16 bits");
        gsys_set_painter(NULL);
    }
    ChangeDisplaySettingsA(NULL, 0);
    gsys_resize();

    dos_box(out);
    SetForegroundWindow(gsys_wnd);
    gsys_set_background(gsys_colour(GSYS_WHITE));
    gsys_resize();
    gsys_step(4, GSYS_SHOT, "back on the desktop after the DOS box");
    if (nv3)
        gsys_log("step 5 skipped: the RIVA 128's overlay is the TNT's, with no BT.709 matrix to pick for HD video");
    else {
        int  w   = gsys_w - 2 * X0 < HD_W / 2 ? gsys_w - 2 * X0 : HD_W / 2;
        RECT dst = { X0, Y0, X0 + w, Y0 + w * HD_H / HD_W };
        overlay(MAKEFOURCC('Y', 'U', 'Y', '2'), HD_W, HD_H, dst, fill_yuy2_hd, 5, "1280x720 YUY2 overlay, shrunk");
    }
    ShowCursor(TRUE);
    return 0;
}
