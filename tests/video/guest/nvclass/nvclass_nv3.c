/* SPDX-License-Identifier: GPL-2.0-or-later */
/* RIVA 128 (NV3) front end and class scripts, for NVIDIA's 3.37 driver on Windows 95/98 and the 3.43 driver Windows
   XP ships. Their RM (nv3rm.vxd, the nv3.sys miniport) keeps
   the NV1 object model: objects live in a PIO channel (class 6Ah) and are joined by patchcord objects (0Eh image,
   33h ROP, 46h zeta) whose handles go into one object's output slot (200h) and another's input slots (204h and
   up), the way nv3ogl.dll and nv3dd32.dll wire theirs. The RM programs PGRAPH once a patch runs from a source to a
   surface. Class numbers are the RM's (1Eh rectangle, 3Eh surface, 48h Direct3D 5), not PGRAPH's.

   NOTIFY (104h) arms an object whose patch is complete; when its next drawing method completes, the RM writes the
   16-byte notifier with the status byte (0Fh) last, 0 for success. A sync draws an empty rectangle with NOTIFY on
   a rectangle of its own patch, after everything sent before it, as nv3ogl does.

   RM calls go to the VxD with DeviceIoControl code 15h, as nv3ogl makes them, else through nv3api.dll. On Windows
   2000/XP, nv3.dll takes them as ExtEscape 7022h-7029h and passes the same blocks to nv3.sys as IOCTL
   8000_2000h | function << 16 (the selector words are not used there). */
#include <windows.h>
#include "nvclass.h"

enum { FN_FREE = 0, FN_ROOT = 1, FN_MEMORY = 2, FN_CTXDMA = 3, FN_CHANNEL_PIO = 4, FN_OBJECT = 5, FN_DEVICE = 6 };

#define H_DEVICE 0x4E0D0001u
#define H_FB     0x4E0D0002u
#define H_FBDMA  0x4E0D0003u
#define H_NOTIFY 0x4E0D0004u
#define H_CHAN   0x4E0D0100u
#define H_OBJ    0x4E100000u /* objects and patchcords: H_OBJ plus a running number */

#define TEST_BYTES (1024u * 1024)
#define SYNC_SUBC  7
#define MAX_CASE_OBJECTS 48

typedef ULONG(__stdcall *nvio_t)(ULONG fn, void *params);

/* nv3.dll's escape and block size for each function above. */
static const struct {
    u16 code, size;
} escapes[] = { { 0x7029, 0x10 }, { 0x7022, 0x0C }, { 0x7027, 0x28 }, { 0x7024, 0x24 },
                { 0x7025, 0x24 }, { 0x7028, 0x14 }, { 0x7023, 0x14 } };

static HANDLE       vxd = INVALID_HANDLE_VALUE;
static nvio_t       nvio;
static HDC          hdc;
static u32          client, chan_handle, flat_ds, test_off, next_object;
static volatile u8 *chan;
static int          stalled;
static u32          bound[8];
static unsigned     next_subc;
static u32          sync_rect;
static u32          case_objects[MAX_CASE_OBJECTS];
static unsigned     case_count;

/* ---- RM calls ---- */

static u32 data_selector(void)
{
    u16 ds;
    __asm__ volatile("movw %%ds, %0" : "=r"(ds));
    return ds;
}

static u32 call(u32 fn, u32 *block, unsigned status_word)
{
    block[status_word] = NVC_NO_CALL;
    if (vxd != INVALID_HANDLE_VALUE) {
        struct {
            u32   fn;
            void *params;
        } io = { fn, block };
        DWORD ret = 0;
        DeviceIoControl(vxd, 0x15, &io, sizeof(io), NULL, 0, &ret, NULL);
    } else if (nvio) {
        nvio(fn, block);
    } else if (ExtEscape(hdc, escapes[fn].code, escapes[fn].size, (LPCSTR) block, escapes[fn].size, (LPSTR) block)
               <= 0) {
        return NVC_NO_CALL;
    }
    return block[status_word];
}

static u32 rm_free(u32 parent, u32 handle)
{
    u32 b[4] = { client, parent, handle, 0 };
    return call(FN_FREE, b, 3);
}

static u32 rm_object(u32 handle, u32 cls)
{
    u32 b[5] = { client, chan_handle, handle, cls, 0 };
    return call(FN_OBJECT, b, 4);
}

static u32 ctxdma(u32 handle, u32 flags, volatile void *base, u32 limit)
{
    u32 b[9] = { client, handle, 0x02, flags, (u32) (UINT_PTR) base, flat_ds, limit, 0, 0 };
    return call(FN_CTXDMA, b, 8);
}

/* ---- the PIO channel: subchannel s at +2000h * s, the free FIFO bytes in the word at +10h ---- */

static void pio_write(nvc *n, unsigned subc, u32 mthd, const u32 *data, unsigned count)
{
    volatile u8 *w    = chan + subc * 0x2000;
    u32          free = 0, start;
    unsigned     i;
    if (n->skipping || n->dead || n->case_lost)
        return;
    for (i = 0; i < count && !stalled; i++) {
        if (free < 4) {
            start = plat_ms();
            while ((free = *(volatile u16 *) (w + 0x10)) < 4) {
                if (plat_ms() - start > n->timeout_ms) {
                    stalled = 1;
                    nvc_log(n, "  PIO FIFO took nothing for %u ms (free %u bytes)", n->timeout_ms, free);
                    return;
                }
                plat_pause();
            }
        }
        *(volatile u32 *) (w + mthd + 4 * i) = data[i];
        free -= 4;
    }
}

static u32 open_channel(nvc *n);

static u32 fe_alloc(nvc *n, u32 handle, u32 cls)
{
    (void) n;
    return rm_object(handle, cls);
}

static u32 fe_free(nvc *n, u32 handle)
{
    (void) n;
    return rm_free(chan_handle, handle);
}

static void fe_methods(nvc *n, unsigned subc, u32 mthd, const u32 *data, unsigned count)
{
    pio_write(n, subc, mthd, data, count);
}

