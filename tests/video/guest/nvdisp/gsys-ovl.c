/* SPDX-License-Identifier: GPL-2.0-or-later */
/* gsys-ovl: a DirectDraw YUY2 overlay shown at twice its size (gap V4, the TNT's PVIDEO overlay). NVIDIA's resource
   managers turn the overlay's filters on (XP 29.57 videoInit_NV04: CONTROL_Y 680204h = 1, CONTROL_X 680208h = 110h,
   CSC_ADJUST 68028Ch = 10000h) and set a buffer's OFFSET bit 5 (68021Ch, 680220h) when the source starts half a line
   down (class047KickoffBuffer_NV04, point-in t with its 0.5 bit; of the drivers run, only XP 72.14 set it, and only
   in the progressive steps). The host's screenshots show the overlay; NV4_TRACE shows the register writes.
   IDirectDrawColorControl's brightness reaches the chip only as the three CSC offsets (680280h-680288h): 29.57's
   ColourControl turns lBrightness into them on NV4 and NV5 and keeps contrast, hue and saturation in the driver.
   Step 5 logs what the driver reports before the first Set: DirectDraw writes that back when the overlay hides.
   A destination colour key (DDOVER_KEYDESTOVERRIDE) shows the overlay only where the screen holds the key: on the
   GeForce PVIDEO FORMAT bit 20 with COLOR_KEY 008B00h, on the TNT OVERLAY 680244h bit 4 with KEY 680240h, the key
   in the screen's pixel format (the chip references).

   The 128x96 source (Y 16 black, 235 white, 128 grey; U = V = 128):
     x 8-55,   y 8-39   one-pixel vertical stripes (x even black): a horizontal filter mixes them
     x 72-119, y 8-39   one-line horizontal stripes (y even black): a vertical filter mixes them; in a bob field
                        they are all black (even field) or all white (odd field)
     x 8-119,  y 48-87  black above white from line 66 left of x 64, white above black right of it: a hard edge
                        both ways, the same in both fields (field line 33)
     y 88-95            eight colour bars (BT.601: white, yellow, cyan, green, magenta, red, blue, black)
   Shown at (64,64), 256x192.

   Steps (marker program 3, GSYS_SHOT):
     1  progressive, the whole source, and a pointer at screen (258,242), on the blue bar: rows 0-7 white, 8-15
        black, the rest clear. The cursor goes on top of the overlay (the chip reference's model choice): those rows
        show white and black there, not blue
     2  progressive, the source from line 1 (a whole line down)
     3  bob of the interleaved fields, even field (DDOVER_BOB | DDOVER_INTERLEAVED, Flip DDFLIP_EVEN)
     4  the same, odd field (DDFLIP_ODD)
     5  progressive again, IDirectDrawColorControl brightness 750 (DirectDraw's default)
     6  the same, brightness 10000
     7  (after 4, at the driver's first brightness) the window teal (0,128,128) on the overlay's left half and white
        on its right, the overlay keyed to teal: it shows on the left half only (skipped at 8 bits)
     0  no overlay (the log says why) */
#define COBJMACROS
#include <ddraw.h>
#include "gsys.h"

const char gsys_name[]  = "gsys-ovl";
const int  gsys_program = 3;

static const GUID iid_ddraw4 = { 0x9c59509a, 0x39bd, 0x11d1, { 0x8c, 0x4a, 0x00, 0xc0, 0x4f, 0xd9, 0x30, 0xc5 } };
static const GUID iid_color_control = { 0x4b9f0ee0, 0x0d7e, 0x11d0,
                                        { 0x9b, 0x06, 0x00, 0xa0, 0xc9, 0x03, 0xa3, 0xb8 } };

enum { W = 128, H = 96, X0 = 64, Y0 = 64 };

#define KEY RGB(0, 128, 128)

static const BYTE bars[8][3] = { { 235, 128, 128 }, { 210, 16, 146 }, { 170, 166, 16 }, { 145, 54, 34 },
                                 { 106, 202, 222 }, { 81, 90, 240 },  { 41, 240, 110 }, { 16, 128, 128 } };

