/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          PGRAPH and PFIFO cases of the test matrix
 *          (tests/video/guest/nvidia/nvidia-matrix.tsv, rows CMNxxx,
 *          PGRxxx, PFIxxx): the methods every class has (NOTIFY,
 *          WAIT_FOR_IDLE, PATCH, PM_TRIGGER, DMA_NOTIFY and the context
 *          binds), the errors PGRAPH raises for a method or value a class
 *          does not take, and PFIFO's push-buffer commands and REF
 *          counter. Phase 0 holds what NVIDIA's drivers send, phase 1 the
 *          error paths.
 *
 *          An error case draws a rectangle before the refused method and
 *          one after it where the channel goes on, so the pixels show
 *          whether PGRAPH kept the refused value out. What the RM does
 *          with the error (an error status in the notifier, the channel
 *          stopped, or nothing) is its own choice and is only logged; the
 *          emulator's trace (NV4_TRACE: "NV4 PGRAPH ERROR") shows the
 *          NSOURCE bits PGRAPH raised. NVIDIA's drivers set DEBUG_3's
 *          data, DMA and state checks (bits 20, 23, and 28 on the TNT
 *          family or 24 on the NV10 family; nvidia-nv5.md,
 *          nvidia-nv15-pgraph.md).
 *
 *          Sources: envytools hwtest (pgraph_mthd_misc.cc MthdNotify,
 *          MthdPatch, MthdPmTrigger, MthdSync; pgraph_mthd_grobj.cc
 *          MthdDmaNotify, MthdOperation; pgraph_mthd.cc
 *          ClassInvalidTests; pgraph_mthd.h; nvhw nv04_pgraph_blowup),
 *          MIT, Marcelina Kościelnicka and the envytools contributors;
 *          doc/hardware/ nvidia-nv15-pgraph.md and nvidia-nv15-2d.md;
 *          nouveau nvkm/engine/fifo for the push-buffer commands and
 *          REF_CNT.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "nvclass.h"

#define OBJ        0    /* the drawing object */
#define SURF       1    /* the 2D surface pair */
#define CTX        2    /* context objects */
#define IDX        0x50 /* object index, apart from the other scripts' objects */
#define CLIP_INDEX 0    /* the core's clip: some RMs (71.84) refuse a second 19h in a channel */

#define RED        0x00FF0000u
#define GREEN      0x0000FF00u
#define BLUE       0x000000FFu

/* Chips, as bits for the cases that only some have. */
enum { C4    = 1,
       C5    = 2,
       C10   = 4,
       C15   = 8,
       CALL  = 15,
       CNV5  = 14,
       CNV10 = 12 };

static int
on(const nvc *n, unsigned chips)
{
    unsigned bit = n->chip == 0x04 ? C4 : n->chip == 0x05 ? C5
        : n->chip == 0x10                                 ? C10
        : n->chip == 0x15                                 ? C15
                                                          : 0;
    return (chips & bit) != 0;
}

/* A 5Eh rectangle object at `index` on a 2D surface pair over `t`, SRCCOPY, X8R8G8B8 colours; `surface` 0 leaves
   the surface unbound. The object's handle, or 0 when the RM refuses it. */
static u32
rect_object(nvc *n, nvc_target *t, u32 index, int surface)
{
    u32 h;
    if (nvc_surf2d(n, SURF, t->fmt, t->pitch, t->offset, t->offset))
        return 0;
    h = nvc_object_get(n, 0x5E, index);
    if (!h)
        return 0;
    nvc_use(n, OBJ, h);
    if (surface)
        nvc_m(n, OBJ, 0x198, nvc_object_get(n, nvc_surf2d_class(n), 0));
    nvc_m(n, OBJ, 0x2FC, 3);
    nvc_m(n, OBJ, 0x300, 3);
    return h;
}

static void
rect(nvc *n, nvc_target *t, const nvc_pipe *p, int x, int y, int w, int h, u32 color)
{
    nvc_m(n, OBJ, 0x304, color);
    nvc_m(n, OBJ, 0x400, (u32) y << 16 | (u32) x);
    nvc_m(n, OBJ, 0x404, (u32) h << 16 | (u32) w);
    nvc_ref_rect(t, p, x, y, w, h, 0xFF000000u | color);
}

/* The Direct3D 5 triangle class: 54h, or the NV10 family's 94h. */
static u32
d3d5_class(const nvc *n)
{
    return on(n, CNV10) ? 0x94 : 0x54;
}

/* The NV10 family's Celsius class: 56h, or NV15's 96h. */
static u32
celsius_class(const nvc *n)
{
    return on(n, C15) ? 0x96 : 0x56;
}

/* A Celsius object. 3.68, 5.32 and 6.50 refuse one in a channel that holds 94h (RM status 5 or 6) and the 71.x RMs
   grant both, so the 94h of the cases before goes first. */
static u32
celsius_object(nvc *n)
{
    nvc_object_free(n, 0x94);
    return nvc_object_get(n, celsius_class(n), IDX);
}

/* Sets up a case on a 32 x 32 X8R8G8B8 target with a rectangle object and a red rectangle drawn. 0 when the RM
   refused something (the case is then skipped). */
static int
setup(nvc *n, nvc_target *t, nvc_pipe *p)
{
    nvc_target_init(n, t, NVC_S_X8R8G8B8, 32, 32, 0);
    nvc_pipe_init(p);
    if (!rect_object(n, t, IDX, 1)) {
        nvc_case_skip(n, "class refused");
        return 0;
    }
    rect(n, t, p, 2, 2, 12, 12, RED);
    nvc_sync(n, OBJ, "before");
    return 1;
}

/* Begins case `id` as setup() does. */
static int
begin(nvc *n, const char *id, nvc_target *t, nvc_pipe *p)
{
    nvc_case_begin(n, "%s", id);
    return !n->skipping && setup(n, t, p);
}

