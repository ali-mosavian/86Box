/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          RIVA 128 (NV3) front end and class scripts, for NVIDIA's 3.37
 *          driver on Windows 95/98 and the 3.43 driver Windows XP ships.
 *          Their RM (nv3rm.vxd, the nv3.sys miniport) keeps the NV1
 *          object model: objects live in a PIO channel (class 6Ah) and
 *          are joined by patchcord objects (0Eh image, 33h ROP, 46h zeta)
 *          whose handles go into one object's output slot (200h) and
 *          another's input slots (204h and up), the way nv3ogl.dll and
 *          nv3dd32.dll wire theirs. The RM programs PGRAPH once a patch
 *          runs from a source to a surface. Class numbers are the RM's
 *          (1Eh rectangle, 3Eh surface, 48h Direct3D 5), not PGRAPH's.
 *
 *          NOTIFY (104h) arms an object whose patch is complete; when its
 *          next drawing method completes, the RM writes the 16-byte
 *          notifier with the status byte (0Fh) last, 0 for success. A
 *          sync draws an empty rectangle with NOTIFY on a rectangle of
 *          its own patch, after everything sent before it, as nv3ogl
 *          does.
 *
 *          RM calls go to the VxD with DeviceIoControl code 15h, as
 *          nv3ogl makes them, else through nv3api.dll. On Windows
 *          2000/XP, nv3.dll takes them as ExtEscape 7022h-7029h and
 *          passes the same blocks to nv3.sys as IOCTL 8000_2000h |
 *          function << 16 (the selector words are not used there).
 *
 *          The phase-1 suites notify, chan and fifo test what the RM's
 *          interrupt handlers do with the state the chip leaves
 *          (grService, grDmaService, fifoService of nv3_mini; their 9x
 *          counterparts in nv3rm.vxd): notify styles and events, a second
 *          PIO channel, cache errors and FIFO overruns.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <windows.h>
#include "nvclass.h"

enum {
    FN_FREE        = 0,
    FN_ROOT        = 1,
    FN_MEMORY      = 2,
    FN_CTXDMA      = 3,
    FN_CHANNEL_PIO = 4,
    FN_OBJECT      = 5,
    FN_DEVICE      = 6,
    FN_EVENT       = 10 /* 9x VxD only */
};

#define H_DEVICE         0x4E0D0001u
#define H_FB             0x4E0D0002u
#define H_FBDMA          0x4E0D0003u
#define H_NOTIFY         0x4E0D0004u
#define H_NOTIFY_CASE    0x4E0D0005u /* a case object's own notifier (100h), at REC_CASE of the notifier page */
#define H_NOTIFY_BUF     0x4E0D0006u /* M2MF's buffer notifier (308h), at REC_BUF */
#define H_NOTIFY_WIDE    0x4E0D0007u /* four records at REC_WIDE, for a notify style's slot */
#define H_CHAN           0x4E0D0100u
#define H_CHAN2          0x4E0D0180u /* the second channel of the two-channel cases */
#define H_EVENT          0x4E0E0000u /* events: H_EVENT plus a running number */
#define H_OBJ            0x4E100000u /* objects and patchcords: H_OBJ plus a running number */

#define REC_CASE         0x100
#define REC_BUF          0x200
#define REC_WIDE         0x300

#define TEST_BYTES       (1024u * 1024)
#define SYNC_SUBC        7
#define MAX_CASE_OBJECTS 48

typedef ULONG(__stdcall *nvio_t)(ULONG fn, void *params);

/* nv3.dll's escape and block size for each function above. */
static const struct {
    u16 code, size;
} escapes[] = {
    { 0x7029, 0x10 },
    { 0x7022, 0x0C },
    { 0x7027, 0x28 },
    { 0x7024, 0x24 },
    { 0x7025, 0x24 },
    { 0x7028, 0x14 },
    { 0x7023, 0x14 }
};

static HANDLE       vxd = INVALID_HANDLE_VALUE;
static nvio_t       nvio;
static HDC          hdc;
static u32          client, chan_handle, flat_ds, test_off, fb_end, next_object;
static volatile u8 *chan;
static int          stalled;
static u32          bound[8];
static unsigned     next_subc;
static u32          sync_rect, sync_cord, sync_surf; /* the current channel's sync objects */
static int          in_other;                        /* the second channel is current */

/* The objects a case allocated in one channel, oldest first, and which of them are surfaces (3Eh). */
typedef struct obj_list {
    u32      handle[MAX_CASE_OBJECTS];
    u8       surface[MAX_CASE_OBJECTS];
    unsigned count;
} obj_list;

static obj_list case_objects, other_objects;

/* ---- RM calls ---- */

static u32
data_selector(void)
{
    u16 ds;
    __asm__ volatile("movw %%ds, %0" : "=r"(ds));
    return ds;
}

static u32
call(u32 fn, u32 *block, unsigned status_word)
{
    block[status_word] = NVC_NO_CALL;
    if (vxd != INVALID_HANDLE_VALUE) {
        struct {
            u32   fn;
            void *params;
        } io      = { fn, block };
        DWORD ret = 0;
        DeviceIoControl(vxd, 0x15, &io, sizeof(io), NULL, 0, &ret, NULL);
    } else if (nvio) {
        nvio(fn, block);
    } else if (fn >= sizeof(escapes) / sizeof(escapes[0])
               || ExtEscape(hdc, escapes[fn].code, escapes[fn].size, (LPCSTR) block, escapes[fn].size, (LPSTR) block)
                   <= 0) {
        return NVC_NO_CALL;
    }
    return block[status_word];
}

static u32
rm_free(u32 parent, u32 handle)
{
    u32 b[4] = { client, parent, handle, 0 };
    return call(FN_FREE, b, 3);
}

static u32
rm_object(u32 handle, u32 cls)
{
    u32 b[5] = { client, chan_handle, handle, cls, 0 };
    return call(FN_OBJECT, b, 4);
}

static u32
ctxdma(u32 handle, u32 flags, volatile void *base, u32 limit)
{
    u32 b[9] = { client, handle, 0x02, flags, (u32) (UINT_PTR) base, flat_ds, limit, 0, 0 };
    return call(FN_CTXDMA, b, 8);
}

typedef DWORD(WINAPI *open_vxd_handle_t)(HANDLE);

/* An event the RM sets when a notify with a style completes on `object`. The 9x RM's call 10 (sub_C0043444) puts
   {event handle, index, class, OS handle} on the object's list; class 79h is a Win32 event by the ring-0 handle
   OpenVxDHandle gives. notifyMethodComplete signals index 0 through osNotifyEvent (sub_C000C26E), which acts on
   style 1 only and sets the event with VWIN32_SetWin32Event. The NT RM has no such call: nv3_mini takes IOCTL
   functions 0-8 and 0Ch-0Fh, its osNotifyEvent walks a list nothing fills, and nv3.dll has no escape for it.
   0 when there is no event; the reason is logged. */
static HANDLE
rm_event(nvc *n, u32 object)
{
    static u32        next_event;
    open_vxd_handle_t open_vxd;
    HANDLE            ev;
    DWORD             ring0;
    u32               b[8], status;
    if (vxd == INVALID_HANDLE_VALUE) {
        nvc_log(n, "  no event call: this RM is not NV3RM.VXD (the NT RM has none)");
        return 0;
    }
    open_vxd = (open_vxd_handle_t) GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    ev       = CreateEventA(NULL, TRUE, FALSE, NULL);
    ring0    = ev && open_vxd ? open_vxd(ev) : 0;
    if (!ring0) {
        nvc_log(n, "  no ring-0 event handle (OpenVxDHandle %s)", open_vxd ? "failed" : "missing");
        if (ev)
            CloseHandle(ev);
        return 0;
    }
    b[0]   = client;
    b[1]   = object;
    b[2]   = H_EVENT + next_event++;
    b[3]   = 0x79;
    b[4]   = 0;
    b[5]   = ring0;
    b[6]   = 0;
    b[7]   = 0;
    status = call(FN_EVENT, b, 7);
    nvc_log(n, "  event %08X class 79h on %08X: RM status %08X", b[2], object, status);
    if (status) {
        CloseHandle(ev);
        return 0;
    }
    return ev;
}

/* ---- notifier records, as the RM's notifyFillNotifier writes them: the time, the object's handle at +8, the
   method at +12, the status at +14 with its high byte (+15) last. PGRAPH's own writes leave +8-+15 zero. ---- */

static volatile u8 *
record(nvc *n, u32 at)
{
    return n->notify.cpu + at;
}

static void
record_clear(volatile u8 *r)
{
    unsigned i;
    for (i = 0; i < 16; i++)
        r[i] = 0xFF;
}

static int
record_written(volatile u8 *r)
{
    return r[15] != 0xFF;
}

static u32
record_method(volatile u8 *r)
{
    return (u32) r[12] | (u32) r[13] << 8;
}

static u32
record_status(volatile u8 *r)
{
    return (u32) r[14] | (u32) r[15] << 8;
}

static u32
record_handle(volatile u8 *r)
{
    return (u32) r[8] | (u32) r[9] << 8 | (u32) r[10] << 16 | (u32) r[11] << 24;
}

static void
record_log(nvc *n, const char *what, volatile u8 *r)
{
    if (n->skipping)
        return;
    if (record_written(r))
        nvc_log(n, "  %s record: handle %08X method %03Xh status %04X", what, record_handle(r), record_method(r),
                record_status(r));
    else
        nvc_log(n, "  %s record: not written", what);
}

/* Waits for a record that is due; 1 when it came. */
static int
record_wait(nvc *n, volatile u8 *r)
{
    u32 start = plat_ms();
    if (n->skipping || n->dead || n->case_lost)
        return 0;
    while (plat_ms() - start < n->timeout_ms) {
        if (record_written(r))
            return 1;
        plat_pause();
    }
    return 0;
}

/* ---- the PIO channel: subchannel s at +2000h * s, the free FIFO bytes in the word at +10h ---- */

static void
pio_write(nvc *n, unsigned subc, u32 mthd, const u32 *data, unsigned count)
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

/* Writes without reading the free count, as a client that overruns the FIFO does, the method stepping through a
   window of `window` words. The writes CACHE1 has no room for run out into RAMRO with the free-count reason, for
   the RM's runout handler (fifoService, PFIFO INTR bit 4) to resend through CACHE0 once CACHE1 is empty. */
static void
pio_burst(nvc *n, unsigned subc, u32 mthd, const u32 *data, unsigned count, unsigned window)
{
    volatile u8 *w = chan + subc * 0x2000;
    unsigned     i;
    if (n->skipping || n->dead || n->case_lost || stalled)
        return;
    for (i = 0; i < count; i++)
        *(volatile u32 *) (w + mthd + 4 * (i % window)) = data[i];
}

static u32 open_channel(nvc *n);

static u32
fe_alloc(nvc *n, u32 handle, u32 cls)
{
    (void) n;
    return rm_object(handle, cls);
}

static u32
fe_free(nvc *n, u32 handle)
{
    (void) n;
    return rm_free(chan_handle, handle);
}

static void
fe_methods(nvc *n, unsigned subc, u32 mthd, const u32 *data, unsigned count)
{
    pio_write(n, subc, mthd, data, count);
}

static int
fe_kick(nvc *n)
{
    (void) n;
    return stalled ? -1 : 0;
}

/* Freeing the stuck channel makes the RM drop what it still holds of it, so a fresh channel runs. On XP the free
   can take the guest down; the boot then ends inside this case and the next one resumes after it. */
static int
fe_reopen(nvc *n)
{
    u32 status;
    nvc_log(n, "  freeing channel %08X", chan_handle);
    status = rm_free(H_DEVICE, chan_handle);
    nvc_log(n, "  free channel: RM status %08X; opening %08X", status, chan_handle + 1);
    chan_handle++;
    return open_channel(n) ? -1 : 0;
}

static const nvc_rm rm = { "nv3-vxd", fe_alloc, fe_free, fe_methods, fe_kick, fe_reopen, 0, 0, 0, 0 }; /* one channel */

/* ---- objects, patchcords and methods ---- */

/* Allocates an object of class `cls`; it is freed at the end of the case unless `keep`, one of the second channel's
   by free_other_objects. 0 when the RM refuses. */
static u32
object(nvc *n, u32 cls, int keep)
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
    if (!keep) {
        obj_list *l = in_other ? &other_objects : &case_objects;
        if (l->count < MAX_CASE_OBJECTS) {
            l->handle[l->count]    = h;
            l->surface[l->count++] = cls == 0x3E;
        }
    }
    return h;
}

static int sync_objects(nvc *n);
static int nv3_sync(nvc *n, const char *step);

/* New sync objects for the current channel, in place of freed ones; the RM builds their patch at their first draw.
   0, else -1 and the run ends. */
static int
new_sync_objects(nvc *n)
{
    sync_rect = sync_cord = sync_surf = 0;
    if (!sync_objects(n))
        return 0;
    nvc_log(n, "WEDGED after %s: the RM refused new sync objects", n->case_id);
    n->dead = 1;
    return -1;
}

static void
free_object(u32 h)
{
    unsigned s;
    if (!h)
        return;
    for (s = 0; s < 8; s++)
        if (bound[s] == h)
            bound[s] = 0;
    rm_free(chan_handle, h);
}

/* Frees the current channel's sync objects, the surface last, and makes new ones without drawing them. A sync on
   the old ones first gives the channel PGRAPH for the frees, as the frees after a case have it. 0, or -1 when the
   RM refused the new ones and the run ends; a failed sync is the case's result. */
static int
renew_sync_objects(nvc *n)
{
    if (nv3_sync(n, "before new sync objects"))
        return 0;
    free_object(sync_rect);
    free_object(sync_cord);
    free_object(sync_surf);
    return new_sync_objects(n);
}

/* Frees a case's objects in the current channel, the newest first, and renews the channel's sync objects. 3.37
   keeps a surface that an object brought into a patch in that patch until the patch goes: freeing the surface
   clears it only from the channel's current patch, and there only from the slot of its own surface index, while a
   surface patched into an input (204h) sits in another slot. Case objects join the sync rectangle's patch, which
   outlived every case: it kept freed surfaces, and once one's memory was reused the RM's next unload of the patch
   (a 3Eh's 300h) took a garbage channel from it and faulted, restarting Windows after 175 cases. So the surfaces
   go after every other object and after the sync rectangle and its patchcord, when no patch holds them. The new
   sync rectangle draws once here, before the next case's objects join it: an image to memory made while it had
   not drawn has a patch with no destination record, from which 3.37 loads the channel's clip state as the real-mode
   vector table at the next switch to the channel (`25-itm-two-channels` lost its second store) and 3.43 faults.
   A case that allocated nothing (skipped or refused) leaves the sync objects as they are. */
static void
free_objects(nvc *n, obj_list *l)
{
    unsigned i, surfaces;
    if (!l->count)
        return;
    for (surfaces = 0; surfaces < 2; surfaces++) {
        for (i = l->count; i--;)
            if (l->surface[i] == surfaces)
                free_object(l->handle[i]);
        if (!surfaces) {
            free_object(sync_rect);
            free_object(sync_cord);
        }
    }
    free_object(sync_surf);
    l->count = 0;
    if (!n->dead && !new_sync_objects(n))
        nv3_sync(n, "new sync objects");
}

static void free_other_objects(nvc *n);

/* The first channel's objects while it still has PGRAPH from the case's last sync, then the second's. Freed the other
   way round, an image to memory (25h) of the first channel went without PGRAPH, and XP 3.43 restarted at the end of
   the run when the client went (see free_other_objects). */
static void
free_case_objects(nvc *n)
{
    free_objects(n, &case_objects);
    free_other_objects(n);
}

static unsigned
subc_of(nvc *n, u32 h)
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

/* Binds `h` again on its subchannel (method 0). */
static void
rebind(nvc *n, u32 h)
{
    if (h)
        pio_write(n, subc_of(n, h), 0, &h, 1);
}

static void
m(nvc *n, u32 h, u32 mthd, u32 data)
{
    if (h)
        pio_write(n, subc_of(n, h), mthd, &data, 1);
}

/* Data into a window of methods (400h to 47Fh for most classes), restarting at its start every `window` words. */
static void
m_data(nvc *n, u32 h, u32 base, unsigned window, const u32 *data, unsigned count)
{
    while (h && count) {
        unsigned k = count < window ? count : window;
        pio_write(n, subc_of(n, h), base, data, k);
        data += k;
        count -= k;
    }
}

/* Joins `from`'s output (200h) to input slot `slot` of `to` through a new patchcord of class `cord`. */
static void
link(nvc *n, u32 from, u32 to, u32 slot, u32 cord)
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

static u32
nv3_format(u32 fmt)
{
    switch (fmt) {
        case NVC_S_Y8:
            return 0x01010000u;
        case NVC_S_Y16:
            return 0x01010001u;
        case NVC_S_X8R8G8B8:
            return 0x00000001u;
        default:
            return 0x01000000u;
    }
}

/* An image-in-memory surface (3Eh) over a target from row `row` down, as nv3dd32 programs its primary surface. */
static u32
surface_rows(nvc *n, const nvc_target *t, unsigned row)
{
    u32 s = object(n, 0x3E, 0);
    m(n, s, 0x304, H_FBDMA);
    m(n, s, 0x300, nv3_format(t->fmt));
    m(n, s, 0x308, t->pitch);
    m(n, s, 0x30C, test_off + t->offset + row * t->pitch);
    return s;
}

static u32
surface(nvc *n, const nvc_target *t)
{
    return surface_rows(n, t, 0);
}

static u32
xy16(int x, int y)
{
    return ((u32) y << 16) | ((u32) x & 0xFFFF);
}

/* ---- sync ---- */