static int fe_kick(nvc *n)
{
    (void) n;
    return stalled ? -1 : 0;
}

/* Freeing the stuck channel makes the RM drop what it still holds of it, so a fresh channel runs. On XP the free
   can take the guest down; the boot then ends inside this case and the next one resumes after it. */
static int fe_reopen(nvc *n)
{
    u32 status;
    nvc_log(n, "  freeing channel %08X", chan_handle);
    status = rm_free(H_DEVICE, chan_handle);
    nvc_log(n, "  free channel: RM status %08X; opening %08X", status, chan_handle + 1);
    chan_handle++;
    return open_channel(n) ? -1 : 0;
}

static const nvc_rm rm = { "nv3-vxd", fe_alloc, fe_free, fe_methods, fe_kick, fe_reopen };

/* ---- objects, patchcords and methods ---- */

/* Allocates an object of class `cls`; it is freed at the end of the case unless `keep`. 0 when the RM refuses. */
static u32 object(nvc *n, u32 cls, int keep)
{
    u32 h, status;
    if (n->skipping || n->dead) {
        n->case_refused = 1;
        return 0;
    }
    h      = H_OBJ + next_object++;
    status = rm_object(h, cls);
    nvc_log(n, "  object %08X class %02Xh: RM status %08X", h, cls, status);
    if (status) {
        n->case_refused = 1;
        return 0;
    }
    if (!keep && case_count < MAX_CASE_OBJECTS)
        case_objects[case_count++] = h;
    return h;
}

static void free_case_objects(nvc *n)
{
    unsigned s;
    while (case_count) {
        u32 h = case_objects[--case_count];
        for (s = 0; s < 8; s++)
            if (bound[s] == h)
                bound[s] = 0;
        rm_free(chan_handle, h);
    }
    (void) n;
}

static unsigned subc_of(nvc *n, u32 h)
{
    unsigned s;
    for (s = 0; s < 8; s++)
        if (bound[s] == h)
            return s;
    s        = h == sync_rect ? SYNC_SUBC : next_subc++ % SYNC_SUBC;
    bound[s] = h;
    pio_write(n, s, 0, &h, 1);
    return s;
}

static void m(nvc *n, u32 h, u32 mthd, u32 data)
{
    if (h)
        pio_write(n, subc_of(n, h), mthd, &data, 1);
}

/* Data into a window of methods (400h to 47Fh for most classes), restarting at its start every `window` words. */
static void m_data(nvc *n, u32 h, u32 base, unsigned window, const u32 *data, unsigned count)
{
    while (h && count) {
        unsigned k = count < window ? count : window;
        pio_write(n, subc_of(n, h), base, data, k);
        data += k;
        count -= k;
    }
}

/* Joins `from`'s output (200h) to input slot `slot` of `to` through a new patchcord of class `cord`. */
static void link(nvc *n, u32 from, u32 to, u32 slot, u32 cord)
{
    u32 c;
    if (!from || !to)
        return;
    c = object(n, cord, 0);
    if (!c)
        return;
    m(n, from, 0x200, c);
    m(n, to, slot, c);
}

static u32 nv3_format(u32 fmt)
{
    switch (fmt) {
        case NVC_S_Y8: return 0x01010000u;
        case NVC_S_Y16: return 0x01010001u;
        case NVC_S_X8R8G8B8: return 0x00000001u;
        default: return 0x01000000u;
    }
}

/* An image-in-memory surface (3Eh) over a target, as nv3dd32 programs its primary surface. */
static u32 surface(nvc *n, const nvc_target *t)
{
    u32 s = object(n, 0x3E, 0);
    m(n, s, 0x304, H_FBDMA);
    m(n, s, 0x300, nv3_format(t->fmt));
    m(n, s, 0x308, t->pitch);
    m(n, s, 0x30C, test_off + t->offset);
    return s;
}

static u32 xy16(int x, int y)
{
    return ((u32) y << 16) | ((u32) x & 0xFFFF);
}

/* ---- sync ---- */

static int sync_objects(nvc *n)
{
    u32 s, cord;
    sync_rect = object(n, 0x1E, 1);
    s         = object(n, 0x3E, 1);
    cord      = object(n, 0x0E, 1);
    if (!sync_rect || !s || !cord)
        return -1;
    m(n, s, 0x304, H_FBDMA);
    m(n, s, 0x300, 0x00000001u);
    m(n, s, 0x308, 64);
    m(n, s, 0x30C, test_off + TEST_BYTES - 4096);
    m(n, sync_rect, 0x200, cord);
    m(n, s, 0x204, cord);
    m(n, sync_rect, 0x100, H_NOTIFY);
    m(n, sync_rect, 0x300, 1);
    return 0;
}

/* Draws an empty rectangle with NOTIFY on the sync rectangle: 0 done, the notifier status, or -1 when nothing came. */
static int notify(nvc *n)
{
    volatile u8 *b = n->notify.cpu;
    u32          start;
    b[14] = 0xFF;
    b[15] = 0xFF;
    m(n, sync_rect, 0x104, 0);
    m(n, sync_rect, 0x304, 0);
    m(n, sync_rect, 0x400, 0);
    m(n, sync_rect, 0x404, 0);
    if (stalled)
        return -1;
    start = plat_ms();
    while (plat_ms() - start < n->timeout_ms) {
        if (b[15] != 0xFF)
            return b[15] ? (int) ((u32) b[15] << 8 | b[14]) : 0;
        plat_pause();
    }
    return -1;
}

/* After a missing notify: a second sync, then a fresh channel and sync objects. When the fresh channel does not
   notify either, the chip takes no more work from this boot and the run ends; the runner resumes after this case
   on a fresh boot. */
static void recover(nvc *n)
{
    if (!stalled && notify(n) == 0)
        return;
    nvc_log(n, "  channel does not notify; opening a fresh one");
    n->generation++;
    if (!fe_reopen(n) && !sync_objects(n) && notify(n) == 0) {
        n->case_lost = 1;
        return;
    }
    nvc_log(n, "WEDGED after %s: a fresh channel does not notify either", n->case_id);
    n->dead = 1;
}