/* Begins case `id` with an object of class `cls` made first, its handle in *h. Making a 3D object clears the RM's
   copy of the channel, subchannel objects and 2D state included, and the copy reaches PGRAPH at the channel's next
   load only if another channel holds PGRAPH (nvidia-nv15-pgraph.md, "The resource manager's copy of a channel"); the
   case's own state, set after it, holds in either timing. */
static int
begin_with(nvc *n, const char *id, u32 cls, u32 *h, nvc_target *t, nvc_pipe *p)
{
    nvc_case_begin(n, "%s", id);
    if (n->skipping)
        return 0;
    *h = nvc_object_get(n, cls, IDX);
    if (!*h) {
        nvc_case_skip(n, "object refused");
        return 0;
    }
    return setup(n, t, p);
}

/* Ends an error case: when the channel went on after the refused method, a blue rectangle drawn after it, which
   shows the state the method left; when the RM stopped the channel, the pixels of the case are not compared. With
   `open`, where PGRAPH stores the refused value all the same and no source says what a draw then does, the blue
   rectangle's pixels are only logged. */
static void
end_open(nvc *n, nvc_target *t, const nvc_pipe *p, int stopped, const char *open)
{
    u32 x, y;
    if (stopped) {
        nvc_log(n, "  the RM stopped the channel: PGRAPH's side is in the emulator trace");
        nvc_case_end(n, 0);
        return;
    }
    rect(n, t, p, 16, 16, 12, 12, BLUE);
    nvc_sync(n, OBJ, "after");
    if (open) {
        for (y = 16; y < 28; y++)
            for (x = 16; x < 28; x++)
                t->care[y * t->w + x] = 0;
        nvc_log(n, "  INFO: %s; the rectangle after it holds %08X", open, nvc_target_get(n, t, 20, 20));
    }
    nvc_case_end(n, t);
}

static void
end_after(nvc *n, nvc_target *t, const nvc_pipe *p, int stopped)
{
    end_open(n, t, p, stopped, 0);
}

/* One method the class refuses, or a value it does not take, between the two rectangles: `data`, or with `cls` the
   handle of an object of that class; `open` as for end_open. */
static void
refused_with(nvc *n, const char *id, u32 mthd, u32 data, u32 cls, const char *open)
{
    static nvc_target t;
    nvc_pipe          p;
    if (!begin(n, id, &t, &p))
        return;
    if (cls) {
        data = nvc_object_get(n, cls, cls == 0x19 ? CLIP_INDEX : IDX);
        if (!data) {
            nvc_case_skip(n, "object refused");
            return;
        }
    }
    nvc_m(n, OBJ, mthd, data);
    /* The TNT2 stores a refused bind in the object's instance before it raises the error (envytools
       nv04_pgraph_set_ctx and MthdDmaNotify), and the next bind of the object loads it: the clip bit, or the wrong
       notifier. The RMs that go on after the error leave it there; the case's objects go when it ends. */
    end_open(n, &t, &p, nvc_sync_error(n, OBJ, "refused"), open);
}

static void
refused(nvc *n, const char *id, u32 mthd, u32 data)
{
    refused_with(n, id, mthd, data, 0, 0);
}

/* ---- phase 0: what NVIDIA's drivers send ---- */

/* NOTIFY 1 (WRITE_AND_AWAKEN): the record as for 0, and the NOTIFY interrupt to the RM (envytools MthdNotify;
   NVIDIA's drivers arm their DirectDraw and OpenGL events this way). Rows CMN005, PGR001, CMN019. */
static void
case_notify_awaken(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    if (!begin(n, "pg-notify-awaken", &t, &p))
        return;
    rect(n, &t, &p, 16, 16, 12, 12, BLUE);
    nvc_sync_notify(n, OBJ, 1, "awaken");
    nvc_case_end(n, &t);
}

/* DMA_NOTIFY (0180h) naming the notifier DMA the RM bound at the object's creation: word B bits 31:16 take it again
   (envytools MthdDmaNotify), and the NOTIFY after the next rectangle completes into it. On the TNT the RM runs the
   bind. Row CMN019. */
static void
case_dma_notify(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    if (!begin(n, "pg-dma-notify", &t, &p))
        return;
    nvc_m(n, OBJ, 0x180, n->notify.handle);
    rect(n, &t, &p, 16, 16, 12, 12, BLUE);
    nvc_sync(n, OBJ, "after the bind");
    nvc_case_end(n, &t);
}

/* WAIT_FOR_IDLE (0108h) of 62h, 7Bh, 88h, 89h, 8Ah and NV15's 9Fh takes any value and holds until earlier rendering
   is done (envytools MthdSync). Row CMN010. */
static void
case_wait_for_idle(nvc *n)
{
    static const u8 classes[] = { 0x62, 0x7B, 0x88, 0x89, 0x8A, 0x9F };
    unsigned        i;
    for (i = 0; i < sizeof(classes); i++) {
        u32 h;
        nvc_case_begin(n, "pg-wfi-%02X", classes[i]);
        if (n->skipping)
            continue;
        h = nvc_object_get(n, classes[i], IDX);
        if (!h) {
            nvc_case_skip(n, "class refused");
            continue;
        }
        nvc_use(n, CTX, h);
        nvc_m(n, CTX, 0x108, 0);
        nvc_sync(n, CTX, "0108=0");
        nvc_m(n, CTX, 0x108, 0xFFFFFFFFu);
        nvc_sync(n, CTX, "0108=FFFFFFFF");
        nvc_case_end(n, 0);
    }
}

/* Objects on all eight subchannels, the rectangle on 0 using the clip on 2: PFIFO keeps each subchannel's engine
   (CACHE1 ENGINE, 3280h) and PGRAPH each one's object words; the clip's context bit counts in CTX_VALID. The
   rectangle is an object of its own, as the clip stays bound to it. Rows PFI046, PGR099, PGR100. */