static int
sync_objects(nvc *n)
{
    u32 s, cord;
    sync_rect = object(n, 0x1E, 1);
    sync_surf = s = object(n, 0x3E, 1);
    sync_cord = cord = object(n, 0x0E, 1);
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
static int
notify(nvc *n)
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
static void
recover(nvc *n)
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

static int
nv3_sync(nvc *n, const char *step)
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

static void
end_case(nvc *n, nvc_target *t)
{
    nvc_case_end(n, t);
    free_case_objects(n);
}

static void
skip_case(nvc *n, const char *why)
{
    nvc_case_skip(n, why);
    free_case_objects(n);
}

/* ---- a second PIO channel of the same client: fifoAlloc gives each channel the next free of 32 and
   dmaBindToChannel binds the client's context DMAs to it. A switch between channels is the RM's: PFIFO runs the
   other channel's writes out while CACHE1 holds work, and PGRAPH's context switch interrupt has grService unload
   the registers of one channel (grUnloadCurrentChannelContext) and load the other's (grLoadChannelContext). ---- */

typedef struct channel_state {
    u32          handle, sync_rect, sync_cord, sync_surf;
    volatile u8 *chan;
    int          stalled;
    u32          bound[8];
    unsigned     next_subc;
} channel_state;

static channel_state other;
static u32           other_status; /* the RM status the second channel's opening came back with */
static int           other_open;

static void
swap_channel(void)
{
    channel_state here;
    unsigned      s;
    here.handle    = chan_handle;
    here.sync_rect = sync_rect;
    here.sync_cord = sync_cord;
    here.sync_surf = sync_surf;
    here.chan      = chan;
    here.stalled   = stalled;
    here.next_subc = next_subc;
    for (s = 0; s < 8; s++)
        here.bound[s] = bound[s];
    chan_handle = other.handle;
    sync_rect   = other.sync_rect;
    sync_cord   = other.sync_cord;
    sync_surf   = other.sync_surf;
    chan        = other.chan;
    stalled     = other.stalled;
    next_subc   = other.next_subc;
    for (s = 0; s < 8; s++)
        bound[s] = other.bound[s];
    other    = here;
    in_other = !in_other;
}

/* Makes the second channel current, opening it with its sync objects on first use: 0, else -1 with the first
   channel still current. */
static int
enter_other(nvc *n)
{
    if (other_open) {
        swap_channel();
        return 0;
    }
    if (other_status)
        return -1;
    other.handle = H_CHAN2;
    swap_channel();
    other_status = open_channel(n);
    if (!other_status && sync_objects(n))
        other_status = NVC_NO_CALL;
    if (other_status) {
        nvc_log(n, "  second channel: not usable (status %08X)", other_status);
        swap_channel();
        return -1;
    }
    other_open = 1;
    return 0;
}

static void
leave_other(void)
{
    if (in_other)
        swap_channel();
}

/* The second channel's objects of a case, freed after the case's result while that channel is current and synced,
   so the frees and the new sync objects add no RM work between the two channels' halves of a case. Kept to the end
   of the run, a fifth surface (3Eh) in that channel came back with RM status 5 from 3.37; and the RM drops an image
   to memory's element of its DMA only while the object's channel has PGRAPH (grDeleteImageMem). */
static void
free_other_objects(nvc *n)
{
    if (!other_objects.count || enter_other(n))
        return;
    nv3_sync(n, "second channel before the free");
    free_objects(n, &other_objects);
    leave_other();
}

/* ---- the RM's verdict on every class number asked about ---- */

static void
s_rm(nvc *n, int phase)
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

/* An X8R8G8B8 colour of 5-bit levels as X1R5G5B5 (RM colour format 01000000h) when `c15`. */
static u32
col15(u32 c, int c15)
{
    return c15 ? ((c >> 9) & 0x7C00u) | ((c >> 6) & 0x03E0u) | ((c >> 3) & 0x001Fu) : c;
}

/* Bit k of a word of monochrome image data: CGA6 order (bit 7 of each byte leftmost, 304h = 1 as the display
   drivers set it) or LE (bit 0 leftmost, 304h = 0). */
static int
mono_bit(u32 word, unsigned k, int cga6)
{
    return (int) ((word >> (cga6 ? (k & ~7u) + 7 - (k & 7) : k)) & 1);
}

/* The reference of a w x h monochrome image at (x, y) whose bits run on across rows, 32 a word, as PGRAPH takes
   them (the cursor of envytools' IFC machine): columns from w_out on are not drawn; set bits are colour 1, clear
   ones colour 0 when `opaque`. */
static void
ref_mono(nvc_target *t, const nvc_pipe *p, int x, int y, unsigned w, unsigned w_out, unsigned h,
         const u32 *words, int cga6, u32 c0, u32 c1, int opaque)
{
    unsigned i;
    for (i = 0; i < w * h; i++) {
        const int px = x + (int) (i % w), py = y + (int) (i / w);
        if (i % w >= w_out)
            continue;
        if (mono_bit(words[i / 32], i % 32, cga6))
            nvc_ref_plot(t, p, px, py, 0xFF000000u | c1);
        else if (opaque)
            nvc_ref_plot(t, p, px, py, 0xFF000000u | c0);
    }
}

/* The start of most cases below: a 40x24 target of `fmt` with the pattern, its surface, and an object of `cls`
   patched into it. 0 when the RM refused one; the case is then skipped. */
static u32
start_2d(nvc *n, nvc_target *t, nvc_pipe *p, u32 fmt, u32 cls)
{
    u32 s, o;
    nvc_target_init(n, t, fmt, 40, 24, 0);
    nvc_target_pattern(n, t);
    nvc_pipe_init(p);
    p->op = 3;
    s     = surface(n, t);
    o     = object(n, cls, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return 0;
    }
    link(n, o, s, 0x204, 0x0E);
    return o;
}

/* Rectangles 1Eh: three rectangles of distinct colors. */
static void
c_rect(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  r[3][4] = {
        { 2,  3, 12, 7  },
        { 10, 8, 20, 11 },
        { 30, 1, 9,  21 }
    };
    nvc_pipe p;
    u32      s, o;
    unsigned i;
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
static void
c_blit(nvc *n, u32 fmt)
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

static u32
image_pixel(unsigned i)
{
    return ((i * 8) & 0xF8) << 16 | ((i * 24) & 0xF8) << 8 | ((255 - i * 8) & 0xF8);
}

/* Image from CPU 21h: 8x4 X8R8G8B8 pixels, through a color-key stage (15h) when `key`. */
static void
c_ifc(nvc *n, u32 fmt, int key)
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
static void
c_lin(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  l[3][4] = {
        { 2,  2,  37, 9  },
        { 5,  20, 14, 1  },
        { 30, 22, 3,  15 }
    };
    nvc_pipe p;
    u32      s, o;
    unsigned i;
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
static void
c_tri(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  v[2][6] = {
        { 2,  2, 30, 6,  8,  21 },
        { 38, 3, 36, 23, 20, 18 }
    };
    nvc_pipe p;
    u32      s, o;
    unsigned i, j;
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
static u32
mirror_bytes(u32 v)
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
static void
c_rop(nvc *n, u32 fmt, u32 rop, u32 mono)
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
static void
c_clip(nvc *n, u32 fmt)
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
static void
c_sifc(nvc *n, u32 fmt)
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
static void
c_sifm(nvc *n, u32 fmt)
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
static void
c_gdi(nvc *n, u32 fmt)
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
static void
c_blend(nvc *n, u32 fmt)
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
static void
c_point(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  pt[6][2] = {
        { 2,  2  },
        { 37, 3  },
        { 5,  20 },
        { 20, 11 },
        { 21, 11 },
        { 39, 23 }
    };
    nvc_pipe p;
    u32      s, o;
    unsigned i;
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
static void
c_line(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  l[3][4] = {
        { 2,  2,  37, 9  },
        { 5,  20, 14, 1  },
        { 30, 22, 3,  15 }
    };
    nvc_pipe p;
    u32      s, o;
    unsigned i;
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
static void
c_bitmap(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const u32  rows[4] = { 0xF00FF00Fu, 0x81422418u, 0x00FF00FFu, 0x5AA5C33Cu };
    nvc_pipe          p;
    u32               s, o;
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
    ref_mono(&t, &p, 4, 6, 32, 32, 4, rows, 1, colors[2], colors[1], 1);
    t.note = "rows of 32 bits, CGA6 bit order";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Memory to memory 39h: 6 lines of 64 bytes from a VRAM image into a target, the DMA objects and the notifier as
   the display driver sets its own (300h in, 304h out, 308h notifier); 328h starts the copy. */
static void
c_m2mf(nvc *n)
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
static void
c_itm(nvc *n, u32 fmt)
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
   solid (17h) holding the mask 204h, the surface as destination 208h, the rectangle as source 20Ch. Both RMs keep
   the stage, set CTX_SWITCH bit 14 on the rectangle and load the mask into a chroma object (03h); no NVIDIA driver
   draws through a plane stage. The rectangle writes every plane: NV3 has no plane mask in its ROP, and envytools'
   hwtest runs it with CTX_SWITCH bit 14 random and expects every plane written (nv03_pgraph_rop); PLANE is NV1's.
   The rectangle's colour is neither key, so the chroma test passes it.

   An image solid keeps one value (object +840) for both roles. Its 304h goes to CHROMA: mthdStaticImage loads it
   as the colour key (grLoadColorKey) and resends 304h to its 03h object. grLoadPlaneMask writes PLANE (400628h)
   from +840 when the plane patch is built, and +840 takes CHROMA only when another key is loaded
   (grUnloadCurrentColorKey). With the mask set after the links, as above, PLANE gets 0. `saved` sets the mask
   first and loads a second image solid as key, so the patch built after puts the mask in PLANE. */
static void
c_plane(nvc *n, int saved)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, op, mask, key = 0, x, y;
    nvc_case_begin(n, "16-plane-s7%s", saved ? "-saved" : "");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    s    = surface(n, &t);
    o    = object(n, 0x1E, 0);
    op   = object(n, 0x16, 0);
    mask = object(n, 0x17, 0);
    if (saved)
        key = object(n, 0x17, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    if (saved) {
        m(n, mask, 0x300, 1);
        m(n, mask, 0x304, 0x00FF00FFu);
        m(n, key, 0x300, 1);
        m(n, key, 0x304, 0x00123456u);
    }
    link(n, mask, op, 0x204, 0x0E);
    link(n, s, op, 0x208, 0x0E);
    link(n, o, op, 0x20C, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    if (!saved) {
        m(n, mask, 0x300, 1);
        m(n, mask, 0x304, 0x00FF00FFu);
    }
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 0x00F8F8F8u);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(30, 17));
    for (y = 3; y < 20; y++)
        for (x = 4; x < 34; x++)
            nvc_ref_raw(&t, (int) x, (int) y, 0x00F8F8F8u);
    t.note = "mask 00FF00FFh: every plane written (envytools hwtest, nv03_pgraph_rop)";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Direct3D 5 points with zeta 47h: a run of eight points from 7FCh, each a color (800h) and a zeta (804h) word, X
   stepping by one; wired as 48h is (clip stage, zeta object, 46h patchcords). 300h is the colour format, as the
   RM's table gives it the handler of the image classes' 300h. Zeta always, no zeta write. With `alpha_test`, 308h
   (hardware 18h D3D0_ALPHA: bits 11:8 a Direct3D compare, 7:0 the reference) passes alphas above 80h and the odd
   points carry alpha 40h: they draw nothing. */
static void
c_zpoint(nvc *n, int alpha_test)
{
    static nvc_target t;
    u32               s, zp, op, c, z, zeta, i;
    nvc_pipe          p;
    nvc_case_begin(n, alpha_test ? "47-zpoint-alpha-test" : "47-zpoint");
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
    if (alpha_test)
        m(n, zp, 0x308, 5u << 8 | 0x80); /* D3DCMP_GREATER than 80h */
    m(n, zp, 0x7FC, xy16(6, 9));
    for (i = 0; i < 8; i++) {
        const int dropped = alpha_test && (i & 1);
        m(n, zp, 0x800, dropped ? 0x4000F800u : 0xFF00F800u);
        m(n, zp, 0x804, 0x80000000u);
        if (!dropped)
            nvc_ref_plot(&t, &p, 6 + (int) i, 9, 0xFF00F800u);
    }
    if (alpha_test)
        t.note = "alpha test GREATER 80h: the odd points (alpha 40h) store nothing";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* ---- Direct3D 5 class 48h ---- */

/* A vertex into 48h `d3d`: `fog_tri` holds the fog byte (31:24), the triangles it closes (23:0) and its slot (3:0);
   colour `color`, at (x, y), depth 0.5, 1/w 1, texture coordinates (u, v). */
static void
d3d_vertex(nvc *n, u32 d3d, u32 fog_tri, u32 color, float x, float y, float u, float v)
{
    u32 w[8];
    w[0] = fog_tri;
    w[1] = color;
    w[2] = nvc_fbits(x);
    w[3] = nvc_fbits(y);
    w[4] = nvc_fbits(0.5f);
    w[5] = nvc_fbits(1.0f);
    w[6] = nvc_fbits(u);
    w[7] = nvc_fbits(v);
    pio_write(n, subc_of(n, d3d), 0x1000 + 0x20 * (fog_tri & 15), w, 8);
}

/* Triangle `tri` (three X, Y pairs) into vertex slots 0-2 of 48h `d3d`: the last vertex closes triangle (2,1,0); every
   vertex samples the texture's middle and has specular `specular`. */
static void
d3d_triangle(nvc *n, u32 d3d, const float *tri, u32 specular)
{
    u32 i;
    for (i = 0; i < 3; i++)
        d3d_vertex(n, d3d, 0xFF000000u | (i == 2 ? 0x222012u : i * 0x111111u), specular, tri[2 * i], tri[2 * i + 1],
                   0.5f, 0.5f);
}

/* A 48h object as both drivers wire it: the D3D image through a clip stage (10h, a clip rectangle 19h) into `t`, a
   32x32 X1R5G5B5 target holding the pattern; zeta through a 45h object, 46h patchcords both ways; the 4x4 texture of
   eight words `texels` at its texture offset (304h). 0 when the RM refuses a class, the case then skipped. */
static u32
d3d_patch(nvc *n, nvc_target *t, const u32 *texels)
{
    u32 s, d3d, op, c, z, zeta, tex, back;
    nvc_target_init(n, t, NVC_S_X1R5G5B5, 32, 32, 0);
    nvc_target_pattern(n, t);
    tex = nvc_vram_alloc(n, 8 * sizeof(*texels), 4096);
    nvc_vram_write(n, tex, texels, 8 * sizeof(*texels));
    zeta = nvc_vram_alloc(n, t->pitch * t->h, 4096);
    s    = surface(n, t);
    d3d  = object(n, 0x48, 0);
    op   = object(n, 0x10, 0);
    c    = object(n, 0x19, 0);
    z    = object(n, 0x45, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return 0;
    }
    m(n, z, 0x304, H_FBDMA);
    m(n, z, 0x308, t->pitch);
    m(n, z, 0x30C, test_off + zeta);
    m(n, z, 0x300, 0x01010001u);
    link(n, c, op, 0x204, 0x0E);
    link(n, d3d, op, 0x208, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    link(n, z, d3d, 0x208, 0x46);
    back = object(n, 0x46, 0);
    m(n, d3d, 0x204, back);
    m(n, z, 0x204, back);
    m(n, c, 0x300, 0);
    m(n, c, 0x304, xy16(t->w, t->h));
    m(n, d3d, 0x100, H_NOTIFY);
    m(n, d3d, 0x300, H_FBDMA);
    m(n, d3d, 0x304, test_off + tex);
    return d3d;
}

/* The texture and the vertices are pure green. Mode 1 adds alpha (318h, outside the RM's 300h-314h window). Mode 2
   syncs on the rectangle between the state and the vertices: both RMs set PGRAPH DEBUG_2 bit 28, so the object switch
   drops the D3D state, the vertices raise a missing-state interrupt and nothing is drawn. Mode 3 sets the colour key
   of 308h (bit 16 on, bits 15:0 the X1R5G5B5 key): a triangle keyed on the texture's green draws nothing, one keyed
   on red draws green. */
static void
c_d3d(nvc *n, int mode)
{
    static const char *const names[4] = { "", "-alpha", "-switch", "-color-key" };
    const int                alpha    = mode == 1;
    static nvc_target        t;
    static const float       tri[6]   = { 3.0f, 4.0f, 28.0f, 7.0f, 9.0f, 27.0f };
    static const float       keyed[6] = { 2.0f, 2.0f, 14.0f, 2.0f, 2.0f, 14.0f }, shown[6] = { 17.0f, 17.0f, 30.0f, 17.0f, 17.0f, 30.0f };
    const u32                format = 1u << 20 | 2u << 24 | 2u << 28; /* X1R5G5B5, 4x4 */
    u32                      d3d, words[8], green = 0xFF00FF00u, i;
    nvc_case_begin(n, "48-flat%s", names[mode]);
    for (i = 0; i < 8; i++)
        words[i] = 0x03E003E0u;
    d3d = d3d_patch(n, &t, words);
    if (!d3d)
        return;
    m(n, d3d, 0x308, mode == 3 ? format | 1u << 16 | 0x03E0 : format);
    m(n, d3d, 0x30C, 0);
    m(n, d3d, 0x310, 0x0000FF00u);
    m(n, d3d, 0x314, 0x440811F0u); /* clamp, normal source, no cull, Z ALWAYS no write, color always */
    if (alpha)
        m(n, d3d, 0x318, 0x800);
    if (mode == 2)
        nv3_sync(n, "state");
    if (mode == 3) {
        d3d_triangle(n, d3d, keyed, green);
        m(n, d3d, 0x308, format | 1u << 16 | 0x7C00);
        d3d_triangle(n, d3d, shown, green);
        nvc_ref_flat_triangle(&t, shown, green);
        t.note = "upper left keyed on the texture's green: nothing; lower right keyed on red: drawn";
    } else {
        d3d_triangle(n, d3d, tri, green);
        if (mode == 2)
            t.note = "object switch with DEBUG_2 bit 28: D3D state dropped, nothing drawn";
        else
            nvc_ref_flat_triangle(&t, tri, green);
    }
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* CONFIG bits 1:0, the interpolator: ZOH_MS (0) and ZOH (1) sample the nearest texel, FOH (2) bilinear. A 4x4
   texture, rows 0 and 1 red, green, blue, white by column, rows 2 and 3 red, red, green, green, across the target at
   8 pixels a texel, u = (x + 1/4) / 32 so that no pixel, sampled at its corner or its centre, lies on a texel's edge;
   v 1/4 for the nearest filters, 3/4 for FOH. ZOH_MS samples Direct3D's grid, the one
   48h's translation gives CORNER (envytools' hwtest): texel x / 8. ZOH and FOH centre texel i at u x 4 = i: ZOH takes
   texel (x + 4) / 8, clamped; FOH is red to x 7 and green from x 16, mixed between. 3.37 sends ZOH_MS for point
   sampling and FOH with its coordinates 7/16 texel back. The rows at the rectangle's edges are left out. */
static void
c_d3d_origin(nvc *n, u32 interpolator)
{
    static const char *const names[3] = { "zoh-ms", "zoh", "foh" };
    static const u32         rgbw[4]  = { 0x7C00u, 0x03E0u, 0x001Fu, 0x7FFFu };
    static nvc_target        t;
    const float              v = interpolator == 2 ? 0.75f : 0.25f;
    u32                      d3d, words[8] = { 0 }, x, y;
    nvc_case_begin(n, "48-origin-%s", names[interpolator]);
    for (y = 0; y < 4; y++)
        for (x = 0; x < 4; x++) {
            const u32 k = nvc_morton(x, y, 2, 2);
            words[k / 2] |= (y < 2 ? rgbw[x] : rgbw[x / 2]) << 16 * (k & 1);
        }
    d3d = d3d_patch(n, &t, words);
    if (!d3d)
        return;
    m(n, d3d, 0x308, 1u << 20 | 2u << 24 | 2u << 28); /* X1R5G5B5, 4x4 */
    m(n, d3d, 0x30C, 0);
    m(n, d3d, 0x310, 0);
    m(n, d3d, 0x314, 0x440811F0u | interpolator); /* clamp, normal source, no cull, Z ALWAYS no write, color always */
    /* (-8.25, 4)-(39.75, 28) at u -1/4 to 5/4, no fog: slot 2 closes triangle (2,1,0), slot 3 (3,2,1). */
    d3d_vertex(n, d3d, 0x000000u, 0xFFFFFFFFu, -8.25f, 4.0f, -0.25f, v);
    d3d_vertex(n, d3d, 0x111111u, 0xFFFFFFFFu, 39.75f, 4.0f, 1.25f, v);
    d3d_vertex(n, d3d, 0x222012u, 0xFFFFFFFFu, -8.25f, 28.0f, -0.25f, v);
    d3d_vertex(n, d3d, 0x333123u, 0xFFFFFFFFu, 39.75f, 28.0f, 1.25f, v);
    nv3_sync(n, "draw");
    for (y = 3; y <= 28; y++)
        for (x = 0; x < t.w; x++) {
            const u32 k = y * t.w + x;
            if (y < 5 || y > 26 || (interpolator == 2 && x > 7 && x < 16))
                t.care[k] = 0;
            else if (interpolator == 0)
                t.ref[k] = rgbw[x / 8];
            else if (interpolator == 1)
                t.ref[k] = rgbw[(x + 4) / 8 < 3 ? (x + 4) / 8 : 3];
            else
                t.ref[k] = rgbw[x < 8 ? 0 : 1];
        }
    nvc_log(n, "  INFO row 16 at x 3, 4, 7, 8, 11, 12: %04X %04X %04X %04X %04X %04X", nvc_target_get(n, &t, 3, 16),
            nvc_target_get(n, &t, 4, 16), nvc_target_get(n, &t, 7, 16), nvc_target_get(n, &t, 8, 16),
            nvc_target_get(n, &t, 11, 16), nvc_target_get(n, &t, 12, 16));
    end_case(n, &t);
}

/* ---- notifies the RM delivers: what grService (PGRAPH, PMC bit 12) and grDmaService (PMC bit 13) do with the
   notify state the chip leaves; no NVIDIA driver sends a notify style or a buffer notify (nv3dd32 polls style-0
   records and always writes 0 to M2MF 328h) ---- */

static int case_notifiers; /* H_NOTIFY_CASE and H_NOTIFY_BUF were made */
static int wide_notifier;  /* H_NOTIFY_WIDE was made */

/* A rectangle into `t` with notifier `note` as its own (100h), drawn once and synced so the RM has built its
   patch and PGRAPH takes the rectangle's methods itself: the notify cases need the chip's path, not the RM's
   resend through CACHE0. */
static void
notify_rect(nvc *n, u32 s, u32 o, nvc_target *t, nvc_pipe *p, u32 note)
{
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x100, note);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, colors[0]);
    m(n, o, 0x400, xy16(2, 3));
    m(n, o, 0x404, xy16(12, 7));
    nvc_ref_rect(t, p, 2, 3, 12, 7, 0xFF000000u | colors[0]);
    nv3_sync(n, "patch");
}

/* R1. NOTIFY (104h) style 1 on a rectangle PGRAPH runs. When the next method completes PGRAPH raises INTR bit 28;
   grService (9x sub_C00226B0) takes the style from NOTIFY bits 23:20 for notifyMethodComplete, which writes the
   object's record and, the style being 1, sets the client's event. Needs the 9x RM's event call. */
static void
c_notify_event(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE);
    nvc_pipe          p;
    HANDLE            ev;
    u32               s, o;
    int               set;
    nvc_case_begin(n, "1E-notify-event");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x1E, 0);
    if (n->case_refused || !case_notifiers) {
        n->case_refused = 1;
        skip_case(n, "class or case notifier refused");
        return;
    }
    ev = n->skipping ? 0 : rm_event(n, o);
    if (!ev) {
        n->case_refused = !n->skipping;
        skip_case(n, "no event call in this RM");
        return;
    }
    notify_rect(n, s, o, &t, &p, H_NOTIFY_CASE);
    record_clear(own);
    m(n, o, 0x104, 1);
    m(n, o, 0x304, colors[1]);
    m(n, o, 0x400, xy16(20, 9));
    m(n, o, 0x404, xy16(15, 11));
    nvc_ref_rect(&t, &p, 20, 9, 15, 11, 0xFF000000u | colors[1]);
    nv3_sync(n, "notify");
    set = WaitForSingleObject(ev, 500) == WAIT_OBJECT_0;
    record_log(n, "own", own);
    nvc_check(n, record_written(own) && record_status(own) == 0 && record_handle(own) == o,
              "the RM wrote the rectangle's record (notifyMethodComplete)");
    nvc_check(n, set, "the style-1 notify set the event (osNotifyEvent)");
    CloseHandle(ev);
    end_case(n, &t);
}

/* R5. NOTIFY (104h) and then a method PGRAPH traps (300h, the colour format, a software method of 1Eh): grService
   sees NOTIFY bit 16 at the trap and marks the object; the software method's notifyMethodComplete writes the
   record for 300h. The RM never writes NOTIFY afterwards (grForceContext writes it only for an object still
   marked), so that notify is spent: a later draw without 104h leaves the record alone. The draw binds the object
   again first, as the trap cases do: the RM resends the method that rebuilds the patch on the last subchannel its
   table names for the object's instance, which after the err suite's freed objects is not this case's, and the
   switch back drops the colour (see the trap cases). */
static void
c_notify_trapped(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE);
    nvc_pipe          p;
    u32               s, o;
    nvc_case_begin(n, "1E-notify-trapped-300");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x1E, 0);
    if (n->case_refused || !case_notifiers) {
        n->case_refused = 1;
        skip_case(n, "class or case notifier refused");
        return;
    }
    notify_rect(n, s, o, &t, &p, H_NOTIFY_CASE);
    record_clear(own);
    m(n, o, 0x104, 0);
    m(n, o, 0x300, 1);
    record_wait(n, own);
    record_log(n, "after 300h", own);
    nvc_check(n, record_written(own) && record_method(own) == 0x300 && record_status(own) == 0,
              "the RM notified the trapped 300h");
    record_clear(own);
    rebind(n, o);
    m(n, o, 0x304, colors[2]);
    m(n, o, 0x400, xy16(20, 9));
    m(n, o, 0x404, xy16(15, 11));
    nvc_ref_rect(&t, &p, 20, 9, 15, 11, 0xFF000000u | colors[2]);
    nv3_sync(n, "draw");
    record_log(n, "after the draw", own);
    nvc_check(n, !record_written(own), "no second record for a draw without 104h");
    end_case(n, &t);
}

/* R3. Memory to memory with a buffer notify (328h = 1, write then awaken). grDmaService (PMC bit 13) acts on
   DMA_INTR bit 16: it swaps the buffer notifier M2MF's 308h set in for the object's own, takes the style from
   401820h, writes that record for 328h and sets the event, then acks bit 16 and writes 401200h = 1. The object's
   own notifier (100h) stays untouched. The copy is c_m2mf's. */
static void
c_m2mf_buffer(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE), *buf = record(n, REC_BUF);
    u32               o, img, data[16 * 6];
    unsigned          i;
    HANDLE            ev  = 0;
    int               set = 0;
    nvc_case_begin(n, "39-m2mf-buffer-notify");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    for (i = 0; i < 16 * 6; i++)
        data[i] = image_pixel(i);
    img = nvc_vram_alloc(n, sizeof(data), 256);
    nvc_vram_write(n, img, data, sizeof(data));
    o = object(n, 0x39, 0);
    if (n->case_refused || !case_notifiers) {
        n->case_refused = 1;
        skip_case(n, "class or case notifier refused");
        return;
    }
    if (!n->skipping)
        ev = rm_event(n, o);
    m(n, o, 0x100, H_NOTIFY_CASE);
    m(n, o, 0x300, H_FBDMA);
    m(n, o, 0x304, H_FBDMA);
    m(n, o, 0x308, H_NOTIFY_BUF);
    m(n, o, 0x30C, test_off + img);
    m(n, o, 0x310, test_off + t.offset + 5 * t.pitch + 6 * 4);
    m(n, o, 0x314, 16 * 4);
    m(n, o, 0x318, t.pitch);
    m(n, o, 0x31C, 16 * 4);
    m(n, o, 0x320, 6);
    m(n, o, 0x324, 0x101);
    if (!n->skipping) {
        record_clear(own);
        record_clear(buf);
    }
    m(n, o, 0x328, 1);
    for (i = 0; i < 16 * 6; i++)
        nvc_ref_raw(&t, 6 + (int) (i % 16), 5 + (int) (i / 16), data[i]);
    nv3_sync(n, "copy");
    if (ev)
        set = WaitForSingleObject(ev, 500) == WAIT_OBJECT_0;
    record_log(n, "buffer", buf);
    record_log(n, "own", own);
    nvc_check(n, record_written(buf) && record_method(buf) == 0x328 && record_status(buf) == 0,
              "the RM wrote the buffer record for 328h (grDmaService)");
    nvc_check(n, !record_written(own), "the M2MF object's own record untouched");
    if (ev) {
        nvc_check(n, set, "the buffer notify set the event");
        CloseHandle(ev);
    } else if (!n->skipping)
        nvc_log(n, "  event check not run: no event call in this RM");
    end_case(n, &t);
}

static void
s_notify(nvc *n, int phase)
{
    if (!phase)
        return;
    c_notify_event(n);
    c_notify_trapped(n);
    c_m2mf_buffer(n);
}

/* ---- two channels: PGRAPH state the RM saves and restores per channel (grUnloadCurrentChannelContext reads
   400400h-4004FCh, 400500h-40054Ch, 400560h-400570h, 400580h, 4005C0h-4005D4h, 400600h-40065Ch, 400680h-40068Ch,
   4006A8h, 401210h-401820h every 10h, 401830h and 401840h, CTX_USER and CTX_CACHE) ---- */

static void
sifm_out(nvc *n, u32 o, int x, int y, int w, int h, u32 step)
{
    m(n, o, 0x300, 1);
    m(n, o, 0x304, H_FBDMA);
    m(n, o, 0x308, 0);
    m(n, o, 0x30C, xy16(40, 24));
    m(n, o, 0x310, xy16(x, y));
    m(n, o, 0x314, xy16(w, h));
    m(n, o, 0x318, step);
    m(n, o, 0x31C, step);
}

/* The source methods: an 8x6 X8R8G8B8 image at `img`, 32 bytes a line; 40Ch draws. */
static void
sifm_in(nvc *n, u32 o, u32 img)
{
    m(n, o, 0x400, xy16(8, 6));
    m(n, o, 0x404, 32);
    m(n, o, 0x408, test_off + img);
    m(n, o, 0x40C, 0);
}

/* R4. Scaled image from memory in two channels. The first sets its SIFM up and draws an image at (10, 6) at 1:1;
   the second draws at (2, 2), 4x3, steps of 2; the first then sends only the source methods (400h-40Ch) with a
   second image, which lands where its own 310h-31Ch say. The first channel does not sync before the second takes
   over: the sync rectangle moves vertices 0 and 1, where SIFM keeps its output (envytools' hwtest). */
static void
c_sifm_channels(nvc *n)
{
    static nvc_target t, u;
    nvc_pipe          p;
    u32               s, o, s2, o2, img, img2, data[48], data2[48];
    unsigned          i;
    nvc_case_begin(n, "37-sifm-two-channels");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_target_init(n, &u, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_pipe_init(&p);
    p.op = 3;
    for (i = 0; i < 48; i++) {
        data[i]  = image_pixel(i);
        data2[i] = 0x000080u | (i % 8) << 21 | (i / 8) << 13;
    }
    img  = nvc_vram_alloc(n, sizeof(data), 256);
    img2 = nvc_vram_alloc(n, sizeof(data2), 256);
    nvc_vram_write(n, img, data, sizeof(data));
    nvc_vram_write(n, img2, data2, sizeof(data2));
    s = surface(n, &t);
    o = object(n, 0x37, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    sifm_out(n, o, 10, 6, 8, 6, 1u << 20);
    sifm_in(n, o, img);
    if (!n->skipping && enter_other(n)) {
        n->case_refused = 1;
        skip_case(n, "second channel refused");
        return;
    }
    s2 = surface(n, &u);
    o2 = object(n, 0x37, 0);
    link(n, o2, s2, 0x204, 0x0E);
    sifm_out(n, o2, 2, 2, 4, 3, 2u << 20);
    sifm_in(n, o2, img);
    nv3_sync(n, "second channel");
    leave_other();
    sifm_in(n, o, img2);
    for (i = 0; i < 48; i++)
        nvc_ref_plot(&t, &p, 10 + (int) (i % 8), 6 + (int) (i / 8), 0xFF000000u | data2[i]);
    t.note = "the second image where the first channel's 310h-31Ch put it";
    nv3_sync(n, "first channel again");
    end_case(n, &t);
}

/* R4. Image to memory in two channels: the first stores a 12x8 block of its surface at (2, 3) to (20, 10); the
   second stores a 4x4 block of its own; the first then sends only 314h (the destination offset, which starts the
   store) for (4, 1), and its point, size and pitch (308h-310h) hold. No sync in the first channel between: the
   sync rectangle moves vertex 0, ITM's point. With `new_sync` the second channel stores nothing: it makes new sync
   objects and draws them once, so the RM builds their patch between the first channel's two stores. */
static void
c_itm_channels(nvc *n, int new_sync)
{
    static nvc_target src, dst, u;
    u32               ss, o, ss2, o2, x, y;
    nvc_case_begin(n, "25-itm-two-channels%s", new_sync ? "-new-sync" : "");
    nvc_target_init(n, &src, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &src);
    nvc_target_init(n, &dst, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &dst);
    nvc_target_init(n, &u, NVC_S_X8R8G8B8, 40, 24, 0);
    ss = surface(n, &src);
    o  = object(n, 0x25, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, ss, o, 0x200, 0x0E);
    m(n, o, 0x300, nv3_format(NVC_S_X8R8G8B8));
    m(n, o, 0x304, H_FBDMA);
    m(n, o, 0x308, xy16(2, 3));
    m(n, o, 0x30C, xy16(12, 8));
    m(n, o, 0x310, dst.pitch);
    m(n, o, 0x314, test_off + dst.offset + 10 * dst.pitch + 20 * 4);
    if (!n->skipping && enter_other(n)) {
        n->case_refused = 1;
        skip_case(n, "second channel refused");
        return;
    }
    if (new_sync) {
        if (!n->skipping && renew_sync_objects(n)) {
            leave_other();
            skip_case(n, "no new sync objects");
            return;
        }
    } else {
        ss2 = surface(n, &u);
        o2  = object(n, 0x25, 0);
        link(n, ss2, o2, 0x200, 0x0E);
        m(n, o2, 0x300, nv3_format(NVC_S_X8R8G8B8));
        m(n, o2, 0x304, H_FBDMA);
        m(n, o2, 0x308, xy16(0, 0));
        m(n, o2, 0x30C, xy16(4, 4));
        m(n, o2, 0x310, 64);
        m(n, o2, 0x314, test_off + u.offset + 12 * u.pitch);
    }
    nv3_sync(n, "second channel");
    leave_other();
    m(n, o, 0x314, test_off + dst.offset + 1 * dst.pitch + 4 * 4);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 12; x++) {
            nvc_ref_raw(&dst, 20 + (int) x, 10 + (int) y, src.ref[(3 + y) * src.w + 2 + x]);
            nvc_ref_raw(&dst, 4 + (int) x, 1 + (int) y, src.ref[(3 + y) * src.w + 2 + x]);
        }
    dst.note = "the second store with the first channel's 308h-310h";
    nv3_sync(n, "first channel again");
    end_case(n, &dst);
}

/* R4. An image streaming in, split between two channels: the first channel's object sends its set-up and the first
   two rows, the second channel draws an image of its own with an object of the same class, the first then sends the
   last two rows, which land under the first two. The image in flight (point, sizes, cursor) is PGRAPH state the
   RM's channel switch saves and restores. No sync in the first channel between: its object stays bound. */
typedef struct image_split {
    const char *id;
    u32         cls;
    void (*setup)(nvc *n, u32 o, int x, int y, int w, int h); /* the methods before the data */
    u32      data_method;
    unsigned per_row; /* data words a row */
    int      opaque;  /* a monochrome image whose clear bits draw colour 0 */
} image_split;

/* Colour 0 of the opaque monochrome images: each channel its own, so the first channel's clear bits show whose
   BITMAP_COLOR_0 they took. */
static u32
color0_here(void)
{
    return in_other ? colors[3] : colors[2];
}

static void
ifc_setup(nvc *n, u32 o, int x, int y, int w, int h)
{
    m(n, o, 0x300, 1);
    m(n, o, 0x304, xy16(x, y));
    m(n, o, 0x308, xy16(w, h));
    m(n, o, 0x30C, xy16(w, h));
}

/* SIFC at 1:1, the point in 12.4, clipped to the target. */
static void
sifc_setup(nvc *n, u32 o, int x, int y, int w, int h)
{
    m(n, o, 0x300, 1);
    m(n, o, 0x304, xy16(w, h));
    m(n, o, 0x308, 1u << 20);
    m(n, o, 0x30C, 1u << 20);
    m(n, o, 0x310, 0);
    m(n, o, 0x314, xy16(40, 24));
    m(n, o, 0x318, xy16(x * 16, y * 16));
}

/* GDI type D: a transparent monochrome image of colour 1 (0FF0h) clipped to the target, 32 bits a row, CGA6 bit
   order as the display drivers set it (CTX_SWITCH bit 8 from 304h). */
static void
gdi_d_setup(nvc *n, u32 o, int x, int y, int w, int h)
{
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 1);
    m(n, o, 0xFE8, xy16(0, 0));
    m(n, o, 0xFEC, xy16(40, 24));
    m(n, o, 0xFF0, colors[1]);
    m(n, o, 0xFF4, xy16(w, h));
    m(n, o, 0xFF8, xy16(w, h));
    m(n, o, 0xFFC, xy16(x, y));
}

/* GDI type E: an opaque monochrome image of colours 0 (13ECh) and 1 (13F0h), clipped to the target. */
static void
gdi_e_setup(nvc *n, u32 o, int x, int y, int w, int h)
{
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 1);
    m(n, o, 0x13E4, xy16(0, 0));
    m(n, o, 0x13E8, xy16(40, 24));
    m(n, o, 0x13EC, color0_here());
    m(n, o, 0x13F0, colors[1]);
    m(n, o, 0x13F4, xy16(w, h));
    m(n, o, 0x13F8, xy16(w, h));
    m(n, o, 0x13FC, xy16(x, y));
}

/* Monochrome image from CPU 22h: colours 0 (308h) and 1 (30Ch), the point and sizes as c_bitmap sends them. */
static void
bitmap_setup(nvc *n, u32 o, int x, int y, int w, int h)
{
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 1);
    m(n, o, 0x308, color0_here());
    m(n, o, 0x30C, colors[1]);
    m(n, o, 0x310, xy16(x, y));
    m(n, o, 0x314, xy16(w, h));
    m(n, o, 0x318, xy16(w, h));
}