static int nv3_sync(nvc *n, const char *step)
{
    int result;
    if (n->skipping)
        return 0;
    if (n->dead)
        return -1;
    if (n->case_lost) {
        nvc_log(n, "  step %s: not run, the channel was lost earlier in this case", step);
        return -1;
    }
    result = notify(n);
    if (result == -1)
        nvc_log(n, "  step %s: STUCK (no notifier in %u ms)", step, n->timeout_ms);
    else if (result)
        nvc_log(n, "  step %s: notifier status %04X", step, (u32) result);
    else
        nvc_log(n, "  step %s: ok", step);
    if (result && (n->case_methods == 0 || result == -1))
        n->case_methods = result;
    if (result == -1)
        recover(n);
    return result;
}

static void end_case(nvc *n, nvc_target *t)
{
    nvc_case_end(n, t);
    free_case_objects(n);
}

static void skip_case(nvc *n, const char *why)
{
    nvc_case_skip(n, why);
    free_case_objects(n);
}

/* ---- the RM's verdict on every class number asked about ---- */

static void s_rm(nvc *n, int phase)
{
    /* After every number of the RM's own class table (01h-51h), NV4 and later numbers. */
    static const u8 later[] = { 0x54, 0x55, 0x56, 0x57, 0x5C, 0x5D, 0x5E, 0x5F, 0x61, 0x66,
                                0x67, 0x77, 0x79, 0x82, 0x85, 0x87, 0x88, 0x96, 0x9E };
    unsigned        i;
    if (phase)
        return;
    for (i = 1; i <= 0x51 + sizeof(later); i++) {
        u32 h = H_OBJ + next_object++, status, cls = i <= 0x51 ? i : later[i - 0x52];
        nvc_case_begin(n, "%02X-rm", cls);
        if (n->skipping || n->dead)
            continue;
        status = rm_object(h, cls);
        if (status) {
            char why[40];
            nvc_fmt(why, sizeof(why), "RM status %08X", status);
            n->case_refused = 1;
            nvc_case_skip(n, why);
        } else {
            nvc_log(n, "  allocated; free: RM status %08X", rm_free(chan_handle, h));
            nvc_case_end(n, 0);
        }
    }
}

/* ---- 2D ---- */

static const u32 colors[4] = { 0xF80000u, 0x00F800u, 0x0000F8u, 0x8040C0u };