static void
case_subchannels(nvc *n)
{
    static const u8   contexts[] = { 0x43, 0x44, 0x12, 0x72, 0x57 };
    static nvc_target t;
    nvc_pipe          p;
    unsigned          i;
    u32               clip;
    nvc_case_begin(n, "pg-subchannels");
    if (n->skipping)
        return;
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 32, 0);
    nvc_pipe_init(&p);
    clip = nvc_object_get(n, 0x19, CLIP_INDEX);
    if (!rect_object(n, &t, IDX + 3, 1) || !clip) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, 2, clip);
    for (i = 0; i < sizeof(contexts); i++) {
        u32 h = nvc_object_try(n, contexts[i], IDX);
        if (h)
            nvc_use(n, 3 + i, h);
    }
    nvc_m(n, 2, 0x300, 4u << 16 | 6);
    nvc_m(n, 2, 0x304, 20u << 16 | 18);
    nvc_m(n, OBJ, 0x184, clip);
    p.clip = 1;
    p.cx0  = 6;
    p.cy0  = 4;
    p.cx1  = 24;
    p.cy1  = 24;
    rect(n, &t, &p, 0, 0, 32, 32, GREEN);
    nvc_sync(n, OBJ, "clipped");
    nvc_case_end(n, &t);
}

/* An object switch drops the volatile 2D state while DEBUG_2 bit 28 (TNT family) or DEBUG_3 bit 19 (NV10 family) is
   set, as NVIDIA's RMs set them (envytools hwtest nv04_pgraph_mthd, pgraph_volatile_reset): COLOR, which MISC32_0
   keeps, is gone after a NOP on another subchannel, so the rectangle sent after it does not draw in that colour.
   Whether it draws in colour 0 or is refused for lacking its colour no source says: logged. Row PGR042. */
static void
case_volatile_color(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               x, y, inside;
    if (!begin(n, "pg-volatile-color", &t, &p))
        return;
    nvc_m(n, OBJ, 0x304, GREEN);
    nvc_m(n, SURF, 0x100, 0);
    nvc_m(n, OBJ, 0x400, 16u << 16 | 16);
    nvc_m(n, OBJ, 0x404, 12u << 16 | 12);
    nvc_sync(n, OBJ, "after the switch");
    for (y = 16; y < 28; y++)
        for (x = 16; x < 28; x++)
            t.care[y * t.w + x] = 0;
    inside = nvc_target_get(n, &t, 20, 20);
    nvc_log(n, "  INFO: the rectangle after the switch holds %08X", inside);
    nvc_check(n, (inside & 0x00FFFFFFu) != GREEN, "  COLOR did not outlive the switch: %08X", inside);
    nvc_case_end(n, &t);
}

/* M2MF (39h) with BUFFER_NOTIFY (0328h) = 1: the copy and its notifier record as for 0, and PGRAPH INTR bit 16
   (BUFFER_NOTIFY), which the RM takes and clears (envytools MthdM2mfTrigger; nvidia-nv15-pgraph.md "Interrupts").
   The trace shows the RM's write of 10000h to INTR (400100h). Row PGR009. */
static void
case_m2mf_buffer_notify(nvc *n)
{
    static nvc_target t;
    u32               h, src, x, y;
    u8                bytes[12 * 6];
    nvc_case_begin(n, "pg-m2mf-buffer-notify");
    if (n->skipping)
        return;
    nvc_target_init(n, &t, NVC_S_Y8, 16, 8, 0x11);
    for (y = 0; y < 6; y++)
        for (x = 0; x < 12; x++)
            bytes[y * 12 + x] = (u8) (x * 13 + y * 37 + 5);
    src = nvc_vram_alloc(n, sizeof(bytes), 64);
    nvc_vram_write(n, src, bytes, sizeof(bytes));
    h = nvc_object_get(n, 0x39, IDX);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x184, n->vram.handle);
    nvc_m(n, CTX, 0x188, n->vram.handle);
    nvc_m(n, CTX, 0x30C, src);
    nvc_m(n, CTX, 0x310, t.offset + t.pitch + 2);
    nvc_m(n, CTX, 0x314, 12);
    nvc_m(n, CTX, 0x318, t.pitch);
    nvc_m(n, CTX, 0x31C, 12);
    nvc_m(n, CTX, 0x320, 6);
    nvc_m(n, CTX, 0x324, 0x101);
    nvc_m(n, CTX, 0x328, 1);
    nvc_sync(n, CTX, "copy");
    for (y = 0; y < 6; y++)
        for (x = 0; x < 12; x++)
            nvc_ref_raw(&t, 2 + (int) x, 1 + (int) y, bytes[y * 12 + x]);
    nvc_case_end(n, &t);
}

/* REF_CNT (method 0050h, NV10 family): the puller stores the value in the channel's REF counter, which the channel's
   control area shows at +48h (nouveau nv10_fifo; envytools pfifo). Rows PFI041, PFI042, PFI058. */
static void
case_ref(nvc *n)
{
    u32 got, clip;
    nvc_case_begin(n, "pf-ref");
    if (n->skipping)
        return;
    clip = nvc_object_get(n, 0x19, CLIP_INDEX);
    if (!n->push || !clip) {
        nvc_case_skip(n, "no push buffer or clip");
        return;
    }
    nvc_use(n, 7, clip);
    nvc_m(n, 7, 0x50, 0x4E5C1234u);
    nvc_sync(n, 7, "ref");
    got = n->push->control[0x48 / 4];
    nvc_check(n, got == 0x4E5C1234u, "  REF at +48h: %08X", got);
    nvc_case_end(n, 0);
}

/* A non-increasing header (40000000h): every data word to the one method. The NV10 family takes it; the TNT family
   has no such command (nouveau's nv10 push-buffer headers; envytools pfifo). Rows PFI061, PFI062. */