static const image_split image_splits[] = {
    { "21-ifc-two-channels",    0x21, ifc_setup,    0x400,  8, 0 },
    { "36-sifc-two-channels",   0x36, sifc_setup,   0x400,  8, 0 },
    { "4B-gdi-d-two-channels",  0x4B, gdi_d_setup,  0x1000, 1, 0 },
    { "4B-gdi-e-two-channels",  0x4B, gdi_e_setup,  0x1400, 1, 1 },
    { "22-bitmap-two-channels", 0x22, bitmap_setup, 0x400,  1, 1 },
};

static void
c_image_channels(nvc *n, const image_split *c)
{
    static nvc_target t, u;
    static const u32  bits[4] = { 0xF00FF00Fu, 0x81422418u, 0x00FF00FFu, 0x5AA5C33Cu };
    nvc_pipe          p;
    u32               s, o, s2, o2, data[32], data2[32];
    const int         mono = c->per_row == 1, w = mono ? 32 : 8;
    unsigned          i;
    nvc_case_begin(n, "%s", c->id);
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_target_init(n, &u, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_pipe_init(&p);
    p.op = 3;
    for (i = 0; i < 32; i++) {
        data[i]  = mono ? bits[i & 3] : image_pixel(i);
        data2[i] = mono ? 0xFFFFFFFFu : 0x000080u | (i % 8) << 21 | (i / 8) << 13;
    }
    s = surface(n, &t);
    o = object(n, c->cls, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    c->setup(n, o, 5, 4, w, 4);
    m_data(n, o, c->data_method, 32, data, 2 * c->per_row);
    if (!n->skipping && enter_other(n)) {
        n->case_refused = 1;
        skip_case(n, "second channel refused");
        return;
    }
    s2 = surface(n, &u);
    o2 = object(n, c->cls, 0);
    link(n, o2, s2, 0x204, 0x0E);
    c->setup(n, o2, 2, 2, w / 2, 2);
    m_data(n, o2, c->data_method, 32, data2, mono ? 2 : 8);
    nv3_sync(n, "second channel");
    leave_other();
    m_data(n, o, c->data_method, 32, data + 2 * c->per_row, 2 * c->per_row);
    if (mono)
        ref_mono(&t, &p, 5, 4, 32, 32, 4, bits, 1, colors[2], colors[1], c->opaque);
    else
        for (i = 0; i < 32; i++)
            nvc_ref_plot(&t, &p, 5 + (int) (i % 8), 4 + (int) (i / 8), 0xFF000000u | data[i]);
    t.note = "the last two rows under the first two";
    nv3_sync(n, "first channel again");
    end_case(n, &t);
}

/* R4. A polyline split between two channels, as 3.37 draws GDI's polylines on LIN (1Ch): a LIN pair, then colour and
   point pairs (600h-60Ch). The first channel draws a pair and one point, the second a pair and a point of its own,
   then the first sends one more point, which draws from its last one: the vertex index and the slots holding a
   vertex are PGRAPH registers (XY_MISC_0 bits 31:28, VALID; envytools nvhw pgraph_bump_vtxid) that the RM's
   channel switch saves. LIN leaves each segment's last pixel. */
static void
c_polyline_channels(nvc *n)
{
    static nvc_target t, u;
    nvc_pipe          p;
    u32               s, o, s2, o2;
    nvc_case_begin(n, "1C-polyline-two-channels");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_target_init(n, &u, NVC_S_X8R8G8B8, 40, 24, 0);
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
    m(n, o, 0x304, colors[0]);
    m(n, o, 0x400, xy16(3, 2));
    m(n, o, 0x404, xy16(30, 2));
    m(n, o, 0x600, colors[1]);
    m(n, o, 0x604, xy16(30, 12));
    if (!n->skipping && enter_other(n)) {
        n->case_refused = 1;
        skip_case(n, "second channel refused");
        return;
    }
    s2 = surface(n, &u);
    o2 = object(n, 0x1C, 0);
    link(n, o2, s2, 0x204, 0x0E);
    m(n, o2, 0x300, 1);
    m(n, o2, 0x304, colors[3]);
    m(n, o2, 0x400, xy16(1, 20));
    m(n, o2, 0x404, xy16(20, 20));
    m(n, o2, 0x608, colors[3]);
    m(n, o2, 0x60C, xy16(20, 5));
    nv3_sync(n, "second channel");
    leave_other();
    m(n, o, 0x608, colors[2]);
    m(n, o, 0x60C, xy16(8, 20));
    nvc_ref_line(&t, &p, 3, 2, 30, 2, 0xFF000000u | colors[0]);
    nvc_ref_line(&t, &p, 30, 2, 30, 12, 0xFF000000u | colors[1]);
    nvc_ref_line(&t, &p, 30, 12, 8, 20, 0xFF000000u | colors[2]);
    t.note = "the last point draws from the first channel's last one";
    nv3_sync(n, "first channel again");
    end_case(n, &t);
}

static void
s_chan(nvc *n, int phase)
{
    unsigned i;
    if (!phase)
        return;
    c_sifm_channels(n);
    c_itm_channels(n, 0);
    c_itm_channels(n, 1);
    for (i = 0; i < sizeof(image_splits) / sizeof(image_splits[0]); i++)
        c_image_channels(n, &image_splits[i]);
    c_polyline_channels(n);
}

/* ---- method forms besides the ones above: GDI types B-E, LIN's polylines, and the 32-bit, polyline and mesh
   forms of 1Bh-1Dh, as envytools' hwtest lists them (pgraph_class_solid.cc: GdiNv3, Line, Tri; rnndb
   graph/nv3_gdi.xml, nv1_solid.xml). 3.37 fills GDI's clipped rectangles with type B, draws text with C, D and
   E, and polylines with LIN's 600h-60Ch (traced in its own channel); no NVIDIA driver sends the others. ---- */

static const u32 mono_rows[4] = { 0xF00FF00Fu, 0x81422418u, 0x00FF00FFu, 0x5AA5C33Cu };

/* Type B: a clip (7F4h top left, 7F8h bottom right, exclusive) and colour (7FCh), then rectangles from two
   corners (800h, 804h), each cut to the clip. */
static void
c_gdi_b(nvc *n, u32 fmt)
{
    static nvc_target t;
    static const int  r[3][4] = {
        { 2,  2,  14, 10 },
        { 20, 6,  37, 22 },
        { 9,  15, 17, 19 }
    };
    nvc_pipe p;
    u32      o;
    unsigned i;
    nvc_case_begin(n, "4B-gdi-b-s%X", fmt);
    if (!(o = start_2d(n, &t, &p, fmt, 0x4B)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x7F4, xy16(5, 4));
    m(n, o, 0x7F8, xy16(30, 20));
    m(n, o, 0x7FC, colors[0]);
    p.clip = 1;
    p.cx0  = 5;
    p.cy0  = 4;
    p.cx1  = 30;
    p.cy1  = 20;
    for (i = 0; i < 3; i++) {
        m(n, o, 0x800 + 8 * i, xy16(r[i][0], r[i][1]));
        m(n, o, 0x804 + 8 * i, xy16(r[i][2], r[i][3]));
        nvc_ref_rect(&t, &p, r[i][0], r[i][1], r[i][2] - r[i][0], r[i][3] - r[i][1], 0xFF000000u | colors[0]);
    }
    t.note = "corners and clip exclusive at the bottom right";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Type C: clip (BECh, BF0h), colour 1 (BF4h), size (BF8h) and point (BFCh), then a transparent monochrome image
   (C00h-DFCh) whose bits run on across rows: 12x4 pixels in two words, the clip cutting its first two columns. */
static void
c_gdi_c(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               o;
    nvc_case_begin(n, "4B-gdi-c-s%X", fmt);
    if (!(o = start_2d(n, &t, &p, fmt, 0x4B)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 1);
    m(n, o, 0xBEC, xy16(6, 0));
    m(n, o, 0xBF0, xy16(40, 24));
    m(n, o, 0xBF4, colors[1]);
    m(n, o, 0xBF8, xy16(12, 4));
    m(n, o, 0xBFC, xy16(4, 5));
    m_data(n, o, 0xC00, 128, mono_rows, 2);
    p.clip = 1;
    p.cx0  = 6;
    p.cx1  = 40;
    p.cy1  = 24;
    ref_mono(&t, &p, 4, 5, 12, 12, 4, mono_rows, 1, 0, colors[1], 0);
    t.note = "bits run on across rows, CGA6 order";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Type D: clip (FE8h, FECh), colour 1 (FF0h), size sent (FF4h) and drawn (FF8h), point (FFCh), then a transparent
   image (1000h-11FCh): rows of 32 bits drawn 20 wide, as NV3GeneralText pads glyph rows. */
static void
c_gdi_d(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               o;
    nvc_case_begin(n, "4B-gdi-d-s%X", fmt);
    if (!(o = start_2d(n, &t, &p, fmt, 0x4B)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 1);
    m(n, o, 0xFE8, xy16(0, 0));
    m(n, o, 0xFEC, xy16(40, 24));
    m(n, o, 0xFF0, colors[1]);
    m(n, o, 0xFF4, xy16(32, 4));
    m(n, o, 0xFF8, xy16(20, 4));
    m(n, o, 0xFFC, xy16(5, 3));
    m_data(n, o, 0x1000, 128, mono_rows, 4);
    ref_mono(&t, &p, 5, 3, 32, 20, 4, mono_rows, 1, 0, colors[1], 0);
    t.note = "32 bits a row, 20 drawn";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Type E: clip (13E4h, 13E8h), colours 0 and 1 (13ECh, 13F0h), sizes (13F4h, 13F8h) and point (13FCh), then an
   opaque image (1400h-15FCh), as NV3MonoScanlineImageTransfer sends it: 28 of 32 columns drawn, the clip cutting
   at 24. */
static void
c_gdi_e(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               o;
    nvc_case_begin(n, "4B-gdi-e-s%X", fmt);
    if (!(o = start_2d(n, &t, &p, fmt, 0x4B)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 1);
    m(n, o, 0x13E4, xy16(0, 0));
    m(n, o, 0x13E8, xy16(24, 24));
    m(n, o, 0x13EC, colors[2]);
    m(n, o, 0x13F0, colors[1]);
    m(n, o, 0x13F4, xy16(32, 3));
    m(n, o, 0x13F8, xy16(28, 3));
    m(n, o, 0x13FC, xy16(2, 10));
    m_data(n, o, 0x1400, 128, mono_rows, 3);
    p.clip = 1;
    p.cx1  = 24;
    p.cy1  = 24;
    ref_mono(&t, &p, 2, 10, 32, 28, 3, mono_rows, 1, colors[2], colors[1], 1);
    t.note = "32 bits a row, 28 drawn, clipped at 24";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* A polyline's points and the colour of the segment that ends at each, for the polyline cases. */
typedef struct poly_pt {
    int x, y;
    u32 color;
} poly_pt;

/* The reference of a polyline through `count` points; `ends` draws each segment's last pixel too (LINE). */
static void
ref_poly(nvc_target *t, const nvc_pipe *p, const poly_pt *v, unsigned count, int ends)
{
    unsigned i;
    for (i = 1; i < count; i++) {
        nvc_ref_line(t, p, v[i - 1].x, v[i - 1].y, v[i].x, v[i].y, 0xFF000000u | v[i].color);
        if (ends)
            nvc_ref_plot(t, p, v[i].x, v[i].y, 0xFF000000u | v[i].color);
    }
}

/* LIN 1Ch polylines as 3.37 draws GDI's: a pair (400h, 404h), points drawn on from the last (500h), then colour
   and point pairs (600h-614h); each segment leaves its last pixel. */
static void
c_polylin(nvc *n, u32 fmt)
{
    static nvc_target    t;
    static const poly_pt v[7] = {
        { 2,  2,  0         },
        { 36, 2,  0xF80000u },
        { 36, 21, 0xF80000u },
        { 4,  21, 0xF80000u },
        { 4,  6,  0x0000F8u },
        { 30, 6,  0x8040C0u },
        { 12, 16, 0x00F800u }
    };
    nvc_pipe p;
    u32      o;
    unsigned i;
    nvc_case_begin(n, "1C-polylin-s%X", fmt);
    if (!(o = start_2d(n, &t, &p, fmt, 0x1C)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, v[1].color);
    m(n, o, 0x400, xy16(v[0].x, v[0].y));
    m(n, o, 0x404, xy16(v[1].x, v[1].y));
    m(n, o, 0x500, xy16(v[2].x, v[2].y));
    m(n, o, 0x504, xy16(v[3].x, v[3].y));
    for (i = 4; i < 7; i++) {
        m(n, o, 0x600 + 8 * (i - 4), v[i].color);
        m(n, o, 0x604 + 8 * (i - 4), xy16(v[i].x, v[i].y));
    }
    ref_poly(&t, &p, v, 7, 0);
    t.note = "Bresenham reference of the NV4 2D chapter";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* LINE 1Bh's other forms: LINE32 (480h-48Ch, X and Y words), then a POLYLINE point (500h), a POLYLINE32 point
   (580h, 584h) and a CPOLYLINE colour and point (600h, 604h), each drawing on from the last with both ends. */
static void
c_line_forms(nvc *n)
{
    static nvc_target    t;
    static const poly_pt v[5] = {
        { 2,  2,  0         },
        { 30, 2,  0xF80000u },
        { 30, 10, 0xF80000u },
        { 10, 18, 0xF80000u },
        { 3,  9,  0x0000F8u }
    };
    nvc_pipe p;
    u32      o;
    nvc_case_begin(n, "1B-line-forms");
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, 0x1B)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, v[1].color);
    m(n, o, 0x480, (u32) v[0].x);
    m(n, o, 0x484, (u32) v[0].y);
    m(n, o, 0x488, (u32) v[1].x);
    m(n, o, 0x48C, (u32) v[1].y);
    m(n, o, 0x500, xy16(v[2].x, v[2].y));
    m(n, o, 0x580, (u32) v[3].x);
    m(n, o, 0x584, (u32) v[3].y);
    m(n, o, 0x600, v[4].color);
    m(n, o, 0x604, xy16(v[4].x, v[4].y));
    ref_poly(&t, &p, v, 5, 1);
    t.note = "Bresenham reference of the NV4 2D chapter, end points drawn";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* LIN 1Ch's 32-bit forms: a LIN32 pair (480h-48Ch) and a POLYLIN32 point (580h, 584h), then a second LIN32
   pair in another colour; last pixels left. */
static void
c_lin_forms(nvc *n)
{
    static nvc_target    t;
    static const poly_pt v[3] = {
        { 2,  2,  0         },
        { 30, 2,  0xF80000u },
        { 30, 12, 0xF80000u }
    };
    nvc_pipe p;
    u32      o;
    nvc_case_begin(n, "1C-lin-forms");
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, 0x1C)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, v[1].color);
    m(n, o, 0x480, (u32) v[0].x);
    m(n, o, 0x484, (u32) v[0].y);
    m(n, o, 0x488, (u32) v[1].x);
    m(n, o, 0x48C, (u32) v[1].y);
    m(n, o, 0x580, (u32) v[2].x);
    m(n, o, 0x584, (u32) v[2].y);
    m(n, o, 0x304, colors[1]);
    m(n, o, 0x480, 5);
    m(n, o, 0x484, 20);
    m(n, o, 0x488, 35);
    m(n, o, 0x48C, 14);
    ref_poly(&t, &p, v, 3, 0);
    nvc_ref_line(&t, &p, 5, 20, 35, 14, 0xFF000000u | colors[1]);
    t.note = "Bresenham reference of the NV4 2D chapter";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* TRIANGLE 1Dh's other forms: TRIANGLE32 (320h-334h), then a strip from it: TRIMESH (400h), TRIMESH32 (480h,
   484h) and CTRIMESH (580h colour, 584h), each vertex replacing the oldest and drawing; then CTRIANGLE (500h
   colour, 504h-50Ch). */
static void
c_tri_forms(nvc *n)
{
    static nvc_target t;
    static const int  v[6][2] = {
        { 2,  2  },
        { 2,  12 },
        { 12, 2  },
        { 12, 12 },
        { 22, 2  },
        { 22, 12 }
    };
    static const int ct[6] = { 26, 2, 38, 2, 32, 12 };
    nvc_pipe         p;
    u32              o;
    unsigned         i;
    nvc_case_begin(n, "1D-tri-forms");
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, 0x1D)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, colors[0]);
    for (i = 0; i < 3; i++) {
        m(n, o, 0x320 + 8 * i, (u32) v[i][0]);
        m(n, o, 0x324 + 8 * i, (u32) v[i][1]);
    }
    m(n, o, 0x400, xy16(v[3][0], v[3][1]));
    m(n, o, 0x480, (u32) v[4][0]);
    m(n, o, 0x484, (u32) v[4][1]);
    m(n, o, 0x580, colors[1]);
    m(n, o, 0x584, xy16(v[5][0], v[5][1]));
    m(n, o, 0x500, colors[2]);
    for (i = 0; i < 3; i++)
        m(n, o, 0x504 + 4 * i, xy16(ct[2 * i], ct[2 * i + 1]));
    for (i = 0; i < 4; i++) {
        const int tri[6] = { v[i][0], v[i][1], v[i + 1][0], v[i + 1][1], v[i + 2][0], v[i + 2][1] };
        nvc_ref_triangle(&t, &p, tri, 0xFF000000u | colors[i < 3 ? 0 : 1]);
    }
    nvc_ref_triangle(&t, &p, ct, 0xFF000000u | colors[2]);
    t.note = "top-left fill rule of the NV4 2D chapter";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

static void
s_forms(nvc *n, int phase)
{
    static const u32 fmts[2] = { NVC_S_X1R5G5B5, NVC_S_X8R8G8B8 };
    unsigned         i;
    if (phase) {
        c_line_forms(n);
        c_lin_forms(n);
        c_tri_forms(n);
        return;
    }
    for (i = 0; i < 2; i++) {
        c_gdi_b(n, fmts[i]);
        c_gdi_c(n, fmts[i]);
        c_gdi_d(n, fmts[i]);
        c_gdi_e(n, fmts[i]);
        c_polylin(n, fmts[i]);
    }
}

/* ---- software methods on a hardware object. Once its patch is built an object's methods go to PGRAPH, which
   traps those its class lacks (INTR bit 0, INVALID bit 0). grService (nv3_mini) passes 200h-308h to
   classSoftwareMethod for the classes and methods its switch names and error-notifies the rest (0800010Ah): 200h
   re-patches the output (mthdSetImageOutput), 300h sets the colour format (mthdSetColorFormat, which invalidates
   the patch to rebuild it), 304h the monochrome one. The display drivers send these only before the patch exists,
   through CACHE1 to the RM (the cases above). Each case below draws once in X8R8G8B8 (300h = 1), the monochrome
   classes in CGA6 (304h = 1), syncs, then sends 200h to a patchcord into a second surface over the target's lower
   half, 304h = 0 (LE) and 300h = 01000000h (X1R5G5B5), and draws the same in 15-bit colours: it must land below,
   in the same colours, the bits in the other order.
   The RM resends the method that rebuilds the patch on the subchannel it last recorded for the object
   (grForceContext). fifoUpdateContext records the last subchannel whose CACHE1 context names the object, and its
   subchannel table keeps entries of freed objects, so the record can name a subchannel the client never used; the
   client's next method on its own subchannel then switches back, PGRAPH resets its volatile state (DEBUG_2 bit 28)
   and the colour is missing (INTR bit 16). Each case binds its object again after the format methods, as a client
   does: mthdSetObject records the subchannel the client uses. ---- */

#define TRAP_ROW 12

typedef struct trap_class {
    const char *id;
    u32         cls;
    int         mono; /* sends 304h, the monochrome format */
    void (*draw)(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, int dy, int c15);
} trap_class;

static void
trap_point(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, int dy, int c15)
{
    static const int pt[4][2] = {
        { 4,  3  },
        { 10, 5  },
        { 20, 8  },
        { 33, 10 }
    };
    unsigned i;
    m(n, o, 0x304, col15(colors[0], c15));
    for (i = 0; i < 4; i++) {
        m(n, o, 0x400 + 4 * i, xy16(pt[i][0], pt[i][1]));
        nvc_ref_plot(t, p, pt[i][0], pt[i][1] + dy, 0xFF000000u | colors[0]);
    }
}

static void
trap_line(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, int dy, int c15)
{
    m(n, o, 0x304, col15(colors[1], c15));
    m(n, o, 0x400, xy16(2, 2));
    m(n, o, 0x404, xy16(30, 9));
    nvc_ref_line(t, p, 2, 2 + dy, 30, 9 + dy, 0xFF000000u | colors[1]);
    nvc_ref_plot(t, p, 30, 9 + dy, 0xFF000000u | colors[1]);
}

static void
trap_lin(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, int dy, int c15)
{
    m(n, o, 0x304, col15(colors[2], c15));
    m(n, o, 0x400, xy16(5, 10));
    m(n, o, 0x404, xy16(36, 1));
    nvc_ref_line(t, p, 5, 10 + dy, 36, 1 + dy, 0xFF000000u | colors[2]);
}

static void
trap_tri(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, int dy, int c15)
{
    const int v[6] = { 2, 1 + dy, 30, 4 + dy, 8, 10 + dy };
    m(n, o, 0x304, col15(colors[3], c15));
    m(n, o, 0x310, xy16(2, 1));
    m(n, o, 0x314, xy16(30, 4));
    m(n, o, 0x318, xy16(8, 10));
    nvc_ref_triangle(t, p, v, 0xFF000000u | colors[3]);
}

/* GDI type E, opaque: the bit order shows 304h. */
static void
trap_gdi(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, int dy, int c15)
{
    m(n, o, 0x13E4, xy16(0, 0));
    m(n, o, 0x13E8, xy16(40, TRAP_ROW));
    m(n, o, 0x13EC, col15(colors[2], c15));
    m(n, o, 0x13F0, col15(colors[1], c15));
    m(n, o, 0x13F4, xy16(32, 2));
    m(n, o, 0x13F8, xy16(32, 2));
    m(n, o, 0x13FC, xy16(4, 3));
    m_data(n, o, 0x1400, 128, mono_rows, 2);
    ref_mono(t, p, 4, 3 + dy, 32, 32, 2, mono_rows, !c15, colors[2], colors[1], 1);
}

static void
trap_bitmap(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, int dy, int c15)
{
    m(n, o, 0x308, col15(colors[2], c15));
    m(n, o, 0x30C, col15(colors[1], c15));
    m(n, o, 0x310, xy16(4, 3));
    m(n, o, 0x314, xy16(32, 2));
    m(n, o, 0x318, xy16(32, 2));
    m_data(n, o, 0x400, 32, mono_rows, 2);
    ref_mono(t, p, 4, 3 + dy, 32, 32, 2, mono_rows, !c15, colors[2], colors[1], 1);
}

/* An image's pixels as IFC and SIFC take them: a word each, or in X1R5G5B5 two a word, the first in the low half. */
static unsigned
image_words(u32 *words, unsigned count, int c15)
{
    unsigned i;
    for (i = 0; i < count; i++)
        if (!c15)
            words[i] = image_pixel(i * 3);
        else if (i & 1)
            words[i / 2] |= col15(image_pixel(i * 3), 1) << 16;
        else
            words[i / 2] = col15(image_pixel(i * 3), 1);
    return c15 ? count / 2 : count;
}

static void
trap_ifc(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, int dy, int c15)
{
    u32      words[32];
    unsigned i, k = image_words(words, 32, c15);
    m(n, o, 0x304, xy16(5, 3));
    m(n, o, 0x308, xy16(8, 4));
    m(n, o, 0x30C, xy16(8, 4));
    m_data(n, o, 0x400, 32, words, k);
    for (i = 0; i < 32; i++)
        nvc_ref_plot(t, p, 5 + (int) (i % 8), 3 + dy + (int) (i / 8), 0xFF000000u | image_pixel(i * 3));
}

static void
trap_sifc(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, int dy, int c15)
{
    u32      words[16];
    unsigned i, k = image_words(words, 16, c15);
    m(n, o, 0x304, xy16(4, 4));
    m(n, o, 0x308, 1u << 20);
    m(n, o, 0x30C, 1u << 20);
    m(n, o, 0x310, 0);
    m(n, o, 0x314, xy16(40, TRAP_ROW));
    m(n, o, 0x318, xy16(6 * 16, 3 * 16));
    m_data(n, o, 0x400, 32, words, k);
    for (i = 0; i < 16; i++)
        nvc_ref_plot(t, p, 6 + (int) (i % 4), 3 + dy + (int) (i / 4), 0xFF000000u | image_pixel(i * 3));
}

static const trap_class trap_classes[] = {
    { "1A-trap-output-format", 0x1A, 0, trap_point  },
    { "1B-trap-output-format", 0x1B, 0, trap_line   },
    { "1C-trap-output-format", 0x1C, 0, trap_lin    },
    { "1D-trap-output-format", 0x1D, 0, trap_tri    },
    { "4B-trap-output-format", 0x4B, 1, trap_gdi    },
    { "22-trap-output-format", 0x22, 1, trap_bitmap },
    { "21-trap-output-format", 0x21, 0, trap_ifc    },
    { "36-trap-output-format", 0x36, 0, trap_sifc   },
};

static void
c_trap(nvc *n, const trap_class *c)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               o, low;
    nvc_case_begin(n, "%s", c->id);
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, c->cls)))
        return;
    low = surface_rows(n, &t, TRAP_ROW);
    m(n, o, 0x300, 1);
    if (c->mono)
        m(n, o, 0x304, 1);
    c->draw(n, o, &t, &p, 0, 0);
    nv3_sync(n, "patch");
    link(n, o, low, 0x204, 0x0E);
    if (c->mono)
        m(n, o, 0x304, 0);
    m(n, o, 0x300, 0x01000000u);
    rebind(n, o);
    c->draw(n, o, &t, &p, TRAP_ROW, 1);
    t.note = "the second draw after 200h, 304h and 300h on the built object";
    nv3_sync(n, "trapped");
    end_case(n, &t);
}

/* Pattern 18h (06h) through a ROP stage as c_rop wires it, ROP F0h (the pattern alone): its colour format (300h)
   and monochrome format (304h) sent again once the patch is built; the second rectangle, in the lower half, takes
   the pattern's colours in X1R5G5B5 and its bits in LE order. PGRAPH stores the bitmap in the order of the
   format it has when 318h-31Ch come (envytools MthdPatternMono), so they are sent again after 304h. */
static void
c_trap_pattern(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, op, r, pat, bits = 0xC0300C03u;
    nvc_case_begin(n, "18-trap-format");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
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
    m(n, pat, 0x300, 0x00000001u);
    m(n, pat, 0x304, 1);
    link(n, r, op, 0x204, 0x33);
    link(n, s, op, 0x208, 0x0E);
    link(n, o, op, 0x20C, 0x0E);
    link(n, pat, op, 0x210, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    m(n, r, 0x300, 0xF0);
    m(n, pat, 0x308, 0);
    m(n, pat, 0x310, colors[2]);
    m(n, pat, 0x314, colors[0]);
    m(n, pat, 0x318, bits);
    m(n, pat, 0x31C, bits);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, colors[1]);
    m(n, o, 0x400, xy16(4, 1));
    m(n, o, 0x404, xy16(30, 10));
    p.op           = 1;
    p.rop          = 0xF0;
    p.pattern      = 1;
    p.pat_select   = 1;
    p.pat_bits[0]  = mirror_bytes(bits);
    p.pat_bits[1]  = p.pat_bits[0];
    p.pat_color[0] = 0xFF000000u | colors[2];
    p.pat_color[1] = 0xFF000000u | colors[0];
    nvc_ref_rect(&t, &p, 4, 1, 30, 10, 0xFF000000u | colors[1]);
    nv3_sync(n, "patch");
    m(n, pat, 0x304, 0);
    m(n, pat, 0x300, 0x01000000u);
    rebind(n, pat);
    m(n, pat, 0x310, col15(colors[2], 1));
    m(n, pat, 0x314, col15(colors[0], 1));
    m(n, pat, 0x318, bits);
    m(n, pat, 0x31C, bits);
    m(n, o, 0x304, colors[1]); /* the switch back to the rectangle's subchannel reset VALID */
    m(n, o, 0x400, xy16(4, 13));
    m(n, o, 0x404, xy16(30, 10));
    p.pat_bits[0] = bits;
    p.pat_bits[1] = bits;
    nvc_ref_rect(&t, &p, 4, 13, 30, 10, 0xFF000000u | colors[1]);
    t.note = "second rectangle: X1R5G5B5 pattern colours, LE bits";
    nv3_sync(n, "trapped");
    end_case(n, &t);
}

/* Image solid 17h (03h) as the colour key of c_ifc's keyed image. Once the patch is built 300h and 304h go to
   PGRAPH's 03h, which has no 300h (NV3 takes the format from the context; envytools hwtest MthdCtxFormat is NV4
   on): it traps, and grService passes only 200h of classes 01h-05h to classSoftwareMethod and error-notifies the
   rest (0800010Ah). The format stays X8R8G8B8, the key 304h reaches PGRAPH as 000003E0h, and no pixel of the
   second image, in the lower half, matches it: it draws whole. */
static void
c_trap_key(nvc *n)
{
    static nvc_target t;
    u32               s, o, op, k, data[32];
    unsigned          i, pass;
    nvc_pipe          p;
    nvc_case_begin(n, "17-format-after-patch");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x21, 0);
    op   = object(n, 0x15, 0);
    k    = object(n, 0x17, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    for (i = 0; i < 32; i++)
        data[i] = image_pixel(i);
    data[5] = data[17] = data[30] = 0x00F800u;
    link(n, o, op, 0x204, 0x0E);
    link(n, k, op, 0x208, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    m(n, k, 0x300, 0x00100001u);
    m(n, k, 0x304, 0xFF00F800u);
    p.key      = 1;
    p.key_argb = 0xFF00F800u;
    m(n, o, 0x300, 1);
    for (pass = 0; pass < 2; pass++) {
        m(n, o, 0x304, xy16(5, 4 + TRAP_ROW * (int) pass));
        m(n, o, 0x308, xy16(8, 4));
        m(n, o, 0x30C, xy16(8, 4));
        m_data(n, o, 0x400, 32, data, 32);
        for (i = 0; i < 32; i++)
            nvc_ref_plot(&t, &p, 5 + (int) (i % 8), 4 + TRAP_ROW * (int) pass + (int) (i / 8),
                         0xFF000000u | data[i]);
        nv3_sync(n, pass ? "trapped" : "patch");
        if (!pass) {
            m(n, k, 0x300, 0x01000000u);
            m(n, k, 0x304, col15(0x00F800u, 1));
            p.key = 0;
        }
    }
    t.note = "the second image whole: 300h on 03h error-notified, the key read as X8R8G8B8";
    end_case(n, &t);
}

/* Blit 1Fh (10h): a second source patched into 204h once the patch is built (trapped, mthdSetImageInput): the
   second blit copies from it, a surface over the source's lower half. */
static void
c_trap_blit(nvc *n)
{
    static nvc_target src, dst;
    u32               ss, ss2, sd, b, x, y;
    nvc_case_begin(n, "1F-trap-input");
    nvc_target_init(n, &src, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &src);
    nvc_target_init(n, &dst, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &dst);
    ss  = surface(n, &src);
    ss2 = surface_rows(n, &src, TRAP_ROW);
    sd  = surface(n, &dst);
    b   = object(n, 0x1F, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, ss, b, 0x204, 0x0E);
    link(n, b, sd, 0x204, 0x0E);
    m(n, b, 0x300, xy16(2, 3));
    m(n, b, 0x304, xy16(20, 1));
    m(n, b, 0x308, xy16(12, 8));
    nv3_sync(n, "patch");
    link(n, ss2, b, 0x204, 0x0E);
    rebind(n, b);
    m(n, b, 0x300, xy16(2, 3));
    m(n, b, 0x304, xy16(4, 13));
    m(n, b, 0x308, xy16(12, 8));
    for (y = 0; y < 8; y++)
        for (x = 0; x < 12; x++) {
            nvc_ref_raw(&dst, 20 + (int) x, 1 + (int) y, src.ref[(3 + y) * src.w + 2 + x]);
            nvc_ref_raw(&dst, 4 + (int) x, 13 + (int) y, src.ref[(TRAP_ROW + 3 + y) * src.w + 2 + x]);
        }
    dst.note = "the second blit from the source's lower half";
    nv3_sync(n, "trapped");
    end_case(n, &dst);
}

/* Image to memory 25h (14h). X1R5G5B5 from an X8R8G8B8 surface fails PGRAPH's draw check (the colour format's
   depth against the surface's, with DEBUG_3 bit 22, INTR bit 20; envytools pgraph_prep_draw), which grService only
   acks: nothing is stored. The patch is built in X1R5G5B5: the first store fails. 300h back at X8R8G8B8 on the
   built object goes to the RM (grService passes 300h of 14h on), which keeps it in the object without touching
   the context: the second store fails too. 200h, a new input, goes to mthdSetImageInput, which invalidates the
   old patchcord's source (the surface; grInvalidateImagePatchcord), not 25h's own context (traced: the RM writes
   no context): the third store fails as well. */
static void
c_trap_itm(nvc *n)
{
    static nvc_target src, dst;
    static const int  at[3][2] = {
        { 20, 10 },
        { 4,  1  },
        { 4,  13 }
    };
    u32 ss, o, pass;
    nvc_case_begin(n, "25-trap-format");
    nvc_target_init(n, &src, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &src);
    nvc_target_init(n, &dst, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &dst);
    ss = surface(n, &src);
    o  = object(n, 0x25, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, ss, o, 0x200, 0x0E);
    m(n, o, 0x304, H_FBDMA);
    for (pass = 0; pass < 3; pass++) {
        if (pass == 2)
            link(n, ss, o, 0x200, 0x0E);
        else
            m(n, o, 0x300, pass ? nv3_format(NVC_S_X8R8G8B8) : 0x01000000u);
        m(n, o, 0x308, xy16(2, 3));
        m(n, o, 0x30C, xy16(12, 8));
        m(n, o, 0x310, dst.pitch);
        m(n, o, 0x314, test_off + dst.offset + (u32) at[pass][1] * dst.pitch + (u32) at[pass][0] * 4);
        nv3_sync(n, pass == 0 ? "patch" : pass == 1 ? "trapped"
                                                    : "new input");
    }
    dst.note = "nothing at (20, 10), (4, 1) or (4, 13): the context stays X1R5G5B5";
    end_case(n, &dst);
}

/* Memory to memory 39h (0Dh): its DMA objects (300h, 304h) and buffer notifier (308h) sent again after a copy;
   PGRAPH traps them and grService passes 300h-308h of 0Dh to classSoftwareMethod; the second copy lands below. */
static void
c_trap_m2mf(nvc *n)
{
    static nvc_target t;
    u32               o, img, data[16 * 6], pass;
    unsigned          i;
    nvc_case_begin(n, "39-trap-dma");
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
    for (pass = 0; pass < 2; pass++) {
        const u32 y0 = 2 + pass * TRAP_ROW;
        m(n, o, 0x300, H_FBDMA);
        m(n, o, 0x304, H_FBDMA);
        m(n, o, 0x308, H_NOTIFY);
        m(n, o, 0x30C, test_off + img);
        m(n, o, 0x310, test_off + t.offset + y0 * t.pitch + 6 * 4);
        m(n, o, 0x314, 16 * 4);
        m(n, o, 0x318, t.pitch);
        m(n, o, 0x31C, 16 * 4);
        m(n, o, 0x320, 6);
        m(n, o, 0x324, 0x101);
        m(n, o, 0x328, 0);
        for (i = 0; i < 16 * 6; i++)
            nvc_ref_raw(&t, 6 + (int) (i % 16), (int) y0 + (int) (i / 16), data[i]);
        nv3_sync(n, pass ? "trapped" : "copy");
    }
    end_case(n, &t);
}

/* Scaled image from memory 37h (0Eh): after a draw from an X8R8G8B8 image, a new output (200h), the image's DMA
   object (304h) and X1R5G5B5 (300h) on the built object; the second draw reads an X1R5G5B5 image of the same
   colours into the lower half. The switch from the sync's subchannel reset VALID (DEBUG_2 bit 28), so the clip and
   output (308h-31Ch) are sent again before the image. */
static void
c_trap_sifm(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               o, low, img, img15, data[48], half[24];
    unsigned          i;
    nvc_case_begin(n, "37-trap-output-format");
    for (i = 0; i < 48; i++)
        data[i] = image_pixel(i);
    for (i = 0; i < 24; i++)
        half[i] = col15(data[2 * i], 1) | col15(data[2 * i + 1], 1) << 16;
    img   = nvc_vram_alloc(n, sizeof(data), 256);
    img15 = nvc_vram_alloc(n, sizeof(half), 256);
    nvc_vram_write(n, img, data, sizeof(data));
    nvc_vram_write(n, img15, half, sizeof(half));
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, 0x37)))
        return;
    low = surface_rows(n, &t, TRAP_ROW);
    sifm_out(n, o, 10, 3, 8, 6, 1u << 20);
    m(n, o, 0x308, 0); /* a clip size without its point raises MISSING (VALID bit 31) */
    m(n, o, 0x30C, xy16(40, TRAP_ROW));
    sifm_in(n, o, img);
    nv3_sync(n, "patch");
    link(n, o, low, 0x204, 0x0E);
    m(n, o, 0x304, H_FBDMA);
    m(n, o, 0x300, 0x01000000u);
    rebind(n, o);
    m(n, o, 0x308, 0);
    m(n, o, 0x30C, xy16(40, 24 - TRAP_ROW));
    m(n, o, 0x310, xy16(10, 3));
    m(n, o, 0x314, xy16(8, 6));
    m(n, o, 0x318, 1u << 20);
    m(n, o, 0x31C, 1u << 20);
    m(n, o, 0x400, xy16(8, 6));
    m(n, o, 0x404, 16);
    m(n, o, 0x408, test_off + img15);
    m(n, o, 0x40C, 0);
    for (i = 0; i < 48; i++) {
        nvc_ref_plot(&t, &p, 10 + (int) (i % 8), 3 + (int) (i / 8), 0xFF000000u | data[i]);
        nvc_ref_plot(&t, &p, 10 + (int) (i % 8), 3 + TRAP_ROW + (int) (i / 8), 0xFF000000u | data[i]);
    }
    t.note = "the second image read as X1R5G5B5 into the lower half";
    nv3_sync(n, "trapped");
    end_case(n, &t);
}

static void
s_trap(nvc *n, int phase)
{
    unsigned i;
    if (!phase)
        return;
    for (i = 0; i < sizeof(trap_classes) / sizeof(trap_classes[0]); i++)
        c_trap(n, &trap_classes[i]);
    c_trap_pattern(n);
    c_trap_key(n);
    c_trap_blit(n);
    c_trap_itm(n);
    c_trap_m2mf(n);
    c_trap_sifm(n);
}

/* ---- errors: what grService does with the interrupts PGRAPH raises for a method its class lacks, a draw its
   check refuses and a notify out of order (NT4 nv3_mini grService, notifyMethodComplete; envytools nvhw/pgraph.c,
   hwtest pgraph_mthd.cc and pgraph_mthd_misc.cc), and grDmaService with DMA faults. Both RMs set DEBUG_2 bit 28
   (an object switch resets VALID's colour bit) and DEBUG_3 bits 20 and 22 (data and format checks): 1131F101h,
   0150F531h in the traces ---- */

/* A 40x24 X8R8G8B8 target and a rectangle with notifier `note` drawn once into it (notify_rect); its surface in
   `*s`. 0 when the RM refused an object or the notifier; the case is then skipped. */
static u32
notify_start(nvc *n, nvc_target *t, nvc_pipe *p, u32 note, u32 *s)
{
    u32 o;
    nvc_target_init(n, t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, t);
    nvc_pipe_init(p);
    p->op = 3;
    *s    = surface(n, t);
    o     = object(n, 0x1E, 0);
    if (n->case_refused || !(note == H_NOTIFY_WIDE ? wide_notifier : case_notifiers)) {
        n->case_refused = 1;
        skip_case(n, "class or case notifier refused");
        return 0;
    }
    notify_rect(n, *s, o, t, p, note);
    return o;
}

/* A rectangle of colour `c` at (20, 9), 15x11, and its reference. */
static void
second_rect(nvc *n, u32 o, nvc_target *t, const nvc_pipe *p, u32 c)
{
    m(n, o, 0x304, c);
    m(n, o, 0x400, xy16(20, 9));
    m(n, o, 0x404, xy16(15, 11));
    nvc_ref_rect(t, p, 20, 9, 15, 11, 0xFF000000u | c);
}

/* A method class 07h lacks (308h) after a notify: PGRAPH traps it (INVALID bit 0) and grService, finding no
   software method of the class for it, error-notifies 0800010Ah: the record names 308h with status 010Ah. */
static void
c_err_method(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE);
    nvc_pipe          p;
    u32               s, o;
    nvc_case_begin(n, "1E-error-no-method");
    if (!(o = notify_start(n, &t, &p, H_NOTIFY_CASE, &s)))
        return;
    record_clear(own);
    m(n, o, 0x104, 0);
    m(n, o, 0x308, 0x12345678u);
    record_wait(n, own);
    record_log(n, "after 308h", own);
    nvc_check(n, record_written(own) && record_method(own) == 0x308 && record_status(own) == 0x010A,
              "the RM error-notified 308h with 0800010Ah");
    second_rect(n, o, &t, &p, colors[1]);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* NOTIFY on a rectangle never patched to a surface: mthdGrSetNotify marks the object, but grLoadNotify writes
   PGRAPH's NOTIFY only for an object whose patch is valid, and nothing of the object reaches PGRAPH. Its colour
   (304h) fails grValidateRender (grValidateImagePatchcord: 0C000117h), which the RM error-notifies: the record
   names 304h with status 0117h, never a completion, and nothing is drawn. Patched afterwards, it draws, and the
   notify asked for before the patch never comes: the record stays. */
static void
c_notify_unwired(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE);
    nvc_pipe          p;
    u32               s, o;
    nvc_case_begin(n, "1E-notify-unwired");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x1E, 0);
    if (n->case_refused || !case_notifiers) {
        n->case_refused = 1;
        skip_case(n, "class or case notifier refused");
        return;
    }
    m(n, o, 0x100, H_NOTIFY_CASE);
    m(n, o, 0x300, 1);
    record_clear(own);
    m(n, o, 0x104, 0);
    m(n, o, 0x304, colors[0]);
    m(n, o, 0x400, xy16(2, 3));
    m(n, o, 0x404, xy16(12, 7));
    nv3_sync(n, "unwired");
    record_log(n, "unwired", own);
    nvc_check(n, record_written(own) && record_method(own) == 0x304 && record_status(own) == 0x0117,
              "the RM error-notified 304h of the unwired object (0C000117h)");
    link(n, o, s, 0x204, 0x0E);
    second_rect(n, o, &t, &p, colors[1]);
    nv3_sync(n, "wired");
    record_log(n, "wired", own);
    nvc_check(n, record_method(own) == 0x304 && record_status(own) == 0x0117,
              "no completion of the notify asked for before the patch");
    end_case(n, &t);
}

