/* SPDX-License-Identifier: GPL-2.0-or-later */
/* GLSTATE.EXE OUTFILE [HOLD]: the OpenGL 1.1 state ATI's OpenGL driver sends to the R100's pixel pipe for smoothing,
   bitmaps, stipples and logic ops, checked in the guest. It writes the context's strings and pixel format to OUTFILE,
   then draws each case below in a 256x256 double-buffered window, reads the back buffer with glReadPixels and checks
   it, writing each case, its tick, glGetError's answer and PASS or FAIL with the first wrong pixel; each case's frame
   goes to GLn.PPM beside OUTFILE. The desktop is set to 640x480 in 32 or 16 bits a pixel while it runs. Each case
   stays HOLD seconds (default 1). The clear colour's red carries the case number, so a register trace can be cut per
   case.
   Orthographic projection, one unit a pixel, window (0, 0) at the bottom left; no depth, no dither.
     1  GL_LINE_SMOOTH: three white lines of slope 1/4 on black, blended SRC_ALPHA, ONE_MINUS_SRC_ALPHA. A smoothed
        line has pixels between black and white, and each column across it sums to about one line width.
     2  GL_POLYGON_SMOOTH: a white triangle with slanted edges, blended the same way: its edge pixels are partly lit.
     3  glBitmap: a 32x32 bitmap (row r, bit b set when (r * 7 + b * 3) % 5 < 2, most significant bit first) at
        (40, 40) in red: each pixel red when its bit is set, black when not.
     4  glPolygonStipple: a 64x64 rectangle at (32, 32) through a stipple (row r of the window, bit b set when
        (r + b) % 3 == 0): each pixel white when the window pixel's bit is set.
     5  glLineStipple: a horizontal line on row 100 from pixel 16 to 239, factor 2, pattern F0F0h: off and on in
        runs of 8 from pixel 16.
     6  glLogicOp XOR: yellow drawn over a red rectangle: green where they overlap.
   Windows 98 and XP; kernel32, user32, gdi32 and opengl32 linked. Based on TEXSTATE.EXE.
   Sources: the OpenGL 1.1 specification (rasterization of smooth lines and polygons, bitmaps, stipples, logic ops);
   the R100 rows it checks are E52, E53, E54, E62 and E159 of ../ati-matrix.tsv, whose register paths come from
   ATI's XP OpenGL driver. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>

#define SIDE 256

static HANDLE out;
static char   dir[128]; /* OUTFILE's folder, with its separator */
static int    current;  /* the case being drawn */
static HDC    dc;
static DWORD  hold;
static int    failures;
static BYTE   frame[SIDE * SIDE * 4];

void *memset(void *to, int value, size_t size)
{
    volatile BYTE *p = to;
    while (size--)
        *p++ = (BYTE) value;
    return to;
}

static void say(const char *fmt, ...)
{
    char    line[256];
    DWORD   n;
    va_list ap;

    va_start(ap, fmt);
    n = wvsprintfA(line, fmt, ap);
    va_end(ap);
    WriteFile(out, line, n, &n, NULL);
}

static const BYTE *px(int x, int y)
{
    return frame + (y * SIDE + x) * 4;
}

static void begin(int n, const char *name)
{
    current = n;
    say("case %d at %lu: %s", n, GetTickCount(), name);
    glClearColor(n / 255.0f, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
}

/* Reads the frame back, then reports what the check found. */
static void read_back(void)
{
    glFinish();
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, SIDE, SIDE, GL_RGBA, GL_UNSIGNED_BYTE, frame);
}

/* The frame read back, top row first, as GLn.PPM beside OUTFILE. */
static void dump(void)
{
    static BYTE row[SIDE * 3];
    char        name[160];
    HANDLE      f;
    DWORD       n;
    int         x, y;

    wsprintfA(name, "%sGL%d.PPM", dir, current);
    f = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    n = wsprintfA(name, "P6\n%d %d\n255\n", SIDE, SIDE);
    WriteFile(f, name, n, &n, NULL);
    for (y = SIDE - 1; y >= 0; y--) {
        for (x = 0; x < SIDE; x++) {
            row[x * 3]     = px(x, y)[0];
            row[x * 3 + 1] = px(x, y)[1];
            row[x * 3 + 2] = px(x, y)[2];
        }
        WriteFile(f, row, sizeof(row), &n, NULL);
    }
    CloseHandle(f);
}

