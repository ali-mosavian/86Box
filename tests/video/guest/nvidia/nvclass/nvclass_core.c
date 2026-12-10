/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Core of the guest class tests: logging, objects, method
 *          submission, notifier syncs, targets, comparison and BMP
 *          output. It uses no C library so the Windows builds run on
 *          Windows 98 and XP alike.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvclass.h"

/* ---- formatting and memory ---- */

static void
put_char(char *out, unsigned size, unsigned *pos, char c)
{
    if (*pos + 1 < size)
        out[*pos] = c;
    (*pos)++;
}

int
nvc_vfmt(char *out, unsigned size, const char *fmt, va_list ap)
{
    unsigned pos = 0;
    for (; *fmt; fmt++) {
        char     digits[24];
        unsigned width = 0, n = 0, base = 10, upper = 0, negative = 0;
        char     pad = ' ';
        u32      value;
        if (*fmt != '%') {
            put_char(out, size, &pos, *fmt);
            continue;
        }
        fmt++;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (unsigned) (*fmt++ - '0');
        while (*fmt == 'l')
            fmt++;
        switch (*fmt) {
            case 's':
                {
                    const char *s   = va_arg(ap, const char *);
                    unsigned    len = 0;
                    if (!s)
                        s = "(null)";
                    while (s[len])
                        len++;
                    while (len < width--)
                        put_char(out, size, &pos, ' ');
                    while (*s)
                        put_char(out, size, &pos, *s++);
                    continue;
                }
            case 'c':
                put_char(out, size, &pos, (char) va_arg(ap, int));
                continue;
            case '%':
                put_char(out, size, &pos, '%');
                continue;
            case 'd':
                {
                    s32 v    = va_arg(ap, s32);
                    negative = v < 0;
                    value    = negative ? (u32) -v : (u32) v;
                    break;
                }
            case 'u':
                value = va_arg(ap, u32);
                break;
            case 'X':
                upper = 1;
                /* fall through */
            case 'x':
                value = va_arg(ap, u32);
                base  = 16;
                break;
            default:
                put_char(out, size, &pos, '?');
                continue;
        }
        do {
            unsigned d  = value % base;
            digits[n++] = (char) (d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
            value /= base;
        } while (value);
        if (negative)
            digits[n++] = '-';
        while (n < width--)
            put_char(out, size, &pos, pad);
        while (n)
            put_char(out, size, &pos, digits[--n]);
    }
    if (size)
        out[pos < size ? pos : size - 1] = 0;
    return (int) pos;
}

int
nvc_fmt(char *out, unsigned size, const char *fmt, ...)
{
    va_list ap;
    int     r;
    va_start(ap, fmt);
    r = nvc_vfmt(out, size, fmt, ap);
    va_end(ap);
    return r;
}

void
nvc_fill(void *p, int value, u32 size)
{
    u8 *b = p;
    while (size--)
        *b++ = (u8) value;
}

void
nvc_copy(void *dst, const void *src, u32 size)
{
    u8       *d = dst;
    const u8 *s = src;
    while (size--)
        *d++ = *s++;
}

int
nvc_streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* 3.68 and 5.32 replay some methods PGRAPH traps as outside the class through PFIFO CACHE0, on the subchannel a word
   of their object record names, a word they never write (doc/hardware/nvidia-nv15-pfifo.md). On the object's own
   subchannel the method traps again and the RM replays it for good, so cases leave those methods out there. The
   methods are the ones their traces showed replayed; the others they drop. */
int
nvc_rm_replays(const nvc *n, u32 cls, u32 method)
{
    if (nvc_streq(n->driver, "3.68"))
        return cls == 0x56 && (method == 0xD40 || (method >= 0x72C && method <= 0x734));
    if (nvc_streq(n->driver, "5.32"))
        return (cls == 0x56 && method == 0xD40) || (cls == 0x48 && method == 0x304);
    return 0;
}

float
nvc_sqrt(float x)
{
    float r;
    __asm__("fsqrt" : "=t"(r) : "0"(x));
    return r;
}

u32
nvc_fbits(float f)
{
    union {
        float f;
        u32   u;
    } v;
    v.f = f;
    return v.u;
}

/* ---- logging ---- */

void
nvc_log(nvc *n, const char *fmt, ...)
{
    char    line[512];
    va_list ap;
    int     len;
    va_start(ap, fmt);
    len = nvc_vfmt(line, sizeof(line) - 2, fmt, ap);
    va_end(ap);
    if (len > (int) sizeof(line) - 3)
        len = sizeof(line) - 3;
    line[len++] = '\r';
    line[len++] = '\n';
    line[len]   = 0;
    if (n->skipping)
        return;
    if (n->log) {
        plat_write(n->log, line, (u32) len);
        plat_sync(n->log); /* the line survives a fault or a guest crash right after it */
    }
    plat_console(line);
}

/* ---- objects and methods ---- */

/* Handles of objects freed, to catch a later bind of one: a handle a script kept past the case or suite that
   allocated it. Such a bind, and the methods on a subchannel whose object went, are logged STALE and not sent: the
   RM would stop the channel on a handle it no longer has. A subchannel whose object went holds SUBC_GONE until the
   next bind, one whose bind was dropped SUBC_STALE. */
#define GONE_RING  256
#define SUBC_GONE  0xFFFFFFFFu
#define SUBC_STALE 0xFFFFFFFEu
static u32      gone[GONE_RING];
static unsigned gone_next;

static void
forget(nvc *n, const nvc_object *o)
{
    unsigned s;
    gone[gone_next++ % GONE_RING] = o->handle;
    for (s = 0; s < 8; s++)
        if (n->subc_handle[s] == o->handle)
            n->subc_handle[s] = SUBC_GONE;
}

static int
is_gone(nvc *n, u32 handle)
{
    unsigned i;
    for (i = 0; i < n->object_count; i++)
        if (n->objects[i].handle == handle && n->objects[i].generation == n->generation)
            return 0;
    for (i = 0; i < GONE_RING; i++)
        if (gone[i] == handle)
            return 1;
    return 0;
}

static void
stale(nvc *n, const char *what, u32 value)
{
    nvc_log(n, "  STALE: %s %08X: its object went at the end of an earlier case or suite", what, value);
    n->case_check = 1;
}

static nvc_object *
object_find(nvc *n, u32 cls, u32 index)
{
    unsigned i;
    for (i = 0; i < n->object_count; i++)
        if (n->objects[i].cls == cls && n->objects[i].index == index && n->objects[i].generation == n->generation)
            return &n->objects[i];
    return 0;
}

static const char *
status_name(u32 status)
{
    switch (status) {
        case 0:
            return "OK";
        case NVC_NO_CALL:
            return "NO-CALL";
        default:
            return "REFUSED";
    }
}

/* The Celsius classes. Making one, the RMs clear their whole saved copy of the channel's PGRAPH context, subchannel
   bindings and 2D state too, and put the class's defaults in it (nvHalGrInitCelsius_NV10), among them PIPE rows no
   method writes (transform rows 35h-37h and 3Ah), which the Celsius cases need. 3.68, 5.32 and 6.50 leave the copy
   to the channel's next load: with the channel on PGRAPH, the next save copies PGRAPH over it first, defaults lost
   (doc/hardware/nvidia-nv15-pgraph.md, "The resource manager's copy of a channel"). So these objects are made with
   PGRAPH on the other channel, and the copy reaches the chip: a case makes its Celsius object before it binds or sets
   what it uses. The NV10 family's 94h and 95h get the same reset (nvHalGrInitDx5_NV10), but no case needs their
   defaults, and the pgraph suite's cases make one before they set what they use (begin_with). */
static int
seeds_context(const nvc *n, u32 cls)
{
    return n->chip >= 0x10 && (cls == 0x56 || cls == 0x96);
}

static void park_pgraph(nvc *n);

u32
nvc_object_try(nvc *n, u32 cls, u32 index)
{
    nvc_object *o = object_find(n, cls, index);
    if (n->skipping)
        return 0;
    if (!o && seeds_context(n, cls))
        park_pgraph(n);
    if (!o) {
        if (n->object_count == NVC_MAX_OBJECTS) {
            unsigned i, keep = 0;
            for (i = 0; i < n->object_count; i++)
                if (n->objects[i].generation == n->generation)
                    n->objects[keep++] = n->objects[i];
            n->object_count = keep;
            if (keep == NVC_MAX_OBJECTS) {
                nvc_log(n, "  class %02Xh: no room for another object in this channel", cls);
                return 0;
            }
        }
        o               = &n->objects[n->object_count++];
        o->cls          = cls;
        o->index        = index;
        o->generation   = n->generation;
        o->handle       = 0x4E000000u | (n->generation & 0xF) << 20 | (n->chan & 1) << 16 | (cls & 0xFF) << 8 | (index & 0xFF);
        o->notify_bound = 0;
        o->user         = 0;
        o->in_case      = n->in_case;
        o->status       = n->rm->alloc(n, o->handle, cls);
        nvc_log(n, "  alloc class %02Xh handle %08X: RM status %08X %s", cls, o->handle, o->status,
                status_name(o->status));
    }
    return o->status ? 0 : o->handle;
}

u32
nvc_object_get(nvc *n, u32 cls, u32 index)
{
    u32 h = nvc_object_try(n, cls, index);
    if (!h)
        n->case_refused = 1;
    return h;
}

nvc_object *
nvc_object_rec(nvc *n, u32 handle)
{
    unsigned i;
    for (i = 0; i < n->object_count; i++)
        if (n->objects[i].handle == handle && n->objects[i].generation == n->generation)
            return &n->objects[i];
    return 0;
}

u32
nvc_object_status(nvc *n, u32 cls, u32 index)
{
    nvc_object *o = object_find(n, cls, index);
    return o ? o->status : NVC_NO_CALL;
}

void
nvc_mv(nvc *n, unsigned subc, u32 mthd, const u32 *data, unsigned count)
{
    if (n->dead || n->skipping || n->case_lost)
        return;
    if (mthd && n->subc_handle[subc & 7] >= SUBC_STALE) {
        if (n->subc_handle[subc & 7] == SUBC_GONE)
            stale(n, "method on a subchannel, data", data[0]);
        n->subc_handle[subc & 7] = SUBC_STALE;
        return;
    }
    n->rm->methods(n, subc, mthd, data, count);
    n->unsynced = 1;
}

void
nvc_m(nvc *n, unsigned subc, u32 mthd, u32 data)
{
    nvc_mv(n, subc, mthd, &data, 1);
}

void
nvc_mf(nvc *n, unsigned subc, u32 mthd, float value)
{
    nvc_m(n, subc, mthd, nvc_fbits(value));
}

void
nvc_bind(nvc *n, unsigned subc, u32 handle)
{
    if (handle && !n->skipping && !n->dead && is_gone(n, handle)) {
        stale(n, "bind of", handle);
        n->subc_handle[subc & 7] = SUBC_STALE;
        return;
    }
    nvc_m(n, subc, 0, handle);
    n->subc_handle[subc & 7] = handle;
}

void
nvc_use(nvc *n, unsigned subc, u32 handle)
{
    unsigned i;
    if (n->case_lost)
        return; /* no notifier bind is sent, so none is recorded */
    nvc_bind(n, subc, handle);
    for (i = 0; i < n->object_count; i++) {
        nvc_object *o = &n->objects[i];
        if (o->handle == handle && o->generation == n->generation && !o->notify_bound) {
            nvc_m(n, subc, 0x180, n->notify.handle);
            o->notify_bound = 1;
        }
    }
}

/* Arms a notify on `subc`, sends a NOP and waits: 0 done, the status written, or -1 when nothing came. */
static int
notify_with(nvc *n, unsigned subc, u32 value)
{
    volatile u16 *status = (volatile u16 *) (n->notify.cpu + 0x0E);
    volatile u32 *words  = (volatile u32 *) n->notify.cpu;
    u32           start;
    words[0] = 0xFFFFFFFFu;
    words[1] = 0xFFFFFFFFu;
    words[2] = 0xFFFFFFFFu;
    *status  = 0x8000;
    nvc_m(n, subc, 0x104, value);
    nvc_m(n, subc, 0x100, 0);
    if (n->rm->kick(n) < 0)
        return -1;
    start = plat_ms();
    while (plat_ms() - start < n->timeout_ms) {
        if (*status != 0x8000) {
            n->unsynced = 0;
            return *status;
        }
        plat_pause();
    }
    return -1;
}

static int
notify(nvc *n, unsigned subc)
{
    return notify_with(n, subc, 0);
}

/* The clip object (19h) the health check and the case marks use: the one the 19h cases test, since some RMs (71.84)
   refuse a second one in a channel. */
#define CLIP_INDEX 0

/* After a stall: a fresh channel, then a context object (19h) set in it. When that does not complete either, the
   chip takes no more work from this boot and the run ends; the runner resumes after this case on a fresh boot. */
static void
channel_lost(nvc *n)
{
    u32 h;
    nvc_log(n, "  channel stopped taking methods; opening a fresh one");
    n->generation++;
    if (n->rm->reopen(n)) {
        nvc_log(n, "WEDGED after %s: no fresh channel", n->case_id);
        n->dead = 1;
        return;
    }
    nvc_fill(n->subc_handle, 0, sizeof(n->subc_handle)); /* the fresh channel has nothing bound */
    h = nvc_object_get(n, 0x19, CLIP_INDEX);
    if (h) {
        nvc_use(n, 7, h);
        nvc_m(n, 7, 0x300, 0);
        if (notify(n, 7) == 0) {
            n->case_lost = 1;
            return;
        }
    }
    nvc_log(n, "WEDGED after %s: a fresh channel does not complete a clip rectangle either", n->case_id);
    n->dead = 1;
}

/* Frees the selected channel's objects, the newest first: those allocated in cases, or all of them. The 7x RMs
   (71.84, 71.86, 71.89, 72.14) keep one context object of a kind in a channel and refuse another with 02010106h,
   whatever its index; the kinds, from Linux 71.86's per-chip class maps (nv004046rm, nv004047rm, nv004048rm): 12h;
   72h; 17h, 57h; 18h, 44h; 19h; 43h; 38h, 88h; 42h, 58h, 59h, 62h; 53h, 5Ah, 5Bh, 93h; 52h, 9Eh. Objects kept for
   later cases made those cases refused, and in a long run they filled the table. Objects of an earlier generation
   went with their channel; refused ones were never made. */
static void
free_objects(nvc *n, int cases_only)
{
    unsigned i = n->object_count, keep = 0;
    while (i--) {
        nvc_object *o = &n->objects[i];
        u32         status;
        if (cases_only && !o->in_case)
            continue;
        if (o->generation == n->generation && !o->status && !n->dead && !n->skipping) {
            status = n->rm->free(n, o->handle);
            if (status)
                nvc_log(n, "  free class %02Xh handle %08X: RM status %08X", o->cls, o->handle, status);
            forget(n, o);
        }
        o->cls = NVC_NO_CALL; /* gone */
    }
    for (i = 0; i < n->object_count; i++)
        if (n->objects[i].cls != NVC_NO_CALL)
            n->objects[keep++] = n->objects[i];
    n->object_count = keep;
}

/* The selected channel runs out what it was sent, on its clip (one made for it where the case made none there), so
   no method left in the push buffer names an object freed after it; a channel that does not is replaced, as after
   a stall, and its objects go with it. `when` names the moment in the log. */
static void
run_out(nvc *n, const char *when)
{
    nvc_object *clip;
    int         result;
    if (!n->unsynced || n->chip < 4 || n->dead || n->skipping || n->case_lost)
        return;
    nvc_object_try(n, 0x19, CLIP_INDEX);
    clip = object_find(n, 0x19, CLIP_INDEX);
    if (!clip || clip->status) {
        nvc_log(n, "  %s: channel %u has methods not synced and no clip to sync on", when, n->chan);
        return;
    }
    nvc_use(n, 7, clip->handle);
    result = notify(n, 7);
    if (result)
        nvc_log(n, "  %s: channel %u did not run out its methods (%s %04X)", when, n->chan,
                result == -1 ? "no notifier" : "notifier status", (u32) result & 0xFFFF);
    if (result == -1)
        channel_lost(n);
}

/* The selected channel's case objects, once it has run out its methods. */
static void
free_channel_case_objects(nvc *n)
{
    run_out(n, "end of case");
    free_objects(n, 1);
}

/* A case's free of a class: as at the end of a case, the channel first runs out its methods, which may still bind
   or use the object. */
void
nvc_object_free(nvc *n, u32 cls)
{
    unsigned i, keep = 0, live = 0;
    for (i = 0; i < n->object_count; i++)
        live |= n->objects[i].cls == cls && n->objects[i].generation == n->generation && !n->objects[i].status;
    if (live)
        run_out(n, "before a free");
    for (i = 0; i < n->object_count; i++) {
        nvc_object *o = &n->objects[i];
        if (o->cls != cls || o->generation != n->generation) {
            n->objects[keep++] = *o;
            continue;
        }
        if (!o->status && !n->dead) {
            nvc_log(n, "  free class %02Xh handle %08X: RM status %08X", cls, o->handle, n->rm->free(n, o->handle));
            forget(n, o);
        }
    }
    n->object_count = keep;
}

/* A case's objects go when it ends, in both channels: the other one is selected for its frees, as the RM frees an
   object through its channel. */
static void
free_case_objects(nvc *n)
{
    unsigned i, chan = n->chan, other = 0;
    free_channel_case_objects(n);
    for (i = 0; i < n->parked.object_count; i++)
        other |= n->parked.objects[i].in_case && n->parked.objects[i].generation == n->parked.generation;
    if (other && !nvc_channel(n, chan ^ 1)) {
        free_channel_case_objects(n);
        nvc_channel(n, chan);
    }
}

void
nvc_give_up_channel(nvc *n)
{
    if (!n->skipping && !n->dead && !n->case_lost)
        channel_lost(n);
}

int
nvc_sync(nvc *n, unsigned subc, const char *step)
{
    return nvc_sync_notify(n, subc, 0, step);
}

int
nvc_sync_notify(nvc *n, unsigned subc, u32 value, const char *step)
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
    result = notify_with(n, subc, value);
    if (result == -1)
        nvc_log(n, "  step %s: STUCK (no notifier in %u ms)", step, n->timeout_ms);
    else if (result)
        nvc_log(n, "  step %s: notifier status %04X", step, (u32) result);
    else
        nvc_log(n, "  step %s: ok", step);
    if (result && (n->case_methods == 0 || result == -1))
        n->case_methods = result;
    if (result == -1)
        channel_lost(n);
    return result;
}