/* NOTIFY style 2: PGRAPH writes the record itself in slot 2 of the notifier (20h on), the time and nothing in the
   RM's fields, with no interrupt; slot 0 stays as it was. */
static void
c_notify_style(nvc *n)
{
    static nvc_target t;
    volatile u8      *slot0 = record(n, REC_WIDE), *slot2 = record(n, REC_WIDE + 0x20);
    nvc_pipe          p;
    u32               s, o;
    nvc_case_begin(n, "1E-notify-style-2");
    if (!(o = notify_start(n, &t, &p, H_NOTIFY_WIDE, &s)))
        return;
    record_clear(slot0);
    record_clear(slot2);
    m(n, o, 0x104, 2);
    second_rect(n, o, &t, &p, colors[1]);
    nv3_sync(n, "notify");
    record_log(n, "slot 0", slot0);
    record_log(n, "slot 2", slot2);
    nvc_check(n, record_written(slot2) && !record_status(slot2) && !record_method(slot2) && !record_handle(slot2),
              "PGRAPH wrote slot 2 itself");
    nvc_check(n, !record_written(slot0), "slot 0 untouched");
    end_case(n, &t);
}

/* NOTIFY twice before a method completes: the second raises INVALID bit 12 and is dropped; grService has no
   software method to run and restarts PGRAPH. The first stands: the colour after it completes it and PGRAPH writes
   the style-0 record. */
