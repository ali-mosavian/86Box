/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- OV0 video overlay.
 *
 *          This file holds the overlay's register latch model (a shadow
 *          set and an active set, with the OV0_REG_LOAD_CNTL lock between
 *          them) and the per-scanline compositor that scales the YUV or
 *          RGB source window onto the screen. The DVD subpicture
 *          registers, which blend into the overlay's pixels, are here too.
 *
 *          The Pro register guide describes only OV0_COL_CONV from this
 *          block. The field layouts come from the Multimedia Registers
 *          supplement [2] and from the XFree86 driver (the DDX), which
 *          drives the block for Xv in xf86-video-r128 r128_video.c
 *          (R128DisplayVideo422, R128DisplayVideo420, R128ResetVideo).
 *          The DDX's register header names the registers and some fields
 *          as macros, such as R128_OV0_KEY_CNTL. Where the supplement and
 *          the DDX disagree, the comment at that spot says so. No public
 *          document gives the subpicture register layout; it is modeled
 *          from what the driver writes.
 *
 *          The compositor is a model, not the chip's datapath: it runs
 *          the chip's two- and four-tap filters on the documented phase
 *          and coefficient layout, with the rounding and the hard-coded
 *          coefficients, which no document gives, modeled.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited below as
 *              "RRG: <register>, p. <printed page> / PDF <viewer page>".
 *
 *          [2] ATI Technologies, "RAGE 128 Register Reference Supplement:
 *              Multimedia Registers", 1999 (the OV0 field layouts). It has
 *              no page numbers; cited as "Multimedia supplement:
 *              <register>".
 *
 *          [3] ATI Technologies, "RAGE 128 VR / RAGE 128 GL Graphics
 *              Controller Specifications", GCS-C04100 Rev 0.05, November
 *              1998 (the subpicture unit). Cited as "GCS: ...".
 *
 * Authors: skiretic.
 *
 *          Copyright 2026 skiretic.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include <86box/vid_svga_render.h>
#include "vid_ati_rage128.h"
#include "vid_ati_rage128_regs.h"

#define OV0_ACT(dev, off) ((dev)->ov0.active[RAGE128_OV0_REG(off)])

/* Log, at most 16 times in all, an OV0 setting the compositor does not
   model, so a guest that uses one shows in the log instead of failing
   silently. */
static void
ov0_log_unhandled(const char *what, uint32_t val)
{
    static int logged = 0;

    if (logged++ < 16)
        rage128_log("[r128 OV0] unhandled: %s = %08x\n", what, val);
}

/* ------------------------------------------------------------------ */
/* Latch model.                                                        */
/* ------------------------------------------------------------------ */

/* The double-buffered fields of the block. With OV0_DOUBLE_BUFFER_REGS
   (bit 24 of OV0_SCALE_CNTL) set, these fields move from the programmed
   register into the working register only at vertical blank, so that a
   scaler setup written over several registers takes effect as one
   (Multimedia supplement: OV0_SCALE_CNTL). Every other bit of these
   registers, and every other register of the block, takes effect at the
   write; the buffer addresses and pitches in particular are not double
   buffered (SDK: Overlay Autonomous Updating, p. 7-12 / PDF 182).
   The supplement's list of double-buffered fields omits the window
   start and end coordinates. Buffering them is modeled on the SDK's
   statement that the overlay position can be changed autonomously,
   like the scale ratio (same page). The same list includes the
   deinterlace pattern, but the field's own description says it is not
   double buffered (Multimedia supplement: OV0_DEINTERLACE_PATTERN).
   The table follows the field description, so only the length field
   is buffered. */
static const struct {
    uint32_t off;
    uint32_t mask;
} ov0_buffered_fields[] = {
    { RAGE128_OV0_Y_X_START,              0x07ff07ff },
    { RAGE128_OV0_Y_X_END,                0x07ff07ff },
    { RAGE128_OV0_SCALE_CNTL,             0x00ff8000 }, /* smart switch and burst */
    { RAGE128_OV0_V_INC,                  0x03ffff00 },
    { RAGE128_OV0_P1_V_ACCUM_INIT,        0x03ff8003 },
    { RAGE128_OV0_P23_V_ACCUM_INIT,       0x01ff8003 },
    { RAGE128_OV0_P1_BLANK_LINES_AT_TOP,  0x0fff0fff },
    { RAGE128_OV0_P23_BLANK_LINES_AT_TOP, 0x07ff07ff },
    { RAGE128_OV0_AUTO_FLIP_CNTL,         RAGE128_OV0_SOFT_EOF_TOGGLE },
    { RAGE128_OV0_DEINTERLACE_PATTERN,    0xf0000000 }, /* pattern length */
    { RAGE128_OV0_H_INC,                  0x3fff3fff },
    { RAGE128_OV0_STEP_BY,                0x00000707 },
    { RAGE128_OV0_P1_H_ACCUM_INIT,        0xf00f8000 },
    { RAGE128_OV0_P23_H_ACCUM_INIT,       0x700f8000 },
    { RAGE128_OV0_P1_X_START_END,         0x000f07ff },
    { RAGE128_OV0_P2_X_START_END,         0x000f03ff },
    { RAGE128_OV0_P3_X_START_END,         0x000f03ff },
};

/* The double-buffered field mask of block register idx, 0 for a
   register with no such field. */
static uint32_t
ov0_buffered_mask(int idx)
{
    for (size_t i = 0; i < sizeof(ov0_buffered_fields) / sizeof(ov0_buffered_fields[0]); i++)
        if (RAGE128_OV0_REG(ov0_buffered_fields[i].off) == (uint32_t) idx)
            return ov0_buffered_fields[i].mask;
    return 0;
}

/* Whether the double-buffered fields wait for the vertical blank. The
   bit is itself not double buffered, so the shadow copy is the value
   in force. */
static inline int
ov0_double_buffered(rage128_t *dev)
{
    return !!(dev->ov0.shadow[RAGE128_OV0_REG(RAGE128_OV0_SCALE_CNTL)]
              & RAGE128_OV0_SCALER_DOUBLE_BUFFER);
}

/* The scaler's field submit. OV0_SOFT_EOF_TOGGLE, the double-buffered
   bit 6 of OV0_AUTO_FLIP_CNTRL, has just reached the active set; when
   it differs from the scaler's internal copy, the copy takes the new
   state and the scaler takes the field the register describes, the
   buffer number OV0_SOFT_BUF_NUM and the odd flag OV0_SOFT_BUF_ODD.
   Until then both are ignored, so a driver that fills an unused buffer
   set, writes its number and flips the toggle in one dword gets the new
   buffer whole at the vertical blank, never part-way down a frame
   (Multimedia supplement: OV0_AUTO_FLIP_CNTRL; SDK: Overlay Autonomous
   Updating, p. 7-12 / PDF 182). A buffer number written without a
   toggle change switches nothing.

   The scaler keeps the last three fields submitted, Next, Curr and
   Prev, shifting each new one in, and its deinterlace pattern pointer
   steps once per field to pick one of the up to ten two-bit directives
   of OV0_DEINT_PAT (SDK: Autoflipping and Advanced Deinterlacing,
   pp. 7-25-7-26 / PDF 195-196). The pointer wraps to entry 0 after
   entry OV0_DEINT_PAT_LEN_M1. OV0_DEINT_PAT holds ten entries, so a
   length field above 9 is modeled as 9. A repeat field resets the
   pointer: the entry in use still applies to the field that just
   arrived, and the next field takes entry 0. With the software port
   selected (OV0_VID_PORT_SELECT 2) every field counts as a repeat field
   unless OV0_IGNORE_REPEAT_FIELD is set (Multimedia supplement:
   OV0_AUTO_FLIP_CNTRL). The model has no capture engine, so its fields
   always come from the register; on ports 0 and 1 they carry no repeat
   flag, and they are submitted on any port, as the Windows 2000 driver
   relies on when it flips buffer sets with the port field 0 (RE:
   ati2dvaa.dll @23af6, @23d5f). Both are modeled. A new field moves the
   pointer first and is shown with the entry it moves to, which
   OV0_DEINT_PAT_PNTR then reads; the documents do not say whether the
   step comes before or after the field is shown, so that order is
   modeled. */