int
nvc_sync_error(nvc *n, unsigned subc, const char *step)
{
    int result;
    if (n->skipping)
        return 0;
    if (n->dead || n->case_lost)
        return -1;
    result = notify(n, subc);
    if (result == -1)
        nvc_log(n, "  step %s: the RM stopped the channel (no notifier in %u ms)", step, n->timeout_ms);
    else if (result)
        nvc_log(n, "  step %s: the RM wrote notifier status %04X", step, (u32) result);
    else
        nvc_log(n, "  step %s: the channel went on", step);
    if (result != -1)
        return 0;
    channel_lost(n);
    return -1;
}

int
nvc_raw(nvc *n, const u32 *words, unsigned count)
{
    if (!n->push || n->skipping || n->dead || n->case_lost)
        return -1;
    nvc_push_words(n->push, words, count);
    n->unsynced = 1;
    return 0;
}

int
nvc_probe(nvc *n, unsigned subc, u32 mthd, u32 data)
{
    char step[32];
    nvc_fmt(step, sizeof(step), "%04X=%08X", mthd, data);
    nvc_m(n, subc, mthd, data);
    return nvc_sync(n, subc, step);
}

int
nvc_kick(nvc *n)
{
    if (n->dead || n->skipping || n->case_lost)
        return -1;
    return n->rm->kick(n);
}