static void
c_notify_double(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE);
    nvc_pipe          p;
    u32               s, o;
    nvc_case_begin(n, "1E-notify-double");
    if (!(o = notify_start(n, &t, &p, H_NOTIFY_CASE, &s)))
        return;
    record_clear(own);
    m(n, o, 0x104, 0);
    m(n, o, 0x104, 0);
    second_rect(n, o, &t, &p, colors[1]);
    nv3_sync(n, "draw");
    record_log(n, "own", own);
    nvc_check(n, record_written(own) && !record_method(own) && !record_status(own), "PGRAPH wrote the first notify");
    end_case(n, &t);
}

/* NOTIFY on one rectangle, then a method of another: the object switch with the notify pending raises INVALID bit
   16 (hwtest MthdCtxSwitch), which grService acknowledges. Asserted: the second rectangle draws; the record is
   logged. */
static void
c_notify_switch(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE);
    nvc_pipe          p;
    u32               s, o, o2;
    nvc_case_begin(n, "1E-notify-switch");
    if (!(o = notify_start(n, &t, &p, H_NOTIFY_CASE, &s)))
        return;
    o2 = object(n, 0x1E, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o2, s, 0x204, 0x0E);
    m(n, o2, 0x300, 1);
    m(n, o2, 0x304, colors[2]);
    m(n, o2, 0x400, xy16(2, 14));
    m(n, o2, 0x404, xy16(12, 7));
    nvc_ref_rect(&t, &p, 2, 14, 12, 7, 0xFF000000u | colors[2]);
    nv3_sync(n, "patch");
    record_clear(own);
    m(n, o, 0x104, 0);
    second_rect(n, o2, &t, &p, colors[1]);
    nv3_sync(n, "switch");
    record_log(n, "own (INFO)", own);
    end_case(n, &t);
}