static void verdict(int bad, int total, int x, int y, const char *what)
{
    const BYTE *p = px(x, y);
    DWORD       i;

    say("; error %04x", glGetError());
    dump();
    if (bad) {
        failures++;
        say("; FAIL %d of %d, first (%d, %d) %02x%02x%02x: %s\r\n", bad, total, x, y, p[0], p[1], p[2], what);
    } else
        say("; PASS %d\r\n", total);
    SwapBuffers(dc);
    for (i = 0; i < hold * 10; i++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(100);
    }
}

/* Case 1: each column a smoothed line crosses holds partly lit pixels and sums to about 255. */
static void smooth_lines(void)
{
    int x, y, bad = 0, total = 0, fx = 0, fy = 0, partial = 0;

    begin(1, "GL_LINE_SMOOTH, slope 1/4");
    glEnable(GL_LINE_SMOOTH);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_LINES);
    for (y = 0; y < 3; y++) {
        glVertex2f(16.0f, 20.0f + y * 80);
        glVertex2f(240.0f, 20.0f + y * 80 + 56);
    }
    glEnd();
    glDisable(GL_LINE_SMOOTH);
    glDisable(GL_BLEND);
    read_back();
    for (y = 0; y < 3; y++)
        for (x = 32; x < 224; x++) {
            int sum = 0, r;

            for (r = 10 + y * 80; r < 10 + y * 80 + 76; r++) {
                const int v = px(x, r)[0];
                sum += v;
                partial += (v > 16 && v < 240);
            }
            total++;
            if ((sum < 180 || sum > 340) && !bad++)
                fx = x, fy = 10 + y * 80;
        }
    if (!partial && !bad++)
        fx = 32, fy = 40;
    verdict(bad, total, fx, fy, partial ? "a column's sum off one line width" : "no partly lit pixel");
}

/* Case 2: a smoothed triangle has partly lit pixels on its slanted edges and is lit inside. */
static void smooth_polygon(void)
{
    int x, y, partial = 0, bad = 0;

    begin(2, "GL_POLYGON_SMOOTH");
    glEnable(GL_POLYGON_SMOOTH);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_TRIANGLES);
    glVertex2f(30.3f, 20.1f);
    glVertex2f(220.7f, 50.4f);
    glVertex2f(90.2f, 230.6f);
    glEnd();
    glDisable(GL_POLYGON_SMOOTH);
    glDisable(GL_BLEND);
    read_back();
    for (y = 0; y < SIDE; y++)
        for (x = 0; x < SIDE; x++) {
            const int v = px(x, y)[0];
            partial += (v > 16 && v < 240);
        }
    if (px(110, 100)[0] < 240)
        bad++;
    verdict(bad || partial < 50, 1, 110, 100, bad ? "the inside is not lit" : "too few partly lit edge pixels");
}

static int bitmap_bit(int r, int b)
{
    return (r * 7 + b * 3) % 5 < 2;
}

/* Case 3: glBitmap at (40, 40) in red. */
static void bitmap(void)
{
    GLubyte bm[32 * 4];
    int     r, b, bad = 0, fx = 0, fy = 0;

    begin(3, "glBitmap 32x32 at (40, 40)");
    memset(bm, 0, sizeof(bm));
    for (r = 0; r < 32; r++)
        for (b = 0; b < 32; b++)
            if (bitmap_bit(r, b))
                bm[r * 4 + b / 8] |= 0x80 >> (b % 8);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_LSB_FIRST, GL_FALSE);
    glColor3f(1, 0, 0);
    glRasterPos2i(40, 40);
    glBitmap(32, 32, 0, 0, 0, 0, bm);
    read_back();
    for (r = 0; r < 32; r++)
        for (b = 0; b < 32; b++) {
            const BYTE *p = px(40 + b, 40 + r);
            const int   on = p[0] > 128 && p[1] < 128 && p[2] < 128, off = p[0] < 128 && p[1] < 128 && p[2] < 128;

            if ((bitmap_bit(r, b) ? !on : !off) && !bad++)
                fx = 40 + b, fy = 40 + r;
        }
    verdict(bad, 32 * 32, fx, fy, "bit and pixel disagree");
}