static void
ov0_take_flip(rage128_t *dev)
{
    uint32_t flip   = OV0_ACT(dev, RAGE128_OV0_AUTO_FLIP_CNTL);
    uint32_t toggle = flip & RAGE128_OV0_SOFT_EOF_TOGGLE;
    uint32_t len_m1 = OV0_ACT(dev, RAGE128_OV0_DEINTERLACE_PATTERN) >> RAGE128_OV0_DEINT_PAT_LEN_M1_SHIFT;
    int      repeat = ((flip & RAGE128_OV0_VID_PORT_SELECT_MASK) == RAGE128_OV0_VID_PORT_SOFTWARE)
        && !(flip & RAGE128_OV0_IGNORE_REPEAT_FIELD);

    if (toggle == dev->ov0.eof_toggle)
        return;
    dev->ov0.eof_toggle = toggle;
    dev->ov0.cur_sel    = dev->ov0.flip_sel;
    dev->ov0.flip_sel   = flip & (RAGE128_OV0_SOFT_BUF_NUM | RAGE128_OV0_SOFT_BUF_ODD);

    if (len_m1 > 9)
        len_m1 = 9;
    if (dev->ov0.pat_rst)
        dev->ov0.pat_ptr = 0;
    else if (!repeat)
        dev->ov0.pat_ptr = (dev->ov0.pat_ptr >= len_m1) ? 0 : dev->ov0.pat_ptr + 1;
    dev->ov0.pat_rst = repeat;
}

/* Publish block register idx from the shadow set, after an unlocked
   write to it or at the unlock. The bits outside its double-buffered
   fields reach the active set now. The fields reach it now too while
   OV0_DOUBLE_BUFFER_REGS is clear; while it is set they are left as
   they are and the register is marked pending for the vertical blank
   commit. With the bit clear the toggle of OV0_AUTO_FLIP_CNTRL has just
   moved, so the field submit runs here, the way the pending fields are
   released at once in that state; the supplement describes the toggle
   only as double buffered, so taking the flip at the write is
   modeled. */
static void
ov0_publish(rage128_t *dev, int idx)
{
    uint32_t held = ov0_double_buffered(dev) ? ov0_buffered_mask(idx) : 0;

    dev->ov0.active[idx] = (dev->ov0.active[idx] & held) | (dev->ov0.shadow[idx] & ~held);
    if (held)
        atomic_fetch_or_explicit(&dev->ov0.pending, 1ull << idx, memory_order_release);
    else if (idx == RAGE128_OV0_REG(RAGE128_OV0_AUTO_FLIP_CNTL))
        ov0_take_flip(dev);
}

/* Commit the double-buffered fields of every pending register from the
   shadow set into the active set, run the field submit when the toggle
   of OV0_AUTO_FLIP_CNTRL was among them, and refresh the overlay
   geometry once. Called at the vertical blank while the lock is clear,
   and from the write path when OV0_DOUBLE_BUFFER_REGS is cleared with
   registers still pending. That release is modeled: the documents do
   not say what clearing the bit does to fields waiting for the vertical
   blank. */
static void
ov0_commit_pending(rage128_t *dev)
{
    uint64_t pend = atomic_exchange_explicit(&dev->ov0.pending, 0, memory_order_acq_rel);

    if (!pend)
        return;
    for (int idx = 0; idx < 64; idx++) {
        if (pend & (1ull << idx)) {
            uint32_t m = ov0_buffered_mask(idx);

            dev->ov0.active[idx] = (dev->ov0.active[idx] & ~m) | (dev->ov0.shadow[idx] & m);
        }
    }
    if (pend & (1ull << RAGE128_OV0_REG(RAGE128_OV0_AUTO_FLIP_CNTL)))
        ov0_take_flip(dev);
    rage128_ov0_update(dev);
}

/* Vertical blank: the point where the double-buffered fields take
   effect. OV0_LOCK holds the commit back, so the pending registers keep
   waiting and the next vertical blank with the lock clear takes them
   (Multimedia supplement: OV0_REG_LOAD_CNTL). Called from
   rage128_vblank_start after the completed frame's CRC capture, since
   that frame was composed from the old working set. */
void
rage128_ov0_vblank(rage128_t *dev)
{
    if (dev->ov0_reg_load_cntl & RAGE128_OV0_REG_LD_CTL_LOCK)
        return;
    ov0_commit_pending(dev);
    /* "OV0_FLIP will go low at unlock and then high during VBlank (when
       the hardware double buffering flips the registers)" (RRG:
       WAIT_UNTIL, p. 3-239 / PDF 257). */
    if (atomic_exchange(&dev->ov0.flip_low, 0))
        rage128_pm4_flip_notify(dev);
}

/* The unlock: publish every register the lock held in the shadow set,
   the way an unlocked write publishes one, and refresh the svga core's
   overlay window. The core latches svga->overlay once per frame and
   calls overlay_draw for each scanline the window covers. The locked
   values' double-buffered fields then take effect at the next vertical
   blank after the unlock (Multimedia supplement: OV0_REG_LOAD_CNTL);
   the unlock itself commits nothing. Holding the bits outside those
   fields until the unlock is modeled: the supplement documents the
   lock as holding back only the vertical blank transfer. */
static void
rage128_ov0_apply(rage128_t *dev)
{
    for (int idx = 0; idx < 64; idx++)
        ov0_publish(dev, idx);
    rage128_ov0_update(dev);
    if (!ov0_double_buffered(dev))
        ov0_commit_pending(dev);
}

void
rage128_ov0_update(rage128_t *dev)
{
    svga_t  *svga  = &dev->svga;
    uint32_t scale = OV0_ACT(dev, RAGE128_OV0_SCALE_CNTL);
    uint32_t strt  = OV0_ACT(dev, RAGE128_OV0_Y_X_START);
    uint32_t end   = OV0_ACT(dev, RAGE128_OV0_Y_X_END);
    int      x1    = strt & 0xfff;
    int      y1    = (strt >> 16) & 0xfff;
    int      y2    = (end >> 16) & 0xfff;

    /* The model shows the overlay only while the extended display path
       is on (CRTC_EXT_DISP_EN), as it does the hardware cursor.
       OV0_SOFT_RESET, bit 31 of OV0_SCALE_CNTL, holds the scaler in
       reset (Multimedia supplement: OV0_SCALE_CNTL). */
    svga->overlay.ena = (scale & RAGE128_OV0_SCALER_ENABLE)
        && !(scale & RAGE128_OV0_SCALER_SOFT_RESET)
        && (dev->crtc_gen_cntl & RAGE128_CRTC_EXT_DISP_EN);
    svga->overlay.x    = x1;
    svga->overlay.y    = y1;
    svga->overlay.xoff = 0;
    svga->overlay.yoff = 0;
    /* OV0_Y_X_END is the last pixel and line of the window, inclusive
       (Multimedia supplement: OV0_Y_X_END). The Windows 2000 driver
       subtracts one from its right and bottom edges before writing it
       (RE: ati2dvaa.dll @241ea). The DDX writes the exclusive edge of
       its clip box (R128DisplayVideo422), one past the end; that extra
       column and line lie outside the area it paints with the color
       key, so graphics shows there. */
    svga->overlay.cur_ysize = (y2 >= y1) ? (y2 - y1 + 1) : 0;
    if (!svga->overlay.cur_ysize)
        svga->overlay.ena = 0;
}