/* ---- two channels ---- */

/* Swaps the selected channel's objects with the parked ones. */
static void
swap_channel(nvc *n)
{
    static nvc_chan c;
    nvc_copy(c.objects, n->objects, sizeof(c.objects));
    c.object_count = n->object_count;
    nvc_copy(c.subc_handle, n->subc_handle, sizeof(c.subc_handle));
    c.generation = n->generation;
    c.unsynced   = n->unsynced;
    nvc_copy(n->objects, n->parked.objects, sizeof(c.objects));
    n->object_count = n->parked.object_count;
    nvc_copy(n->subc_handle, n->parked.subc_handle, sizeof(c.subc_handle));
    n->generation = n->parked.generation;
    n->unsynced   = n->parked.unsynced;
    n->parked     = c;
}

int
nvc_channel(nvc *n, unsigned chan)
{
    if (n->skipping)
        return 0;
    if (n->dead || !n->rm->select)
        return -1;
    chan &= 1;
    if (chan == n->chan)
        return 0;
    if (n->rm->select(n, chan)) {
        nvc_log(n, "  channel %u: not available", chan);
        return -1;
    }
    swap_channel(n);
    n->chan = chan;
    return 0;
}

u32
nvc_channel_close(nvc *n, unsigned chan)
{
    u32 status;
    if (n->skipping || n->dead)
        return 0;
    chan &= 1;
    if (chan == n->chan || !n->rm->close)
        return NVC_NO_CALL;
    status = n->rm->close(n, chan);
    nvc_log(n, "  free channel %u: RM status %08X", chan, status);
    n->parked.object_count = 0;
    nvc_fill(n->parked.subc_handle, 0, sizeof(n->parked.subc_handle));
    n->parked.generation++;
    n->parked.unsynced = 0;
    return status;
}

