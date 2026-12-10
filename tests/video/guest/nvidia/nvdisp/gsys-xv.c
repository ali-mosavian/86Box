/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          gsys-xv: one YUY2 or YV12 picture through an Xv overlay
 *          adaptor (gap V4 on Linux; NVIDIA's 71.86 X driver on the TNT
 *          has "NV04 Video Overlay"). The picture is gsys-ovl's 128x96
 *          source (stripes, a hard edge both ways, colour bars), shown in
 *          a window at (64,64). NVIDIA's resource manager turns the
 *          PVIDEO filters on and sets a buffer's OFFSET bit 5 for a
 *          source that starts half a line down; the emulator's screen and
 *          NV4_TRACE show what the chip did.
 *
 *          gsys-xv ADAPTOR SRC_Y SRC_H DST_W DST_H [YV12]
 *          [ATTRIBUTE=VALUE]: ADAPTOR is part of the adaptor's name; YV12
 *          the planar format (its chroma per 2x2 block) in place of YUY2,
 *          which shows whether the driver gives the GeForce's PVIDEO a
 *          planar buffer (FORMAT bit 0, UVPLANE 8800h) or packs it;
 *          ATTRIBUTE a port attribute set first if the port has it
 *          (XV_ITURBT_709=1: the BT.709 matrix, PVIDEO FORMAT bit 24 on
 *          the GeForce). Prints "ready" once the image is up, then keeps
 *          it there until killed. Xlib and Xv are declared here, so it
 *          builds without their headers: gcc -O -o gsys-xv gsys-xv.c
 *          /usr/lib/libXv.so.1 /usr/lib/libX11.so.6 (the Linux job builds
 *          it in the guest).
 *
 *          gsys-xv settle: returns once the screen shows what was drawn,
 *          for the job's shots. With X up, a GetImage of one root pixel
 *          makes the X driver finish its drawing first; then three
 *          vertical retraces start (port 3DAh bit 3, as root), so the
 *          frame scanned between the second and third began after the
 *          drawing. A mode or VT switch can hold the first retrace back
 *          by up to a frame of 2048 lines (a VT written below the current
 *          line).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/io.h>

typedef struct {
    char          depth;
    unsigned long visual_id;
} XvFormat;
typedef struct {
    unsigned long base_id, num_ports;
    char          type;
    char         *name;
    unsigned long num_formats;
    XvFormat     *formats;
    unsigned long num_adaptors;
} XvAdaptorInfo;
typedef struct {
    int   id, width, height, data_size, num_planes;
    int  *pitches, *offsets;
    char *data;
    char *obdata;
} XvImage;
typedef struct {
    int   flags, min_value, max_value;
    char *name;
} XvAttribute;
typedef struct {
    long pad[24];
} XEvent;
typedef void  Display;
Display      *XOpenDisplay(const char *);
unsigned long XDefaultRootWindow(Display *);
unsigned long XCreateSimpleWindow(Display *, unsigned long, int, int, unsigned, unsigned, unsigned, unsigned long,
                                  unsigned long);
int           XMapRaised(Display *, unsigned long), XSync(Display *, int), XStoreName(Display *, unsigned long, const char *);
int           XSelectInput(Display *, unsigned long, long), XWindowEvent(Display *, unsigned long, long, XEvent *);
void         *XGetImage(Display *, unsigned long, int, int, unsigned, unsigned, unsigned long, int);
void         *XCreateGC(Display *, unsigned long, unsigned long, void *);
int           XvQueryAdaptors(Display *, unsigned long, unsigned *, XvAdaptorInfo **);
int           XvGrabPort(Display *, unsigned long, unsigned long);
XvImage      *XvCreateImage(Display *, unsigned long, int, char *, int, int);
XvAttribute  *XvQueryPortAttributes(Display *, unsigned long, int *);
unsigned long XInternAtom(Display *, const char *, int);
int           XvSetPortAttribute(Display *, unsigned long, unsigned long, int);
int           XvPutImage(Display *, unsigned long, unsigned long, void *, XvImage *, int, int, unsigned, unsigned, int, int,
                         unsigned, unsigned);

enum { W        = 128,
       H        = 96,
       EXPOSURE = 1L << 15,
       YUY2     = 0x32595559,
       YV12     = 0x32315659 };

static const unsigned char bars[8][3] = {
    { 235, 128, 128 },
    { 210, 16,  146 },
    { 170, 166, 16  },
    { 145, 54,  34  },
    { 106, 202, 222 },
    { 81,  90,  240 },
    { 41,  240, 110 },
    { 16,  128, 128 }
};

