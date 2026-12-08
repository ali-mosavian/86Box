/* SPDX-License-Identifier: GPL-2.0-or-later */
/* gsys-mode: mode sets through ChangeDisplaySettings and what the driver shows in them (matrix rows of the display,
   PRAMDAC, VGA and cursor areas). NVIDIA's resource managers set a mode through CR28 (1, 2, 3: 8, 16, 32 bits), the
   PRAMDAC's GENERAL_CONTROL 680600h (bit 20 the 8-bit DAC, bit 12 RGB565, bits 5:4 pixels through the palette) and
   PLL_COEFF_SELECT 68050Ch, and the CRTC (XP 29.57 dacSetModeMulti, dacProgramCRTC). A gamma ramp loads the palette
   as three per-component tables (29.57 nvSetDeviceGammaRamp, dacProgramLUT). A double-scanned mode sets CR09 bit 7
   and the cursor's double-scan bit, CR31 bit 1 or CURSOR_CONFIG 600810h bit 4 (29.57 dacProgramCRTC; nouveau's
   crtc.c and xf86-video-nv's nv_dac.c set the same bits for a V_DBLSCAN mode and give the cursor position in the
   mode's lines). The host's screenshots show the result, NV4_TRACE the register writes.

   First the program logs the modes the driver lists and the monitor's EDID as the system stored it: XP keeps it in
   Enum\DISPLAY\<monitor>\<instance>\Device Parameters\EDID (VideoPortDDCMonitorHelper reads it through the
   driver's CR3F/CR3E bus), Windows 98 under Enum\MONITOR.

   Steps (marker program 5, GSYS_SHOT; a step whose mode the driver does not list is logged and left out):
     1  640x480, 8 bits: 32 grey bars 80h-9Fh, then red 81h, green 82h, blue 83h and greys 1, 2, 3 from a logical
        palette: an 8-bit DAC shows each value, a 6-bit one only multiples of 4
     2  640x480, 16 bits: 64 green bars 4k+2 (each 6-bit green of RGB565; X1R5G5B5 shows 32 levels), 32 red and 32
        blue bars 8k+4, 16 grey bars 16k+8, a grey 128 field below
     3  the same with the gamma ramp out = in * in / 255 (black and white stay, so the marker does), and a pointer on
        the field: rows 0-15 inverting, 16-31 white. The cursor goes on after the palette (the chip reference's model
        choice): its inverting rows show 255 minus the ramped grey, its white stays 255
     4  640x480, 32 bits: as 3
     5  a double-scanned mode (the first listed of 320x240, 400x300, 320x200, 512x384 and 640x400, at 16 then 8 bits),
        white, gsys-cur's block pointer (rows 0-15 inverting, 16-31 black on the left) at the mode's centre: with the
        double-scan bit the cursor covers 32 of the mode's lines from there
     6  1280x1024, 16 bits, as 2 (CR1A bit 2, LARGE_SCREEN, is clear at widths of 1280 and more)
     7  back in the desktop mode */
#include "gsys.h"

const char gsys_name[]  = "gsys-mode";
const int  gsys_program = 5;

enum { GREYS = 32, PALETTE = GREYS + 6 };

static HPALETTE palette;
static WORD     ramp[3][256], identity[3][256];