static void
case_non_increasing(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               words[3];
    int               stopped;
    if (!begin(n, on(n, CNV10) ? "pf-non-increasing" : "pf-non-increasing-tnt", &t, &p))
        return;
    words[0] = 0x40000000u | 2u << 18 | (u32) OBJ << 13 | 0x304;
    words[1] = RED;
    words[2] = GREEN;
    if (nvc_raw(n, words, 3)) {
        nvc_case_skip(n, "no push buffer");
        return;
    }
    if (on(n, CNV10)) {
        nvc_m(n, OBJ, 0x400, 16u << 16 | 16);
        nvc_m(n, OBJ, 0x404, 12u << 16 | 12);
        nvc_ref_rect(&t, &p, 16, 16, 12, 12, 0xFF000000u | GREEN);
        nvc_sync(n, OBJ, "non-increasing");
        nvc_case_end(n, &t);
        return;
    }
    stopped = nvc_sync_error(n, OBJ, "invalid command");
    end_after(n, &t, &p, stopped);
}

/* ---- phase 1: errors ---- */

/* A header with bits 1:0 set is no command on NV4 to NV15: the pusher stops with DMA_PUSHER error 4 (envytools
   pfifo dma-pusher; NV11 and later give 10b a meaning, NV15 not). Row PFI004. */
static void
case_invalid_command(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               words[2];
    if (!begin(n, "pf-invalid-command", &t, &p))
        return;
    words[0] = 1u << 18 | (u32) OBJ << 13 | 0x304 | 1;
    words[1] = GREEN;
    if (nvc_raw(n, words, 2)) {
        nvc_case_skip(n, "no push buffer");
        return;
    }
    end_after(n, &t, &p, nvc_sync_error(n, OBJ, "invalid command"));
}

/* A data word for a method below 100h the puller does not know (40h): the pusher stops with DMA_PUSHER error 2,
   INVALID_MTHD, the word reaching neither CACHE1 nor PGRAPH (envytools' DMA pusher and puller documentation);
   NV4_TRACE logs "NV4 PUSHER ERROR ... error=2". Row PFI005. */
static void
case_invalid_mthd(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               words[2];
    if (!begin(n, "pf-invalid-mthd", &t, &p))
        return;
    words[0] = 1u << 18 | (u32) OBJ << 13 | 0x40;
    words[1] = GREEN;
    if (nvc_raw(n, words, 2)) {
        nvc_case_skip(n, "no push buffer");
        return;
    }
    end_after(n, &t, &p, nvc_sync_error(n, OBJ, "invalid method"));
}

/* A second NOTIFY while one is armed: DOUBLE_NOTIFY (NSTATUS STATE_IN_USE), FIFO access off. Rows CMN007, PGR024. */
static void
case_notify_double(nvc *n)
{
    refused(n, "pg-notify-double", 0x104, 0);
}

/* NOTIFY of an object without a notifier DMA: STATE_INVALID under DEBUG_3's state check; it still arms. The case's
   second object has no 0180h bind. Rows CMN008, PGR023, PGR065. */
static void
case_notify_no_dma(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               h;
    if (!begin(n, "pg-notify-no-dma", &t, &p))
        return;
    h = nvc_object_get(n, 0x5E, IDX + 1);
    if (!h) {
        nvc_case_skip(n, "second object refused");
        return;
    }
    nvc_bind(n, 3, h);
    nvc_m(n, 3, 0x104, 0);
    nvc_m(n, 3, 0x100, 0);
    end_after(n, &t, &p, nvc_sync_error(n, OBJ, "notify without DMA"));
}

/* PATCH (010Ch): the TNT clears PATCH_VALID for 0 under DEBUG_1 bit 8 (a draw then raises PATCH_EXCEPTION), raises
   MISSING_HW for 1 or 0 without the bit and DATA_ERROR above 1; the TNT2 raises MISSING_HW for any value; the NV10
   family's 2D classes do not list it (ILLEGAL_MTHD). After 0 on the TNT the second rectangle is the RM's business,
   so its pixels are not compared there. Rows CMN012-CMN016, PGR003, PGR022, PGR059. */
static void
case_patch(nvc *n, u32 value)
{
    static nvc_target t;
    nvc_pipe          p;
    char              id[32];
    int               stopped;
    nvc_fmt(id, sizeof(id), "pg-patch-%u", value);
    if (!begin(n, id, &t, &p))
        return;
    nvc_m(n, OBJ, 0x10C, value);
    stopped = nvc_sync_error(n, OBJ, "patch");
    if (!stopped && on(n, C4) && value == 0) {
        u32 x, y;
        for (y = 16; y < 28; y++)
            for (x = 16; x < 28; x++)
                t.care[y * t.w + x] = 0;
        nvc_m(n, OBJ, 0x304, BLUE);
        nvc_m(n, OBJ, 0x400, 16u << 16 | 16);
        nvc_m(n, OBJ, 0x404, 12u << 16 | 12);
        nvc_sync_error(n, OBJ, "draw without PATCH_VALID");
        nvc_case_end(n, &t);
        return;
    }
    end_after(n, &t, &p, stopped);
}

/* DMA_NOTIFY (0180h) naming an object that is no notifier DMA (the clip): DATA_ERROR under DEBUG_3 bit 23, the
   binding kept. Kept, the NOTIFY that follows completes; taken, it would write into the clip object. Rows CMN020,
   PGR064. */
static void
case_dma_notify_wrong(nvc *n)
{
    refused_with(n, "pg-dma-notify-wrong", 0x180, 0, 0x19, 0);
}

/* A context bind of the wrong class (a pattern in the clip slot, 0184h): DATA_ERROR under bit 23, the slot kept
   (no clip), so the second rectangle is drawn whole. The TNT runs the binds in the RM. Rows CMN028, PGR064,
   PGR066. */
static void
case_ctx_wrong(nvc *n)
{
    refused_with(n, "pg-ctx-wrong", 0x184, 0, 0x44, 0);
}