int
nvc_fresh_channel(nvc *n)
{
    if (nvc_channel(n, 0))
        return -1;
    nvc_kick(n); /* the case's trace mark, so a trace finds it before the methods channel 1 runs */
    if (n->rm->close)
        nvc_channel_close(n, 1);
    if (!nvc_channel(n, 1))
        return 0;
    nvc_channel(n, 0);
    return -1;
}

/* A NOP with notify on the selected channel's clip object (CLIP_INDEX, subchannel 7). */
static int
clip_sync(nvc *n, const char *step)
{
    const u32 h = nvc_object_try(n, 0x19, CLIP_INDEX);
    if (!h)
        return -1;
    nvc_use(n, 7, h);
    return nvc_sync(n, 7, step);
}

/* Takes PGRAPH off the selected channel: its methods are waited for, then the other channel runs a NOP, so PGRAPH
   holds the other channel until the selected one sends again (seeds_context). */
static void
park_pgraph(nvc *n)
{
    const unsigned home = n->chan;
    if (n->dead || n->case_lost || !n->rm->select)
        return;
    if (clip_sync(n, "this channel idle before a 3D object") || nvc_channel(n, home ^ 1))
        return;
    clip_sync(n, "the other channel takes PGRAPH");
    nvc_channel(n, home);
}

u32
nvc_release(nvc *n)
{
    u32 status;
    if (n->skipping || n->dead || !n->rm->release)
        return NVC_NO_CALL;
    status  = n->rm->release(n);
    n->dead = 1;
    return status;
}