static void texel(int x, int y, BYTE yuv[3])
{
    BYTE l = 128;
    yuv[1] = yuv[2] = 128;
    if (y >= 88) {
        yuv[0] = bars[x / 16][0];
        yuv[1] = bars[x / 16][1];
        yuv[2] = bars[x / 16][2];
        return;
    }
    if (y >= 8 && y < 40 && x >= 8 && x < 56)
        l = (x & 1) ? 235 : 16;
    else if (y >= 8 && y < 40 && x >= 72 && x < 120)
        l = (y & 1) ? 235 : 16;
    else if (y >= 48 && y < 88 && x >= 8 && x < 120)
        l = ((y >= 66) ^ (x >= 64)) ? 235 : 16;
    yuv[0] = l;
}

static HRESULT fill(IDirectDrawSurface4 *s)
{
    DDSURFACEDESC2 d;
    HRESULT        hr;
    int            x, y;
    memset(&d, 0, sizeof(d));
    d.dwSize = sizeof(d);
    hr       = IDirectDrawSurface4_Lock(s, NULL, &d, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
    if (FAILED(hr))
        return hr;
    gsys_log("locked: pitch %ld at %08lX", d.lPitch, (DWORD) (UINT_PTR) d.lpSurface);
    for (y = 0; y < H; y++) {
        BYTE *row = (BYTE *) d.lpSurface + y * d.lPitch;
        for (x = 0; x < W; x += 2) {
            BYTE a[3], b[3];
            texel(x, y, a);
            texel(x + 1, y, b);
            row[2 * x]     = a[0];
            row[2 * x + 1] = (BYTE) ((a[1] + b[1]) / 2);
            row[2 * x + 2] = b[0];
            row[2 * x + 3] = (BYTE) ((a[2] + b[2]) / 2);
        }
    }
    return IDirectDrawSurface4_Unlock(s, NULL);
}

static void log_caps(IDirectDraw4 *dd)
{
    DDCAPS hal, hel;
    DWORD  n = 0, codes[32], i;
    memset(&hal, 0, sizeof(hal));
    memset(&hel, 0, sizeof(hel));
    hal.dwSize = hel.dwSize = sizeof(hal);
    gsys_log("GetCaps %08lX", (DWORD) IDirectDraw4_GetCaps(dd, &hal, &hel));
    gsys_log("caps %08lX caps2 %08lX ckey %08lX fx %08lX", hal.dwCaps, hal.dwCaps2, hal.dwCKeyCaps, hal.dwFXCaps);
    gsys_log("overlays %lu visible %lu, stretch %lu-%lu, align src %lu/%lu dest %lu/%lu", hal.dwMaxVisibleOverlays,
             hal.dwCurrVisibleOverlays, hal.dwMinOverlayStretch, hal.dwMaxOverlayStretch, hal.dwAlignBoundarySrc,
             hal.dwAlignSizeSrc, hal.dwAlignBoundaryDest, hal.dwAlignSizeDest);
    if (SUCCEEDED(IDirectDraw4_GetFourCCCodes(dd, &n, NULL)) && n) {
        if (n > 32)
            n = 32;
        IDirectDraw4_GetFourCCCodes(dd, &n, codes);
        for (i = 0; i < n; i++)
            gsys_log("FOURCC %c%c%c%c", (char) codes[i], (char) (codes[i] >> 8), (char) (codes[i] >> 16),
                     (char) (codes[i] >> 24));
    }
}

static IDirectDrawSurface4 *overlay_surface(IDirectDraw4 *dd, int flip)
{
    DDSURFACEDESC2       d;
    IDirectDrawSurface4 *s = NULL;
    HRESULT              hr;
    memset(&d, 0, sizeof(d));
    d.dwSize         = sizeof(d);
    d.dwFlags        = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | (flip ? DDSD_BACKBUFFERCOUNT : 0);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY | (flip ? DDSCAPS_FLIP | DDSCAPS_COMPLEX : 0);
    d.dwWidth        = W;
    d.dwHeight       = H;
    d.dwBackBufferCount           = flip ? 1 : 0;
    d.ddpfPixelFormat.dwSize      = sizeof(d.ddpfPixelFormat);
    d.ddpfPixelFormat.dwFlags     = DDPF_FOURCC;
    d.ddpfPixelFormat.dwFourCC    = MAKEFOURCC('Y', 'U', 'Y', '2');
    hr = IDirectDraw4_CreateSurface(dd, &d, &s, NULL);
    gsys_log("YUY2 overlay %dx%d%s: %08lX", W, H, flip ? " with a back buffer" : "", (DWORD) hr);
    return SUCCEEDED(hr) ? s : NULL;
}

static HRESULT show(IDirectDrawSurface4 *ovl, IDirectDrawSurface4 *primary, int top, DWORD flags)
{
    RECT    src = { 0, top, W, H }, dst = { X0, Y0, X0 + 2 * W, Y0 + 2 * (H - top) };
    HRESULT hr  = IDirectDrawSurface4_UpdateOverlay(ovl, &src, primary, &dst, flags, NULL);
    gsys_log("UpdateOverlay src %d,%d-%d,%d dst %d,%d-%d,%d flags %08lX: %08lX", src.left, src.top, src.right,
             src.bottom, dst.left, dst.top, dst.right, dst.bottom, flags, (DWORD) hr);
    return hr;
}

/* Logs the overlay's colour controls as the driver reports them. */
static void log_controls(IDirectDrawColorControl *cc, const char *when)
{
    DDCOLORCONTROL c;
    HRESULT        hr;
    memset(&c, 0, sizeof(c));
    c.dwSize = sizeof(c);
    hr       = IDirectDrawColorControl_GetColorControls(cc, &c);
    gsys_log("GetColorControls %s %08lX: flags %08lX brightness %ld contrast %ld hue %ld saturation %ld", when,
             (DWORD) hr, c.dwFlags, c.lBrightness, c.lContrast, c.lHue, c.lSaturation);
}

/* Sets the overlay's brightness, logs what the driver reads back (and, at step 5, what it reported first), and shows
   the overlay as step `step`. */
static void brightness(IDirectDrawSurface4 *ovl, int step, LONG value)
{
    IDirectDrawColorControl *cc = NULL;
    DDCOLORCONTROL           c;
    HRESULT                  hr = IDirectDrawSurface4_QueryInterface(ovl, &iid_color_control, (void **) &cc);
    gsys_log("IDirectDrawColorControl: %08lX", (DWORD) hr);
    if (FAILED(hr))
        return;
    if (step == 5)
        log_controls(cc, "before");
    memset(&c, 0, sizeof(c));
    c.dwSize      = sizeof(c);
    c.dwFlags     = DDCOLOR_BRIGHTNESS;
    c.lBrightness = value;
    gsys_log("SetColorControls brightness %ld: %08lX", value, (DWORD) IDirectDrawColorControl_SetColorControls(cc, &c));
    log_controls(cc, "after");
    IDirectDrawColorControl_Release(cc);
    gsys_step(step, GSYS_SHOT, value == 750 ? "brightness 750" : "brightness 10000");
}

/* The key's half of the overlay's rectangle teal, the other half white. */
static void paint_key(HDC dc)
{
    RECT   keyed = { X0, Y0, X0 + W, Y0 + 2 * H }, open = { X0 + W, Y0, X0 + 2 * W, Y0 + 2 * H };
    HBRUSH k = CreateSolidBrush(KEY), w = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &keyed, k);
    FillRect(dc, &open, w);
    DeleteObject(k);
    DeleteObject(w);
}