int
rage128_ov0_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    if (off < RAGE128_OV0_BLOCK_BASE || off > RAGE128_OV0_BLOCK_END)
        return 0;

    if (off == RAGE128_OV0_REG_LOAD_CNTL) {
        /* OV0_LOCK_READBACK (bit 3) reports that a requested lock has
           taken effect. The supplement says it normally takes before the
           first read (Multimedia supplement: OV0_REG_LOAD_CNTL), and both
           the DDX (R128DisplayVideo422) and the Windows 98 DirectX HAL
           (RE: ati3draa.dll @b00c3fc0) spin on it after setting OV0_LOCK.
           The model grants the lock at once, so the bit reads back equal
           to OV0_LOCK. OV0_VBLANK_DURING_LOCK (bit 1) is the status
           latched at the last falling edge of OV0_LOCK (see the write
           path); a read during a lock shows that previous interval, not
           the vertical blanks of the one in progress. Neither bit is ever
           in the stored word, so both are ORed in here. */
        *val = dev->ov0_reg_load_cntl;
        if (*val & RAGE128_OV0_REG_LD_CTL_LOCK)
            *val |= RAGE128_OV0_REG_LD_CTL_LOCK_READBACK;
        if (dev->ov0.vblank_during_lock)
            *val |= RAGE128_OV0_REG_LD_CTL_VBLANK_DURING_LOCK;
        return 1;
    }

    /* Registers read back the programmed (shadow) values, except the
       read-only OV0_DEINT_PAT_PNTR, which reports the deinterlace
       pattern entry in use (Multimedia supplement:
       OV0_DEINTERLACE_PATTERN). */
    *val = dev->ov0.shadow[RAGE128_OV0_REG(off)];
    if (off == RAGE128_OV0_DEINTERLACE_PATTERN)
        *val = (*val & ~RAGE128_OV0_DEINT_PAT_PNTR_MASK)
            | (dev->ov0.pat_ptr << RAGE128_OV0_DEINT_PAT_PNTR_SHIFT);
    return 1;
}

int
rage128_ov0_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
    int idx;

    if (off < RAGE128_OV0_BLOCK_BASE || off > RAGE128_OV0_BLOCK_END)
        return 0;

    if (off == RAGE128_OV0_REG_LOAD_CNTL) {
        int was_locked = !!(dev->ov0_reg_load_cntl & RAGE128_OV0_REG_LD_CTL_LOCK);
        int locked;

        /* OV0_LOCK_READBACK (bit 3) and OV0_VBLANK_DURING_LOCK (bit 1)
           are read-only status (Multimedia supplement: OV0_REG_LOAD_CNTL),
           so a write can neither set nor clear them: both stay out of
           the stored word and the read path synthesizes them. */
        dev->ov0_reg_load_cntl = ((dev->ov0_reg_load_cntl & ~mask) | (val & mask))
            & ~(RAGE128_OV0_REG_LD_CTL_LOCK_READBACK
                | RAGE128_OV0_REG_LD_CTL_VBLANK_DURING_LOCK);
        locked = !!(dev->ov0_reg_load_cntl & RAGE128_OV0_REG_LD_CTL_LOCK);

        /* A driver that wants the GUI held behind the overlay update
           sets OV0_STALL_GUI_UNTIL_FLIP while it holds the lock, and
           OV0_FLIP goes low at the unlock (RRG: WAIT_UNTIL, p. 3-239 /
           PDF 257). The guide leaves the bit undefined without the lock;
           here it then does nothing. */
        if (locked && (dev->ov0_reg_load_cntl & RAGE128_OV0_REG_LD_CTL_STALL_GUI_UNTIL_FLIP))
            dev->ov0.stall_armed = 1;
        if (was_locked && !locked) {
            atomic_store(&dev->ov0.flip_low, dev->ov0.stall_armed);
            dev->ov0.stall_armed = 0;
        }

        /* OV0_VBLANK_DURING_LOCK is updated only when OV0_LOCK goes from 1
           to 0, to 1 when a vertical blank happened while the lock was
           held and to 0 otherwise. The rising edge takes the vertical
           blank count; a repeated OV0_LOCK=1 write is not an edge and
           keeps that snapshot. The falling edge compares the count with
           the snapshot and latches the result, which then holds through
           every write and the next lock until the following falling
           edge. */
        if (!was_locked && locked)
            dev->ov0.lock_vblank_seq = atomic_load_explicit(&dev->ov0.vblank_seq,
                                                            memory_order_relaxed);
        if (was_locked && !locked) {
            dev->ov0.vblank_during_lock = atomic_load_explicit(&dev->ov0.vblank_seq,
                                                               memory_order_relaxed)
                != dev->ov0.lock_vblank_seq;
            /* Clearing OV0_LOCK publishes the shadow set (see
               rage128_ov0_apply): the double-buffered fields wait for the
               next vertical blank, everything else takes effect now. A
               write that leaves the lock clear or sets it again is not an
               unlock and publishes nothing. */
            rage128_ov0_apply(dev);
        }
        return 1;
    }

    idx                  = RAGE128_OV0_REG(off);
    dev->ov0.shadow[idx] = (dev->ov0.shadow[idx] & ~mask) | (val & mask);

    /* With the lock clear, a write is published at once: its bits
       outside the double-buffered fields reach the active set, and the
       fields do too unless OV0_DOUBLE_BUFFER_REGS holds them for the
       vertical blank (see ov0_publish). The DDX writes the key and
       color-adjust registers this way (R128ResetVideo). The window
       registers refresh the svga core's overlay geometry for the bits
       that took effect; the commit refreshes it again for the fields.
       Clearing OV0_DOUBLE_BUFFER_REGS with registers pending releases
       them, since nothing holds them any more. */
    if (!(dev->ov0_reg_load_cntl & RAGE128_OV0_REG_LD_CTL_LOCK)) {
        ov0_publish(dev, idx);
        if (off == RAGE128_OV0_SCALE_CNTL || off == RAGE128_OV0_Y_X_START
            || off == RAGE128_OV0_Y_X_END)
            rage128_ov0_update(dev);
        if (!ov0_double_buffered(dev))
            ov0_commit_pending(dev);
    }
    return 1;
}

void
rage128_ov0_reset(rage128_t *dev)
{
    memset(&dev->ov0, 0, sizeof(dev->ov0));
    memset(&dev->subpic, 0, sizeof(dev->subpic));
    /* The atomic vertical blank counter and pending mask are stored
       through their own interface rather than left to the memset: no
       register waits for a vertical blank after a reset, and the snapshot
       and the latched OV0_VBLANK_DURING_LOCK status start at 0 with the
       rest. */
    atomic_store_explicit(&dev->ov0.vblank_seq, 0, memory_order_relaxed);
    atomic_store_explicit(&dev->ov0.pending, 0, memory_order_relaxed);
    atomic_store(&dev->ov0.flip_low, 0);
    dev->ov0.lock_vblank_seq    = 0;
    dev->ov0.vblank_during_lock = 0;
    dev->ov0_reg_load_cntl      = 0;
    rage128_ov0_update(dev);
}

/* ------------------------------------------------------------------ */
/* DVD subpicture block (0x0540-0x0588).                               */
/* ------------------------------------------------------------------ */

/* No public document gives this block's register layout. The GCS lists
   the unit: a 2 bpp DVD subpicture decoder with button support, and a
   scaler (GCS: DVD Subpicture Decoder and Scaler, p. 4-4 / PDF 52). The
   registers here are modeled from what the driver writes.

   Reads return the programmed value. The driver read-modify-writes
   RAGE128_SUBPIC_CNTL around each update, so a read that returned
   anything else would make it drop the display enable. Writes collect in
   subpic.regs, and the compositor copies them to subpic.active once per
   frame. The supplement's OV0_LOCK text has the subpicture registers
   updated at vertical blank along with the scaler's (Multimedia
   supplement: OV0_REG_LOAD_CNTL), and the driver rewrites the pixel data
   pointer and flips its double buffer mid-frame without a strobe, so
   reading the registers live on each line would tear the subtitle.
   RAGE128_SUBPIC_CNTL_NEW_FRAME reads back clear, like a strobe that has
   been taken. */

int
rage128_subpic_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    if (off < RAGE128_SUBPIC_BLOCK_BASE || off > RAGE128_SUBPIC_BLOCK_END)
        return 0;

    if (off == RAGE128_SUBPIC_PALETTE_DATA)
        *val = dev->subpic.pal[dev->subpic.regs[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_PALETTE_INDEX)] & 0xf];
    else if (off == RAGE128_SUBPIC_CNTL)
        *val = dev->subpic.regs[0] & ~RAGE128_SUBPIC_CNTL_NEW_FRAME;
    else
        *val = dev->subpic.regs[RAGE128_SUBPIC_REG(off)];
    return 1;
}