static void bar(HDC dc, int x0, int x1, int y0, int y1, COLORREF c)
{
    RECT   r = { x0, y0, x1, y1 };
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void make_palette(void)
{
    static const BYTE extra[6][3] = { { 0x81, 0, 0 }, { 0, 0x82, 0 }, { 0, 0, 0x83 }, { 1, 1, 1 }, { 2, 2, 2 },
                                      { 3, 3, 3 } };
    static struct {
        WORD         version, entries;
        PALETTEENTRY e[PALETTE];
    } p;
    int i;
    p.version = 0x300;
    p.entries = PALETTE;
    for (i = 0; i < PALETTE; i++) {
        const BYTE v = (BYTE) (0x80 + i);
        p.e[i].peRed   = i < GREYS ? v : extra[i - GREYS][0];
        p.e[i].peGreen = i < GREYS ? v : extra[i - GREYS][1];
        p.e[i].peBlue  = i < GREYS ? v : extra[i - GREYS][2];
        p.e[i].peFlags = PC_NOCOLLAPSE;
    }
    palette = CreatePalette((LOGPALETTE *) &p);
}

/* Step 1: palette bars in rows h/8-3h/8 (greys) and h/2-3h/4 (the rest). */
static void paint_palette(HDC dc)
{
    HPALETTE old = SelectPalette(dc, palette, FALSE);
    int      i;
    RealizePalette(dc);
    for (i = 0; i < GREYS; i++)
        bar(dc, i * gsys_w / GREYS, (i + 1) * gsys_w / GREYS, gsys_h / 8, gsys_h * 3 / 8, PALETTEINDEX(i));
    for (i = GREYS; i < PALETTE; i++)
        bar(dc, (i - GREYS) * gsys_w / 6, (i - GREYS + 1) * gsys_w / 6, gsys_h / 2, gsys_h * 3 / 4, PALETTEINDEX(i));
    SelectPalette(dc, old, FALSE);
}

/* Steps 2-4 and 6: green, red, blue and grey ramps in the rows from h/8 down by h/8, the grey field from 5h/8 + 8. */
static void paint_ramps(HDC dc)
{
    int k;
    for (k = 0; k < 64; k++)
        bar(dc, k * gsys_w / 64, (k + 1) * gsys_w / 64, gsys_h / 8, gsys_h / 4, RGB(0, 4 * k + 2, 0));
    for (k = 0; k < 32; k++) {
        bar(dc, k * gsys_w / 32, (k + 1) * gsys_w / 32, gsys_h / 4, gsys_h * 3 / 8, RGB(8 * k + 4, 0, 0));
        bar(dc, k * gsys_w / 32, (k + 1) * gsys_w / 32, gsys_h * 3 / 8, gsys_h / 2, RGB(0, 0, 8 * k + 4));
    }
    for (k = 0; k < 16; k++)
        bar(dc, k * gsys_w / 16, (k + 1) * gsys_w / 16, gsys_h / 2, gsys_h * 5 / 8, RGB(16 * k + 8, 16 * k + 8, 16 * k + 8));
    bar(dc, gsys_w / 2 - 64, gsys_w / 2 + 64, gsys_h * 5 / 8 + 8, gsys_h * 7 / 8, RGB(128, 128, 128));
}

static void log_mode(const char *what, const DEVMODEA *m)
{
    gsys_log("%s: %lux%lu, %lu bits, %lu Hz, flags %08lX", what, m->dmPelsWidth, m->dmPelsHeight, m->dmBitsPerPel,
             m->dmDisplayFrequency, m->dmDisplayFlags);
}

/* The first listed mode of that size and depth, or 0. */
static int listed(DWORD w, DWORD h, DWORD bpp, DEVMODEA *found)
{
    DEVMODEA m;
    DWORD    i;
    for (i = 0;; i++) {
        memset(&m, 0, sizeof(m));
        m.dmSize = sizeof(m);
        if (!EnumDisplaySettingsA(NULL, i, &m))
            return 0;
        if (m.dmPelsWidth == w && m.dmPelsHeight == h && m.dmBitsPerPel == bpp) {
            *found = m;
            return 1;
        }
    }
}

static int set_mode(DWORD w, DWORD h, DWORD bpp)
{
    DEVMODEA m;
    LONG     r;
    if (!listed(w, h, bpp, &m)) {
        gsys_log("%lux%lu, %lu bits: not listed", w, h, bpp);
        return 0;
    }
    m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
    r          = ChangeDisplaySettingsA(&m, CDS_FULLSCREEN);
    log_mode("set", &m);
    gsys_log("ChangeDisplaySettings: %ld", (long) r);
    if (r != DISP_CHANGE_SUCCESSFUL)
        return 0;
    gsys_resize();
    return 1;
}

static void log_modes(void)
{
    DEVMODEA m;
    DWORD    i;
    memset(&m, 0, sizeof(m));
    m.dmSize = sizeof(m);
    EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &m);
    log_mode("current mode", &m);
    for (i = 0;; i++) {
        memset(&m, 0, sizeof(m));
        m.dmSize = sizeof(m);
        if (!EnumDisplaySettingsA(NULL, i, &m))
            break;
        log_mode("mode", &m);
    }
}