/* The key as the screen holds it: the painted teal pixel read back from the primary (Windows 98's GDI rounds teal to
   03EFh at 16 bits, not the 0410h its top bits give). 0 when the primary cannot be locked. Not DDLOCK_READONLY: XP's
   nv3 (3.43) waits for the engine only on a lock that may write, and a read-only one read the background while the
   teal fill still sat in the FIFO. */
static DWORD painted_key(IDirectDrawSurface4 *primary, DWORD bits)
{
    RECT           at = { X0 + 4, Y0 + 4, X0 + 5, Y0 + 5 };
    DDSURFACEDESC2 d;
    DWORD          v;
    HRESULT        hr;
    memset(&d, 0, sizeof(d));
    d.dwSize = sizeof(d);
    hr       = IDirectDrawSurface4_Lock(primary, &at, &d, DDLOCK_WAIT, NULL);
    if (FAILED(hr)) {
        gsys_log("primary lock: %08lX", (DWORD) hr);
        return 0;
    }
    v = bits == 32 ? *(DWORD *) d.lpSurface : *(WORD *) d.lpSurface;
    IDirectDrawSurface4_Unlock(primary, &at);
    return v;
}

/* Step 7: the overlay keyed to teal over the painted window. */
static void keyed(IDirectDrawSurface4 *ovl, IDirectDrawSurface4 *primary)
{
    RECT          src = { 0, 0, W, H }, dst = { X0, Y0, X0 + 2 * W, Y0 + 2 * H };
    DDPIXELFORMAT f;
    DDOVERLAYFX   fx;
    HRESULT       hr;
    memset(&f, 0, sizeof(f));
    f.dwSize = sizeof(f);
    hr       = IDirectDrawSurface4_GetPixelFormat(primary, &f);
    gsys_log("primary format %08lX: %lu bits, masks %08lX %08lX %08lX", (DWORD) hr, f.dwRGBBitCount, f.dwRBitMask,
             f.dwGBitMask, f.dwBBitMask);
    if (FAILED(hr) || !(f.dwFlags & DDPF_RGB) || (f.dwRGBBitCount != 16 && f.dwRGBBitCount != 32))
        return;
    gsys_set_painter(paint_key);
    gsys_repaint();
    memset(&fx, 0, sizeof(fx));
    fx.dwSize                                = sizeof(fx);
    fx.dckDestColorkey.dwColorSpaceLowValue  = painted_key(primary, f.dwRGBBitCount);
    fx.dckDestColorkey.dwColorSpaceHighValue = fx.dckDestColorkey.dwColorSpaceLowValue;
    hr = IDirectDrawSurface4_UpdateOverlay(ovl, &src, primary, &dst, DDOVER_SHOW | DDOVER_KEYDESTOVERRIDE, &fx);
    gsys_log("UpdateOverlay keyed to %08lX: %08lX", fx.dckDestColorkey.dwColorSpaceLowValue, (DWORD) hr);
    if (SUCCEEDED(hr))
        gsys_step(7, GSYS_SHOT, "overlay keyed to teal, left half");
    gsys_set_painter(NULL);
    gsys_repaint();
}