int
rage128_subpic_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
    uint32_t idx;

    if (off < RAGE128_SUBPIC_BLOCK_BASE || off > RAGE128_SUBPIC_BLOCK_END)
        return 0;

    idx                   = RAGE128_SUBPIC_REG(off);
    dev->subpic.regs[idx] = (dev->subpic.regs[idx] & ~mask) | (val & mask);

    if (off == RAGE128_SUBPIC_PALETTE_DATA)
        dev->subpic.pal[dev->subpic.regs[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_PALETTE_INDEX)] & 0xf] = dev->subpic.regs[idx];

    return 1;
}

/* Blend the subpicture into one video pixel, in YCbCr before the
   conversion to RGB. Output pixel (out_x, out_row) maps into subpicture
   space through the block's own 16.16 step and start registers; the
   model takes the nearest subpicture pixel, where the GCS lists a
   two-tap scaler. The pixel's 2 bpp class n picks a palette index from
   bits [19+4n:16+4n] of RAGE128_SUBPIC_COLOR_CONTRAST and a contrast
   from bits [3+4n:4n], so class 0 (background) is the low nibble of each
   half, the order of the DVD subpicture color and contrast commands.
   Contrast 0 to 15 is modeled as a linear blend from transparent to
   opaque. */
static void
ov0_subpicture(const rage128_t *dev, gfx3d_subpicture_t *sp)
{
    const uint32_t *r     = dev->subpic.active;
    const uint32_t  pitch = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_PITCH_LENGTH)] & 0xffff;
    const uint32_t  das   = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_DAREA_START)];
    const uint32_t  dae   = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_DAREA_END)];
    const uint32_t  hlt   = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_HL_TOP)];
    const uint32_t  hlb   = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_HL_BOTTOM)];

    memset(sp, 0, sizeof(*sp));
    if (!(r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_CNTL)] & RAGE128_SUBPIC_CNTL_DISPLAY_EN) || !pitch)
        return;
    /* 2 bpp, least significant pair first: pixel n of a byte is bits
       [2n+1:2n]. This order is the one that decodes a captured subtitle
       correctly; most significant first decodes solid menu rectangles
       the same way but garbles text. RAGE128_SUBPIC_PXD_A points at the
       display area's first row, y0, not at row 0: the driver's buffer
       holds exactly the display-area rows and other data follows it, so
       the row index is taken relative to y0. Button highlight: inside the
       rectangle given by RAGE128_SUBPIC_HL_TOP and
       RAGE128_SUBPIC_HL_BOTTOM, RAGE128_SUBPIC_HL_COLOR_CONTRAST replaces
       the global color and contrast word. */
    sp->enable         = 1;
    sp->pixels.offset  = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_PXD_A)];
    sp->pixels.pitch   = pitch;
    sp->wrap           = 1;
    sp->x_phase        = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_H_ACC)];
    sp->x_step         = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_H_STEP)];
    sp->y_phase        = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_V_ACC)];
    sp->y_step         = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_V_STEP)];
    sp->left           = (int) (das & 0x3ff);
    sp->top            = (int) ((das >> 16) & 0x3ff);
    sp->right          = (int) (dae & 0x3ff);
    sp->bottom         = (int) ((dae >> 16) & 0x3ff);
    sp->color_contrast = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_COLOR_CONTRAST)];
    sp->highlight      = r[RAGE128_SUBPIC_REG(RAGE128_SUBPIC_HL_COLOR_CONTRAST)];
    sp->hl_left        = (int) (hlt & 0x3ff);
    sp->hl_top         = (int) ((hlt >> 16) & 0x3ff);
    sp->hl_right       = (int) (hlb & 0x3ff);
    sp->hl_bottom      = (int) ((hlb >> 16) & 0x3ff);
    memcpy(sp->palette, dev->subpic.apal, sizeof(sp->palette));
}

/* ------------------------------------------------------------------ */
/* Compositor.                                                         */
/* ------------------------------------------------------------------ */

/* Rebuild a .20 horizontal start from OV0_P1_H_ACCUM_INIT or
   OV0_P23_H_ACCUM_INIT. Bits [19:15] are the fraction that sets the
   filter blend for the first output pixel, already at their .20
   position. The integer part is OV0_PRESHIFT_P1_TO [31:28] (or
   OV0_PRESHIFT_P23_TO [30:28]), the number of source pixels the
   four-tap filter takes in before the first output pixel (Multimedia
   supplement: OV0_P1_H_ACCUM_INIT); it moves to bit 20 and up. int_mask
   is 0xf for P1 and 0x7 for P23. The DDX builds these registers from a
   16.16 value in R128DisplayVideo422 and R128DisplayVideo420. The
   vertical start registers need no rebuild: their field at [25:15] or
   [24:15] is one fixed-point value already at its .20 position. */
static inline uint32_t
ov0_h_accum_init(uint32_t reg, uint32_t int_mask)
{
    return (((reg >> 28) & int_mask) << 20) | (reg & 0x000f8000);
}

/* Hard-coded filter coefficients, in the layout of OV0_FOUR_TAP_COEF_0
   to OV0_FOUR_TAP_COEF_4. The chip has a built-in set suitable for
   upscaling that OV0_FILTER_CNTL can pick per filter in place of the
   programmable one (Multimedia supplement: OV0_FILTER_CNTL; SDK:
   Calculating the Filter Coefficients, p. 7-22 / PDF 192), but no
   document gives its values. The model uses ATI's own upscaling set,
   the one its drivers program for scale ratios of 1:1 and up: a
   truncated sinc that is the identity at phase 0. */
static const uint32_t ov0_hc_coef[5] = {
    0x00002000, 0x00051d0e, 0x0f091b0d, 0x0e0e180c, 0x0d13130d
};

/* The eight phases of one of the four filters: which is 0 for
   horizontal luma, 1 horizontal chroma, 2 vertical luma and 3 vertical
   chroma, the bit order of OV0_FILTER_CNTL, whose bit set selects the
   hard-coded coefficients over the programmable ones (Multimedia
   supplement: OV0_FILTER_CNTL). A phase is the position of the output
   pixel between the second and third of the four source pixels, in
   eighths. Register n holds phase n for phases 0 to 4, and phases 5, 6
   and 7 are the mirror images of phases 3, 2 and 1, so no register holds
   them; the coefficients of a phase add up to 32 (SDK: Calculating the
   Filter Coefficients, p. 7-22 / PDF 192). The first and fourth taps are
   4-bit fields and the middle two 7-bit fields (Multimedia supplement:
   OV0_FOUR_TAP_COEF_0). The outer taps of ATI's sets are negative and
   their phase sums reach 32 only as two's complement, so the model reads
   the outer fields as signed and the middle ones as unsigned. With
   nearest, every phase takes phase 0's taps (see rage128_overlay_draw). */
static void
ov0_kernel(const uint32_t coef[5], uint32_t filt_cntl, int which, int nearest, int8_t k[8][4])
{
    const uint32_t *c = (filt_cntl & (1u << which)) ? ov0_hc_coef : coef;

    for (int p = 0; p < 5; p++) {
        k[p][0] = (int8_t) (((int) (c[p] & 0xf) ^ 8) - 8);
        k[p][1] = (int8_t) ((c[p] >> 8) & 0x7f);
        k[p][2] = (int8_t) ((c[p] >> 16) & 0x7f);
        k[p][3] = (int8_t) (((int) ((c[p] >> 24) & 0xf) ^ 8) - 8);
    }
    for (int p = 5; p < 8; p++)
        for (int t = 0; t < 4; t++)
            k[p][t] = k[8 - p][3 - t];
    for (int p = 1; nearest && (p < 8); p++)
        memcpy(k[p], k[0], sizeof(k[0]));
}

/* The two-tap vertical filter, a linear blend of two lines (SDK: Setting
   up the Horizontal Accumulator, p. 7-18 / PDF 188), as the second and
   third of four taps: 32 - 4f and 4f at phase f, so that both filters
   work in 32nds. Its phase resolution is not documented; eighths are
   modeled. With nearest, every phase is phase 0. */
static void
ov0_blend(int nearest, int8_t k[8][4])
{
    for (int f = 0; f < 8; f++) {
        const int g = nearest ? 0 : f;

        k[f][0] = 0;
        k[f][1] = (int8_t) (32 - 4 * g);
        k[f][2] = (int8_t) (4 * g);
        k[f][3] = 0;
    }
}