typedef LONG(WINAPI *reg_open_t)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG(WINAPI *reg_enum_t)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPSTR, LPDWORD, PFILETIME);
typedef LONG(WINAPI *reg_query_t)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG(WINAPI *reg_close_t)(HKEY);

static struct {
    reg_open_t  open;
    reg_enum_t  enumerate;
    reg_query_t query;
    reg_close_t close;
} reg;

static void log_edid(const char *key, const BYTE *e, DWORD n)
{
    DWORD i, sum = 0;
    char  line[80];
    for (i = 0; i < n && i < 128; i++)
        sum += e[i];
    gsys_log("EDID %s: %lu bytes, manufacturer %c%c%c, product %02X%02X, checksum %s", key, n,
             '@' + ((e[8] >> 2) & 31), '@' + (((e[8] & 3) << 3) | (e[9] >> 5)), '@' + (e[9] & 31), e[11], e[10],
             n >= 128 && !(sum & 0xff) ? "good" : "bad");
    for (i = 0; i < n && i < 128; i += 16) {
        int j, len = 0;
        for (j = 0; j < 16 && i + j < n; j++)
            len += wsprintfA(line + len, "%02X ", e[i + j]);
        gsys_log("EDID %02lX: %s", i, line);
    }
}

/* Each <root>\<monitor>\<instance>[\<sub>] key's EDID value. */
static void find_edids(const char *root, const char *sub)
{
    HKEY  top, mon, key;
    char  id[128], inst[128], path[512];
    DWORD i, j, n, type, found = 0;
    BYTE  edid[256];
    if (reg.open(HKEY_LOCAL_MACHINE, root, 0, KEY_READ, &top))
        return;
    for (i = 0; n = sizeof(id), !reg.enumerate(top, i, id, &n, NULL, NULL, NULL, NULL); i++) {
        if (reg.open(top, id, 0, KEY_READ, &mon))
            continue;
        for (j = 0; n = sizeof(inst), !reg.enumerate(mon, j, inst, &n, NULL, NULL, NULL, NULL); j++) {
            wsprintfA(path, sub ? "%s\\%s" : "%s", inst, sub);
            if (reg.open(mon, path, 0, KEY_READ, &key))
                continue;
            n = sizeof(edid);
            if (!reg.query(key, "EDID", NULL, &type, edid, &n)) {
                wsprintfA(path, "%s\\%s\\%s", root, id, inst);
                log_edid(path, edid, n);
                found++;
            }
            reg.close(key);
        }
        reg.close(mon);
    }
    reg.close(top);
    gsys_log("%s: %lu EDID values", root, found);
}

static void log_edids(void)
{
    reg.open      = (reg_open_t) gsys_proc("advapi32.dll", "RegOpenKeyExA");
    reg.enumerate = (reg_enum_t) gsys_proc("advapi32.dll", "RegEnumKeyExA");
    reg.query     = (reg_query_t) gsys_proc("advapi32.dll", "RegQueryValueExA");
    reg.close     = (reg_close_t) gsys_proc("advapi32.dll", "RegCloseKey");
    if (!reg.open || !reg.enumerate || !reg.query || !reg.close) {
        gsys_log("no registry functions");
        return;
    }
    find_edids("SYSTEM\\CurrentControlSet\\Enum\\DISPLAY", "Device Parameters");
    find_edids("Enum\\MONITOR", NULL);
}