/* A context bind of NULL (class 30h) clears the slot's context bit: the clip bound first no longer clips. Row
   CMN027. */
static void
case_ctx_null(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               null, clip;
    if (!begin(n, "pg-ctx-null", &t, &p))
        return;
    null = nvc_object_try(n, 0x30, IDX);
    clip = nvc_object_get(n, 0x19, CLIP_INDEX);
    if (!null || !clip) {
        nvc_case_skip(n, "NULL or clip refused");
        return;
    }
    nvc_use(n, CTX, clip);
    nvc_m(n, CTX, 0x300, 0);
    nvc_m(n, CTX, 0x304, 1u << 16 | 1);
    nvc_m(n, OBJ, 0x184, clip);
    nvc_m(n, OBJ, 0x184, null);
    rect(n, &t, &p, 16, 16, 12, 12, BLUE);
    nvc_sync(n, OBJ, "after NULL");
    nvc_case_end(n, &t);
}

/* NOTIFY above 1: DATA_ERROR under bit 20; the notifier stays as it was. Rows CMN006, PGR015, PGR062. */
static void
case_notify_value(nvc *n)
{
    refused(n, "pg-notify-2", 0x104, 2);
}

/* OPERATION 6 (02FCh; 0-5 valid): DATA_ERROR under bit 20, and PGRAPH stores bits 2:0 in word A all the same
   (envytools MthdOperation); what operation 6 draws no source says. Rows CMN039, PGR062. */
static void
case_operation(nvc *n)
{
    refused_with(n, "pg-operation-6", 0x2FC, 6, 0, "operation 6 stored, its draw unknown");
}

/* COLOR_FORMAT 0 (0300h; 1-3 valid on 5Eh): DATA_ERROR under bit 20, and PGRAPH stores the invalid format all the
   same (envytools MthdSolidFormat); whether a draw then raises STATE_INVALID or draws nothing no source says. Row
   CMN040. */
static void
case_color_format(nvc *n)
{
    refused_with(n, "pg-color-format-0", 0x300, 0, 0, "format 0 stored, its draw unknown");
}

/* Methods the class does not list: WAIT_FOR_IDLE (0108h), a Celsius method (0110h), PM_TRIGGER (0140h, valid only
   with DEBUG_3 bit 15, which NVIDIA's drivers leave clear): ILLEGAL_MTHD (NSOURCE 40h; NOTIFY on the TNT family,
   ERROR on the NV10 family). Rows CMN011, CMN017, CMN018, CMN022, PGR002, PGR010, PGR070. */
static void
case_illegal(nvc *n)
{
    refused(n, "pg-illegal-0108", 0x108, 0);
    refused(n, "pg-illegal-0110", 0x110, 0);
    if (on(n, CNV10))
        refused(n, "pg-pm-trigger", 0x140, 0);
}

/* The first patchcord output (0200h) of 5Eh: MISSING_HW, FIFO access off. Row PGR003. */
static void
case_missing(nvc *n)
{
    refused(n, "pg-missing-0200", 0x200, 0);
}

/* A rectangle from an object with no surface bound: taken, nothing drawn on the TNT (its RM sets PATCH_VALID only with
   the surface bound, so the draw raises PATCH_EXCEPTION) and the NV10 family (no surface in word A); whether PGRAPH
   raises STATE_INVALID there is open (nvidia-nv15-2d.md). The TNT2's RMs set DEBUG_3 bit 31 IGNORE_PATCHVALID, under
   which no bit of word A gates a draw (envytools rnndb nv4_pgraph.xml; the RMs clear the surface bit whenever they
   rewrite word A, nvidia-nv5.md), so it draws on the surface pair PGRAPH holds, the target's. Row CMN042. */
static void
case_no_surface(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    nvc_case_begin(n, "pg-no-surface");
    if (n->skipping)
        return;
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 32, 0);
    nvc_pipe_init(&p);
    if (!rect_object(n, &t, IDX + 2, 0)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_m(n, OBJ, 0x304, RED);
    nvc_m(n, OBJ, 0x400, 2u << 16 | 2);
    nvc_m(n, OBJ, 0x404, 12u << 16 | 12);
    if (on(n, C5))
        nvc_ref_rect(&t, &p, 2, 2, 12, 12, 0xFF000000u | RED);
    nvc_sync_error(n, OBJ, "no surface");
    nvc_case_end(n, &t);
}

/* A 54h vertex's last word (8th, 41Ch; 94h on the NV10 family, whose RMs refuse 54h) in a channel whose 3D surface
   format was never set (SURF_FORMAT bits 11:8 0): FORMAT_EXCEPTION under DEBUG_3 bit 22, which NVIDIA's RMs set;
   the vertex is still taken (envytools MthdD3D56TlvUv). The pgraph suite runs in a channel of its own, so no 53h or 93h FORMAT reached it; an RM that
   sets one at channel creation leaves the case nothing to raise (the trace shows which). Row PGR021. */
static void
case_format_exception(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               h, i;
    if (!begin_with(n, "pg-format-exception", d3d5_class(n), &h, &t, &p))
        return;
    nvc_use(n, CTX, h);
    for (i = 0; i < 8; i++)
        nvc_m(n, CTX, 0x400 + 4 * i, 0);
    end_after(n, &t, &p, nvc_sync_error(n, CTX, "vertex without a 3D format"));
}

/* A 54h (94h) vertex's last word (V, 41Ch) alone, right after the switch to the object: the vertex's other words are
   missing (VALID2) and the vertex VALID bits 19:16 name, 0 after the switch's volatile reset, is not valid, so PGRAPH
   raises METHOD_CNT (NSOURCE 4000h, NSTATUS INVALID_STATE; envytools MthdD3D56TlvUv), FORMAT_EXCEPTION with it where
   the channel has no 3D format. Row PGR025. */