int gsys_main(int argc, char **argv)
{
    HRESULT(WINAPI * create)(GUID *, LPDIRECTDRAW *, IUnknown *);
    IDirectDraw         *dd1 = NULL;
    IDirectDraw4        *dd  = NULL;
    IDirectDrawSurface4 *primary = NULL, *ovl = NULL, *back = NULL;
    HCURSOR              pointer = gsys_pointer("wwwwwwwwbbbbbbbb................", "wwwwwwwwbbbbbbbb................");
    DDSURFACEDESC2       d;
    DDSCAPS2             caps;
    HRESULT              hr;
    int                  flip = 1;
    (void) argc;
    (void) argv;
    ShowCursor(FALSE);
    SetCursorPos(gsys_w - 1, gsys_h - 1);
    gsys_set_background(gsys_colour(GSYS_BLUE));
    gsys_repaint();

    create = (HRESULT(WINAPI *)(GUID *, LPDIRECTDRAW *, IUnknown *)) gsys_proc("ddraw.dll", "DirectDrawCreate");
    if (!create || FAILED(hr = create(NULL, &dd1, NULL))) {
        gsys_log("DirectDrawCreate failed");
        goto fail;
    }
    if (FAILED(hr = IDirectDraw_QueryInterface(dd1, &iid_ddraw4, (void **) &dd))) {
        gsys_log("no IDirectDraw4: %08lX", (DWORD) hr);
        goto fail;
    }
    gsys_log("SetCooperativeLevel %08lX", (DWORD) IDirectDraw4_SetCooperativeLevel(dd, gsys_wnd, DDSCL_NORMAL));
    log_caps(dd);
    memset(&d, 0, sizeof(d));
    d.dwSize         = sizeof(d);
    d.dwFlags        = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (FAILED(hr = IDirectDraw4_CreateSurface(dd, &d, &primary, NULL))) {
        gsys_log("primary surface: %08lX", (DWORD) hr);
        goto fail;
    }
    ovl = overlay_surface(dd, 1);
    if (!ovl) {
        flip = 0;
        ovl  = overlay_surface(dd, 0);
    }
    if (!ovl)
        goto fail;
    if (flip) {
        memset(&caps, 0, sizeof(caps));
        caps.dwCaps = DDSCAPS_BACKBUFFER;
        hr          = IDirectDrawSurface4_GetAttachedSurface(ovl, &caps, &back);
        gsys_log("back buffer: %08lX", (DWORD) hr);
    }
    gsys_log("fill front: %08lX", (DWORD) fill(ovl));
    if (back)
        gsys_log("fill back: %08lX", (DWORD) fill(back));

    if (FAILED(show(ovl, primary, 0, DDOVER_SHOW)))
        goto fail;
    gsys_set_cursor(pointer);
    SetCursorPos(X0 + 2 * 96 + 2, Y0 + 2 * 88 + 2);
    ShowCursor(TRUE);
    gsys_step(1, GSYS_SHOT, "progressive 2x, pointer on the blue bar");
    ShowCursor(FALSE);
    SetCursorPos(gsys_w - 1, gsys_h - 1);
    if (SUCCEEDED(show(ovl, primary, 1, DDOVER_SHOW)))
        gsys_step(2, GSYS_SHOT, "progressive 2x from source line 1");
    if (back) {
        hr = show(ovl, primary, 0, DDOVER_SHOW | DDOVER_BOB | DDOVER_INTERLEAVED);
        if (FAILED(hr))
            hr = show(ovl, primary, 0, DDOVER_SHOW | DDOVER_BOB);
        if (SUCCEEDED(hr)) {
            hr = IDirectDrawSurface4_Flip(ovl, NULL, DDFLIP_EVEN | DDFLIP_WAIT);
            gsys_log("Flip even: %08lX", (DWORD) hr);
            gsys_step(3, GSYS_SHOT, "bob, even field");
            hr = IDirectDrawSurface4_Flip(ovl, NULL, DDFLIP_ODD | DDFLIP_WAIT);
            gsys_log("Flip odd: %08lX", (DWORD) hr);
            gsys_step(4, GSYS_SHOT, "bob, odd field");
        }
    }
    keyed(ovl, primary);
    if (SUCCEEDED(show(ovl, primary, 0, DDOVER_SHOW))) {
        brightness(ovl, 5, 750);
        brightness(ovl, 6, 10000);
    }
    IDirectDrawSurface4_UpdateOverlay(ovl, NULL, primary, NULL, DDOVER_HIDE, NULL);
    IDirectDrawSurface4_Release(ovl);
    IDirectDrawSurface4_Release(primary);
    IDirectDraw4_Release(dd);
    IDirectDraw_Release(dd1);
    ShowCursor(TRUE);
    return 0;
fail:
    gsys_step(0, GSYS_SHOT, "no overlay");
    ShowCursor(TRUE);
    return 1;
}
