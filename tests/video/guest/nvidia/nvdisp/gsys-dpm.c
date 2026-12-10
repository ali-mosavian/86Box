/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          gsys-dpm: monitor power and interlaced modes (gap V3).
 *          SC_MONITORPOWER asks the display driver for DPMS; NVIDIA's
 *          resource managers turn the syncs off with CR1A bits 7:6 (XP
 *          29.57 dacSetSyncState; nouveau's nv_crtc_dpms writes the same
 *          bits: 80h standby, 40h suspend, C0h off). A monitor without
 *          syncs shows nothing, so the emulator's frame must go black
 *          until the monitor is asked back on. Then the program lists the
 *          modes the driver offers with DM_INTERLACED (CR39, the
 *          half-line position, is how the CRTC interlaces) and sets the
 *          first one it finds.
 *
 *          Steps (marker program 2):
 *            1  GSYS_BLANK: colour bars; on F9 SC_MONITORPOWER 2 (off),
 *               on the next F9 -1 (on)
 *            2  GSYS_BLANK: the same with 1 (low power)
 *            3  GSYS_SHOT: an interlaced mode, when the driver offers one
 *               and takes it
 *            4  GSYS_SHOT: back in the first mode (or no interlaced mode)
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "gsys.h"

const char gsys_name[]  = "gsys-dpm";
const int  gsys_program = 2;

static void
bars(HDC dc)
{
    static const int order[] = { GSYS_WHITE, GSYS_YELLOW, GSYS_CYAN, GSYS_GREEN, GSYS_MAGENTA, GSYS_RED, GSYS_BLUE };
    int              i;
    for (i = 0; i < 7; i++) {
        RECT   r = { gsys_w * i / 7, gsys_h / 4, gsys_w * (i + 1) / 7, gsys_h * 3 / 4 };
        HBRUSH b = CreateSolidBrush(gsys_colour(order[i]));
        FillRect(dc, &r, b);
        DeleteObject(b);
    }
}

static void
monitor(int level)
{
    LRESULT r = SendMessageA(gsys_wnd, WM_SYSCOMMAND, SC_MONITORPOWER, (LPARAM) level);
    gsys_log("SC_MONITORPOWER %d: %ld", level, (long) r);
}

static void
blank(int step, int level, const char *what)
{
    gsys_step(step, GSYS_BLANK, what);
    monitor(level);
    gsys_wait_key();
    monitor(-1);
    gsys_repaint();
}

static void
log_mode(const char *what, const DEVMODEA *m)
{
    gsys_log("%s: %lux%lu, %lu bits, %lu Hz, flags %08lX", what, m->dmPelsWidth, m->dmPelsHeight, m->dmBitsPerPel,
             m->dmDisplayFrequency, m->dmDisplayFlags);
}

int
gsys_main(int argc, char **argv)
{
    DEVMODEA now, m, found;
    DWORD    i, modes = 0, interlaced = 0;
    LONG     r;
    (void) argc;
    (void) argv;
    ShowCursor(FALSE);
    SetCursorPos(gsys_w - 1, gsys_h - 1);
    gsys_set_background(gsys_colour(GSYS_BLACK));
    gsys_set_painter(bars);
    blank(1, 2, "colour bars; F9: monitor off (2), F9: on");
    blank(2, 1, "colour bars; F9: monitor low power (1), F9: on");

    memset(&now, 0, sizeof(now));
    now.dmSize = sizeof(now);
    EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &now);
    log_mode("current mode", &now);
    for (i = 0;; i++) {
        memset(&m, 0, sizeof(m));
        m.dmSize = sizeof(m);
        if (!EnumDisplaySettingsA(NULL, i, &m))
            break;
        modes++;
        if (m.dmDisplayFlags & DM_INTERLACED) {
            if (!interlaced++)
                found = m;
            log_mode("interlaced mode", &m);
        }
    }
    gsys_log("%lu modes, %lu interlaced", modes, interlaced);
    /* The current mode asked for interlaced: what the driver answers (a test only). */
    m = now;
    m.dmFields |= DM_DISPLAYFLAGS;
    m.dmDisplayFlags = DM_INTERLACED;
    r                = ChangeDisplaySettingsA(&m, CDS_TEST);
    gsys_log("current mode with DM_INTERLACED, CDS_TEST: %ld", (long) r);
    if (interlaced) {
        found.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY | DM_DISPLAYFLAGS;
        r              = ChangeDisplaySettingsA(&found, CDS_FULLSCREEN);
        log_mode("set interlaced mode", &found);
        gsys_log("ChangeDisplaySettings: %ld", (long) r);
        if (r == DISP_CHANGE_SUCCESSFUL) {
            gsys_resize();
            gsys_step(3, GSYS_SHOT, "interlaced mode");
            ChangeDisplaySettingsA(NULL, 0);
            gsys_resize();
        }
    }
    gsys_step(4, GSYS_SHOT, interlaced ? "back in the desktop mode" : "no interlaced mode offered");
    ShowCursor(TRUE);
    return 0;
}