static void
case_method_cnt(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               h;
    if (!begin_with(n, "pg-method-cnt", d3d5_class(n), &h, &t, &p))
        return;
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x41C, 0);
    end_after(n, &t, &p, nvc_sync_error(n, CTX, "a vertex's last word alone"));
}

/* The 2D surface's source bound to the system memory DMA object: PROTECTION_ERROR (NSOURCE 4h), the object
   lying outside VRAM (envytools MthdDmaSurf); the base is taken all the same, and the destination, which the
   rectangles draw to, stays. Row PGR016. */
static void
case_surface_sys(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    if (!begin(n, "pg-surface-sys", &t, &p))
        return;
    if (!n->sys.size) {
        nvc_case_skip(n, "no system memory DMA object");
        return;
    }
    nvc_m(n, SURF, 0x184, n->sys.handle);
    end_after(n, &t, &p, nvc_sync_error(n, OBJ, "source outside VRAM"));
}

/* 53h's CLIP_HORIZONTAL (02F8h) and CLIP_VERTICAL (02FCh): PGRAPH runs them on the NV10 family and, where DEBUG_3
   bit 25 (SURF3D_CLIP_METHODS) is set, on the TNT2; otherwise they are ILLEGAL_MTHD, which the RM may run as its
   software methods (29.57 nvHalGrClassSoftwareMethod_NV04). The trace shows which. Row PGR067. */
static void
case_surf3d_clip(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               h;
    if (!begin(n, "pg-surf3d-clip", &t, &p))
        return;
    h = nvc_object_get(n, 0x53, IDX);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x2F8, 32u << 16);
    nvc_m(n, CTX, 0x2FC, 32u << 16);
    end_after(n, &t, &p, nvc_sync_error(n, CTX, "3D clip"));
}

/* DMA_NOTIFY while a Celsius warning is armed (WARNING 0108h = 1): NOTIFY_IN_USE (NSOURCE 2000h, NSTATUS
   STATE_IN_USE; envytools MthdDmaNotify). Row PGR025. */
static void
case_notify_in_use(nvc *n)
{
    u32 h;
    nvc_case_begin(n, "pg-notify-in-use");
    if (n->skipping)
        return;
    h = celsius_object(n);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, CTX, h);
    nvc_m(n, CTX, 0x108, 1);
    nvc_m(n, CTX, 0x180, n->notify.handle);
    /* Where the RM goes on (3.68, 5.32, 6.50) the report stays armed, and the next notifier bind would be refused. */
    if (!nvc_sync_error(n, CTX, "DMA_NOTIFY with a warning armed"))
        nvc_m(n, CTX, 0x108, 0);
    nvc_case_end(n, 0);
}

static void
s_pgraph(nvc *n, int phase)
{
    if (phase == 0) {
        case_notify_awaken(n);
        case_dma_notify(n);
        if (on(n, CNV10)) {
            case_wait_for_idle(n);
            case_ref(n);
        }
        case_m2mf_buffer_notify(n);
        case_subchannels(n);
        case_volatile_color(n);
        if (on(n, CNV10))
            case_non_increasing(n);
        return;
    }
    case_illegal(n);
    case_missing(n);
    case_notify_value(n);
    case_notify_double(n);
    case_color_format(n);
    if (on(n, CNV5)) {
        case_operation(n);
        case_ctx_wrong(n);
        case_ctx_null(n);
    }
    case_dma_notify_wrong(n);
    case_patch(n, 0);
    case_patch(n, 1);
    if (on(n, C4))
        case_patch(n, 2);
    case_no_surface(n);
    case_surface_sys(n);
    case_surf3d_clip(n);
    case_notify_no_dma(n);
    case_format_exception(n);
    case_method_cnt(n);
    if (on(n, CNV10))
        case_notify_in_use(n);
    if (on(n, C4 | C5))
        case_non_increasing(n);
    case_invalid_mthd(n);
    case_invalid_command(n);
}

/* ---- the rows the pgraph suite leaves (suite nvcpg) ---- */

/* Context DMA handles of these cases, apart from the front ends' (4E0D0001h-4E0D0210h) and the objects'. */
#define H_SMALL 0x4E0D0040u
#define H_HOLE  0x4E0D0041u

/* PBUS017, PBUS018, PMC003: the media port classes 4Dh (external video decoder), 4Eh (external decompressor) and 4Fh
   (external parallel bus), asked of the RM. Their PMEDIA interrupts need a transfer, which only a granted object
   could start: the statuses are logged. */
static void
case_media_classes(nvc *n)
{
    static const u32 cls[3] = { 0x4D, 0x4E, 0x4F };
    unsigned         i, granted = 0;
    nvc_case_begin(n, "media-classes");
    for (i = 0; i < 3; i++)
        if (nvc_object_try(n, cls[i], IDX)) {
            granted++;
            nvc_object_free(n, cls[i]);
        }
    nvc_log(n, "  INFO %u of the media port classes 4Dh-4Fh granted", granted);
    nvc_case_end(n, 0);
}

/* PGR018: a rectangle whose lower half lies past the end of the surface's DMA object (the 1 MB test VRAM object):
   LIMIT_COLOR (NSOURCE bit 4, NSTATUS PROTECTION_FAULT; nouveau's logs of NV25, NV31 and G71 blits), which the 71.x
   RMs answer by stopping the channel and 3.68, 5.32 and 6.50 by going on. Which of the rectangle's pixels the chip
   draws no source says: where the channel goes on they are logged, and the rest of the target is compared. */