static int stipple_bit(int r, int b)
{
    return (r + b) % 3 == 0;
}

/* Case 4: a stippled rectangle; the pattern repeats from the window's bottom left. */
static void polygon_stipple(void)
{
    GLubyte pattern[128];
    int     r, b, x, y, bad = 0, fx = 0, fy = 0;

    begin(4, "glPolygonStipple");
    memset(pattern, 0, sizeof(pattern));
    for (r = 0; r < 32; r++)
        for (b = 0; b < 32; b++)
            if (stipple_bit(r, b))
                pattern[r * 4 + b / 8] |= 0x80 >> (b % 8);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPolygonStipple(pattern);
    glEnable(GL_POLYGON_STIPPLE);
    glColor3f(1, 1, 1);
    glRecti(32, 32, 96, 96);
    glDisable(GL_POLYGON_STIPPLE);
    read_back();
    for (y = 32; y < 96; y++)
        for (x = 32; x < 96; x++) {
            const int on = px(x, y)[0] > 128;

            if (on != stipple_bit(y % 32, x % 32) && !bad++)
                fx = x, fy = y;
        }
    verdict(bad, 64 * 64, fx, fy, "stipple bit and pixel disagree");
}

/* Case 5: a stippled line, factor 2, F0F0h: pixel i of the line lit when bit (i / 2) % 16 of the pattern is. */
static void line_stipple(void)
{
    int x, bad = 0, fx = 0;

    begin(5, "glLineStipple 2, F0F0h");
    glLineStipple(2, 0xf0f0);
    glEnable(GL_LINE_STIPPLE);
    glColor3f(1, 1, 1);
    glBegin(GL_LINES);
    glVertex2f(16.5f, 100.5f);
    glVertex2f(239.5f, 100.5f);
    glEnd();
    glDisable(GL_LINE_STIPPLE);
    read_back();
    for (x = 16; x < 239; x++) {
        const int on = px(x, 100)[0] > 128, want = (0xf0f0 >> (((x - 16) / 2) % 16)) & 1;

        if (on != want && !bad++)
            fx = x;
    }
    verdict(bad, 223, fx, 100, "pattern bit and pixel disagree");
}

/* Case 6: XOR of yellow over red leaves green. */
static void logic_op(void)
{
    int x, y, bad = 0, fx = 0, fy = 0;

    begin(6, "glLogicOp XOR");
    glColor3f(1, 0, 0);
    glRecti(40, 40, 120, 120);
    glEnable(GL_COLOR_LOGIC_OP);
    glLogicOp(GL_XOR);
    glColor3f(1, 1, 0);
    glRecti(80, 80, 160, 160);
    glDisable(GL_COLOR_LOGIC_OP);
    read_back();
    for (y = 40; y < 160; y++)
        for (x = 40; x < 160; x++) {
            const BYTE *p   = px(x, y);
            const int   red = x < 120 && y < 120, yellow = x >= 80 && y >= 80;
            const int   wr = red != yellow, wg = yellow;

            if (((p[0] > 128) != wr || (p[1] > 128) != wg || p[2] > 128) && !bad++)
                fx = x, fy = y;
        }
    verdict(bad, 120 * 120, fx, fy, "not the XOR");
}

/* The desktop at 640x480 in 32 bits a pixel, else 16, until the probe exits: an ICD gives no context on an 8-bit
   desktop (Windows 98's default), and the generic one would stand in for it. */