u64
nvc_cycles(void)
{
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return (u64) hi << 32 | lo;
}

/* ---- targets ---- */

static u32 vram_next;
static u32 sys_next;

u32
nvc_vram_alloc(nvc *n, u32 size, u32 align)
{
    u32 off = (vram_next + align - 1) & ~(align - 1);
    if (off + size > n->vram.size)
        off = 0;
    vram_next = off + size;
    return off;
}

void
nvc_vram_write(nvc *n, u32 offset, const void *data, u32 size)
{
    const u8 *s = data;
    u32       i;
    if ((offset | size) & 3) {
        for (i = 0; i < size; i++)
            n->vram.cpu[offset + i] = s[i];
        return;
    }
    for (i = 0; i < size; i += 4)
        *(volatile u32 *) (n->vram.cpu + offset + i) = (u32) s[i] | (u32) s[i + 1] << 8 | (u32) s[i + 2] << 16
            | (u32) s[i + 3] << 24;
}

u32
nvc_sys_alloc(nvc *n, u32 size, u32 align)
{
    u32 off = (sys_next + align - 1) & ~(align - 1);
    if (off + size > n->sys.size)
        off = 0;
    sys_next = off + size;
    return off;
}

void
nvc_sys_write(nvc *n, u32 offset, const void *data, u32 size)
{
    const u8 *s = data;
    u32       i;
    for (i = 0; i < size; i++)
        n->sys.cpu[offset + i] = s[i];
}

u32
nvc_fmt_bpp(u32 fmt)
{
    switch (fmt) {
        case NVC_S_Y8:
            return 1;
        case 2:
        case 3:
        case 4:
        case 5:
            return 2;
        default:
            return 4;
    }
}

u32
nvc_fmt_mask(u32 fmt)
{
    switch (fmt) {
        case NVC_S_Y8:
            return 0xFF;
        case NVC_S_X1R5G5B5_Z:
        case NVC_S_X1R5G5B5:
            return 0x7FFF;
        case NVC_S_R5G6B5:
        case NVC_S_Y16:
            return 0xFFFF;
        case NVC_S_X8R8G8B8_Z:
        case NVC_S_X8R8G8B8:
            return 0xFFFFFF;
        case 8:
        case 9:
            return 0x7FFFFFFF;
        default:
            return 0xFFFFFFFFu;
    }
}

static u32
expand5(u32 v)
{
    return (v << 3) | (v >> 2);
}
static u32
expand6(u32 v)
{
    return (v << 2) | (v >> 4);
}

u32
nvc_encode(u32 fmt, u32 argb)
{
    u32 a = argb >> 24, r = (argb >> 16) & 0xFF, g = (argb >> 8) & 0xFF, b = argb & 0xFF;
    switch (fmt) {
        case NVC_S_Y8:
            return b;
        case NVC_S_X1R5G5B5_Z:
        case NVC_S_X1R5G5B5:
            return (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
        case NVC_S_R5G6B5:
            return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
        case NVC_S_Y16:
            return argb & 0xFFFF;
        case NVC_S_X8R8G8B8_Z:
        case NVC_S_X8R8G8B8:
            return argb & 0xFFFFFF;
        case 8:
        case 9:
            return (a >> 1) << 24 | (argb & 0xFFFFFF);
        default:
            return argb;
    }
}

u32
nvc_decode(u32 fmt, u32 raw)
{
    switch (fmt) {
        case NVC_S_Y8:
            return 0xFF000000u | raw * 0x010101u;
        case NVC_S_X1R5G5B5_Z:
        case NVC_S_X1R5G5B5:
            return 0xFF000000u | expand5((raw >> 10) & 31) << 16 | expand5((raw >> 5) & 31) << 8 | expand5(raw & 31);
        case NVC_S_R5G6B5:
            return 0xFF000000u | expand5((raw >> 11) & 31) << 16 | expand6((raw >> 5) & 63) << 8 | expand5(raw & 31);
        case NVC_S_Y16:
            return 0xFF000000u | (raw >> 8) * 0x010101u;
        case NVC_S_X8R8G8B8_Z:
        case NVC_S_X8R8G8B8:
            return 0xFF000000u | (raw & 0xFFFFFF);
        case 8:
        case 9:
            return ((raw >> 24) & 0x7F) << 25 | (raw & 0xFFFFFF);
        default:
            return raw;
    }
}

static u32
read_pixel(nvc *n, const nvc_target *t, u32 x, u32 y)
{
    volatile u8 *p = n->vram.cpu + t->offset + y * t->pitch + x * t->bpp;
    switch (t->bpp) {
        case 1:
            return p[0];
        case 2:
            return *(volatile u16 *) p;
        default:
            return *(volatile u32 *) p;
    }
}

static void
write_pixel(nvc *n, const nvc_target *t, u32 x, u32 y, u32 v)
{
    volatile u8 *p = n->vram.cpu + t->offset + y * t->pitch + x * t->bpp;
    switch (t->bpp) {
        case 1:
            p[0] = (u8) v;
            break;
        case 2:
            *(volatile u16 *) p = (u16) v;
            break;
        default:
            *(volatile u32 *) p = v;
            break;
    }
}

void
nvc_target_init(nvc *n, nvc_target *t, u32 fmt, u32 w, u32 h, u32 fill)
{
    u32 x, y;
    t->fmt       = fmt;
    t->bpp       = nvc_fmt_bpp(fmt);
    t->w         = w;
    t->h         = h;
    t->pitch     = (w * t->bpp + 63) & ~63u;
    t->offset    = nvc_vram_alloc(n, t->pitch * h, 256);
    t->tolerance = 0;
    t->compare   = nvc_fmt_mask(fmt);
    t->note      = 0;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            t->ref[y * w + x]  = fill & nvc_fmt_mask(fmt);
            t->care[y * w + x] = 1;
            write_pixel(n, t, x, y, fill);
        }
    /* X1A7R8G8B8: what lands in A7 is not known. */
    if (fmt == 8 || fmt == 9)
        nvc_target_skip_top_byte(t);
}

