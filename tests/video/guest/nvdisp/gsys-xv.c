/* SPDX-License-Identifier: GPL-2.0-or-later */
/* gsys-xv: one YUY2 picture through an Xv overlay adaptor (gap V4 on Linux; NVIDIA's 71.86 X driver on the TNT has
   "NV04 Video Overlay"). The picture is gsys-ovl's 128x96 source (stripes, a hard edge both ways, colour bars),
   shown in a window at (64,64). NVIDIA's resource manager turns the PVIDEO filters on and sets a buffer's OFFSET
   bit 5 for a source that starts half a line down; the emulator's screen and NV4_TRACE show what the chip did.

   gsys-xv ADAPTOR SRC_Y SRC_H DST_W DST_H: ADAPTOR is part of the adaptor's name. Prints "ready" once the image is
   up, then keeps it there until killed. Xlib and Xv are declared here, so it builds without their headers:
   gcc -O -o gsys-xv gsys-xv.c /usr/lib/libXv.so.1 /usr/lib/libX11.so.6 (the Linux job builds it in the guest). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { char depth; unsigned long visual_id; } XvFormat;
typedef struct { unsigned long base_id, num_ports; char type; char *name; unsigned long num_formats; XvFormat *formats;
                 unsigned long num_adaptors; } XvAdaptorInfo;
typedef struct { int id, width, height, data_size, num_planes; int *pitches, *offsets; char *data; char *obdata; } XvImage;
typedef struct { long pad[24]; } XEvent;
typedef void Display;
Display *XOpenDisplay(const char *);
unsigned long XDefaultRootWindow(Display *);
unsigned long XCreateSimpleWindow(Display *, unsigned long, int, int, unsigned, unsigned, unsigned, unsigned long,
                                  unsigned long);
int XMapRaised(Display *, unsigned long), XSync(Display *, int), XStoreName(Display *, unsigned long, const char *);
int XSelectInput(Display *, unsigned long, long), XWindowEvent(Display *, unsigned long, long, XEvent *);
void *XCreateGC(Display *, unsigned long, unsigned long, void *);
int XvQueryAdaptors(Display *, unsigned long, unsigned *, XvAdaptorInfo **);
int XvGrabPort(Display *, unsigned long, unsigned long);
XvImage *XvCreateImage(Display *, unsigned long, int, char *, int, int);
int XvPutImage(Display *, unsigned long, unsigned long, void *, XvImage *, int, int, unsigned, unsigned, int, int,
               unsigned, unsigned);

enum { W = 128, H = 96, EXPOSURE = 1L << 15 };

static const unsigned char bars[8][3] = { { 235, 128, 128 }, { 210, 16, 146 }, { 170, 166, 16 }, { 145, 54, 34 },
                                          { 106, 202, 222 }, { 81, 90, 240 },  { 41, 240, 110 }, { 16, 128, 128 } };

/* The same texels as gsys-ovl.c. */
static void texel(int x, int y, unsigned char yuv[3])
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

int main(int argc, char **argv)
{
    Display       *d = XOpenDisplay(0);
    XvAdaptorInfo *ad;
    XvImage       *im;
    XEvent         ev;
    unsigned       n = 0, i;
    unsigned long  win, port = 0, k;
    int            x, y, src_y, src_h, dst_w, dst_h;
    void          *gc;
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
    im = port ? XvCreateImage(d, port, 0x32595559, 0, W, H) : 0;
    if (!im) {
        printf("gsys-xv: no port or no YUY2 image on %s\n", ad[i].name);
        return 1;
    }
    im->data = calloc(1, im->data_size);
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
    XvPutImage(d, port, win, gc, im, 0, src_y, W, src_h, 0, 0, dst_w, dst_h);
    XSync(d, 0);
    printf("gsys-xv: %s port %lu, pitch %d, source 0,%d %dx%d, window 64,64 %dx%d\nready\n", ad[i].name, port,
           im->pitches[0], src_y, W, src_h, dst_w, dst_h);
    fflush(stdout);
    for (;;)
        pause();
}