static void
case_limit_color(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               x, y;
    nvc_case_begin(n, "pg-limit-color");
    nvc_target_init(n, &t, NVC_S_X8R8G8B8, 32, 16, 0);
    t.offset = n->vram.size - t.pitch * t.h;
    nvc_target_pattern(n, &t);
    nvc_pipe_init(&p);
    if (!rect_object(n, &t, IDX, 1)) {
        nvc_case_skip(n, "class refused");
        return;
    }
    rect(n, &t, &p, 4, 8, 20, 16, GREEN);
    if (nvc_sync_error(n, OBJ, "rectangle past the limit")) {
        nvc_case_end(n, 0);
        return;
    }
    for (y = 8; y < t.h; y++)
        for (x = 4; x < 24; x++)
            t.care[y * t.w + x] = 0;
    nvc_log(n, "  INFO the rectangle's pixel (10, 12) holds %08X", nvc_target_get(n, &t, 10, 12));
    nvc_case_end(n, &t);
}

/* PGR020 probe: the M2MF's input bound to the notifier's DMA object, which every front end's RM makes class 03h
   (TO_MEMORY). The RMs set DEBUG_3 bit 23 (DMA_CHECK), so the bind is a DATA_ERROR before any read (CMN044) and
   DMA_R_PROTECTION is not reached; with no input bound, the output bind and the trigger are state errors and nothing
   is copied. The 71.x RMs stop the channel at the first error; 3.68, 5.32 and 6.50 go on, and the Y8 target keeps
   its fill. The refused bind leaves the input an earlier case bound in PGRAPH's context, so the case takes a fresh
   object. */
static void
case_read_protection(nvc *n)
{
    static nvc_target t;
    u32               h, words[8], i;
    nvc_case_begin(n, "pg-read-protection");
    nvc_target_init(n, &t, NVC_S_Y8, 16, 1, 0x11);
    nvc_object_free(n, 0x39);
    h = nvc_object_get(n, 0x39, IDX);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    for (i = 0; i < 16 && !n->skipping; i++)
        n->notify.cpu[0x10 + i] = (u8) (0x80 + 7 * i);
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x184, n->notify.handle);
    nvc_m(n, OBJ, 0x188, n->vram.handle);
    words[0] = 0x10;
    words[1] = t.offset;
    words[2] = 16;
    words[3] = t.pitch;
    words[4] = 16;
    words[5] = 1;
    words[6] = 0x101;
    words[7] = 0;
    nvc_mv(n, OBJ, 0x30C, words, 8);
    if (nvc_sync_error(n, OBJ, "copy from a TO_MEMORY DMA object")) {
        nvc_case_end(n, 0);
        return;
    }
    nvc_case_end(n, &t);
}

/* PFI060: a JUMP over one word to the next: GET moves to the target and the channel goes on; the word jumped over,
   an invalid command, is never fetched. */
static void
case_jump_mid(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               words[2];
    if (!begin(n, "pf-jump-mid", &t, &p))
        return;
    if (!n->push) {
        nvc_case_skip(n, "no push buffer");
        return;
    }
    words[0] = 0x20000000u | (n->push->cur + 2) * 4;
    words[1] = 1u << 18 | (u32) OBJ << 13 | 0x304 | 1;
    nvc_raw(n, words, 2);
    end_after(n, &t, &p, nvc_sync_error(n, OBJ, "after the jump"));
}

/* PFI038: a JUMP past the push buffer's DMA object limit, with PUT one word past the target: the pusher faults
   (MEM_FAULT, PFIFO INTR bit 12) without fetching there. The 71.x RMs stop the channel; 3.68, 5.32 and 6.50 step GET
   a word and restart the pusher, once per fault, so PUT one word on ends it (a target far past the limit faulted
   millions of times). GET is logged and the channel given up. The target clears the 100h bytes the 71.x RMs add to
   a DMA object's limit: 71.89 maps them over the buffer's first page again, so a JUMP to its end runs it anew. */
static void
case_past_limit(nvc *n)
{
    static nvc_target t;
    nvc_pipe          p;
    u32               target, word;
    if (!begin(n, "pf-past-limit", &t, &p))
        return;
    if (!n->push) {
        nvc_case_skip(n, "no push buffer");
        return;
    }
    target = n->push->words * 4 + 0x200;
    word   = 0x20000000u | target;
    nvc_raw(n, &word, 1);
    nvc_log(n, "  INFO GET after the fault: %08X, PUT %08X", nvc_push_put(n->push, target + 4), target + 4);
    nvc_give_up_channel(n);
    nvc_case_end(n, 0);
}

/* PFI001: a bind of a handle no object has on subchannel 3: the puller's RAMHT lookup fails, CACHE_ERROR (PFIFO INTR
   bit 0) with PULL0 bit 4 for the RM; its answer is logged. */
static void
case_unknown_handle(nvc *n)
{
    const u32 words[2] = { 1u << 18 | 3u << 13, 0x4E0DBEEFu };
    nvc_case_begin(n, "pg-unknown-handle");
    if (nvc_raw(n, words, 2)) {
        nvc_case_skip(n, "no push buffer");
        return;
    }
    nvc_sync_error(n, 7, "bind of an unknown handle");
    nvc_case_end(n, 0);
}

/* PGR006: Celsius VERTEX_DMA (18Ch) bound to an object that is not a DMA object (the clip, 19h), whose word A has
   neither the page-table nor the linear bit: INTR bit 10 with FIFO access off (and DATA_ERROR for the class under
   DEBUG_3 bit 23); the RM's answer is logged. */
static void
case_celsius_vtx_dma(nvc *n)
{
    u32 h, clip;
    nvc_case_begin(n, "pg-celsius-vtx-dma");
    h    = celsius_object(n);
    clip = nvc_object_get(n, 0x19, CLIP_INDEX);
    if (!h || !clip) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_use(n, OBJ, h);
    nvc_m(n, OBJ, 0x18C, clip);
    nvc_sync_error(n, OBJ, "vertex DMA");
    nvc_case_end(n, 0);
}

/* D3D012, CMN023: NV15's PGRAPH has no 48h, which the RMs grant: the bind and a NOP are taken, 0304h raises
   ILLEGAL_MTHD (NSOURCE bit 6); the RM's answer is logged. */