void
nvc_target_skip_top_byte(nvc_target *t)
{
    t->compare &= 0x00FFFFFFu;
    t->note = "top byte not compared: model choice";
}

u32
nvc_target_get(nvc *n, const nvc_target *t, u32 x, u32 y)
{
    return read_pixel(n, t, x, y) & nvc_fmt_mask(t->fmt);
}

void
nvc_target_set(nvc *n, nvc_target *t, u32 x, u32 y, u32 raw)
{
    raw &= nvc_fmt_mask(t->fmt);
    write_pixel(n, t, x, y, raw);
    t->ref[y * t->w + x] = raw;
}

void
nvc_target_pattern(nvc *n, nvc_target *t)
{
    static const u32 colors[8] = { 0xFF202020u, 0xFF4080C0u, 0xFF80C040u, 0xFFC04080u,
                                   0xFF6060E0u, 0xFFE06060u, 0xFF60E060u, 0xFFA0A0A0u };
    u32              x, y;
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++)
            nvc_target_set(n, t, x, y, t->fmt == NVC_S_Y8 ? ((x / 4 + y / 4) & 7) * 0x21 + 0x10 : nvc_encode(t->fmt, colors[(x / 4 + y / 4) & 7]));
}

u32
nvc_morton(u32 x, u32 y, u32 lw, u32 lh)
{
    u32 index = 0, bit = 0, i;
    for (i = 0; i < 11; i++) {
        if (i < lw)
            index |= ((x >> i) & 1) << bit++;
        if (i < lh)
            index |= ((y >> i) & 1) << bit++;
    }
    return index;
}

/* ---- cases ---- */

void
nvc_case_begin(nvc *n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    nvc_vfmt(n->case_id, sizeof(n->case_id), fmt, ap);
    va_end(ap);
    n->case_methods = 0;
    n->case_refused = 0;
    n->case_check   = 0;
    n->case_lost    = 0;
    vram_next       = 0;
    sys_next        = 0;
    /* Resuming: every case up to and including the one named is skipped. After a wedge no case runs. */
    n->skipping = n->dead || n->resume[0] != 0;
    if (n->skipping && nvc_streq(n->case_id, n->resume))
        n->resume[0] = 0;
    n->in_case = !n->skipping && !n->dead;
    nvc_log(n, "CASE %s", n->case_id);
    /* A mark in the method stream: a NOP on the clip object whose data numbers the case, so an emulator trace of
       PFIFO splits into cases. NV3's PIO classes have no NOP. A clip object the RM refuses is the 19h cases' own
       result, not this case's. */
    if (!n->skipping && !n->dead && n->chip >= 4) {
        u32 h           = nvc_object_get(n, 0x19, CLIP_INDEX);
        n->case_refused = 0;
        if (h) {
            nvc_use(n, 7, h);
            nvc_m(n, 7, 0x100, 0x4E5C0000u | (++n->case_mark & 0xFFFF));
            nvc_log(n, "  trace mark %08X", 0x4E5C0000u | (n->case_mark & 0xFFFF));
        }
    }
    if (n->log)
        plat_sync(n->log);
}

static void
put16(u8 *p, u32 v)
{
    p[0] = (u8) v;
    p[1] = (u8) (v >> 8);
}

static void
put32(u8 *p, u32 v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}

/* Three panels, each pixel doubled: the pixels read back, the reference and the difference (red differs, green
   matches, grey undefined). */
static void
write_bmp(nvc *n, const nvc_target *t)
{
    static u8 row[3 * 2 * NVC_MAX_W * 3 + 16 + 4];
    char      name[160];
    u8        head[54];
    u32       pw = t->w * 2, width = pw * 3 + 4, stride = (width * 3 + 3) & ~3u, y, x, i;
    nvc_file *f;
    char     *c;
    /* Only the case name is made safe for a file name: the directory may hold a drive letter. */
    c = name + nvc_fmt(name, sizeof(name), "%s", n->outdir);
    nvc_fmt(c, sizeof(name) - (u32) (c - name), "%s.bmp", n->case_id);
    for (; *c; c++)
        if (*c == ' ' || *c == ':' || *c == '/' || *c == '=' || *c == ',')
            *c = '_';
    f = plat_create(name);
    if (!f)
        return;
    nvc_fill(head, 0, sizeof(head));
    head[0] = 'B';
    head[1] = 'M';
    put32(head + 2, 54 + stride * t->h * 2);
    put32(head + 10, 54);
    put32(head + 14, 40);
    put32(head + 18, width);
    put32(head + 22, t->h * 2);
    put16(head + 26, 1);
    put16(head + 28, 24);
    put32(head + 34, stride * t->h * 2);
    plat_write(f, head, sizeof(head));
    for (y = t->h * 2; y-- > 0;) {
        u32 py = y / 2;
        nvc_fill(row, 0x40, stride);
        for (x = 0; x < t->w * 2; x++) {
            u32 px = x / 2, k = py * t->w + px;
            u32 got = nvc_decode(t->fmt, t->got[k]), ref = nvc_decode(t->fmt, t->ref[k]);
            u32 m    = t->compare;
            u32 diff = !t->care[k] ? 0x808080 : ((t->got[k] & m) == (t->ref[k] & m) ? 0x00C000 : 0xFF0000);
            u32 cols[3];
            cols[0] = got;
            cols[1] = ref;
            cols[2] = diff;
            for (i = 0; i < 3; i++) {
                u8 *p = row + ((i * (pw + 2)) + x) * 3;
                p[0]  = (u8) cols[i];
                p[1]  = (u8) (cols[i] >> 8);
                p[2]  = (u8) (cols[i] >> 16);
            }
        }
        plat_write(f, row, stride);
    }
    plat_close(f);
}