/* Sets (on) or takes back the ramp of step 3, through the screen's DC. */
static void gamma(int on)
{
    HDC  dc = GetDC(NULL);
    BOOL ok = SetDeviceGammaRamp(dc, on ? ramp : identity);
    gsys_log("SetDeviceGammaRamp %s: %d (error %lu)", on ? "square" : "back", ok, GetLastError());
    ReleaseDC(NULL, dc);
}

static void ramps_step(int step, int with_gamma, const char *what, HCURSOR pointer)
{
    gsys_set_background(gsys_colour(GSYS_BLACK));
    gsys_set_painter(paint_ramps);
    gsys_repaint();
    if (with_gamma) {
        gamma(1);
        gsys_set_cursor(pointer);
        SetCursorPos(gsys_w / 2 - 16, gsys_h * 5 / 8 + 24);
        ShowCursor(TRUE);
    }
    gsys_step(step, GSYS_SHOT, what);
    if (with_gamma) {
        ShowCursor(FALSE);
        gamma(0);
    }
}

int gsys_main(int argc, char **argv)
{
    static const DWORD low[5][2] = { { 320, 240 }, { 400, 300 }, { 320, 200 }, { 512, 384 }, { 640, 400 } };
    HCURSOR            white = gsys_pointer("iiiiiiiiiiiiiiiiwwwwwwwwwwwwwwww", "iiiiiiiiiiiiiiiiwwwwwwwwwwwwwwww"),
            block = gsys_pointer("iiiiiiiiiiiiiiiibbbbbbbbbbbbbbbb", "iiiiiiiiiiiiiiii................");
    HDC   dc = GetDC(NULL);
    DWORD i, c, d;
    int   got;
    (void) argc;
    (void) argv;
    ShowCursor(FALSE);
    if (!GetDeviceGammaRamp(dc, identity))
        for (c = 0; c < 3; c++)
            for (i = 0; i < 256; i++)
                identity[c][i] = (WORD) (i * 257);
    ReleaseDC(NULL, dc);
    for (c = 0; c < 3; c++)
        for (i = 0; i < 256; i++)
            ramp[c][i] = (WORD) (i * i * 65535 / (255 * 255));
    gsys_log("identity ramp: %u %u %u", identity[0][0], identity[0][128], identity[0][255]);
    log_modes();
    log_edids();
    make_palette();

    if (set_mode(640, 480, 8)) {
        gsys_set_background(gsys_colour(GSYS_BLACK));
        gsys_set_painter(paint_palette);
        gsys_repaint();
        gsys_step(1, GSYS_SHOT, "8 bits: palette bars");
    }
    if (set_mode(640, 480, 16)) {
        ramps_step(2, 0, "16 bits: ramps", NULL);
        ramps_step(3, 1, "16 bits: ramps, square gamma ramp, pointer on the grey field", white);
    }
    if (set_mode(640, 480, 32))
        ramps_step(4, 1, "32 bits: ramps, square gamma ramp, pointer on the grey field", white);
    for (got = 0, d = 16; !got && d >= 8; d -= 8)
        for (i = 0; !got && i < 5; i++)
            got = set_mode(low[i][0], low[i][1], d);
    if (got) {
        gsys_set_background(gsys_colour(GSYS_WHITE));
        gsys_set_painter(NULL);
        gsys_set_cursor(block);
        SetCursorPos(gsys_w / 2, gsys_h / 2);
        ShowCursor(TRUE);
        gsys_repaint();
        gsys_step(5, GSYS_SHOT, "double-scanned mode: block pointer at the centre");
        ShowCursor(FALSE);
    }
    if (set_mode(1280, 1024, 16))
        ramps_step(6, 0, "1280x1024, 16 bits: ramps", NULL);
    ChangeDisplaySettingsA(NULL, 0);
    gsys_resize();
    gsys_set_painter(paint_ramps);
    gsys_set_cursor(LoadCursorA(NULL, (LPCSTR) IDC_ARROW));
    gsys_step(7, GSYS_SHOT, "back in the desktop mode");
    ShowCursor(TRUE);
    DestroyCursor(white);
    DestroyCursor(block);
    DeleteObject(palette);
    return 0;
}