/* The frame's four filters. OV0_P1_H_STEP_BY 0 selects the four-tap
   vertical filter for the P1 plane and OV0_P23_H_STEP_BY 0 for the
   chroma planes, the two-tap blend otherwise (Multimedia supplement:
   OV0_STEP_BY); the chroma of a packed surface sits in the same words as
   its luma, so it takes the luma lines and P1's choice, weighted by the
   chroma vertical kernel. Horizontally both filters are four-tap.
   OV0_HORZ_PICK_NEAREST and OV0_VERT_PICK_NEAREST, bits 2 and 3 of
   OV0_SCALE_CNTL, fix the horizontal and the vertical filter phase
   (H_ALPHA, V_ALPHA) at 0 (Multimedia supplement: OV0_SCALE_CNTL). The
   accumulators still step, so each output takes the phase-0 taps at its
   position's integer part: with HORZ_PICK_NEAREST set the guide starts
   the horizontal accumulator at 3.0 plus half a step instead of 2.5 plus
   half a step, so that dropping the fraction lands on the nearest source
   pixel (SDK: Setting up the Horizontal Accumulator, p. 7-19 / PDF 189). */
static void
ov0_kernels(rage128_t *dev, uint32_t scale, int four_y, int four_c, gfx3d_overlay_kernels_t *k)
{
    const uint32_t filt   = OV0_ACT(dev, RAGE128_OV0_FILTER_CNTL) & 0xf;
    const int      h_near = !!(scale & RAGE128_OV0_SCALER_HORZ_PICK_NEAREST);
    const int      v_near = !!(scale & RAGE128_OV0_SCALER_VERT_PICK_NEAREST);
    uint32_t       coef[5];

    for (int n = 0; n < 5; n++)
        coef[n] = OV0_ACT(dev, RAGE128_OV0_FOUR_TAP_COEF_0 + 4 * n);
    ov0_kernel(coef, filt, 0, h_near, k->taps[0][0]);
    ov0_kernel(coef, filt, 1, h_near, k->taps[0][1]);
    if (four_y)
        ov0_kernel(coef, filt, 2, v_near, k->taps[1][0]);
    else
        ov0_blend(v_near, k->taps[1][0]);
    if (four_c)
        ov0_kernel(coef, filt, 3, v_near, k->taps[1][1]);
    else
        ov0_blend(v_near, k->taps[1][1]);
}

/* Graphics key: the model compares the framebuffer pixel as stored,
   ahead of the palette and DAC. The DDX sets OV0_GRAPHICS_KEY_MSK to
   (1 << depth) - 1 (R128ResetVideo), a mask that fits the stored pixel,
   and the supplement widens the key and mask to 32 bits for the spare
   byte of 32 bpp modes (Multimedia supplement: OV0_GRAPHICS_KEY_CLR).
   So at 8 bpp the compare is on the palette index, not its color, and
   loading a gamma ramp does not change which pixels match. The scanline renderer has already advanced
   svga->memaddr, but memaddr_backup holds this line's start address
   until the end-of-line advance, so screen x maps linearly from it to the
   same bytes the renderer read. */
static void
ov0_frame(rage128_t *dev, gfx3d_overlay_keys_t *k)
{
    static int     odd_seen = 0;
    const svga_t  *svga     = &dev->svga;
    const int      bpb      = (svga->bpp == 15) ? 2 : ((svga->bpp + 7) >> 3);
    static const gfx3d_format_t formats[4] = { GFX3D_FMT_CI8, GFX3D_FMT_RGB565, GFX3D_FMT_RGB888, GFX3D_FMT_ARGB8888 };

    k->frame.format = formats[(bpb - 1) & 3];
    k->frame.wrap   = 1;
    if (!dev->scanout_tiled) { /* this line's bytes, x * bpb on, where the scan address hook moves them */
        k->frame.buffer.offset = svga->remap_required ? svga->remap_func((svga_t *) svga, svga->memaddr_backup) : svga->memaddr_backup;
        return;
    }
    /* A tiled frame: the line's position through the tile transform
       (rage128_scan_remap), its column in whole pixels. */
    {
        uint32_t xb;
        uint32_t line;

        rage128_scanout_tile_pos(dev, dev->scan_remap_orig((svga_t *) svga, svga->memaddr_backup), &xb, &line);
        k->frame.buffer = rage128_gfx3d_buffer(dev->scanout_tile_c0, dev->scanout_tile_pitch, 1);
        k->frame_dx     = (int) (xb / (uint32_t) bpb);
        k->frame_dy     = (int) line - svga->displine;
        if ((xb % (uint32_t) bpb) && !odd_seen) {
            odd_seen = 1;
            rage128_log("RAGE128 OV0: graphics key of a tiled frame starting %u bytes into a pixel, taken from the pixel\n",
                        xb % (uint32_t) bpb);
        }
    }
}

/* One key function from OV0_KEY_CNTL, OV0_VIDEO_KEY_FN [2:0] or
   OV0_GRAPHICS_KEY_FN [6:4]: returns 1 when the key lets video through.
   In the supplement 0 is false, 1 is true, 4 is true where the masked
   pixel differs from the masked key, 5 is true where they are equal, and
   2 and 3 are reserved (Multimedia supplement: OV0_KEY_CNTL).
   OV0_CMP_MIX then ORs or ANDs the two results. The supplement does not
   say which layer a true result selects; the model shows video, which
   is what the drivers' values need. The Windows 98 DirectX HAL builds
   its value from 0x11 (both true: no key), 0x114 (source key) and an OR
   of 0x50 (destination key), and writes 0 to hide the overlay (RE:
   ati3draa.dll @b00bd970). The DDX header has 4 and 5 the other way
   round (R128_GRAPHIC_KEY_FN_EQ is 0x40, R128_GRAPHIC_KEY_FN_NE is
   0x50), but the DDX only ever writes 0x50 and paints the key color
   where video should show, which matches the supplement. The Windows
   2000 driver writes video key function 3, a reserved code, for its
   source key (RE: ati2dvaa.dll @24cd8); the model treats 3 as 4, a guess
   from that use. */
static inline int
ov0_key_fn(uint32_t fn, int eq)
{
    switch (fn & 7) {
        case 1:
            return 1;
        case 3:
        case 4:
            return !eq;
        case 5:
            return eq;
        default: /* FALSE + reserved encodings */
            return 0;
    }
}

/* The keys and OV0_CMP_MIX, which ORs or ANDs their functions' results,
   as a truth table over whether the graphics and the video pixel equal
   their keys. The video key compares the RGB output after color adjust
   and subpicture blending; replicating OV0_VIDEO_KEY_MSK[7:0] across the
   three channels excludes alpha and reserved mask bits (Multimedia
   supplement: OV0_VIDEO_KEY_CLR, OV0_VIDEO_KEY_MSK). A true mix result
   shows video over graphics. The DDX paints its clip region with the key
   color and sets OV0_KEY_CNTL to 0x50 (R128ResetVideo, R128PutImage), so
   video shows exactly where the graphics pixel equals the key. */
static void
ov0_keys(rage128_t *dev, gfx3d_overlay_keys_t *k)
{
    const uint32_t key_cntl = OV0_ACT(dev, RAGE128_OV0_KEY_CNTL);
    const uint32_t vkey_fn  = key_cntl & RAGE128_OV0_VIDEO_KEY_FN_MASK;
    const uint32_t gkey_fn  = (key_cntl & RAGE128_OV0_GRAPHIC_KEY_FN_MASK) >> RAGE128_OV0_GRAPHIC_KEY_FN_SHIFT;
    const int      mix_and  = !!(key_cntl & RAGE128_OV0_CMP_MIX_AND);

    memset(k, 0, sizeof(*k));
    k->enable = 1;
    ov0_frame(dev, k);
    k->graphics.mode = GFX3D_KEY_EQUAL;
    k->graphics.key  = OV0_ACT(dev, RAGE128_OV0_GRAPHICS_KEY_CLR);
    k->graphics.mask = OV0_ACT(dev, RAGE128_OV0_GRAPHICS_KEY_MSK);
    k->video.mode    = GFX3D_KEY_EQUAL;
    k->video.key     = OV0_ACT(dev, RAGE128_OV0_VIDEO_KEY_CLR);
    k->video.mask    = (OV0_ACT(dev, RAGE128_OV0_VIDEO_KEY_MSK) & 0xff) * 0x010101;
    for (int g = 0; g < 2; g++)
        for (int v = 0; v < 2; v++) {
            const int gp = ov0_key_fn(gkey_fn, g);
            const int vp = ov0_key_fn(vkey_fn, v);

            if (mix_and ? (gp && vp) : (gp || vp))
                k->mix |= (uint8_t) (1u << (g * 2 + v));
        }
}