static int
component_diff(u32 a, u32 b)
{
    int d = 0, s;
    for (s = 0; s < 32; s += 8) {
        int x = (int) ((a >> s) & 0xFF) - (int) ((b >> s) & 0xFF);
        if (x < 0)
            x = -x;
        if (x > d)
            d = x;
    }
    return d;
}

void
nvc_log_block(nvc *n, const nvc_target *t, u32 x, u32 y, u32 w, u32 h, const char *what)
{
    char     line[200];
    unsigned at;
    u32      i, j;
    if (n->skipping)
        return;
    for (j = 0; j < h; j++) {
        at = (unsigned) nvc_fmt(line, sizeof(line), "  INFO %s (%u, %u):", what, x, y + j);
        for (i = 0; i < w && at < sizeof(line) - 8; i++)
            at += (unsigned) nvc_fmt(line + at, sizeof(line) - at, " %06X",
                                     nvc_decode(t->fmt, read_pixel(n, t, x + i, y + j)) & 0xFFFFFFu);
        nvc_log(n, "%s", line);
    }
}

void
nvc_case_end(nvc *n, nvc_target *t)
{
    u32         differ = 0, cared = 0, first = 0xFFFFFFFFu;
    const char *verdict;
    char        detail[96];
    if (n->skipping)
        return;
    if (t) {
        u32 x, y, m = t->compare;
        for (y = 0; y < t->h; y++)
            for (x = 0; x < t->w; x++) {
                u32 k     = y * t->w + x;
                u32 g     = read_pixel(n, t, x, y) & m;
                u32 r     = t->ref[k] & m;
                int wrong = t->tolerance ? component_diff(nvc_decode(t->fmt, g), nvc_decode(t->fmt, r)) > (int) t->tolerance
                                         : g != r;
                t->got[k] = g;
                t->ref[k] = r;
                if (!t->care[k])
                    continue;
                cared++;
                if (wrong) {
                    if (!differ)
                        first = k;
                    differ++;
                }
            }
        write_bmp(n, t);
    }
    if (n->case_refused)
        verdict = "REFUSED";
    else if (n->case_methods == -1)
        verdict = "STUCK";
    else if (n->case_methods)
        verdict = "METHOD-ERROR";
    else if (n->case_check)
        verdict = "CHECK-FAILED";
    else if (differ)
        verdict = "PIXELS-DIFFER";
    else
        verdict = "PASS";
    if (t && differ)
        nvc_fmt(detail, sizeof(detail), " first (%u,%u) got %08X want %08X", first % t->w, first / t->w,
                t->got[first], t->ref[first]);
    else
        detail[0] = 0;
    if (t)
        nvc_log(n, "RESULT %s %s methods=%d diff=%u/%u%s%s%s", n->case_id, verdict, n->case_methods, differ, cared,
                detail, t->note ? " note: " : "", t->note ? t->note : "");
    else
        nvc_log(n, "RESULT %s %s methods=%d", n->case_id, verdict, n->case_methods);
    if (n->case_refused)
        n->refused++;
    else if (n->case_methods == -1)
        n->stuck++;
    else if (n->case_methods || n->case_check || differ)
        n->fail++;
    else
        n->pass++;
    free_case_objects(n);
    n->in_case = 0;
    if (n->log)
        plat_sync(n->log);
}

int
nvc_check(nvc *n, int ok, const char *fmt, ...)
{
    char    what[160];
    va_list ap;
    if (n->skipping)
        return ok;
    va_start(ap, fmt);
    nvc_vfmt(what, sizeof(what), fmt, ap);
    va_end(ap);
    nvc_log(n, "  check %s: %s", ok ? "ok" : "FAILED", what);
    if (!ok)
        n->case_check = 1;
    return ok;
}

void
nvc_case_skip(nvc *n, const char *why)
{
    if (n->skipping)
        return;
    nvc_log(n, "RESULT %s %s (%s)", n->case_id, n->case_refused ? "REFUSED" : "SKIP", why);
    if (n->case_refused)
        n->refused++;
    else
        n->skipped++;
    free_case_objects(n);
    n->in_case = 0;
    if (n->log)
        plat_sync(n->log);
}

/* ---- surfaces ---- */

u32
nvc_surf2d_class(const nvc *n)
{
    return n->chip >= 0x10 ? 0x62 : 0x42;
}

int
nvc_surf2d(nvc *n, unsigned subc, u32 fmt, u32 pitch, u32 dst_offset, u32 src_offset)
{
    u32 h = nvc_object_get(n, nvc_surf2d_class(n), 0);
    if (!h)
        return -1;
    nvc_use(n, subc, h);
    nvc_m(n, subc, 0x184, n->vram.handle);
    nvc_m(n, subc, 0x188, n->vram.handle);
    nvc_m(n, subc, 0x300, fmt);
    nvc_m(n, subc, 0x304, pitch << 16 | pitch);
    nvc_m(n, subc, 0x308, src_offset);
    nvc_m(n, subc, 0x30C, dst_offset);
    return 0;
}

/* ---- the run ---- */

static int    sel_argc;
static char **sel_argv;

int
nvc_selected(const char *suite)
{
    int i;
    if (sel_argc <= 0)
        return 1;
    for (i = 0; i < sel_argc; i++)
        if (nvc_streq(sel_argv[i], suite))
            return 1;
    return 0;
}

/* The RM's verdict on every graphics class number, by allocation alone: a short first pass for runs where the
   drawing cases cannot all be reached. It runs only when named. */
