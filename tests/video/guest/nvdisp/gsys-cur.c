/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          gsys-cur: inverting mouse pointers (gap V1). A monochrome
 *          pointer's pixels with AND = 1 and XOR = 1 invert the screen.
 *          XP 29.57's nv4_disp.dll (Nv1BppToHw16BppCursor, from
 *          NVSetPointerShapeOn16BppHwMode for cursor classes 46h, 49h and
 *          67h, and from NVSetPointerShapeOn32BppHwMode for class 7Ch
 *          when a pointer has such pixels) writes them as A1R5G5B5 7FFFh
 *          with the alpha bit clear; AND = 1, XOR = 0 becomes 0000h
 *          (transparent), AND = 0 becomes 8000h | colour (opaque). The
 *          pointer sits at the screen's centre throughout; the host's
 *          screenshots show it.
 *
 *          Steps (marker program 1, all GSYS_SHOT):
 *            1  white screen, the system I-beam (IDC_IBEAM): on white its
 *               inverting pixels must show black
 *            2  white screen, a 32x32 pointer, hot spot top left: rows
 *               0-15 inverting (black on white), rows 16-31 opaque black
 *               in columns 0-15 (shows the pointer is there), transparent
 *               in columns 16-31
 *            3  black screen, the same pointer: rows 0-15 must show
 *               white, the rest black
 *            4  as 1, with XP's pointer shadow (SPI_SETCURSORSHADOW) off,
 *               where the system has it
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "gsys.h"

const char gsys_name[]  = "gsys-cur";
const int  gsys_program = 1;

static void
place(void)
{
    POINT p;
    SetCursorPos(gsys_w / 2, gsys_h / 2);
    gsys_pump(100);
    GetCursorPos(&p);
    gsys_log("pointer at %d,%d", p.x, p.y);
}

int
gsys_main(int argc, char **argv)
{
    BOOL    shadow = FALSE, had_shadow;
    HCURSOR ibeam  = LoadCursorA(NULL, (LPCSTR) IDC_IBEAM),
            block  = gsys_pointer("iiiiiiiiiiiiiiiibbbbbbbbbbbbbbbb", "iiiiiiiiiiiiiiii................");
    (void) argc;
    (void) argv;
    had_shadow = SystemParametersInfoA(SPI_GETCURSORSHADOW, 0, &shadow, 0);
    gsys_log("I-beam %08lX, block pointer %08lX, pointer shadow %s", (DWORD) (UINT_PTR) ibeam,
             (DWORD) (UINT_PTR) block, had_shadow ? (shadow ? "on" : "off") : "not supported");
    ShowCursor(TRUE);

    gsys_set_background(gsys_colour(GSYS_WHITE));
    gsys_set_cursor(ibeam);
    place();
    gsys_step(1, GSYS_SHOT, "I-beam over white");

    gsys_set_cursor(block);
    place();
    gsys_step(2, GSYS_SHOT, "block pointer over white: rows 0-15 inverting, 16-31 black left, clear right");

    gsys_set_background(gsys_colour(GSYS_BLACK));
    place();
    gsys_step(3, GSYS_SHOT, "block pointer over black");

    if (had_shadow && shadow) {
        SystemParametersInfoA(SPI_SETCURSORSHADOW, 0, (PVOID) FALSE, 0);
        gsys_set_background(gsys_colour(GSYS_WHITE));
        gsys_set_cursor(ibeam);
        place();
        gsys_step(4, GSYS_SHOT, "I-beam over white, pointer shadow off");
        SystemParametersInfoA(SPI_SETCURSORSHADOW, 0, (PVOID) TRUE, 0);
    }
    gsys_set_cursor(LoadCursorA(NULL, (LPCSTR) IDC_ARROW));
    DestroyCursor(block);
    return 0;
}