static void
case_illegal_48(nvc *n)
{
    u32 h;
    nvc_case_begin(n, "48-illegal-nv15");
    if (nvc_rm_replays(n, 0x48, 0x304)) {
        nvc_case_skip(n, "the RM replays it on a subchannel it never sets, and on the object's own for good");
        return;
    }
    h = nvc_object_get(n, 0x48, IDX);
    if (!h) {
        nvc_case_skip(n, "class refused");
        return;
    }
    nvc_bind(n, OBJ, h);
    nvc_m(n, OBJ, 0x100, 0);
    nvc_sync(n, 7, "bind and NOP");
    nvc_m(n, OBJ, 0x304, 0);
    nvc_sync_error(n, 7, "0304h");
    nvc_case_end(n, 0);
}

/* CMN009: a notifier DMA object of 8 bytes, shorter than the 16-byte record (write-only, limit 7), bound at 0180h of
   a clip object, then NOTIFY and a NOP. What the chip does is open; the model writes no record. 3.68, 5.32 and 6.50
   keep the limit; the 71.x RMs, Linux 71.86 too, add 100h bytes to it, and the record fits. The object is made
   before a fresh second channel, which holds it. The RM's status for it, the 8 bytes after the NOP and the RM's
   answer are logged. */
static void
case_notify_small(nvc *n)
{
    volatile u8 *mem = 0;
    u32          status, h, i;
    nvc_case_begin(n, "notify-small");
    if (n->skipping)
        return;
    if (!n->rm->ctxdma) {
        nvc_case_skip(n, "no context DMA call in this front end");
        return;
    }
    status = n->rm->ctxdma(n, H_SMALL, 2, 1, 1, 7, &mem);
    nvc_log(n, "  notifier DMA object of 8 bytes: RM status %08X", status);
    if (status) {
        nvc_case_skip(n, "the RM refused the DMA object");
        return;
    }
    for (i = 0; i < 8; i++)
        mem[i] = 0x5A;
    if (nvc_fresh_channel(n)) {
        nvc_case_skip(n, "no second channel");
        return;
    }
    h = nvc_object_get(n, 0x19, CLIP_INDEX);
    if (h) {
        nvc_use(n, OBJ, h);
        nvc_m(n, OBJ, 0x180, H_SMALL);
        nvc_m(n, OBJ, 0x104, 0);
        nvc_m(n, OBJ, 0x100, 0);
        nvc_m(n, OBJ, 0x180, n->notify.handle);
        nvc_sync_error(n, OBJ, "NOTIFY into 8 bytes");
        nvc_log(n, "  INFO the 8 bytes after it: %08X %08X", *(volatile u32 *) mem, *(volatile u32 *) (mem + 4));
    }
    nvc_channel(n, 0);
    nvc_channel_close(n, 1);
    if (!h)
        nvc_case_skip(n, "class refused");
    else
        nvc_case_end(n, 0);
}

/* PGR005, PFI006: a context DMA object over three pages, the middle one reserved only (not present). Where the RM
   makes it, M2MF reads its missing page in a fresh second channel (TLB_PRESENT_A, INTR bit 8, on the chip; the model
   copies nothing and writes the transfer's notify with a protection fault). Every RM traced refuses it (3.68 to
   72.14, and Linux 71.86 with FFFFFFFFh), so no DMA object of a client, push buffer included, has a page that is not
   present. */
static void
case_dma_hole(nvc *n)
{
    static nvc_target t;
    volatile u8      *mem = 0;
    u32               status, h, words[8];
    nvc_case_begin(n, "pg-dma-hole");
    if (n->skipping)
        return;
    if (!n->rm->ctxdma) {
        nvc_case_skip(n, "no context DMA call in this front end");
        return;
    }
    status = n->rm->ctxdma(n, H_HOLE, 0, 3, 1, 3 * 4096 - 1, &mem);
    nvc_log(n, "  context DMA object over pages present, reserved, present: RM status %08X", status);
    if (status) {
        nvc_case_skip(n, "the RM refused a DMA object over a page that is not present");
        return;
    }
    nvc_target_init(n, &t, NVC_S_Y8, 16, 1, 0x11);
    if (nvc_fresh_channel(n)) {
        nvc_case_skip(n, "no second channel");
        return;
    }
    h = nvc_object_get(n, 0x39, IDX);
    if (h) {
        nvc_use(n, OBJ, h);
        nvc_m(n, OBJ, 0x184, H_HOLE);
        nvc_m(n, OBJ, 0x188, n->vram.handle);
        words[0] = 0x1000;
        words[1] = t.offset;
        words[2] = 16;
        words[3] = t.pitch;
        words[4] = 16;
        words[5] = 1;
        words[6] = 0x101;
        words[7] = 0;
        nvc_mv(n, OBJ, 0x30C, words, 8);
        nvc_sync_error(n, OBJ, "copy from the missing page");
        nvc_log(n, "  INFO the target after it: %08X", nvc_target_get(n, &t, 0, 0));
    }
    nvc_channel(n, 0);
    nvc_channel_close(n, 1);
    if (!h)
        nvc_case_skip(n, "class refused");
    else
        nvc_case_end(n, 0);
}

/* Error paths each in its own case, the ones that may stop the channel last and the new context DMAs after them. */
static void
s_nvcpg(nvc *n, int phase)
{
    if (phase != 1)
        return;
    case_media_classes(n);
    case_limit_color(n);
    case_read_protection(n);
    case_jump_mid(n);
    if (on(n, C15))
        case_illegal_48(n);
    if (on(n, CNV10))
        case_celsius_vtx_dma(n);
    case_unknown_handle(n);
    case_past_limit(n);
    case_notify_small(n);
    case_dma_hole(n);
}

const nvc_suite nvc_suites_pgraph[] = {
    { "pgraph", s_pgraph },
    { "nvcpg",  s_nvcpg  },
    { 0,        0        }
};
