/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Shared layer of the nvdisp Windows programs (gsys-cur, -dpm,
 *          -ovl, -pwr, -mode, -flip): a log file, one full-screen window
 *          and the step marker the host's runner reads from the screen.
 *          They drive the display, cursor, overlay and power paths of
 *          NVIDIA's own drivers through plain Win32 and DirectDraw calls;
 *          the emulator's screen and its NV4_TRACE log show what the chip
 *          did. No C runtime (kernel32, user32 and gdi32 only), so one
 *          binary runs on Windows 98 and XP.
 *
 *          The marker: four 16x16 squares at the top left. The first is
 *          magenta; the others give the program, the step and what the
 *          host does (GSYS_SHOT and so on), each as one of eight colours
 *          (black, red, green, blue, yellow, cyan, magenta, white). Each
 *          step waits for F9 from the host before it goes on.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef GSYS_H
#define GSYS_H

#include <windows.h>

/* What the host does at a step. */
enum {
    GSYS_SHOT  = 1, /* screenshot, then F9 */
    GSYS_BLANK = 2, /* screenshot, F9, wait for a black screen (screenshot), F9 */
    GSYS_SLEEP = 3, /* screenshot, F9, wait for the guest to sleep (screenshot), wake it */
};

/* The eight marker colours, by index. */
enum { GSYS_BLACK,
       GSYS_RED,
       GSYS_GREEN,
       GSYS_BLUE,
       GSYS_YELLOW,
       GSYS_CYAN,
       GSYS_MAGENTA,
       GSYS_WHITE };

extern HWND gsys_wnd;
extern int  gsys_w, gsys_h; /* the screen */

/* Each program defines these: its name (the log is OUT\<name>.log), its marker number and its body. */
extern const char gsys_name[];
extern const int  gsys_program;
int               gsys_main(int argc, char **argv);

void     gsys_log(const char *fmt, ...);
COLORREF gsys_colour(int index);
/* The window's look: background colour, and a painter for anything else (may be NULL). */
void gsys_set_background(COLORREF c);
void gsys_set_painter(void (*paint)(HDC dc));
/* The window's pointer (WM_SETCURSOR). */
void gsys_set_cursor(HCURSOR c);
/* A 32x32 monochrome pointer, hot spot top left: left[r] and right[r] give row r's columns 0-15 and 16-31 as 'i'
   (inverting: AND 1, XOR 1), 'b' (black: AND 0, XOR 0), 'w' (white: AND 0, XOR 1) or '.' (clear: AND 1, XOR 0). */
HCURSOR gsys_pointer(const char *left, const char *right);
/* Off: WM_PAINT leaves the screen alone (a program that owns the primary through DirectDraw). */
void gsys_set_painting(int on);
/* Paints the marker for (step, action) into dc, at its top left. */
void gsys_paint_marker(HDC dc, int step, int action);
/* After a mode change: the screen size again, the window over all of it, repainted. */
void gsys_resize(void);
/* Shows the marker for (step, action), repaints, logs it and waits for F9. */
void gsys_step(int step, int action, const char *what);
/* Waits for F9 without changing the marker. */
void gsys_wait_key(void);
/* Runs the window's messages for `ms` milliseconds (lets the system act on a posted request). */
void gsys_pump(DWORD ms);
void gsys_repaint(void);
/* A procedure of a DLL loaded by name, or NULL. */
void *gsys_proc(const char *dll, const char *name);

/* Modes. Logs a mode as "what: WxH, B bits, F Hz, flags X". */
void gsys_log_mode(const char *what, const DEVMODEA *m);
/* Sets the first listed mode of that size and depth full screen (logged); 0 when it is not listed or refused. */
int gsys_set_mode(DWORD w, DWORD h, DWORD bpp);

/* The overlay test picture (gsys_yuv.c), W x H = 128 x 96: Y, U and V of the texel at (x, y). */
enum { GSYS_YUV_W = 128,
       GSYS_YUV_H = 96 };
void gsys_yuv_texel(int x, int y, BYTE yuv[3]);

#endif