static void
s_rm(nvc *n, int phase)
{
    static const u8 classes[] = { 0x10, 0x11, 0x12, 0x13, 0x15, 0x17, 0x18, 0x19, 0x1C, 0x1D, 0x1E, 0x1F, 0x21,
                                  0x36, 0x37, 0x38, 0x39, 0x42, 0x43, 0x44, 0x48, 0x4A, 0x4B, 0x52, 0x53, 0x54,
                                  0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F, 0x60, 0x61,
                                  0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x72, 0x76, 0x77, 0x79, 0x7A, 0x7B, 0x7C,
                                  0x82, 0x85, 0x87, 0x88, 0x89, 0x8A, 0x93, 0x94, 0x95, 0x96, 0x98, 0x99, 0x9E,
                                  0x9F };
    unsigned        i;
    if (phase)
        return;
    for (i = 0; i < sizeof(classes); i++) {
        u32 handle = 0x4E0E0000u | classes[i], status;
        nvc_case_begin(n, "%02X-rm", classes[i]);
        if (n->skipping)
            continue;
        free_case_objects(n); /* the mark's clip: the 7x RMs take one 19h a channel */
        status = n->rm->alloc(n, handle, classes[i]);
        nvc_log(n, "  alloc class %02Xh handle %08X: RM status %08X %s", classes[i], handle, status,
                status_name(status));
        if (status) {
            n->case_refused = 1;
            nvc_case_skip(n, "class refused");
            continue;
        }
        nvc_log(n, "  free: RM status %08X", n->rm->free(n, handle));
        nvc_case_end(n, 0);
    }
}

static const nvc_suite nvc_suites_rm[] = {
    { "rm", s_rm },
    { 0,    0    }
};

static int
named(const char *suite)
{
    return sel_argc > 0 && nvc_selected(suite);
}

/* Suites that run only when named: the RM census, and the PGRAPH and PFIFO error suites, which stop channels. */
static int
named_only(const nvc_suite *s)
{
    const nvc_suite *p;
    if (s->run == s_rm)
        return 1;
    for (p = nvc_suites_pgraph; p->name; p++)
        if (p == s)
            return 1;
    return 0;
}

static void
run_suites(nvc *n, const nvc_suite *s, int phase)
{
    for (; s->name; s++) {
        if (named_only(s) ? !named(s->name) : !nvc_selected(s->name))
            continue;
        if (n->dead) {
            n->skipping = 0;
            nvc_log(n, "SUITE %s phase %d not run: no channel", s->name, phase);
            continue;
        }
        nvc_log(n, "SUITE %s phase %d", s->name, phase);
        n->case_lost = 0;
        s->run(n, phase);
        n->in_case = 0;
        free_objects(n, 0);
    }
}

int
nvc_run(nvc *n, int argc, char **argv)
{
    /* The two-channel list is last: its final case frees the client. */
    static const nvc_suite *const lists[] = { nvc_suites_rm, nvc_suites_2d, nvc_suites_3d,
                                              nvc_suites_pgraph, nvc_suites_chan, 0 };
    return nvc_run_lists(n, argc, argv, lists);
}

int
nvc_run_lists(nvc *n, int argc, char **argv, const nvc_suite *const *lists)
{
    unsigned i;
    int      phase;
    sel_argc = argc;
    sel_argv = argv;
    if (!n->timeout_ms)
        n->timeout_ms = 1500;
    nvc_log(n, "nvclass front end %s, chip NV%X (PCI %04X:%04X), driver %s", n->frontend, n->chip,
            n->pci_id & 0xFFFF, n->pci_id >> 16, n->driver);
    nvc_log(n, "test VRAM %u bytes at handle %08X (class %02Xh), system memory %u bytes at handle %08X, notifier "
               "handle %08X (class %02Xh, %s)",
            n->vram.size, n->vram.handle, n->vram.cls, n->sys.size, n->sys.handle, n->notify.handle, n->notify.cls,
            n->notify.vram ? "VRAM" : "system memory");
    for (phase = 0; phase < 2; phase++)
        for (i = 0; lists[i]; i++)
            run_suites(n, lists[i], phase);
    n->skipping = 0;
    nvc_log(n, "SUMMARY pass %u, fail %u, stuck %u, refused %u, skipped %u", n->pass, n->fail, n->stuck, n->refused,
            n->skipped);
    return n->fail || n->stuck;
}

/* ---- front-end arguments ---- */

static u32
parse_hex(const char *s)
{
    u32 v = 0;
    for (; *s; s++) {
        u32 d = *s >= '0' && *s <= '9' ? (u32) (*s - '0') : *s >= 'a' && *s <= 'f' ? (u32) (*s - 'a' + 10)
            : *s >= 'A' && *s <= 'F'                                               ? (u32) (*s - 'A' + 10)
                                                                                   : 16;
        if (d > 15)
            break;
        v = v * 16 + d;
    }
    return v;
}

static u32
parse_dec(const char *s)
{
    u32 v = 0;
    for (; *s >= '0' && *s <= '9'; s++)
        v = v * 10 + (u32) (*s - '0');
    return v;
}

int
nvc_args(nvc *n, int argc, char **argv)
{
    static char outdir[128], logname[160];
    int         i, rest = 0;
    outdir[0] = 0;
    for (i = 0; i < argc; i++) {
        if (nvc_streq(argv[i], "-chip") && i + 1 < argc)
            n->chip = parse_hex(argv[++i]);
        else if (nvc_streq(argv[i], "-driver") && i + 1 < argc)
            nvc_fmt(n->driver, sizeof(n->driver), "%s", argv[++i]);
        else if (nvc_streq(argv[i], "-o") && i + 1 < argc)
            nvc_fmt(outdir, sizeof(outdir), "%s", argv[++i]);
        else if (nvc_streq(argv[i], "-resume") && i + 1 < argc)
            nvc_fmt(n->resume, sizeof(n->resume), "%s", argv[++i]);
        else if (nvc_streq(argv[i], "-timeout") && i + 1 < argc)
            n->timeout_ms = parse_dec(argv[++i]);
        else
            argv[rest++] = argv[i];
    }
    n->outdir = outdir;
    nvc_fmt(logname, sizeof(logname), "%snvclass.log", outdir);
    n->log = plat_create(logname);
    return rest;
}