/* NOTIFY with data 10h: with DEBUG_3 bit 20 PGRAPH raises INVALID bit 4 and arms nothing (hwtest MthdNotify), and
   grService restarts PGRAPH. The rectangle after it draws and no record comes. */
static void
c_notify_data(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE);
    nvc_pipe          p;
    u32               s, o;
    nvc_case_begin(n, "1E-notify-data");
    if (!(o = notify_start(n, &t, &p, H_NOTIFY_CASE, &s)))
        return;
    record_clear(own);
    m(n, o, 0x104, 0x10);
    second_rect(n, o, &t, &p, colors[1]);
    nv3_sync(n, "draw");
    record_log(n, "own", own);
    nvc_check(n, !record_written(own), "no record from a refused notify");
    end_case(n, &t);
}

/* NOTIFY on a rectangle that has no notifier (100h never sent): its completion finds no DMA object and PGRAPH
   raises DMA_INTR bit 0, which grDmaService clears. Asserted: both rectangles draw. */
static void
c_notify_nodma(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               o;
    nvc_case_begin(n, "1E-notify-no-dma");
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, 0x1E)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, colors[0]);
    m(n, o, 0x400, xy16(2, 3));
    m(n, o, 0x404, xy16(12, 7));
    nvc_ref_rect(&t, &p, 2, 3, 12, 7, 0xFF000000u | colors[0]);
    nv3_sync(n, "patch");
    m(n, o, 0x104, 0);
    second_rect(n, o, &t, &p, colors[1]);
    nv3_sync(n, "notify");
    end_case(n, &t);
}

/* A LINE32 end past 16 bits (X 10002h): the vertex notes it in X_MISC and the draw check raises INTR bit 12
   (pgraph_prep_draw), which grService acknowledges: nothing drawn. The line after it, in range, draws. */
static void
c_xy_range(nvc *n)
{
    static nvc_target    t;
    static const poly_pt v[2] = {
        { 2,  10, 0         },
        { 30, 10, 0x00F800u }
    };
    nvc_pipe p;
    u32      o;
    nvc_case_begin(n, "1B-xy-range");
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, 0x1B)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, colors[0]);
    m(n, o, 0x480, 2);
    m(n, o, 0x484, 2);
    m(n, o, 0x488, 0x10002u);
    m(n, o, 0x48C, 2);
    nv3_sync(n, "range");
    m(n, o, 0x304, v[1].color);
    m(n, o, 0x480, (u32) v[0].x);
    m(n, o, 0x484, (u32) v[0].y);
    m(n, o, 0x488, (u32) v[1].x);
    m(n, o, 0x48C, (u32) v[1].y);
    ref_poly(&t, &p, v, 2, 1);
    nv3_sync(n, "line");
    end_case(n, &t);
}

/* A rectangle without its colour: the sync's object switch cleared VALID's colour bit, so the draw check raises
   INTR bit 16. grService error-notifies 06010113h for the object marked by the notify pending at the draw, and
   writes VALID 33h: the record names 404h with status 0113h, nothing is drawn. The next rectangle, with its
   colour, draws. */
static void
c_missing(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE);
    nvc_pipe          p;
    u32               s, o;
    nvc_case_begin(n, "1E-missing-color");
    if (!(o = notify_start(n, &t, &p, H_NOTIFY_CASE, &s)))
        return;
    record_clear(own);
    m(n, o, 0x400, xy16(20, 9));
    m(n, o, 0x104, 0);
    m(n, o, 0x404, xy16(15, 11));
    record_wait(n, own);
    record_log(n, "after 404h", own);
    nvc_check(n, record_written(own) && record_method(own) == 0x404 && record_status(own) == 0x0113,
              "the RM error-notified 404h with 06010113h");
    m(n, o, 0x304, colors[1]);
    m(n, o, 0x400, xy16(4, 14));
    m(n, o, 0x404, xy16(10, 6));
    nvc_ref_rect(&t, &p, 4, 14, 10, 6, 0xFF000000u | colors[1]);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* A pattern shape of 3: PGRAPH raises INVALID bit 4 (hwtest MthdPatternShape takes 0-2) and grService restarts it.
   The shape sent after it, 0 (8x8), stands: a pattern-copy rectangle (ROP F0h) shows the 8x8 pattern. */