static int desktop_depth(void)
{
    static const DWORD depths[] = { 32, 16 };
    DEVMODEA           mode;
    int                i;

    for (i = 0; i < 2; i++) {
        ZeroMemory(&mode, sizeof(mode));
        mode.dmSize       = sizeof(mode);
        mode.dmPelsWidth  = 640;
        mode.dmPelsHeight = 480;
        mode.dmBitsPerPel = depths[i];
        mode.dmFields     = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
        if (ChangeDisplaySettingsA(&mode, CDS_FULLSCREEN) == DISP_CHANGE_SUCCESSFUL)
            return (int) depths[i];
    }
    return GetDeviceCaps(GetDC(NULL), BITSPIXEL);
}

void __stdcall start(void)
{
    PIXELFORMATDESCRIPTOR pfd;
    WNDCLASSA             cls;
    HWND                  window;
    HGLRC                 rc;
    char                 *cmd = GetCommandLineA(), path[128], *p = path;
    int                   format;

    while (*cmd && *cmd != ' ')
        cmd++;
    while (*cmd == ' ')
        cmd++;
    while (*cmd && *cmd != ' ' && p < path + sizeof(path) - 1)
        *p++ = *cmd++;
    *p = 0;
    while (*cmd == ' ')
        cmd++;
    while (*cmd >= '0' && *cmd <= '9')
        hold = hold * 10 + *cmd++ - '0';
    if (!hold)
        hold = 1;
    lstrcpyA(dir, path);
    for (p = dir + lstrlenA(dir); p > dir && p[-1] != '\\' && p[-1] != ':'; p--)
        ;
    *p  = 0;
    out = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_FLAG_WRITE_THROUGH, NULL);
    say("desktop %d bits a pixel\r\n", desktop_depth());

    ZeroMemory(&cls, sizeof(cls));
    cls.style         = CS_OWNDC;
    cls.lpfnWndProc   = DefWindowProcA;
    cls.hInstance     = GetModuleHandleA(NULL);
    cls.lpszClassName = "glstate";
    RegisterClassA(&cls);
    window = CreateWindowExA(WS_EX_TOPMOST, "glstate", "glstate", WS_POPUP | WS_VISIBLE, 0, 0, SIDE, SIDE, NULL, NULL,
                             GetModuleHandleA(NULL), NULL);
    dc = GetDC(window);
    ZeroMemory(&pfd, sizeof(pfd));
    pfd.nSize      = sizeof(pfd);
    pfd.nVersion   = 1;
    pfd.dwFlags    = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.iLayerType = PFD_MAIN_PLANE;
    format         = ChoosePixelFormat(dc, &pfd);
    SetPixelFormat(dc, format, &pfd);
    DescribePixelFormat(dc, format, sizeof(pfd), &pfd);
    rc = wglCreateContext(dc);
    if (!rc || !wglMakeCurrent(dc, rc)) {
        say("pixel format %d, no context\r\n", format);
        CloseHandle(out);
        ExitProcess(1);
    }
    say("pixel format %d: flags %08lx, colour %d bits (%d %d %d %d); %s; %s; %s\r\n", format, pfd.dwFlags,
        pfd.cColorBits, pfd.cRedBits, pfd.cGreenBits, pfd.cBlueBits, pfd.cAlphaBits, glGetString(GL_VENDOR),
        glGetString(GL_RENDERER), glGetString(GL_VERSION));
    if (pfd.dwFlags & PFD_GENERIC_FORMAT)
        say("generic (software) format: not ATI's driver\r\n");

    glViewport(0, 0, SIDE, SIDE);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, SIDE, 0, SIDE, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_DITHER);
    glDrawBuffer(GL_BACK);

    smooth_lines();
    smooth_polygon();
    bitmap();
    polygon_stipple();
    line_stipple();
    logic_op();

    say("done, %d failed\r\n", failures);
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(rc);
    CloseHandle(out);
    ChangeDisplaySettingsA(NULL, 0);
    ExitProcess(failures != 0);
}