/* The same texels as gsys-ovl.c. */
static void
texel(int x, int y, unsigned char yuv[3])
{
    unsigned char l = 128;
    yuv[1] = yuv[2] = 128;
    if (y >= 88) {
        memcpy(yuv, bars[x / 16], 3);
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

/* YUY2: Y0 U Y1 V, each pair's chroma the mean of its two texels. */
static void
fill_packed(XvImage *im)
{
    int x, y;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x += 2) {
            unsigned char a[3], b[3], *p = (unsigned char *) im->data + im->offsets[0] + y * im->pitches[0] + 2 * x;
            texel(x, y, a);
            texel(x + 1, y, b);
            p[0] = a[0];
            p[1] = (a[1] + b[1]) / 2;
            p[2] = b[0];
            p[3] = (a[2] + b[2]) / 2;
        }
}

/* YV12: the Y plane, then V and U at half size each way, each the mean of its 2x2 block. */
static void
fill_planar(XvImage *im)
{
    int           x, y, i, c[2];
    unsigned char t[3];
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            texel(x, y, t);
            im->data[im->offsets[0] + y * im->pitches[0] + x] = (char) t[0];
        }
    for (y = 0; y < H; y += 2)
        for (x = 0; x < W; x += 2) {
            c[0] = c[1] = 0;
            for (i = 0; i < 4; i++) {
                texel(x + (i & 1), y + (i >> 1), t);
                c[0] += t[2];
                c[1] += t[1];
            }
            im->data[im->offsets[1] + y / 2 * im->pitches[1] + x / 2] = (char) (c[0] / 4);
            im->data[im->offsets[2] + y / 2 * im->pitches[2] + x / 2] = (char) (c[1] / 4);
        }
}

/* Waits for vertical retrace to start on port 3DAh: 0 once it has, 1 if it did not within a few million reads. */
static int
retrace(void)
{
    long n;
    for (n = 0; n < 4000000 && (inb(0x3da) & 8); n++)
        ;
    for (; n < 8000000; n++)
        if (inb(0x3da) & 8)
            return 0;
    return 1;
}

static int
settle(Display *d)
{
    int i;
    if (d && !XGetImage(d, XDefaultRootWindow(d), 0, 0, 1, 1, ~0UL, 2))
        printf("gsys-xv settle: GetImage failed\n");
    if (ioperm(0x3da, 1, 1)) {
        printf("gsys-xv settle: no access to port 3DAh\n");
        return 1;
    }
    for (i = 0; i < 3; i++)
        if (retrace()) {
            printf("gsys-xv settle: no vertical retrace on port 3DAh\n");
            return 1;
        }
    return 0;
}

int
main(int argc, char **argv)
{
    Display       *d = XOpenDisplay(0);
    XvAdaptorInfo *ad;
    XvImage       *im;
    XEvent         ev;
    unsigned       n = 0, i;
    unsigned long  win, port = 0, k;
    int            src_y, src_h, dst_w, dst_h, na = 0, a, arg, fourcc = YUY2;
    void          *gc;
    if (argc == 2 && !strcmp(argv[1], "settle"))
        return settle(d);
    if (argc < 6 || !d || XvQueryAdaptors(d, XDefaultRootWindow(d), &n, &ad)) {
        printf("gsys-xv: no display or no Xv\n");
        return 1;
    }
    src_y = atoi(argv[2]);
    src_h = atoi(argv[3]);
    dst_w = atoi(argv[4]);
    dst_h = atoi(argv[5]);
    for (i = 0; i < n && !strstr(ad[i].name, argv[1]); i++)
        ;
    if (i == n) {
        printf("gsys-xv: no adaptor %s\n", argv[1]);
        return 1;
    }
    win = XCreateSimpleWindow(d, XDefaultRootWindow(d), 64, 64, dst_w, dst_h, 0, 0, 0);
    XStoreName(d, win, "gsys-xv");
    XSelectInput(d, win, EXPOSURE);
    XMapRaised(d, win);
    XWindowEvent(d, win, EXPOSURE, &ev);
    gc = XCreateGC(d, win, 0, 0);
    for (k = 0; k < ad[i].num_ports && !port; k++)
        if (!XvGrabPort(d, ad[i].base_id + k, 0))
            port = ad[i].base_id + k;
    for (arg = 6; arg < argc; arg++)
        if (!strcmp(argv[arg], "YV12"))
            fourcc = YV12;
    im = port ? XvCreateImage(d, port, fourcc, 0, W, H) : 0;
    if (!im) {
        printf("gsys-xv: no port or no %s image on %s\n", fourcc == YV12 ? "YV12" : "YUY2", ad[i].name);
        return 1;
    }
    for (arg = 6; arg < argc; arg++) {
        XvAttribute *at;
        char        *eq = strchr(argv[arg], '=');
        if (!eq)
            continue;
        at  = XvQueryPortAttributes(d, port, &na);
        *eq = 0;
        for (a = 0; a < na && strcmp(at[a].name, argv[arg]); a++)
            ;
        if (a == na)
            printf("gsys-xv: no attribute %s\n", argv[arg]);
        else
            printf("gsys-xv: %s=%d: %d\n", argv[arg], atoi(eq + 1),
                   XvSetPortAttribute(d, port, XInternAtom(d, argv[arg], 0), atoi(eq + 1)));
    }
    im->data = calloc(1, im->data_size);
    if (fourcc == YV12)
        fill_planar(im);
    else
        fill_packed(im);
    XvPutImage(d, port, win, gc, im, 0, src_y, W, src_h, 0, 0, dst_w, dst_h);
    XSync(d, 0);
    printf("gsys-xv: %s port %lu, %s, pitch %d, source 0,%d %dx%d, window 64,64 %dx%d\nready\n", ad[i].name, port,
           fourcc == YV12 ? "YV12" : "YUY2", im->pitches[0], src_y, W, src_h, dst_w, dst_h);
    fflush(stdout);
    for (;;)
        pause();
}