static void
c_err_data(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, op, r, pat, bits = 0xC3A55A3Cu;
    nvc_case_begin(n, "18-error-shape");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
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
    m(n, pat, 0x304, 1);
    link(n, r, op, 0x204, 0x33);
    link(n, s, op, 0x208, 0x0E);
    link(n, o, op, 0x20C, 0x0E);
    link(n, pat, op, 0x210, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    m(n, r, 0x300, 0xF0);
    m(n, pat, 0x308, 3);
    m(n, pat, 0x308, 0);
    m(n, pat, 0x310, 0xFF0000F8u);
    m(n, pat, 0x314, 0xFFF80000u);
    m(n, pat, 0x318, bits);
    m(n, pat, 0x31C, ~bits);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 0x00F8F800u);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(30, 17));
    p.op           = 1;
    p.rop          = 0xF0;
    p.pattern      = 1;
    p.pat_select   = 1;
    p.pat_bits[0]  = mirror_bytes(bits);
    p.pat_bits[1]  = mirror_bytes(~bits);
    p.pat_color[0] = 0xFF0000F8u;
    p.pat_color[1] = 0xFFF80000u;
    nvc_ref_rect(&t, &p, 4, 3, 30, 17, 0xFFF8F800u);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* An M2MF copy whose destination runs past the frame buffer DMA's limit. NV3's 0Dh has one DMA object, its other
   side raw VRAM (CTX_SWITCH_C bit 16); with both objects in VRAM the RM makes the source the raw side (traced), so
   the destination is the one checked: PGRAPH raises DMA_INTR bit 12 and copies nothing (nvhw/pgraph.c),
   grDmaService clears DMA_INTR. The copy after it, in range, lands; the sync between them reset VALID, so it sends
   every copy method again. */
static void
c_m2mf_limit(nvc *n)
{
    static nvc_target t;
    u32               o, img, data[16 * 6], pass;
    unsigned          i;
    nvc_case_begin(n, "39-dma-limit");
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
    for (pass = 0; pass < 2; pass++) {
        m(n, o, 0x30C, test_off + img);
        m(n, o, 0x310, pass ? test_off + t.offset + 12 * t.pitch + 6 * 4 : fb_end - 0x20);
        m(n, o, 0x314, 16 * 4);
        m(n, o, 0x318, t.pitch);
        m(n, o, 0x31C, 16 * 4);
        m(n, o, 0x320, 6);
        m(n, o, 0x324, 0x101);
        m(n, o, 0x328, 0);
        if (!pass)
            nv3_sync(n, "past the limit");
    }
    for (i = 0; i < 16 * 6; i++)
        nvc_ref_raw(&t, 6 + (int) (i % 16), 12 + (int) (i / 16), data[i]);
    nv3_sync(n, "copy");
    end_case(n, &t);
}

static void
s_err(nvc *n, int phase)
{
    if (!phase)
        return;
    c_err_method(n);
    c_notify_unwired(n);
    c_notify_style(n);
    c_notify_double(n);
    c_notify_switch(n);
    c_notify_data(n);
    c_xy_range(n);
    c_missing(n);
    c_err_data(n);
    c_m2mf_limit(n);
    c_notify_nodma(n);
}

/* ---- colour formats and what PGRAPH does with them: the RM's 300h through grColorFormatTable gives CTX_SWITCH
   bits 2:0, bit 20 its alpha bit 3; envytools nvhw/pgraph.c expands colours (pgraph_expand_color), blends
   (nv03_pgraph_do_blend), dithers 15-bit stores (nv01_pgraph_dither_10to5) and runs the ROP (nv03_pgraph_rop) ----
   */

enum { CF_15,
       CF_32,
       CF_30,
       CF_Y8,
       CF_Y16,
       CF_YUV };

typedef struct ifc_format {
    const char *id;
    u32         rm; /* 300h */
    int         kind;
    unsigned    bytes; /* a pixel's in the data words, low pixel first */
} ifc_format;

static const ifc_format ifc_formats[] = {
    { "21-ifc-cf-x1r5g5b5",    0x01000000u, CF_15,  2 },
    { "21-ifc-cf-x8r8g8b8",    0x00000001u, CF_32,  4 },
    { "21-ifc-cf-a2r10g10b10", 0x00000002u, CF_30,  4 },
    { "21-ifc-cf-y8",          0x01010000u, CF_Y8,  1 },
    { "21-ifc-cf-y16",         0x01010001u, CF_Y16, 2 },
    { "21-ifc-cf-yuv422",      0x00020000u, CF_YUV, 2 },
};

/* Values `v` as one INFO line. */
static void
log_values(nvc *n, const char *what, const u32 *v, unsigned count)
{
    char     line[200];
    unsigned at = (unsigned) nvc_fmt(line, sizeof(line), "  INFO %s:", what), i;
    for (i = 0; i < count && at < sizeof(line) - 8; i++)
        at += (unsigned) nvc_fmt(line + at, sizeof(line) - at, " %06X", v[i]);
    nvc_log(n, "%s", line);
}

/* An 8x2 image from CPU 21h in one colour format into X8R8G8B8: each pixel the X8R8G8B8 colour its format
   expands to (pgraph_expand_color, then the top 8 of 10 bits a channel). Y8 is a grey level. Y16 (format 4) has no
   source for how many bytes a pixel takes in the data words: 01010001h carries the bit 24 that the two-a-word
   formats here carry (01000000h X1R5G5B5, 01010000h Y8, both drawn so), but the RM drops it (mthdSetColorFormat
   masks FEEFFFFFh, grColorFormatTable holds 10001h), so 01010001h and 00010001h reach PGRAPH alike, and envytools
   (pgraph_expand_color) reads format 4 as A16Y16, a pixel a word with Y in the low half. The case sends two a word;
   its 16 pixels are logged as INFO beside both readings, not compared. YUV 4:2:2 has no source for its decoding (no
   YUV case in nv03_pgraph_rop): its pixels are logged, not compared. */
static void
c_ifc_format(nvc *n, const ifc_format *f)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               o, words[16], two[16], one[8];
    unsigned          i;
    nvc_case_begin(n, "%s", f->id);
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, 0x21)))
        return;
    nvc_fill(words, 0, sizeof(words));
    for (i = 0; i < 16; i++) {
        const u32 c = image_pixel(i), y = (i * 17u) & 0xFF, r = c >> 16, g = (c >> 8) & 0xFF, b = c & 0xFF;
        u32       enc, want = c;
        switch (f->kind) {
            case CF_15:
                enc = col15(c, 1);
                break;
            case CF_30:
                enc = r << 22 | g << 12 | b << 2;
                break;
            case CF_Y8:
                enc = y, want = y * 0x010101u;
                break;
            case CF_Y16:
                enc = y << 8 | 0x55, want = y * 0x010101u;
                two[i] = want;
                if (!(i & 1))
                    one[i / 2] = want; /* word i / 2's low half: pixel i */
                break;
            case CF_YUV:
                enc = (i & 1) ? 0x80 | y << 8 : 0x40 | y << 8;
                break;
            default:
                enc = c;
                break;
        }
        words[i * f->bytes / 4] |= enc << (8 * ((i * f->bytes) & 3));
        if (f->kind == CF_YUV || f->kind == CF_Y16)
            t.care[(4 + i / 8) * t.w + 5 + i % 8] = 0;
        else
            nvc_ref_plot(&t, &p, 5 + (int) (i % 8), 4 + (int) (i / 8), 0xFF000000u | want);
    }
    m(n, o, 0x300, f->rm);
    m(n, o, 0x304, xy16(5, 4));
    m(n, o, 0x308, xy16(8, 2));
    m(n, o, 0x30C, xy16(8, 2));
    m_data(n, o, 0x400, 32, words, 16 * f->bytes / 4);
    if (f->kind == CF_YUV)
        t.note = "YUV 4:2:2 pixels logged as INFO, not compared: no source decodes them";
    if (f->kind == CF_Y16)
        t.note = "Y16 pixels logged as INFO, not compared: no source gives their packing";
    nv3_sync(n, "draw");
    if (f->kind == CF_YUV || f->kind == CF_Y16)
        nvc_log_block(n, &t, 5, 4, 8, 2, "drawn");
    if (f->kind == CF_Y16) {
        log_values(n, "two a word (bit 24), rows 4 and 5", two, 16);
        log_values(n, "a word each (A16Y16), row 4; row 5 gets no data", one, 8);
    }
    end_case(n, &t);
}

/* A channel of an op-1Dh blend into a 32-bit surface: nv03_pgraph_do_blend at 5 bits of alpha over 10-bit channels,
   the stored 8 bits the top of the 10. */
static u32
blend8(u32 s, u32 d, u32 a)
{
    const u32 f = a >> 3;
    if (f == 31)
        return s;
    return (d * (32 - f) + s * f) >> 5;
}

/* An 8x2 A8R8G8B8 image with alpha (300h 00100001h): the RM sets OP 1Dh for SRCCOPY, so each pixel goes over the
   destination by its alpha (nv03_pgraph_rop, op 1Dh); alpha 0 stores nothing. */
static void
c_ifc_alpha(nvc *n)
{
    static nvc_target t;
    static const u32  alphas[4] = { 0x00, 0xFF, 0x80, 0x40 };
    nvc_pipe          p;
    u32               o, data[16];
    unsigned          i;
    nvc_case_begin(n, "21-ifc-alpha");
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, 0x21)))
        return;
    for (i = 0; i < 16; i++) {
        const int x = 5 + (int) (i % 8), y = 4 + (int) (i / 8);
        const u32 c = image_pixel(i), a = alphas[i % 4], d = t.ref[y * t.w + x];
        data[i] = a << 24 | c;
        nvc_ref_raw(&t, x, y,
                    blend8(c >> 16, (d >> 16) & 0xFF, a) << 16 | blend8((c >> 8) & 0xFF, (d >> 8) & 0xFF, a) << 8
                        | blend8(c & 0xFF, d & 0xFF, a));
    }
    m(n, o, 0x300, 0x00100001u);
    m(n, o, 0x304, xy16(5, 4));
    m(n, o, 0x308, xy16(8, 2));
    m(n, o, 0x30C, xy16(8, 2));
    m_data(n, o, 0x400, 32, data, 16);
    t.note = "alpha 0, FFh, 80h, 40h; nv03_pgraph_do_blend";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* A pattern-copy rectangle (ROP F0h) whose colour 0 has alpha 0: with the ROP ops (09h-15h) a pattern pixel of
   alpha 0 stores nothing (nv03_pgraph_rop), so only the colour-1 bits draw. */
static void
c_pattern_alpha(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, op, r, pat, bits = 0x3CC3A55Au, x, y;
    nvc_case_begin(n, "18-pattern-alpha");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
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
    m(n, pat, 0x304, 1);
    link(n, r, op, 0x204, 0x33);
    link(n, s, op, 0x208, 0x0E);
    link(n, o, op, 0x20C, 0x0E);
    link(n, pat, op, 0x210, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    m(n, r, 0x300, 0xF0);
    m(n, pat, 0x308, 0);
    m(n, pat, 0x310, 0x000000F8u);
    m(n, pat, 0x314, 0xFFF80000u);
    m(n, pat, 0x318, bits);
    m(n, pat, 0x31C, bits);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 0x00F8F800u);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(30, 17));
    for (y = 3; y < 20; y++)
        for (x = 4; x < 34; x++)
            if (mono_bit(bits, (y & 3) * 8 + (x & 7), 1))
                nvc_ref_raw(&t, (int) x, (int) y, 0xF80000u);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* NV3's ordered dither of a 10-bit channel to 5 bits (envytools nvhw/pgraph.c, nv01_pgraph_dither_10to5): the
   three bits under the kept five pick how many of a 2x2 cell's pixels, by a 4x4 table of 4x4 blocks, step up. */
static u32
dither5(u32 v10, int x, int y, int g)
{
    static const u8 tab[4][4] = {
        { 0, 1, 1, 0 },
        { 0, 0, 1, 0 },
        { 0, 0, 1, 1 },
        { 1, 1, 1, 1 }
    };
    const u32 step = (v10 >> 2) & 7, w = ((u32) (x ^ y) >> 1) & 1;
    const u32 tx = (u32) x & 1, ty = (u32) y & 1;
    u32       z = tab[(y >> 2) & 3][(x >> 2) & 3] ^ (u32) g, d, v = v10 >> 5;
    if (step & 1)
        z ^= w;
    switch (step) {
        case 1:
            d = !tx && !ty && z;
            break;
        case 2:
            d = !(tx ^ ty) && (tx ^ z);
            break;
        case 3:
            d = !(tx ^ ty) && (!tx || z);
            break;
        case 4:
            d = !(tx ^ ty);
            break;
        case 5:
            d = !(tx ^ ty) || (tx && !ty && z);
            break;
        case 6:
            d = !(tx ^ ty) || (ty ^ z);
            break;
        case 7:
            d = tx || !ty || z;
            break;
        default:
            d = 0;
            break;
    }
    return v < 0x1F ? v + d : v;
}

/* A rectangle of a colour between 5-bit levels (84h, 45h, 23h) into X1R5G5B5: the colour is taken at 10 bits a
   channel and the store dithers it to 15 bits (nv01_pgraph_downconvert_to_r5g5b5), green with the table
   inverted. */
static void
c_dither(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               o, x, y;
    nvc_case_begin(n, "1E-dither-s3");
    if (!(o = start_2d(n, &t, &p, NVC_S_X1R5G5B5, 0x1E)))
        return;
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 0x00844523u);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(32, 16));
    for (y = 3; y < 19; y++)
        for (x = 4; x < 36; x++)
            nvc_ref_raw(&t, (int) x, (int) y,
                        dither5(0x84u << 2, (int) x, (int) y, 0) << 10 | dither5(0x45u << 2, (int) x, (int) y, 1) << 5
                            | dither5(0x23u << 2, (int) x, (int) y, 0));
    t.note = "ordered dither of nv01_pgraph_dither_10to5";
    nv3_sync(n, "draw");
    end_case(n, &t);
}

/* Scaled YUV 4:2:0 from memory 38h (0Eh, colour format 7 from class56Create). Its first render method (308h)
   builds the patch, so ImageIn (500h-514h: size, pitch, Y, U and V offsets, point) goes to PGRAPH's 0Eh as sent.
   0Eh's 4:2:0 forms are 400h-414h (envytools hwtest MthdSyfm*); every method outside a class's list raises INVALID
   bit 0 (hwtest ClassInvalidTests), and grService error-notifies those of 0Eh but 200h, 300h and 304h: the first
   image draws nothing. The RM resends ImageIn unchanged (class56ImageIn, mthdDmaRender, fifoResend) only while the
   object is in software. The same methods at 400h-414h on the built object draw the second image. The sync between
   them switches subchannels, which resets VALID, so each image sends its clip and steps again. Planes of Y 80h and
   U, V 80h: under any BT.601 reading a grey of 80h-82h, compared within 4. */
static void
c_sifm_yuv(nvc *n)
{
    static nvc_target t;
    static u8         planes[16 * 8 + 2 * 8 * 4];
    nvc_pipe          p;
    u32               s, o, img, base;
    nvc_case_begin(n, "38-sifm-yuv420");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    nvc_fill(planes, 0x80, sizeof(planes));
    img = nvc_vram_alloc(n, sizeof(planes), 256);
    nvc_vram_write(n, img, planes, sizeof(planes));
    s = surface(n, &t);
    o = object(n, 0x38, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x304, H_FBDMA);
    for (base = 0x500; base >= 0x400; base -= 0x100) {
        m(n, o, 0x308, 0);
        m(n, o, 0x30C, xy16(40, 24));
        m(n, o, 0x318, 1u << 20);
        m(n, o, 0x31C, 1u << 20);
        m(n, o, 0x310, xy16(10, base == 0x500 ? 2 : 13));
        m(n, o, 0x314, xy16(16, 8));
        m(n, o, base, xy16(16, 8));
        m(n, o, base + 4, 16);
        m(n, o, base + 8, test_off + img);
        m(n, o, base + 0xC, test_off + img + 16 * 8);
        m(n, o, base + 0x10, test_off + img + 16 * 8 + 8 * 4);
        m(n, o, base + 0x14, 0);
        nv3_sync(n, base == 0x500 ? "500h" : "400h");
    }
    nvc_ref_rect(&t, &p, 10, 13, 16, 8, 0xFF818181u);
    t.tolerance = 4;
    t.note      = "500h-514h error-notified, nothing at (10, 2); 400h-414h grey of the luma at (10, 13)";
    end_case(n, &t);
}

/* Stretched image from CPU 36h with steps of 0, then of 1: no source says what a step of 0 or below draws (envytools
   nvhw has no SIFC step rule), so the upper half, where the first image may land (clipped to it), is logged, not
   compared; the second image below draws as usual. */
static void
c_sifc_steps(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               o, data[16];
    unsigned          i;
    nvc_case_begin(n, "36-sifc-steps");
    if (!(o = start_2d(n, &t, &p, NVC_S_X8R8G8B8, 0x36)))
        return;
    for (i = 0; i < 16; i++)
        data[i] = image_pixel(i * 2);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, xy16(4, 4));
    m(n, o, 0x308, 0);
    m(n, o, 0x30C, 0);
    m(n, o, 0x310, 0);
    m(n, o, 0x314, xy16(40, 12));
    m(n, o, 0x318, xy16(6 * 16, 5 * 16));
    m_data(n, o, 0x400, 32, data, 16);
    nv3_sync(n, "steps 0");
    m(n, o, 0x308, 1u << 20);
    m(n, o, 0x30C, 1u << 20);
    m(n, o, 0x310, xy16(0, 12));
    m(n, o, 0x314, xy16(40, 12));
    m(n, o, 0x318, xy16(20 * 16, 15 * 16));
    m_data(n, o, 0x400, 32, data, 16);
    for (i = 0; i < 40 * 12; i++)
        t.care[i] = 0;
    for (i = 0; i < 16; i++)
        nvc_ref_plot(&t, &p, 20 + (int) (i % 4), 15 + (int) (i / 4), 0xFF000000u | data[i]);
    t.note = "rows 0-11 (steps 0) logged, not compared";
    nv3_sync(n, "steps 1");
    end_case(n, &t);
}