void
rage128_overlay_draw(svga_t *svga, int displine)
{
    rage128_t *dev   = (rage128_t *) svga->priv;
    uint32_t   scale = OV0_ACT(dev, RAGE128_OV0_SCALE_CNTL);
    int        fmt   = (scale & RAGE128_OV0_SCALER_SURFAC_FORMAT) >> RAGE128_OV0_SCALER_FORMAT_SHIFT;
    uint32_t   vmask = dev->vram_mask;

    /* The overlay is mixed in ahead of the DAC. With the DAC powered down,
       DAC_PDWN (RRG: DAC_CNTL, p. 3-125 / PDF 143), or its inputs forced,
       DAC_FORCE_DATA_EN (RRG: DAC_EXT_CNTL, p. 3-217 / PDF 235), none of
       it reaches the screen. */
    if (dev->dac_const_on)
        return;

    /* Destination window in screen pixels, x in the low half and y in the
       high half. OV0_Y_X_END is inclusive (see rage128_ov0_update). The
       svga core has already gated the vertical range; x is clipped
       here. */
    uint32_t strt    = OV0_ACT(dev, RAGE128_OV0_Y_X_START);
    uint32_t end     = OV0_ACT(dev, RAGE128_OV0_Y_X_END);
    int      dst_x1  = strt & 0xfff;
    int      dst_x2  = (end & 0xfff) + 1;
    int      out_row = svga->displine - svga->overlay_latch.y;
    /* The vertical DDA's row (y_shift below). The drivers' V_INC settings show
       that the accumulator steps once per line the CRTC scans: the DDX
       doubles V_INC for an interlaced mode and halves it for a
       double-scanned one (R128DisplayVideo422), and the Windows 2000
       driver doubles it when CRTC_INTERLACE_EN (RRG: CRTC_GEN_CNTL,
       p. 3-61 / PDF 79) is set (RE: ati2dvaa.dll @40c67). Under interlace
       the svga core draws one field per sweep and steps displine by 2, so
       the index is the line within the field and each field starts the
       accumulator over. Under CRTC_DBL_SCAN_EN displine already counts
       physical lines. */

    /* Horizontal steps. OV0_H_INC holds OV0_P1_H_INC [13:0] for luma and
       OV0_P23_H_INC [29:16] for chroma, each a 2.12 number. OV0_STEP_BY
       holds OV0_P1_H_STEP_BY [2:0] and OV0_P23_H_STEP_BY [10:8]; a code
       n of 1 or more decimates the source by 2^(n - 1) ahead of the H_INC
       scaler, and 0 steps as 1 does (Multimedia supplement: OV0_H_INC,
       OV0_STEP_BY). So the .20 step per output is H_INC << 8 in the
       pixels the decimation leaves, every 2^dsh source pixel, the filter
       taps 2^dsh source pixels apart. The scaler makes one output pixel
       per ECP clock, and ECP_DIV sets how many screen pixels each one is
       repeated across (RRG: VCLK_ECP_CNTL, p. 3-95 / PDF 113), so the DDX
       multiplies H_INC by 2^ECP_DIV (R128DisplayVideo422); each output is
       held for 2^ECP_DIV screen pixels (hold_log2 below), the ECP clocks
       counted from the window's first pixel, which is modeled. At 1:1
       with ECP_DIV 0 the DDX writes H_INC 0x1000 and STEP_BY 1, which
       gives 0x100000, 1.0. Bits of either register outside the documented
       fields are reserved and take no part. */
    uint32_t h_inc_reg = OV0_ACT(dev, RAGE128_OV0_H_INC);
    uint32_t step_reg  = OV0_ACT(dev, RAGE128_OV0_STEP_BY);
    uint32_t v_inc     = OV0_ACT(dev, RAGE128_OV0_V_INC); /* .20 */
    int      ecp_div   = (dev->pll_regs[RAGE128_PLL_VCLK_ECP_CNTL] >> RAGE128_ECP_DIV_SHIFT) & 3;
    uint32_t h_step_y  = (h_inc_reg & 0x3fff) << 8;
    uint32_t h_step_c  = ((h_inc_reg >> 16) & 0x3fff) << 8;
    int      four_y    = (step_reg & 7) == 0;
    int      four_c    = ((step_reg >> 8) & 7) == 0;
    int      dsh_y     = ((step_reg & 7) > 1) ? (int) (step_reg & 7) - 1 : 0;
    int      dsh_c     = (((step_reg >> 8) & 7) > 1) ? (int) ((step_reg >> 8) & 7) - 1 : 0;

    /* Horizontal DDA starts. The drivers load OV0_P1_H_ACCUM_INIT and
       OV0_P23_H_ACCUM_INIT with 2.5 plus half a source step, plus the
       first source pixel's position inside its fetch group and the
       fraction of the source left edge (SDK: Setting up the Horizontal
       Accumulator, p. 7-19 / PDF 189). The DDX does the same: it keeps
       the two low integer bits of the luma left edge and the low integer
       bit of the chroma left edge in the start (R128DisplayVideo422,
       R128DisplayVideo420). The integer part is the number of source
       pixels shifted into the four-tap filter before the first output
       pixel (Multimedia supplement: OV0_P1_H_ACCUM_INIT), and the filter
       interpolates between its second and third taps (SDK: Calculating
       the Filter Coefficients, p. 7-22 / PDF 192). With three pixels in,
       the second tap holds the first pixel of the fetch group, so the
       accumulator less 3.0 is the output pixel's position in source
       pixels from that pixel: the drivers' 1:1 start of 3.0 puts output
       pixel 0 on it at phase 0, and their 2.5 plus half a step centers
       each output pixel on the source. The model keeps that difference
       signed; a start below 3.0 reaches taps left of the group, which
       the fetch holds at the plane's first pixel. */
    uint32_t h_rel0_y = ov0_h_accum_init(OV0_ACT(dev, RAGE128_OV0_P1_H_ACCUM_INIT), 0xf) - 0x300000u;
    uint32_t h_rel0_c = ov0_h_accum_init(OV0_ACT(dev, RAGE128_OV0_P23_H_ACCUM_INIT), 0x7) - 0x300000u;

    /* The first source pixel within the line's first octword (16 bytes)
       is OV0_P1_X_START [19:16], and the last is OV0_P1_X_END [10:0],
       counted from pixel 0 of that octword (Multimedia supplement:
       OV0_P1_X_START_END). P2 and P3 have the same start field and a
       ten-bit end field, [9:0] (Multimedia supplement:
       OV0_P2_X_START_END); the bits around these fields are reserved
       and take no part.
       The scaler fetches source pixels in groups, and the drivers put
       the start pixel's position inside its group into the accumulator
       start (see above). The DDA origin is therefore the first pixel of
       the group that holds the start field, the field rounded down to a
       multiple of the group size; counting from the field itself would
       add the in-group position twice. A luma group is 2 pixels for the
       15 and 16 bpp RGB formats and with the four-tap filter, which the
       drivers select with OV0_P1_H_STEP_BY 0, and 4 pixels otherwise; a
       chroma group is 2 pixels in every mode. These are the values of
       ATI's scaling table, which returns the group sizes alongside H_INC
       and STEP_BY (SDK: Setting up the Horizontal Accumulator, p. 7-17 /
       PDF 187). What the chip shows for a start field inside a group
       with an accumulator start that carries no in-group term is not
       documented; the group origin is modeled. The software loop below
       and the GPU compose both take these aligned starts.
       Planar chroma: P2 positions the Cb plane and P3 the Cr plane. The
       supplement requires the two to be programmed alike (Multimedia
       supplement: OV0_P3_X_START_END) and the DDX does so
       (R128DisplayVideo420). The model runs one chroma DDA for both and
       clamps each plane to its own end. */
    uint32_t p1_se  = OV0_ACT(dev, RAGE128_OV0_P1_X_START_END);
    uint32_t p2_se  = OV0_ACT(dev, RAGE128_OV0_P2_X_START_END);
    uint32_t p3_se  = OV0_ACT(dev, RAGE128_OV0_P3_X_START_END);
    int      p1_grp = (fmt == RAGE128_OV0_SCALER_SOURCE_15BPP
                       || fmt == RAGE128_OV0_SCALER_SOURCE_16BPP
                       || (step_reg & 7) == 0)
             ? 2
             : 4;
    int      p1_x0  = ((p1_se >> 16) & 0x0f) & ~(p1_grp - 1);
    int      p1_xe  = p1_se & 0x07ff;
    int      p2_x0  = ((p2_se >> 16) & 0x0f) & ~1;
    int      p2_xe  = p2_se & 0x03ff;
    int      p3_x0  = ((p3_se >> 16) & 0x0f) & ~1;
    int      p3_xe  = p3_se & 0x03ff;

    /* Vertical DDA. OV0_V_INC is a 6.12 number at [25:8], so the whole
       register reads as a .20 value. The DDX loads OV0_P1_V_ACCUM_INIT
       with the source-top fraction plus 1.5 lines (R128DisplayVideo420);
       the integer part is the number of lines the chip loads into its
       line buffers before the first output line, and the fraction is the
       blend of source lines for it (Multimedia supplement:
       OV0_P1_V_ACCUM_INIT). The four-tap filter interpolates between its
       second and third lines, so with three lines in, the line the
       accumulator less 3.0 names is the second tap; the two-tap blend,
       with two lines in, takes the accumulator less 2.0. This rule is
       modeled on the documented horizontal start (see above). At the
       DDX's 1.5 lines each output line of a 1:1 image falls halfway
       between two source lines. OV0_P1_ACTIVE_LINES_M1 [27:16] is the
       source height minus one. Planar chroma has its own start in the P23
       registers, the way the DDX programs them, and steps at the rate the
       format subsamples it by: half the luma rate for YUV12 (4:2:0), a
       quarter for YUV9 (4:1:0, a sample per 4 x 4 pixels). */
    uint32_t v_acc0_y = OV0_ACT(dev, RAGE128_OV0_P1_V_ACCUM_INIT) & 0x03ff8000;
    uint32_t v_acc0_c = OV0_ACT(dev, RAGE128_OV0_P23_V_ACCUM_INIT) & 0x01ff8000;
    int      src_h_y  = ((OV0_ACT(dev, RAGE128_OV0_P1_BLANK_LINES_AT_TOP) >> 16) & 0xfff) + 1;
    int      src_h_c  = ((OV0_ACT(dev, RAGE128_OV0_P23_BLANK_LINES_AT_TOP) >> 16) & 0x7ff) + 1;

    /* Source buffers. Each of OV0_VID_BUF0_BASE_ADRS to
       OV0_VID_BUF5_BASE_ADRS holds in [25:4] the address of the octword
       with the first pixel, and in bit 0 a pitch select
       (OV0_VID_BUF0_PITCH_SEL for buffer 0) that picks
       OV0_VID_BUF_PITCH1_VALUE over OV0_VID_BUF_PITCH0_VALUE (Multimedia
       supplement: OV0_VID_BUF0_BASE_ADRS). The DDX sets it on the planar
       chroma buffers (R128DisplayVideo420).

       OV0_SOFT_BUF_NUM, bits [2:0] of OV0_AUTO_FLIP_CNTL, picks the
       buffer: 0 to 5 for a packed surface, 0 or 3 for a planar one, whose
       next two registers hold U and V (Multimedia supplement:
       OV0_AUTO_FLIP_CNTRL). The scaler takes the number only when its
       internal OV0_SOFT_EOF_TOGGLE changes state, at an unlocked vertical
       blank, so the compositor reads the number the last toggle change
       submitted (see ov0_take_flip), not the register. The DDX leaves
       the number 0 and rewrites the first three registers for every
       image. The Windows 2000 driver alternates between sets 0 and 3: it
       writes the new set's three registers, sets OV0_SOFT_BUF_NUM to 0
       or 3 and toggles OV0_SOFT_EOF_TOGGLE (RE: ati2dvaa.dll @23d5f and
       @23e51), so its new buffer shows whole from the next frame.
       Tiled surfaces are not modeled.

       Deinterlacing picks which kept field is shown. The directive is the
       entry of OV0_DEINT_PAT the pattern pointer names (see
       ov0_take_flip). The field is not double buffered (Multimedia
       supplement: OV0_DEINTERLACE_PATTERN), so a pattern write reaches the
       active set at once and applies from the next line drawn. The
       directives: 0 weaves Next with Curr, 1 weaves Curr with Prev, 2 bobs
       Next and 3 bobs Curr (SDK: Autoflipping and Advanced Deinterlacing,
       p. 7-26 / PDF 196). The SDK has weave read whole frames from the
       frame buffer, with even and odd lines already interleaved there
       (SDK: Autoflipping and Advanced Deinterlacing, p. 7-27 / PDF 197),
       and documents no line interleave of two field buffers, so directives
       0 and 1 show Next and Curr as frames. That is modeled; with it,
       pattern 0, the reset value the DDX leaves in place, shows the newest
       buffer. The model keeps no Prev record, since no directive it shows
       reads one. A bobbed field labeled even by OV0_SOFT_BUF_ODD moves
       down half a source line when OV0_SHIFT_EVEN_DOWN is set, one labeled
       odd when OV0_SHIFT_ODD_DOWN is set (same SDK page; Multimedia
       supplement: OV0_AUTO_FLIP_CNTRL). The model starts the vertical
       accumulators half a luma line earlier for it, which is a quarter
       line of a planar chroma plane; the chroma amount is modeled. */
    uint32_t flip  = OV0_ACT(dev, RAGE128_OV0_AUTO_FLIP_CNTL);
    uint32_t deint = OV0_ACT(dev, RAGE128_OV0_DEINTERLACE_PATTERN) & RAGE128_OV0_DEINT_PAT_MASK;
    uint32_t dir   = (deint >> (2 * dev->ov0.pat_ptr)) & 3;
    uint32_t field = (dir & 1) ? dev->ov0.cur_sel : dev->ov0.flip_sel;
    int      buf_n = (int) (field & RAGE128_OV0_SOFT_BUF_NUM);
    uint32_t buf0, buf1, buf2;

    if ((dir >= 2)
        && (flip & ((field & RAGE128_OV0_SOFT_BUF_ODD) ? RAGE128_OV0_SHIFT_ODD_DOWN : RAGE128_OV0_SHIFT_EVEN_DOWN))) {
        v_acc0_y -= 0x80000;
        v_acc0_c -= 0x40000;
    }

    if (buf_n > 5)
        buf_n = 5;
    buf0 = dev->ov0.active[RAGE128_OV0_REG(RAGE128_OV0_VID_BUF0_BASE_ADRS) + buf_n];
    buf1 = dev->ov0.active[RAGE128_OV0_REG(RAGE128_OV0_VID_BUF0_BASE_ADRS) + ((buf_n < 4) ? buf_n + 1 : 5)];
    buf2 = dev->ov0.active[RAGE128_OV0_REG(RAGE128_OV0_VID_BUF0_BASE_ADRS) + ((buf_n < 3) ? buf_n + 2 : 5)];
    /* OV0_VID_BUF_PITCH0_VALUE and OV0_VID_BUF_PITCH1_VALUE hold the
       pitch in bytes in bits 25:4; bits 3:0 are reserved and a pitch is
       a whole number of octwords (Multimedia supplement:
       OV0_VID_BUF_PITCH0_VALUE). The mask keeps the field at its byte
       position, a whole number of octwords. */
    uint32_t pitch0 = OV0_ACT(dev, RAGE128_OV0_VID_BUF_PITCH0_VALUE) & 0x03fffff0u;
    uint32_t pitch1 = OV0_ACT(dev, RAGE128_OV0_VID_BUF_PITCH1_VALUE) & 0x03fffff0u;

    /* Color adjust (Multimedia supplement: OV0_COLOUR_CNTL).
       OV0_BRIGHTNESS [6:0] is a signed offset added to Y, and
       OV0_SATURATION_U [12:8] and OV0_SATURATION_V [20:16] are 1.4 gains
       on Cb and Cr, 16 being 1.0. */
    uint32_t colour = OV0_ACT(dev, RAGE128_OV0_COLOUR_CNTL);
    int      bright = (int) ((int8_t) ((colour & 0x7f) << 1)) >> 1; /* sign-extend 7 bit */
    int      sat_u  = (colour >> 8) & 0x1f;
    int      sat_v  = (colour >> 16) & 0x1f;


    if (out_row < 0)
        return;

    switch (fmt) {
        case RAGE128_OV0_SCALER_SOURCE_15BPP:
        case RAGE128_OV0_SCALER_SOURCE_16BPP:
        case RAGE128_OV0_SCALER_SOURCE_32BPP:
        case RAGE128_OV0_SCALER_SOURCE_YUV9:
        case RAGE128_OV0_SCALER_SOURCE_YUV12:
        case RAGE128_OV0_SCALER_SOURCE_VYUY422:
        case RAGE128_OV0_SCALER_SOURCE_YVYU422:
            break;
        default:
            ov0_log_unhandled("SCALE_CNTL surface format", scale);
            return;
    }

    /* Copy the subpicture registers to the active set once per frame (see
       the subpicture block above). */
    if (dev->subpic.frame_stamp != dev->frame_count) {
        dev->subpic.frame_stamp = dev->frame_count;
        memcpy(dev->subpic.active, dev->subpic.regs, sizeof(dev->subpic.active));
        memcpy(dev->subpic.apal, dev->subpic.pal, sizeof(dev->subpic.apal));
    }

    gfx3d_overlay_t      o;
    const gfx3d_memory_t vram = { svga->vram, vmask + 1u };
    const int            sh   = rage128_hdbl_shift(dev);

    memset(&o, 0, sizeof(o));
    if (dst_x2 <= dst_x1)
        return;
    /* The window in scan pixels: in the doubled 320-pixel presentation
       (rage128_hdbl_shift) svga->hdisp holds the doubled width, so the
       clip undoes the shift and each pixel covers two columns. Each output
       line's DDA row is dda_row, the line within an interlaced field. */
    o.x       = dst_x1;
    o.y       = svga->overlay_latch.y;
    o.width   = (unsigned int) (dst_x2 - dst_x1);
    o.height  = UINT32_MAX; /* the svga core gates the lines */
    o.x_shift   = (unsigned int) sh;
    o.y_shift   = svga->interlace ? 1 : 0;
    o.hold_log2 = (unsigned int) ecp_div;

    /* Source pixels and lines through the frame's filters (ov0_kernels):
       the vertical filter runs first, over every source column of the
       planes in use, and the horizontal one then reads four taps per
       output pixel from those (SDK: Calculating the Filter Coefficients,
       p. 7-22 / PDF 192). The sum of 32nds is rounded to nearest and
       clamped to a byte; the rounding inside the chip's filters is not
       documented and is modeled. RGB sources filter each 8-bit channel
       with the P1 position and kernels, 15 and 16 bpp pixels widened
       first. The horizontal taps count from the group origin and hold at
       the end field; the vertical ones hold at the first and the last
       active line. The supplement says the chip shows blank lines below
       the active lines, and above them as set by OV0_P1_BLNK_LN_AT_TOP_M1
       (Multimedia supplement: OV0_P1_BLANK_LINES_AT_TOP), which the model
       does not do. Addresses pass through the VRAM mask. */
    gfx3d_overlay_kernels_t kernels;
    const int               planar = (fmt == RAGE128_OV0_SCALER_SOURCE_YUV9) || (fmt == RAGE128_OV0_SCALER_SOURCE_YUV12);

    ov0_kernels(dev, scale, four_y, planar ? four_c : four_y, &kernels);
    kernels.x_spacing_log2[0] = (unsigned int) dsh_y;
    kernels.x_spacing_log2[1] = (unsigned int) (planar ? dsh_c : dsh_y);
    o.kernels                 = &kernels;
    o.source.buffer.offset    = buf0 & 0xfffffff0;
    o.source.buffer.pitch     = (buf0 & 1) ? pitch1 : pitch0;
    o.source.wrap             = 1;
    o.src_x                   = p1_x0;
    o.step_x                  = (gfx3d_step_t) { h_rel0_y, h_step_y, 1u << 20, p1_xe, 1 };
    o.step_y                  = (gfx3d_step_t) { v_acc0_y - (four_y ? 0x300000u : 0x200000u), v_inc, 1u << 20, src_h_y - 1, 1 };
    switch (fmt) {
        case RAGE128_OV0_SCALER_SOURCE_15BPP:
            o.source.format = GFX3D_FMT_ARGB1555;
            break;
        case RAGE128_OV0_SCALER_SOURCE_16BPP:
            o.source.format = GFX3D_FMT_RGB565;
            break;
        case RAGE128_OV0_SCALER_SOURCE_32BPP:
            o.source.format = GFX3D_FMT_ARGB8888;
            break;
        case RAGE128_OV0_SCALER_SOURCE_VYUY422: /* YUY2: Y0 U Y1 V */
        case RAGE128_OV0_SCALER_SOURCE_YVYU422: /* UYVY: U Y0 V Y1 */
            /* One Cb and one Cr per two luma pixels, sited with the even
               pixel, so the chroma position is half the luma position. */
            o.source.format = (fmt == RAGE128_OV0_SCALER_SOURCE_VYUY422) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY;
            o.chroma_x      = (gfx3d_step_t) { h_rel0_y, h_step_y, 1u << 21, p1_xe >> 1, 1 };
            break;
        default: /* YUV9 and YUV12: the U and V planes on the P23 DDA, each held at its own end */
            o.source.format     = (fmt == RAGE128_OV0_SCALER_SOURCE_YUV9) ? GFX3D_FMT_YUV410 : GFX3D_FMT_YUV420;
            o.chroma[0].offset  = buf1 & 0xfffffff0;
            o.chroma[0].pitch   = (buf1 & 1) ? pitch1 : pitch0;
            o.chroma[1].offset  = buf2 & 0xfffffff0;
            o.chroma[1].pitch   = (buf2 & 1) ? pitch1 : pitch0;
            o.planar_steps      = 1;
            o.chroma_src_x[0]   = p2_x0;
            o.chroma_src_x[1]   = p3_x0;
            o.planar_x[0]       = (gfx3d_step_t) { h_rel0_c, h_step_c, 1u << 20, p2_xe, 1 };
            o.planar_x[1]       = (gfx3d_step_t) { h_rel0_c, h_step_c, 1u << 20, p3_xe, 1 };
            o.planar_y          = (gfx3d_step_t) { v_acc0_c - (four_c ? 0x300000u : 0x200000u),
                                                   v_inc >> ((fmt == RAGE128_OV0_SCALER_SOURCE_YUV9) ? 2 : 1), 1u << 20, src_h_c - 1, 1 };
            break;
    }
    /* RGB15 and RGB16 widen each channel as PIX_EXPAND says, the bit the
       Mach64 family's SCALE_PIX_EXPAND (Mach64 RRG-G02700:
       OVERLAY_SCALE_CNTL, p. 5-8): set, "dynamic range correct", its top
       bits repeated below it; clear, zero low bits. */
    o.widen = (scale & RAGE128_OV0_SCALER_PIX_EXPAND) ? GFX3D_WIDEN_REPEAT : GFX3D_WIDEN_ZERO;
    /* YCbCr through OV0_COLOUR_CNTL, the subpicture and the BT.601 matrix
       (r128_yuv_to_rgb, gfx3d's when the matrix is zero). The
       programmable matrix in OV0_COL_CONV (RRG: OV0_COL_CONV, p. 3-217 /
       PDF 235) and the color temperature bit OV0_Y2R_TEMP are not
       modeled. */
    o.gains = (gfx3d_video_gains_t) { 1, bright, sat_u, sat_v, 4 };
    ov0_subpicture(dev, &o.subpicture);
    ov0_keys(dev, &o.keys);
    gfx3d_compose_overlay(&vram, &o, svga->displine, buffer32->line[displine] + svga->x_add, 0, svga->hdisp >> sh);
}