/* Rectangles 1Eh: three rectangles of distinct colors. */
static void c_rect(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  r[3][4] = { { 2, 3, 12, 7 }, { 10, 8, 20, 11 }, { 30, 1, 9, 21 } };
    nvc_pipe          p;
    u32               s, o;
    unsigned          i;
    nvc_case_begin(n, "1E-rect-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x1E, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x300, 1);
    for (i = 0; i < 3; i++) {
        m(n, o, 0x304, colors[i]);
        m(n, o, 0x400, xy16(r[i][0], r[i][1]));
        m(n, o, 0x404, xy16(r[i][2], r[i][3]));
        nvc_ref_rect(&t, &p, r[i][0], r[i][1], r[i][2], r[i][3], 0xFF000000u | colors[i]);
    }
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Blit 1Fh from one surface to another. */
static void c_blit(nvc *n, u32 fmt)
{
    static nvc_target src, dst;
    u32               ss, sd, b, x, y;
    nvc_case_begin(n, "1F-blit-s%X", fmt);
    nvc_target_init(n, &src, fmt, 40, 24, 0);
    nvc_target_pattern(n, &src);
    nvc_target_init(n, &dst, fmt, 40, 24, 0);
    nvc_target_pattern(n, &dst);
    ss = surface(n, &src);
    sd = surface(n, &dst);
    b  = object(n, 0x1F, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, ss, b, 0x204, 0x0E);
    link(n, b, sd, 0x204, 0x0E);
    m(n, b, 0x300, xy16(2, 3));
    m(n, b, 0x304, xy16(20, 10));
    m(n, b, 0x308, xy16(12, 8));
    for (y = 0; y < 8; y++)
        for (x = 0; x < 12; x++)
            nvc_ref_raw(&dst, 20 + x, 10 + y, src.ref[(3 + y) * src.w + 2 + x]);
    nv3_sync(n, "draw");
    end_case(n, &dst);
}

static u32 image_pixel(unsigned i)
{
    return ((i * 8) & 0xF8) << 16 | ((i * 24) & 0xF8) << 8 | ((255 - i * 8) & 0xF8);
}

/* Image from CPU 21h: 8x4 X8R8G8B8 pixels, through a color-key stage (15h) when `key`. */
static void c_ifc(nvc *n, u32 fmt, int key)
{
    static nvc_target t;
    u32               s, o, op = 0, k = 0, data[32];
    unsigned          i;
    nvc_pipe          p;
    nvc_case_begin(n, "21-ifc-s%X%s", fmt, key ? "-key" : "");
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x21, 0);
    if (key) {
        op = object(n, 0x15, 0);
        k  = object(n, 0x17, 0);
    }
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    for (i = 0; i < 32; i++)
        data[i] = image_pixel(i);
    if (key) {
        data[5] = data[17] = data[30] = 0x00F800u;
        link(n, o, op, 0x204, 0x0E);
        link(n, k, op, 0x208, 0x0E);
        link(n, op, s, 0x204, 0x0E);
        m(n, k, 0x300, 0x00100001u);
        m(n, k, 0x304, 0xFF00F800u);
        p.key      = 1;
        p.key_argb = 0xFF00F800u;
    } else {
        link(n, o, s, 0x204, 0x0E);
    }
    m(n, o, 0x300, 1);
    m(n, o, 0x304, xy16(5, 4));
    m(n, o, 0x308, xy16(8, 4));
    m(n, o, 0x30C, xy16(8, 4));
    m_data(n, o, 0x400, 32, data, 32);
    for (i = 0; i < 32; i++)
        nvc_ref_plot(&t, &p, 5 + (int) (i % 8), 4 + (int) (i / 8), 0xFF000000u | data[i]);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Lines 1Ch: three LIN pairs (the second end point is not drawn). */
static void c_lin(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  l[3][4] = { { 2, 2, 37, 9 }, { 5, 20, 14, 1 }, { 30, 22, 3, 15 } };
    nvc_pipe          p;
    u32               s, o;
    unsigned          i;
    nvc_case_begin(n, "1C-lin-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x1C, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x300, 1);
    for (i = 0; i < 3; i++) {
        m(n, o, 0x304, colors[i]);
        m(n, o, 0x400, xy16(l[i][0], l[i][1]));
        m(n, o, 0x404, xy16(l[i][2], l[i][3]));
        nvc_ref_line(&t, &p, l[i][0], l[i][1], l[i][2], l[i][3], 0xFF000000u | colors[i]);
    }
    t.note = "Bresenham reference of the NV4 2D chapter";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Triangles 1Dh: two triangles from three points each (310h-318h). */
static void c_tri(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  v[2][6] = { { 2, 2, 30, 6, 8, 21 }, { 38, 3, 36, 23, 20, 18 } };
    nvc_pipe          p;
    u32               s, o;
    unsigned          i, j;
    nvc_case_begin(n, "1D-tri-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x1D, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x300, 1);
    for (i = 0; i < 2; i++) {
        m(n, o, 0x304, colors[i]);
        for (j = 0; j < 3; j++)
            m(n, o, 0x310 + 4 * j, xy16(v[i][2 * j], v[i][2 * j + 1]));
        nvc_ref_triangle(&t, &p, v[i], 0xFF000000u | colors[i]);
    }
    t.note = "top-left fill rule of the NV4 2D chapter";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* A pattern word in the other bit order: bit 7 of each byte for bit 0. */
static u32 mirror_bytes(u32 v)
{
    u32      r = 0;
    unsigned i;
    for (i = 0; i < 32; i++)
        r |= ((v >> i) & 1) << (i ^ 7);
    return r;
}

/* Rectangle through a ROP stage (13h) fed by a ROP (43h), the surface as destination and a pattern (18h), as
   nv3dd32 chains every 2D source: rop 204h, destination 208h, source 20Ch, pattern 210h. The pattern's monochrome
   format (304h) is 1 (CGA6, bit 7 leftmost), as the display driver sets its own, or 0 (LE, bit 0 leftmost). The RM
   keeps 304h in its own state, any value but 0 as CGA6, and writes it into the pattern's instance (CTX_SWITCH bit 8)
   when it builds the patch, so it goes in before the links. */
static void c_rop(nvc *n, u32 fmt, u32 rop, u32 mono)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, op, r, pat, bits = 0xAA55AA55u;
    nvc_case_begin(n, "13-rop-s%X-r%02X%s", fmt, rop, mono ? "" : "-le");
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    s   = surface(n, &t);
    o   = object(n, 0x1E, 0);
    op  = object(n, 0x13, 0);
    r   = object(n, 0x43, 0);
    pat = object(n, 0x18, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    m(n, pat, 0x300, 0x00100001u);
    m(n, pat, 0x304, mono);
    link(n, r, op, 0x204, 0x33);
    link(n, s, op, 0x208, 0x0E);
    link(n, o, op, 0x20C, 0x0E);
    link(n, pat, op, 0x210, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    m(n, r, 0x300, rop);
    m(n, pat, 0x308, 0);
    m(n, pat, 0x310, 0xFF0000F8u);
    m(n, pat, 0x314, 0xFFF80000u);
    m(n, pat, 0x318, bits);
    m(n, pat, 0x31C, bits);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 0x00F8F800u);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(30, 17));
    p.op           = 1;
    p.rop          = rop;
    p.pattern      = 1;
    p.pat_select   = 1;
    p.pat_bits[0]  = mono ? mirror_bytes(bits) : bits;
    p.pat_bits[1]  = p.pat_bits[0];
    p.pat_color[0] = 0xFF0000F8u;
    p.pat_color[1] = 0xFFF80000u;
    nvc_ref_rect(&t, &p, 4, 3, 30, 17, 0xFFF8F800u);
    t.note = mono ? "pattern bit order CGA6 (304h = 1)" : "pattern bit order LE (304h = 0)";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Rectangle through a clip stage (10h) and a clip rectangle (19h): clip 204h, image 208h as nv3ogl wires it. */
static void c_clip(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, op, c;
    nvc_case_begin(n, "10-clip-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    s  = surface(n, &t);
    o  = object(n, 0x1E, 0);
    op = object(n, 0x10, 0);
    c  = object(n, 0x19, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, c, op, 0x204, 0x0E);
    link(n, o, op, 0x208, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    m(n, c, 0x300, xy16(6, 5));
    m(n, c, 0x304, xy16(20, 12));
    m(n, o, 0x300, 1);
    m(n, o, 0x304, colors[3]);
    m(n, o, 0x400, xy16(0, 0));
    m(n, o, 0x404, xy16(40, 24));
    p.op   = 3;
    p.clip = 1;
    p.cx0  = 6;
    p.cy0  = 5;
    p.cx1  = 26;
    p.cy1  = 17;
    nvc_ref_rect(&t, &p, 0, 0, 40, 24, 0xFF000000u | colors[3]);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Scaled image from CPU 36h at 1:1: a 4x4 image at (6, 5), the point in 12.4 fixed point. */
static void c_sifc(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, data[16];
    unsigned          i;
    nvc_case_begin(n, "36-sifc-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x36, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    for (i = 0; i < 16; i++)
        data[i] = image_pixel(i * 2);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, xy16(4, 4));
    m(n, o, 0x308, 1u << 20);
    m(n, o, 0x30C, 1u << 20);
    m(n, o, 0x310, 0);
    m(n, o, 0x314, xy16(40, 24));
    m(n, o, 0x318, xy16(6 * 16, 5 * 16));
    m_data(n, o, 0x400, 32, data, 16);
    for (i = 0; i < 16; i++)
        nvc_ref_plot(&t, &p, 6 + (int) (i % 4), 5 + (int) (i / 4), 0xFF000000u | data[i]);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Scaled image from memory 37h at 1:1: an 8x6 X8R8G8B8 image in VRAM through the frame buffer DMA. The RM takes
   the image's DMA object at 304h, as for image to memory (25h); its 108h does nothing. */
static void c_sifm(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, img, data[48];
    unsigned          i;
    nvc_case_begin(n, "37-sifm-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    for (i = 0; i < 48; i++)
        data[i] = image_pixel(i);
    img = nvc_vram_alloc(n, sizeof(data), 256);
    nvc_vram_write(n, img, data, sizeof(data));
    s = surface(n, &t);
    o = object(n, 0x37, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, H_FBDMA);
    m(n, o, 0x308, 0);
    m(n, o, 0x30C, xy16(40, 24));
    m(n, o, 0x310, xy16(10, 6));
    m(n, o, 0x314, xy16(8, 6));
    m(n, o, 0x318, 1u << 20);
    m(n, o, 0x31C, 1u << 20);
    m(n, o, 0x400, xy16(8, 6));
    m(n, o, 0x404, 32);
    m(n, o, 0x408, test_off + img);
    m(n, o, 0x40C, 0);
    for (i = 0; i < 48; i++)
        nvc_ref_plot(&t, &p, 10 + (int) (i % 8), 6 + (int) (i / 8), 0xFF000000u | data[i]);
    t.note = "source point 0 taken as the first texel";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* GDI 4Bh, type A unclipped rectangles: X and W in the high halves. */
static void c_gdi(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o;
    nvc_case_begin(n, "4B-gdi-a-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x4B, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x300, 1);
    m(n, o, 0x3FC, colors[0]);
    m(n, o, 0x400, 3u << 16 | 2);
    m(n, o, 0x404, 10u << 16 | 6);
    m(n, o, 0x408, 20u << 16 | 9);
    m(n, o, 0x40C, 15u << 16 | 12);
    nvc_ref_rect(&t, &p, 3, 2, 10, 6, 0xFF000000u | colors[0]);
    nvc_ref_rect(&t, &p, 20, 9, 15, 12, 0xFF000000u | colors[0]);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Beta blend: an image through a blend stage (11h) with a beta (12h) of one half: beta 204h, destination 208h,
   source 20Ch, in the order of the ROP stage. The beta goes in through a beta patchcord (31h); with the other
   one-method class of the RM table, 06h, the RM leaves the stage unbuilt. */
static void c_blend(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, op, beta;
    nvc_case_begin(n, "11-blend-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    s    = surface(n, &t);
    o    = object(n, 0x1E, 0);
    op   = object(n, 0x11, 0);
    beta = object(n, 0x12, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, beta, op, 0x204, 0x31);
    link(n, s, op, 0x208, 0x0E);
    link(n, o, op, 0x20C, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    m(n, beta, 0x300, 0x40000000u);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 0x00F8F8F8u);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(30, 17));
    p.op   = 2;
    p.beta = 0x80;
    nvc_ref_rect(&t, &p, 4, 3, 30, 17, 0xFFF8F8F8u);
    t.tolerance = 16;
    t.note      = "beta 1/2; NV3 weighs at 5 bits";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* ---- the RM classes the display drivers do not draw with: their PGRAPH classes come from the RM's class table
   (its method ranges) and the trace ---- */

/* Points 1Ah: six from 400h (Y in the high half), one from the 480h pair (X, then Y draws), one from the 500h pair
   (a color, then the point). */
static void c_point(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  pt[6][2] = { { 2, 2 }, { 37, 3 }, { 5, 20 }, { 20, 11 }, { 21, 11 }, { 39, 23 } };
    nvc_pipe          p;
    u32               s, o;
    unsigned          i;
    nvc_case_begin(n, "1A-point-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x1A, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, colors[0]);
    for (i = 0; i < 6; i++) {
        m(n, o, 0x400 + 4 * i, xy16(pt[i][0], pt[i][1]));
        nvc_ref_plot(&t, &p, pt[i][0], pt[i][1], 0xFF000000u | colors[0]);
    }
    m(n, o, 0x480, 12);
    m(n, o, 0x484, 17);
    nvc_ref_plot(&t, &p, 12, 17, 0xFF000000u | colors[0]);
    m(n, o, 0x500, colors[1]);
    m(n, o, 0x504, xy16(30, 9));
    nvc_ref_plot(&t, &p, 30, 9, 0xFF000000u | colors[1]);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Lines 1Bh: the LIN pairs of 1Ch with their end points drawn too. */
static void c_line(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  l[3][4] = { { 2, 2, 37, 9 }, { 5, 20, 14, 1 }, { 30, 22, 3, 15 } };
    nvc_pipe          p;
    u32               s, o;
    unsigned          i;
    nvc_case_begin(n, "1B-line-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x1B, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x300, 1);
    for (i = 0; i < 3; i++) {
        m(n, o, 0x304, colors[i]);
        m(n, o, 0x400, xy16(l[i][0], l[i][1]));
        m(n, o, 0x404, xy16(l[i][2], l[i][3]));
        nvc_ref_line(&t, &p, l[i][0], l[i][1], l[i][2], l[i][3], 0xFF000000u | colors[i]);
        nvc_ref_plot(&t, &p, l[i][2], l[i][3], 0xFF000000u | colors[i]);
    }
    t.note = "Bresenham reference of the NV4 2D chapter, end points drawn";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Monochrome image from CPU 22h: 32x4 bits at (4, 6), a word a row, set bits color 1 and clear ones color 0, in
   the display driver's CGA6 order (304h = 1: bit 7 of each byte is the leftmost pixel). */
static void c_bitmap(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const u32  rows[4] = { 0xF00FF00Fu, 0x81422418u, 0x00FF00FFu, 0x5AA5C33Cu };
    nvc_pipe          p;
    u32               s, o, x, y;
    nvc_case_begin(n, "22-bitmap-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x22, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 1);
    m(n, o, 0x308, colors[2]);
    m(n, o, 0x30C, colors[1]);
    m(n, o, 0x310, xy16(4, 6));
    m(n, o, 0x314, xy16(32, 4));
    m(n, o, 0x318, xy16(32, 4));
    m_data(n, o, 0x400, 32, rows, 4);
    for (y = 0; y < 4; y++)
        for (x = 0; x < 32; x++) {
            const u32 bit = (rows[y] >> ((x & ~7u) + 7 - (x & 7))) & 1;
            nvc_ref_plot(&t, &p, 4 + (int) x, 6 + (int) y, 0xFF000000u | colors[bit ? 1 : 2]);
        }
    t.note = "rows of 32 bits, CGA6 bit order";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Memory to memory 39h: 6 lines of 64 bytes from a VRAM image into a target, the DMA objects and the notifier as
   the display driver sets its own (300h in, 304h out, 308h notifier); 328h starts the copy. */
static void c_m2mf(nvc *n)
{
    static nvc_target t;
    u32               o, img, data[16 * 6];
    unsigned          i;
    nvc_case_begin(n, "39-m2mf-vram");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    for (i = 0; i < 16 * 6; i++)
        data[i] = image_pixel(i);
    img = nvc_vram_alloc(n, sizeof(data), 256);
    nvc_vram_write(n, img, data, sizeof(data));
    o = object(n, 0x39, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    m(n, o, 0x300, H_FBDMA);
    m(n, o, 0x304, H_FBDMA);
    m(n, o, 0x308, H_NOTIFY);
    m(n, o, 0x30C, test_off + img);
    m(n, o, 0x310, test_off + t.offset + 5 * t.pitch + 6 * 4);
    m(n, o, 0x314, 16 * 4);
    m(n, o, 0x318, t.pitch);
    m(n, o, 0x31C, 16 * 4);
    m(n, o, 0x320, 6);
    m(n, o, 0x324, 0x101);
    m(n, o, 0x328, 0);
    for (i = 0; i < 16 * 6; i++)
        nvc_ref_raw(&t, 6 + (int) (i % 16), 5 + (int) (i / 16), data[i]);
    nv3_sync(n, "copy");
    end_case(n, &t);
}

/* Image to memory 25h: a surface's 12x8 block at (2, 3) stored into a second surface at (20, 10). The surface
   patches into the object's one slot (200h); 300h is the colour format, the surface's own, since PGRAPH refuses an
   ITM whose format and source depth differ; 304h names the DMA object, 308h-314h point, size, pitch and offset as
   PGRAPH's ITM class takes them. */
static void c_itm(nvc *n, u32 fmt)
{
    static nvc_target src, dst;
    u32               ss, o, x, y, bpp = nvc_fmt_bpp(fmt);
    nvc_case_begin(n, "25-itm-s%X", fmt);
    nvc_target_init(n, &src, fmt, 40, 24, 0);
    nvc_target_pattern(n, &src);
    nvc_target_init(n, &dst, fmt, 40, 24, 0);
    nvc_target_pattern(n, &dst);
    ss = surface(n, &src);
    o  = object(n, 0x25, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, ss, o, 0x200, 0x0E);
    m(n, o, 0x300, nv3_format(fmt));
    m(n, o, 0x304, H_FBDMA);
    m(n, o, 0x308, xy16(2, 3));
    m(n, o, 0x30C, xy16(12, 8));
    m(n, o, 0x310, dst.pitch);
    m(n, o, 0x314, test_off + dst.offset + 10 * dst.pitch + 20 * bpp);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 12; x++)
            nvc_ref_raw(&dst, 20 + (int) x, 10 + (int) y, src.ref[(3 + y) * src.w + 2 + x]);
    nv3_sync(n, "store");
    end_case(n, &dst);
}

/* Plane mask: a rectangle through a plane stage (16h) in the order of the ROP and blend stages' inputs: an image
   solid (17h) holding the mask 204h, the surface as destination 208h, the rectangle as source 20Ch; the rectangle
   writes the mask's bits only. Both RMs keep the stage, set CTX_SWITCH bit 14 on the rectangle and load the mask
   into a chroma object (03h); no NVIDIA driver draws through a plane stage. */
static void c_plane(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, op, mask, x, y;
    nvc_case_begin(n, "16-plane-s7");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    s    = surface(n, &t);
    o    = object(n, 0x1E, 0);
    op   = object(n, 0x16, 0);
    mask = object(n, 0x17, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, mask, op, 0x204, 0x0E);
    link(n, s, op, 0x208, 0x0E);
    link(n, o, op, 0x20C, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    m(n, mask, 0x300, 1);
    m(n, mask, 0x304, 0x00FF00FFu);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 0x00F8F8F8u);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(30, 17));
    for (y = 3; y < 20; y++)
        for (x = 4; x < 34; x++)
            nvc_ref_raw(&t, (int) x, (int) y, (t.ref[y * t.w + x] & 0xFF00FF00u) | 0x00F800F8u);
    t.note = "mask 00FF00FFh: red and blue written, green kept";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Direct3D 5 points with zeta 47h: a run of eight points from 7FCh, each a color (800h) and a zeta (804h) word, X
   stepping by one; wired as 48h is (clip stage, zeta object, 46h patchcords). 300h is the colour format, as the
   RM's table gives it the handler of the image classes' 300h. Zeta always, no zeta write. */
static void c_zpoint(nvc *n)
{
    static nvc_target t;
    u32               s, zp, op, c, z, zeta, i;
    nvc_pipe          p;
    nvc_case_begin(n, "47-zpoint");
    nvc_target_init(n, &t, NVC_S_X1R5G5B5, 32, 32, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    zeta = nvc_vram_alloc(n, t.pitch * t.h, 4096);
    s    = surface(n, &t);
    zp   = object(n, 0x47, 0);
    op   = object(n, 0x10, 0);
    c    = object(n, 0x19, 0);
    z    = object(n, 0x45, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    m(n, z, 0x304, H_FBDMA);
    m(n, z, 0x308, t.pitch);
    m(n, z, 0x30C, test_off + zeta);
    m(n, z, 0x300, 0x01010001u);
    link(n, op, s, 0x204, 0x0E);
    link(n, zp, op, 0x204, 0x0E);
    link(n, c, op, 0x208, 0x0E);
    link(n, z, zp, 0x208, 0x46);
    {
        u32 back = object(n, 0x46, 0);
        m(n, zp, 0x204, back);
        m(n, z, 0x204, back);
    }
    m(n, c, 0x300, 0);
    m(n, c, 0x304, xy16(t.w, t.h));
    m(n, zp, 0x300, 1);
    m(n, zp, 0x304, 0x44080000u);
    m(n, zp, 0x7FC, xy16(6, 9));
    for (i = 0; i < 8; i++) {
        m(n, zp, 0x800, 0xFF00F800u);
        m(n, zp, 0x804, 0x80000000u);
        nvc_ref_plot(&t, &p, 6 + (int) i, 9, 0xFF00F800u);
    }
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* ---- Direct3D 5 class 48h ---- */

/* As both drivers wire it: the D3D image through a clip stage (10h, a clip rectangle 19h) into a 16-bit surface;
   zeta through a 45h object, 46h patchcords both ways. The texture and the vertices are pure green. Mode 1 adds
   alpha (318h, outside the RM's 300h-314h window). Mode 2 syncs on the rectangle between the state and the
   vertices: both RMs set PGRAPH DEBUG_2 bit 28, so the object switch drops the D3D state, the vertices raise a
   missing-state interrupt and nothing is drawn. */
static void c_d3d(nvc *n, int mode)
{
    static const char *const names[3] = { "", "-alpha", "-switch" };
    const int                alpha    = mode == 1;
    static nvc_target  t;
    static const float tri[6] = { 3.0f, 4.0f, 28.0f, 7.0f, 9.0f, 27.0f };
    u32                s, d3d, op, c, z, zeta, tex, words[8], green = 0xFF00FF00u, i;
    nvc_case_begin(n, "48-flat%s", names[mode]);
    nvc_target_init(n, &t, NVC_S_X1R5G5B5, 32, 32, 0);
    nvc_target_pattern(n, &t);
    for (i = 0; i < 8; i++)
        words[i] = 0x03E003E0u;
    tex = nvc_vram_alloc(n, sizeof(words), 4096);
    nvc_vram_write(n, tex, words, sizeof(words));
    zeta = nvc_vram_alloc(n, t.pitch * t.h, 4096);
    s    = surface(n, &t);
    d3d  = object(n, 0x48, 0);
    op   = object(n, 0x10, 0);
    c    = object(n, 0x19, 0);
    z    = object(n, 0x45, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    m(n, z, 0x304, H_FBDMA);
    m(n, z, 0x308, t.pitch);
    m(n, z, 0x30C, test_off + zeta);
    m(n, z, 0x300, 0x01010001u);
    link(n, c, op, 0x204, 0x0E);
    link(n, d3d, op, 0x208, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    link(n, z, d3d, 0x208, 0x46);
    {
        u32 back = object(n, 0x46, 0);
        m(n, d3d, 0x204, back);
        m(n, z, 0x204, back);
    }
    m(n, c, 0x300, 0);
    m(n, c, 0x304, xy16(t.w, t.h));
    m(n, d3d, 0x100, H_NOTIFY);
    m(n, d3d, 0x300, H_FBDMA);
    m(n, d3d, 0x304, test_off + tex);
    m(n, d3d, 0x308, 1u << 20 | 2u << 24 | 2u << 28); /* X1R5G5B5, 4x4 */
    m(n, d3d, 0x30C, 0);
    m(n, d3d, 0x310, 0x0000FF00u);
    m(n, d3d, 0x314, 0x440811F0u); /* clamp, normal source, no cull, Z ALWAYS no write, color always */
    if (alpha)
        m(n, d3d, 0x318, 0x800);
    if (mode == 2)
        nv3_sync(n, "state");
    for (i = 0; i < 3; i++) {
        u32 base = 0x1000 + 0x20 * i, v[8];
        /* Slot i; the last vertex closes triangle (2,1,0). */
        v[0] = 0xFF000000u | (i == 2 ? 0x222012u : i * 0x111111u);
        v[1] = green;
        v[2] = nvc_fbits(tri[2 * i]);
        v[3] = nvc_fbits(tri[2 * i + 1]);
        v[4] = nvc_fbits(0.5f);
        v[5] = nvc_fbits(1.0f);
        v[6] = nvc_fbits(0.5f);
        v[7] = nvc_fbits(0.5f);
        pio_write(n, subc_of(n, d3d), base, v, 8);
    }
    if (mode == 2)
        t.note = "object switch with DEBUG_2 bit 28: D3D state dropped, nothing drawn";
    else
        nvc_ref_flat_triangle(&t, tri, green);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* ---- suites ---- */

static void s_2d(nvc *n, int phase)
{
    static const u32 fmts[2] = { NVC_S_X1R5G5B5, NVC_S_X8R8G8B8 };
    unsigned         i;
    if (phase) {
        for (i = 0; i < 2; i++)
            c_blend(n, fmts[i]);
        return;
    }
    for (i = 0; i < 2; i++) {
        c_rect(n, fmts[i]);
        c_blit(n, fmts[i]);
        c_ifc(n, fmts[i], 0);
        c_ifc(n, fmts[i], 1);
        c_lin(n, fmts[i]);
        c_tri(n, fmts[i]);
        c_rop(n, fmts[i], 0x5A, 1);
        c_rop(n, fmts[i], 0xCA, 1);
        c_rop(n, fmts[i], 0x5A, 0);
        c_clip(n, fmts[i]);
        c_sifc(n, fmts[i]);
        c_sifm(n, fmts[i]);
        c_gdi(n, fmts[i]);
        c_point(n, fmts[i]);
        c_line(n, fmts[i]);
        c_bitmap(n, fmts[i]);
        c_itm(n, fmts[i]);
    }
    c_m2mf(n);
    c_plane(n);
}

static void s_d3d(nvc *n, int phase)
{
    int mode;
    if (!phase) {
        c_d3d(n, 0);
        c_zpoint(n);
    }
    else
        for (mode = 1; mode < 3; mode++)
            c_d3d(n, mode);
}

static const nvc_suite nv3_suites[] = { { "rm", s_rm }, { "2d", s_2d }, { "48", s_d3d }, { 0, 0 } };

/* ---- start-up ---- */

static u32 open_channel(nvc *n)
{
    u32 b[9] = { client, H_DEVICE, chan_handle, 0x6A, 0, 0, flat_ds, 0, 0 }, status;
    unsigned s;
    status = call(FN_CHANNEL_PIO, b, 8);
    nvc_log(n, "PIO channel class 6Ah handle %08X: RM status %08X user area %08X", chan_handle, status, b[5]);
    if (status || !b[5])
        return status ? status : NVC_NO_CALL;
    chan    = (volatile u8 *) (UINT_PTR) b[5];
    stalled = 0;
    for (s = 0; s < 8; s++)
        bound[s] = 0;
    return 0;
}

int fe_main(int argc, char **argv)
{
    static const nvc_suite *const lists[] = { nv3_suites, 0 };
    static nvc                    n;
    static char                   name[16];
    u32                           b[10], status, fb_limit;
    volatile u8                  *fb;
    void                         *notify_mem;

    argc = nvc_args(&n, argc, argv);
    if (!n.log)
        return 2;
    nvc_fmt(n.frontend, sizeof(n.frontend), "nv3-vxd");
    n.rm    = &rm;
    flat_ds = data_selector();

    vxd = CreateFileA("\\\\.\\NV3RM.VXD", 0, 0, NULL, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (vxd == INVALID_HANDLE_VALUE) {
        HMODULE lib = LoadLibraryA("nv3api.dll");
        nvio        = lib ? (nvio_t) GetProcAddress(lib, (LPCSTR) 9) : 0;
        nvc_log(&n, "NV3RM.VXD did not open; nv3api.dll NvIoControl %s", nvio ? "found" : "not found");
        if (!nvio) {
            hdc = GetDC(NULL);
            nvc_fmt(n.frontend, sizeof(n.frontend), "nv3-escape");
            nvc_log(&n, "display driver escapes");
        }
    }

    nvc_fill(b, 0, sizeof(b));
    status = call(FN_ROOT, b, 2);
    client = b[0];
    nvc_log(&n, "root: RM status %08X client %08X", status, client);
    if (status)
        goto done;

    b[0]   = client;
    b[1]   = H_DEVICE;
    b[2]   = 0x80;
    b[3]   = (u32) (UINT_PTR) name;
    status = call(FN_DEVICE, b, 4);
    nvc_log(&n, "device: RM status %08X name \"%s\"", status, name);
    if (status)
        goto out;

    {
        u32 mb[10] = { client, H_DEVICE, H_FB, 0x40, 0, 0, flat_ds, 0, 0, 0 };
        status     = call(FN_MEMORY, mb, 9);
        fb         = (volatile u8 *) (UINT_PTR) mb[5];
        fb_limit   = mb[7];
        nvc_log(&n, "frame buffer memory: RM status %08X pointer %08X limit %08X", status, mb[5], fb_limit);
    }
    if (!fb && vxd != INVALID_HANDLE_VALUE) {
        u32   p[8];
        DWORD ret = 0;
        nvc_fill(p, 0, sizeof(p));
        DeviceIoControl(vxd, 0x12, p, sizeof(p), NULL, 0, &ret, NULL);
        fb = (volatile u8 *) (UINT_PTR) p[2];
        nvc_log(&n, "hardware pointers: registers %08X frame buffer %08X", p[0], p[2]);
    }
    if (status || !fb || fb_limit < 2 * TEST_BYTES)
        goto out;

    test_off    = ((fb_limit + 1) / 2) & ~0xFFFFu;
    n.vram.cpu  = fb + test_off;
    n.vram.size = TEST_BYTES - 4096; /* the last page holds the sync surface */
    n.vram.vram = 1;
    n.vram.cls  = 0x02;

    notify_mem = VirtualAlloc(NULL, 4096, MEM_COMMIT, PAGE_READWRITE);
    status     = notify_mem ? ctxdma(H_NOTIFY, 0, notify_mem, 0x0F) : NVC_NO_CALL;
    nvc_log(&n, "notifier context DMA: RM status %08X", status);
    if (status)
        goto out;
    n.notify.cpu    = (volatile u8 *) notify_mem;
    n.notify.size   = 0x10;
    n.notify.handle = H_NOTIFY;
    n.notify.cls    = 0x02;
    status          = ctxdma(H_FBDMA, 0, fb, fb_limit);
    nvc_log(&n, "frame buffer context DMA: RM status %08X", status);
    if (status)
        goto out;
    n.vram.handle = H_FBDMA;

    chan_handle = H_CHAN;
    if (open_channel(&n))
        goto out;
    if (sync_objects(&n)) {
        nvc_log(&n, "the sync rectangle could not be set up");
        goto out;
    }
    nvc_log(&n, "test VRAM at frame buffer offset %08X", test_off);
    nvc_run_lists(&n, argc, argv, lists);

out:
    nvc_log(&n, "free channel: RM status %08X", rm_free(H_DEVICE, chan_handle));
    nvc_log(&n, "free client: RM status %08X", rm_free(0, client));
done:
    if (vxd != INVALID_HANDLE_VALUE)
        CloseHandle(vxd);
    plat_close(n.log);
    return 0;
}