static void
s_fmt(nvc *n, int phase)
{
    unsigned i;
    if (!phase)
        return;
    for (i = 0; i < sizeof(ifc_formats) / sizeof(ifc_formats[0]); i++)
        c_ifc_format(n, &ifc_formats[i]);
    c_ifc_alpha(n);
    c_pattern_alpha(n);
    c_rop(n, NVC_S_X8R8G8B8, 0xAA, 1);
    c_dither(n);
    c_sifm_yuv(n);
    c_sifc_steps(n);
}

/* ---- the FIFO ---- */

/* R2. A handle the channel has no object for, bound on a spare subchannel, then a method there. The RAMHT lookup
   fails and CACHE1 stops with a cache error (PFIFO INTR bit 0; 2080h bit 4 is CACHE1's); fifoService hands the
   entry to fifoSoftwareMethod, whose mthdSetObject finds nothing and sets the subchannel's context to 0, so the
   method after it is a software method on no object (classSoftwareMethod returns 05010014h). mcService loops
   while 2080h bit 0 (CACHE0's error) is set, which no client action reaches: the RM resends through CACHE0 only
   with contexts holding the engine bit. The channel goes on. */
static void
c_unknown_handle(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, bad = H_OBJ + 0xFFF0u, data = 0x00F8F8F8u;
    unsigned          sub;
    nvc_case_begin(n, "00-cache-error-unknown-handle");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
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
    sub        = next_subc++ % SYNC_SUBC;
    bound[sub] = 0;
    nvc_log(n, "  handle %08X on subchannel %u, then 304h there", bad, sub);
    pio_write(n, sub, 0, &bad, 1);
    pio_write(n, sub, 0x304, &data, 1);
    nv3_sync(n, "unknown handle");
    m(n, o, 0x304, colors[3]);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(30, 17));
    nvc_ref_rect(&t, &p, 4, 3, 30, 17, 0xFF000000u | colors[3]);
    nv3_sync(n, "draw");
    end_case(n, &t);
}

#define BUSY_W 512
#define BUSY_H 256

static u32
overrun_pixel(unsigned i)
{
    return 0x000080u | (i & 15) << 19 | (i >> 4) << 11;
}

/* F4. An overrun: with the patches built and synced, a 512x256 rectangle fill that keeps PGRAPH busy, then a
   16x16 image from CPU, 262 writes without reading the free count. CACHE1 takes 31; the rest run out into RAMRO
   (PFIFO INTR bit 4). fifoService waits for CACHE1 to empty, then resends each RAMRO entry through CACHE0
   (classSoftwareMethod for 100h and up, fifoSoftwareMethod below) and steps RUNOUT_GET (2420h). Nothing may be
   lost while RAMRO has room. */
static void
c_overrun(nvc *n)
{
    static nvc_target t;
    static u32        data[256];
    nvc_pipe          p;
    u32               s, sb, r, o, big, head[3], fill = 0x00808080u;
    unsigned          i, rs, os;
    nvc_case_begin(n, "21-ifc-overrun");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    p.op = 3;
    big  = nvc_vram_alloc(n, BUSY_W * BUSY_H * 4, 4096);
    s    = surface(n, &t);
    sb   = object(n, 0x3E, 0);
    r    = object(n, 0x1E, 0);
    o    = object(n, 0x21, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    m(n, sb, 0x304, H_FBDMA);
    m(n, sb, 0x300, nv3_format(NVC_S_X8R8G8B8));
    m(n, sb, 0x308, BUSY_W * 4);
    m(n, sb, 0x30C, test_off + big);
    link(n, r, sb, 0x204, 0x0E);
    link(n, o, s, 0x204, 0x0E);
    m(n, r, 0x300, 1);
    m(n, r, 0x304, 0);
    m(n, r, 0x400, xy16(0, 0));
    m(n, r, 0x404, xy16(1, 1));
    for (i = 0; i < 256; i++)
        data[i] = overrun_pixel(i);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, xy16(2, 2));
    m(n, o, 0x308, xy16(8, 1));
    m(n, o, 0x30C, xy16(8, 1));
    m_data(n, o, 0x400, 32, data + 128, 8);
    for (i = 0; i < 8; i++)
        nvc_ref_plot(&t, &p, 2 + (int) i, 2, 0xFF000000u | data[128 + i]);
    nv3_sync(n, "set-up");
    rs      = subc_of(n, r);
    os      = subc_of(n, o);
    head[0] = xy16(0, 0);
    head[1] = xy16(BUSY_W, BUSY_H);
    pio_burst(n, rs, 0x304, &fill, 1, 1);
    pio_burst(n, rs, 0x400, head, 2, 2);
    head[0] = xy16(20, 4);
    head[1] = xy16(16, 16);
    head[2] = xy16(16, 16);
    pio_burst(n, os, 0x304, head, 3, 3);
    pio_burst(n, os, 0x400, data, 256, 32);
    for (i = 0; i < 256; i++)
        nvc_ref_plot(&t, &p, 20 + (int) (i % 16), 4 + (int) (i / 16), 0xFF000000u | data[i]);
    t.note = "262 writes past the free count";
    nv3_sync(n, "overrun");
    end_case(n, &t);
}

static void
s_fifo(nvc *n, int phase)
{
    if (!phase)
        return;
    c_unknown_handle(n);
    c_overrun(n);
}

/* ---- PGRAPH state the RM builds into an object's context (CTX_SWITCH) ---- */

/* A pixel of `t` as stored, all its bits. */
static u32
raw_pixel(nvc *n, const nvc_target *t, u32 x, u32 y)
{
    volatile u8 *p = n->vram.cpu + t->offset + y * t->pitch + x * t->bpp;
    return t->bpp == 2 ? *(volatile u16 *) p : *(volatile u32 *) p;
}

/* CTX_SWITCH bit 9 is the high bit of every 16- and 32-bit pixel PGRAPH stores (nv03_pgraph_rop: bit 15, bit 31).
   The RM builds the context of a 2D object from its patch (the operation and the chroma, plane and stencil bits),
   the colour format (bits 3:0) and the monochrome format (bit 8) (NT grValidateRender, mthdSetColorFormat,
   mthdSetMonochromeFormat) and never sets bit 9: a rectangle into a target whose pixels all have the high bit
   set leaves it clear. */
static void
c_high_bit(nvc *n, u32 fmt)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, x, y, k, hi = nvc_fmt_bpp(fmt) == 4 ? 0x80000000u : 0x8000u;
    nvc_case_begin(n, "1E-high-bit-s%X", fmt);
    nvc_target_init(n, &t, fmt, 40, 24, 0xFFFFFFFFu);
    nvc_pipe_init(&p);
    p.op = 3;
    s    = surface(n, &t);
    o    = object(n, 0x1E, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    t.compare |= hi;
    for (k = 0; k < t.w * t.h; k++)
        t.ref[k] |= hi;
    link(n, o, s, 0x204, 0x0E);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 0x00F8F800u);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(30, 17));
    for (y = 3; y < 20; y++)
        for (x = 4; x < 34; x++)
            nvc_ref_raw(&t, (int) x, (int) y, nvc_encode(fmt, 0x00F8F800u));
    t.note = "high bit compared: CTX_SWITCH bit 9, clear";
    nv3_sync(n, "draw");
    if (!n->skipping)
        nvc_log(n, "  INFO pixel (10, 8) %08X, (0, 0) %08X", raw_pixel(n, &t, 10, 8), raw_pixel(n, &t, 0, 0));
    end_case(n, &t);
}

/* A pattern (18h) in one input of the blend stage (11h): grValidateBlend makes the operation 1Bh with the pattern in
   the first input (208h) and 1Ch with it in the second (20Ch), as it makes 19h and 1Ah of a surface there. No
   source gives what PGRAPH stores for 1Bh or 1Ch (envytools nv03_pgraph_rop has neither) and no NVIDIA driver
   patches a pattern into a blend: the rectangle is logged as INFO, not compared; the rest of the target is. */
static void
c_blend_pattern(nvc *n, u32 op_mode)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               s, o, op, beta, pat, bits = 0x3CC3A55Au, x, y;
    nvc_case_begin(n, "11-blend-pattern-%02X", op_mode);
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 40, 24, 0);
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    s    = surface(n, &t);
    o    = object(n, 0x1E, 0);
    op   = object(n, 0x11, 0);
    beta = object(n, 0x12, 0);
    pat  = object(n, 0x18, 0);
    if (n->case_refused) {
        skip_case(n, "class refused");
        return;
    }
    m(n, pat, 0x300, 0x00100001u);
    m(n, pat, 0x304, 1);
    link(n, beta, op, 0x204, 0x31);
    link(n, op_mode == 0x1B ? pat : o, op, 0x208, 0x0E);
    link(n, op_mode == 0x1B ? o : pat, op, 0x20C, 0x0E);
    link(n, op, s, 0x204, 0x0E);
    m(n, beta, 0x300, 0x40000000u);
    m(n, pat, 0x308, 0);
    m(n, pat, 0x310, 0x800000F8u);
    m(n, pat, 0x314, 0xFFF80000u);
    m(n, pat, 0x318, bits);
    m(n, pat, 0x31C, bits);
    m(n, o, 0x300, 1);
    m(n, o, 0x304, 0x00F8F8F8u);
    m(n, o, 0x400, xy16(4, 3));
    m(n, o, 0x404, xy16(30, 17));
    for (y = 3; y < 20; y++)
        for (x = 4; x < 34; x++)
            t.care[y * t.w + x] = 0;
    t.note = "rectangle logged as INFO, not compared: no source gives operations 1Bh and 1Ch";
    nv3_sync(n, "draw");
    nvc_log_block(n, &t, 4, 3, 8, 4, "rectangle");
    end_case(n, &t);
}

/* NOTIFY style 1 with no event: when the next method completes PGRAPH raises INTR bit 28 and grService hands
   notifyMethodComplete the style from NOTIFY bits 23:20, which writes the object's record; osNotifyEvent finds no
   event (the NT RM has no call to add one). The channel goes on: a rectangle after it draws. */
static void
c_notify_style1(nvc *n)
{
    static nvc_target t;
    volatile u8      *own = record(n, REC_CASE);
    nvc_pipe          p;
    u32               s, o;
    nvc_case_begin(n, "1E-notify-style-1");
    if (!(o = notify_start(n, &t, &p, H_NOTIFY_CASE, &s)))
        return;
    record_clear(own);
    m(n, o, 0x104, 1);
    second_rect(n, o, &t, &p, colors[1]);
    nv3_sync(n, "notify");
    record_log(n, "own", own);
    nvc_check(n, record_written(own) && record_status(own) == 0 && record_handle(own) == o,
              "the RM wrote the rectangle's record (notifyMethodComplete)");
    m(n, o, 0x304, colors[2]);
    m(n, o, 0x400, xy16(30, 2));
    m(n, o, 0x404, xy16(6, 18));
    nvc_ref_rect(&t, &p, 30, 2, 6, 18, 0xFF000000u | colors[2]);
    nv3_sync(n, "after");
    end_case(n, &t);
}

static void
s_probe(nvc *n, int phase)
{
    if (!phase)
        return;
    c_high_bit(n, NVC_S_X1R5G5B5);
    c_high_bit(n, NVC_S_X8R8G8B8);
    c_blend_pattern(n, 0x1B);
    c_blend_pattern(n, 0x1C);
    c_notify_style1(n);
}

/* ---- the media port, 4Fh: Write (300h-308h: size, index, data) stores the data at PME 200E00h + 4 * index, one
   byte a word for sizes 2-4, the whole word for size 1; Read (30Ch-314h) gathers the words back into info32 of slot
   1 of the object's notifiers (9x sub_C0048F7F, NT class04FWrite and class04FRead). SetInterruptNotify (318h) sets
   PME INTR_EN bit 16; the media port's interrupt, which only a device on the port raises, would have class04F_VMI
   write slot 2. The model keeps PME as storage. ---- */

static u32
media_start(nvc *n)
{
    u32 o = object(n, 0x4F, 0);
    if (n->case_refused || !wide_notifier) {
        n->case_refused = 1;
        skip_case(n, "class or notifier refused");
        return 0;
    }
    m(n, o, 0x180, H_NOTIFY_WIDE);
    return o;
}

/* Writes `data` of `size` bytes at `index` and reads it back: 1 when slot 1 came with it. */
static int
media_round_trip(nvc *n, u32 o, u32 size, u32 index, u32 data)
{
    volatile u8 *slot1 = record(n, REC_WIDE + 0x10);
    record_clear(slot1);
    m(n, o, 0x300, size);
    m(n, o, 0x304, index);
    m(n, o, 0x308, data);
    m(n, o, 0x30C, size);
    m(n, o, 0x310, index);
    m(n, o, 0x314, 0);
    nv3_sync(n, "read");
    record_wait(n, slot1);
    record_log(n, "slot 1", slot1);
    return record_written(slot1) && !record_status(slot1) && record_handle(slot1) == data;
}

static void
c_media_rw(nvc *n)
{
    u32 o;
    nvc_case_begin(n, "4F-media-write-read");
    if (!(o = media_start(n)))
        return;
    nvc_check(n, media_round_trip(n, o, 4, 0x10, 0x5AC3E718u), "size 4: the bytes back in slot 1 (200E40h-200E4Ch)");
    nvc_check(n, media_round_trip(n, o, 1, 0x20, 0x13579BDFu), "size 1: the word back in slot 1 (200E80h)");
    end_case(n, 0);
}

static void
c_media_interrupt(nvc *n)
{
    volatile u8 *slot2 = record(n, REC_WIDE + 0x20);
    u32          o;
    nvc_case_begin(n, "4F-media-interrupt-notify");
    if (!(o = media_start(n)))
        return;
    record_clear(slot2);
    m(n, o, 0x318, 0);
    nv3_sync(n, "enable");
    record_log(n, "slot 2", slot2);
    nvc_check(n, !record_written(slot2), "no media port interrupt without a device on the port");
    nvc_check(n, media_round_trip(n, o, 4, 0x11, 0x0F1E2D3Cu), "the object takes methods after it");
    end_case(n, 0);
}

static void
s_media(nvc *n, int phase)
{
    if (!phase)
        return;
    c_media_rw(n);
    c_media_interrupt(n);
}

/* ---- suites ---- */

static void
s_2d(nvc *n, int phase)
{
    static const u32 fmts[2] = { NVC_S_X1R5G5B5, NVC_S_X8R8G8B8 };
    unsigned         i;
    if (phase) {
        for (i = 0; i < 2; i++)
            c_blend(n, fmts[i]);
        c_plane(n, 1);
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
    c_plane(n, 0);
}

static void
s_d3d(nvc *n, int phase)
{
    int mode;
    if (!phase) {
        c_d3d(n, 0);
        for (mode = 0; mode < 3; mode++)
            c_d3d_origin(n, (u32) mode);
        c_zpoint(n, 0);
        c_zpoint(n, 1);
    } else
        for (mode = 1; mode < 4; mode++)
            c_d3d(n, mode);
}

/* The FIFO cases last: an overrun that loses its channel costs nothing after it. */
static const nvc_suite nv3_suites[] = {
    { "rm",     s_rm     },
    { "2d",     s_2d     },
    { "forms",  s_forms  },
    { "48",     s_d3d    },
    { "trap",   s_trap   },
    { "fmt",    s_fmt    },
    { "err",    s_err    },
    { "notify", s_notify },
    { "chan",   s_chan   },
    { "probe",  s_probe  },
    { "media",  s_media  },
    { "fifo",   s_fifo   },
    { 0,        0        }
};

/* ---- start-up ---- */

static u32
open_channel(nvc *n)
{
    u32      b[9] = { client, H_DEVICE, chan_handle, 0x6A, 0, 0, flat_ds, 0, 0 }, status;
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

int
fe_main(int argc, char **argv)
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
    {
        u32 own  = ctxdma(H_NOTIFY_CASE, 0, (u8 *) notify_mem + REC_CASE, 0x0F);
        u32 buf  = ctxdma(H_NOTIFY_BUF, 0, (u8 *) notify_mem + REC_BUF, 0x0F);
        u32 wide = ctxdma(H_NOTIFY_WIDE, 0, (u8 *) notify_mem + REC_WIDE, 0x3F);
        nvc_log(&n, "case notifier context DMAs: RM status %08X, %08X, %08X", own, buf, wide);
        case_notifiers = !own && !buf;
        wide_notifier  = !wide;
    }
    fb_end = fb_limit;
    status = ctxdma(H_FBDMA, 0, fb, fb_limit);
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
    if (other_open) {
        /* The RM drops an image to memory's element in its DMA's list only while the object's channel has PGRAPH
           (grDeleteImageMem); one left makes dmaDelete free a slot of the element table with the client, a bug
           check on XP. A sync in the second channel loads its context before it goes. */
        if (!enter_other(&n)) {
            nv3_sync(&n, "second channel before its free");
            leave_other();
        }
        nvc_log(&n, "free second channel: RM status %08X", rm_free(H_DEVICE, other.handle));
    }
    nvc_log(&n, "free channel: RM status %08X", rm_free(H_DEVICE, chan_handle));
    nvc_log(&n, "free client: RM status %08X", rm_free(0, client));
done:
    if (vxd != INVALID_HANDLE_VALUE)
        CloseHandle(vxd);
    plat_close(n.log);
    return 0;
}
