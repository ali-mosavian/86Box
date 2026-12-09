/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The OV0 video overlay the ATI Rage 128 Pro and the Radeon
 *          share: the register latch (a programmed set and a set in
 *          force, with the OV0_REG_LOAD_CNTL lock between them), the
 *          vertical blank that takes the double-buffered fields, the
 *          field flips and deinterlace pattern, and the scaler's window,
 *          source, steps and four-tap filters as gfx3d composes them.
 *          The chips keep their own colour conversion and keys
 *          (vid_ati_rage128_ov0.c, vid_ati_radeon_ov0.c), and give their
 *          field widths and double-buffered fields in an ati_ov0_chip_t;
 *          the DVD subpicture unit beside the overlay is
 *          vid_ati_subpic.c.
 *
 *          The Radeon's overlay is the Rage 128 Pro's with wider fields,
 *          a base address, a linear transform and gamma in place of the
 *          Pro's colour controls, and range keys: the register guides
 *          give the same offsets and the same meaning to everything
 *          here [1][4], and the drivers program both alike (the DDX's
 *          R128DisplayVideo422 and RADEONDisplayVideo; the Windows 98
 *          drivers' lock, write and unlock sequence, traced on both).
 *
 *          The compositor is a model, not the chips' datapath: it runs
 *          the two- and four-tap filters on the documented phase and
 *          coefficient layout, with the rounding and the hard-coded
 *          coefficients, which no document gives, modeled.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 Register Reference Supplement:
 *              Multimedia Registers", 1999 (the OV0 field layouts). It has
 *              no page numbers; cited as "Multimedia supplement:
 *              <register>".
 *
 *          [2] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited as "RRG:
 *              <register>, p. <printed page> / PDF <viewer page>".
 *
 *          [3] ATI Technologies, "RAGE 128 Software Development Manual"
 *              (the overlay chapter). Cited as "SDK: <section>, p.
 *              <printed page> / PDF <viewer page>".
 *
 *          [4] ATI Technologies, "Mobility M6 Register Reference Manual",
 *              RRG-216M6-00-01, 2000. Cited as "M6 RRG: <register>, p.
 *              <page>".
 *
 *          [5] xf86-video-r128 r128_video.c and xf86-video-ati 6.9.0
 *              radeon_video.c (the DDX), X.Org Foundation.
 *
 * Authors: skiretic (the Rage 128 overlay this block was taken from),
 *          Ali Mosavian.
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include "vid_ati.h"

#define OV0_ACT(ov0, off) ((ov0)->active[ATI_OV0_REG(off)])

/* ------------------------------------------------------------------ */
/* Latch model.                                                        */
/* ------------------------------------------------------------------ */

/* The mask a chip's table gives block register idx, none for a
   register the table does not list. */
static uint32_t
ov0_field(const ati_ov0_field_t *table, unsigned int n, int idx, uint32_t none)
{
    for (unsigned int i = 0; i < n; i++)
        if (ATI_OV0_REG(table[i].off) == (uint32_t) idx)
            return table[i].mask;
    return none;
}

/* The double-buffered field mask of block register idx, 0 for a
   register with none. With OV0_DOUBLE_BUFFER_REGS (bit 24 of
   OV0_SCALE_CNTL) set, these fields move from the programmed register
   into the working register only at vertical blank, so that a scaler
   setup written over several registers takes effect as one (Multimedia
   supplement: OV0_SCALE_CNTL; M6 RRG: OV0_SCALE_CNTL, p. 2-231). Every
   other bit, and every other register of the block, takes effect at the
   write; the buffer addresses and pitches in particular are not double
   buffered (SDK: Overlay Autonomous Updating, p. 7-12 / PDF 182). Each
   chip lists its own fields. */
static uint32_t
ov0_buffered_mask(const ati_ov0_t *ov0, int idx)
{
    return ov0_field(ov0->chip->buffered, ov0->chip->nbuffered, idx, 0);
}

/* Whether the double-buffered fields wait for the vertical blank. The
   bit is itself not double buffered, so the shadow copy is the value
   in force. */
static inline int
ov0_double_buffered(const ati_ov0_t *ov0)
{
    return !!(ov0->shadow[ATI_OV0_REG(ATI_OV0_SCALE_CNTL)] & ATI_OV0_DOUBLE_BUFFER_REGS);
}

static void
ov0_update(ati_ov0_t *ov0)
{
    if (ov0->chip->update)
        ov0->chip->update(ov0->priv);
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
   toggle change switches nothing. The Radeon reports the take in
   OV0_FLIP_READBACK (M6 RRG: OV0_REG_LOAD_CNTL, p. 2-229).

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
   flag, and they are submitted on any port, as the Rage 128's Windows
   2000 driver relies on when it flips buffer sets with the port field 0
   (RE: ati2dvaa.dll @23af6, @23d5f). Both are modeled. A new field
   moves the pointer first and is shown with the entry it moves to,
   which OV0_DEINT_PAT_PNTR then reads; the documents do not say whether
   the step comes before or after the field is shown, so that order is
   modeled. */
static void
ov0_take_flip(ati_ov0_t *ov0)
{
    uint32_t flip   = OV0_ACT(ov0, ATI_OV0_AUTO_FLIP_CNTL);
    uint32_t toggle = flip & ATI_OV0_SOFT_EOF_TOGGLE;
    uint32_t len_m1 = OV0_ACT(ov0, ATI_OV0_DEINTERLACE_PATTERN) >> ATI_OV0_DEINT_PAT_LEN_SHIFT;
    int      repeat = ((flip & ATI_OV0_VID_PORT_SELECT) == ATI_OV0_VID_PORT_SOFTWARE)
        && !(flip & ATI_OV0_IGNORE_REPEAT_FIELD);

    if (toggle == ov0->eof_toggle)
        return;
    ov0->eof_toggle = toggle;
    ov0->prev_sel   = ov0->cur_sel;
    ov0->cur_sel    = ov0->flip_sel;
    ov0->flip_sel   = flip & (ATI_OV0_SOFT_BUF_NUM | ATI_OV0_SOFT_BUF_ODD);
    ov0->flip_taken = 1;

    if (len_m1 > 9)
        len_m1 = 9;
    if (ov0->pat_rst)
        ov0->pat_ptr = 0;
    else if (!repeat)
        ov0->pat_ptr = (ov0->pat_ptr >= len_m1) ? 0 : ov0->pat_ptr + 1;
    ov0->pat_rst = repeat;
}

/* Publish block register idx from the shadow set, after an unlocked
   write to it or at the unlock. The bits outside its double-buffered
   fields reach the active set now. The fields reach it now too while
   OV0_DOUBLE_BUFFER_REGS is clear; while it is set they are left as
   they are and the register is marked pending for the vertical blank
   commit. With the bit clear the toggle of OV0_AUTO_FLIP_CNTL has just
   moved, so the field submit runs here, the way the pending fields are
   released at once in that state; the supplement describes the toggle
   only as double buffered, so taking the flip at the write is
   modeled. */
static void
ov0_publish(ati_ov0_t *ov0, int idx)
{
    uint32_t held = ov0_double_buffered(ov0) ? ov0_buffered_mask(ov0, idx) : 0;

    ov0->active[idx] = (ov0->active[idx] & held) | (ov0->shadow[idx] & ~held);
    if (held)
        atomic_fetch_or_explicit(&ov0->pending, 1ull << idx, memory_order_release);
    else if (idx == ATI_OV0_REG(ATI_OV0_AUTO_FLIP_CNTL))
        ov0_take_flip(ov0);
}

/* Commit the double-buffered fields of every pending register from the
   shadow set into the active set, run the field submit when the toggle
   of OV0_AUTO_FLIP_CNTL was among them, and refresh the overlay
   geometry once. Called at the vertical blank while the lock is clear,
   and from the write path when OV0_DOUBLE_BUFFER_REGS is cleared with
   registers still pending. That release is modeled: the documents do
   not say what clearing the bit does to fields waiting for the vertical
   blank. */
static void
ov0_commit_pending(ati_ov0_t *ov0)
{
    uint64_t pend = atomic_exchange_explicit(&ov0->pending, 0, memory_order_acq_rel);

    if (!pend)
        return;
    for (int idx = 0; idx < ATI_OV0_REGS; idx++) {
        if (pend & (1ull << idx)) {
            uint32_t m = ov0_buffered_mask(ov0, idx);

            ov0->active[idx] = (ov0->active[idx] & ~m) | (ov0->shadow[idx] & m);
        }
    }
    if (pend & (1ull << ATI_OV0_REG(ATI_OV0_AUTO_FLIP_CNTL)))
        ov0_take_flip(ov0);
    ov0_update(ov0);
}

/* Vertical blank: the point where the double-buffered fields take
   effect. OV0_LOCK holds the commit back, so the pending registers keep
   waiting and the next vertical blank with the lock clear takes them
   (Multimedia supplement: OV0_REG_LOAD_CNTL; M6 RRG: OV0_REG_LOAD_CNTL,
   p. 2-228). The count the lock's edges compare moves at every one. A
   chip calls this after the completed frame's CRC capture, since that
   frame was composed from the old working set. */
void
ati_ov0_vblank(ati_ov0_t *ov0)
{
    if (!(ov0->reg_load_cntl & ATI_OV0_LOCK)) {
        ov0_commit_pending(ov0);
        /* "OV0_FLIP will go low at unlock and then high during VBlank
           (when the hardware double buffering flips the registers)"
           (RRG: WAIT_UNTIL, p. 3-239 / PDF 257). */
        if (atomic_exchange(&ov0->flip_low, 0) && ov0->chip->flip_high)
            ov0->chip->flip_high(ov0->priv);
    }
    atomic_fetch_add_explicit(&ov0->vblank_seq, 1, memory_order_relaxed);
}

/* The unlock: publish every register the lock held in the shadow set,
   the way an unlocked write publishes one, and refresh the window. The
   locked values' double-buffered fields then take effect at the next
   vertical blank after the unlock (Multimedia supplement:
   OV0_REG_LOAD_CNTL); the unlock itself commits nothing. Holding the
   bits outside those fields until the unlock is modeled: the supplement
   documents the lock as holding back only the vertical blank
   transfer. */
static void
ov0_apply(ati_ov0_t *ov0)
{
    for (int idx = 0; idx < ATI_OV0_REGS; idx++)
        ov0_publish(ov0, idx);
    ov0_update(ov0);
    if (!ov0_double_buffered(ov0))
        ov0_commit_pending(ov0);
}

int
ati_ov0_window(const ati_ov0_t *ov0, int x_delay, ati_ov0_window_t *window)
{
    const uint32_t scale = OV0_ACT(ov0, ATI_OV0_SCALE_CNTL);
    const uint32_t strt  = OV0_ACT(ov0, ATI_OV0_Y_X_START) & ov0->chip->window;
    const uint32_t end   = OV0_ACT(ov0, ATI_OV0_Y_X_END) & ov0->chip->window;
    const int      y1    = (int) (strt >> 16);
    const int      y2    = (int) (end >> 16);

    /* OV0_Y_X_END is the last pixel and line of the window, inclusive
       (Multimedia supplement: OV0_Y_X_END; M6 RRG: OV0_Y_X_END, p.
       2-227). The Rage 128's Windows 2000 driver subtracts one from its
       right and bottom edges before writing it (RE: ati2dvaa.dll
       @241ea), the Radeon's Windows 98 driver too (trace: 320x240 at 0,
       0 writes 013F00EFh). OV0_SOFT_RESET, bit 31 of OV0_SCALE_CNTL,
       holds the scaler in reset (Multimedia supplement:
       OV0_SCALE_CNTL). */
    window->x     = (int) (strt & 0xffff) + x_delay;
    window->y     = y1;
    window->width = (int) (end & 0xffff) - (int) (strt & 0xffff) + 1;
    window->lines = (y2 >= y1) ? (y2 - y1 + 1) : 0;
    return (scale & ATI_OV0_OVERLAY_EN) && !(scale & ATI_OV0_SOFT_RESET) && window->lines;
}

int
ati_ov0_read(ati_ov0_t *ov0, uint32_t off, uint32_t *val)
{
    if (off < ATI_OV0_BASE || off >= ATI_OV0_BASE + 4 * ATI_OV0_REGS)
        return 0;

    if (off == ATI_OV0_REG_LOAD_CNTL) {
        /* OV0_LOCK_READBACK (bit 3) reports that a requested lock has
           taken effect. The guides say it normally takes before the first
           read (Multimedia supplement: OV0_REG_LOAD_CNTL; M6 RRG:
           OV0_REG_LOAD_CNTL, p. 2-228), and the DDX and the Windows 98
           drivers spin on it after setting OV0_LOCK (R128DisplayVideo422,
           RADEONDisplayVideo; RE: ati3draa.dll @b00c3fc0). The model
           grants the lock at once, so the bit reads back equal to
           OV0_LOCK. OV0_VBLANK_DURING_LOCK (bit 1) is the status latched
           at the last falling edge of OV0_LOCK (see the write path); a
           read during a lock shows that previous interval, not the
           vertical blanks of the one in progress. Neither bit, nor the
           Radeon's OV0_FLIP_READBACK, is in the stored word; all are
           ORed in here. */
        *val = ov0->reg_load_cntl;
        if (*val & ATI_OV0_LOCK)
            *val |= ATI_OV0_LOCK_READBACK;
        if (ov0->vblank_during_lock)
            *val |= ATI_OV0_VBLANK_DURING_LOCK;
        if (ov0->flip_taken)
            *val |= ov0->chip->flip_readback;
        return 1;
    }

    /* The Radeon's read-only OV0_SUBMIT_HISTORY: the last three fields
       submitted, NEXT, CURR and PREV, each its OV0_SOFT_BUF_NUM and
       OV0_SOFT_BUF_ODD (M6 RRG: OV0_SUBMIT_HISTORY, p. 2-240). */
    if ((off == ATI_OV0_SUBMIT_HISTORY) && ov0->chip->submit_history) {
        *val = ov0->flip_sel | (ov0->cur_sel << 8) | (ov0->prev_sel << 16);
        return 1;
    }

    /* Registers read back the programmed (shadow) values, except the
       read-only OV0_DEINT_PAT_PNTR, which reports the deinterlace
       pattern entry in use (Multimedia supplement:
       OV0_DEINTERLACE_PATTERN). */
    *val = ov0->shadow[ATI_OV0_REG(off)];
    if (off == ATI_OV0_DEINTERLACE_PATTERN)
        *val = (*val & ~ATI_OV0_DEINT_PAT_PNTR) | (ov0->pat_ptr << ATI_OV0_DEINT_PAT_PNTR_SHIFT);
    return 1;
}

int
ati_ov0_write(ati_ov0_t *ov0, uint32_t off, uint32_t val, uint32_t mask)
{
    int idx;

    if (off < ATI_OV0_BASE || off >= ATI_OV0_BASE + 4 * ATI_OV0_REGS)
        return 0;

    if (off == ATI_OV0_REG_LOAD_CNTL) {
        const uint32_t status     = ATI_OV0_LOCK_READBACK | ATI_OV0_VBLANK_DURING_LOCK | ov0->chip->flip_readback;
        const int      was_locked = !!(ov0->reg_load_cntl & ATI_OV0_LOCK);
        int            locked;

        /* OV0_LOCK_READBACK, OV0_VBLANK_DURING_LOCK and the Radeon's
           OV0_FLIP_READBACK are read-only status, so a write can neither
           set nor clear them: they stay out of the stored word and the
           read path synthesizes them. */
        ov0->reg_load_cntl = ((ov0->reg_load_cntl & ~mask) | (val & mask)) & ~status;
        locked             = !!(ov0->reg_load_cntl & ATI_OV0_LOCK);

        /* A driver that wants the GUI held behind the overlay update
           sets OV0_STALL_GUI_UNTIL_FLIP while it holds the lock, and
           OV0_FLIP goes low at the unlock (RRG: WAIT_UNTIL, p. 3-239 /
           PDF 257; M6 RRG: OV0_REG_LOAD_CNTL, p. 2-228). The guides leave
           the bit undefined without the lock; here it then does
           nothing. */
        if (locked && (ov0->reg_load_cntl & ATI_OV0_STALL_GUI_UNTIL_FLIP))
            ov0->stall_armed = 1;
        if (was_locked && !locked) {
            atomic_store(&ov0->flip_low, ov0->stall_armed);
            ov0->stall_armed = 0;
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
            ov0->lock_vblank_seq = atomic_load_explicit(&ov0->vblank_seq, memory_order_relaxed);
        if (was_locked && !locked) {
            ov0->vblank_during_lock = atomic_load_explicit(&ov0->vblank_seq, memory_order_relaxed)
                != ov0->lock_vblank_seq;
            /* Clearing OV0_LOCK publishes the shadow set (see ov0_apply):
               the double-buffered fields wait for the next vertical
               blank, everything else takes effect now. A write that leaves
               the lock clear or sets it again is not an unlock and
               publishes nothing. */
            ov0_apply(ov0);
        }
        return 1;
    }

    idx = ATI_OV0_REG(off);
    /* A write that moves OV0_SOFT_EOF_TOGGLE submits a flip, which
       OV0_FLIP_READBACK reports as not taken until the scaler takes it
       (M6 RRG: OV0_REG_LOAD_CNTL, p. 2-228). */
    if ((off == ATI_OV0_AUTO_FLIP_CNTL) && (mask & ATI_OV0_SOFT_EOF_TOGGLE)
        && ((val ^ ov0->shadow[idx]) & ATI_OV0_SOFT_EOF_TOGGLE))
        ov0->flip_taken = 0;
    /* A register keeps only the bits its chip gives it; the rest read 0. */
    ov0->shadow[idx] = ((ov0->shadow[idx] & ~mask) | (val & mask))
        & ov0_field(ov0->chip->fields, ov0->chip->nfields, idx, 0xffffffff);

    /* With the lock clear, a write is published at once: its bits
       outside the double-buffered fields reach the active set, and the
       fields do too unless OV0_DOUBLE_BUFFER_REGS holds them for the
       vertical blank (see ov0_publish). The DDX writes the key and
       colour registers this way (R128ResetVideo, RADEONResetVideo). The
       window registers refresh the window for the bits that took effect;
       the commit refreshes it again for the fields. Clearing
       OV0_DOUBLE_BUFFER_REGS with registers pending releases them, since
       nothing holds them any more. */
    if (!(ov0->reg_load_cntl & ATI_OV0_LOCK)) {
        ov0_publish(ov0, idx);
        if ((off == ATI_OV0_SCALE_CNTL) || (off == ATI_OV0_Y_X_START) || (off == ATI_OV0_Y_X_END))
            ov0_update(ov0);
        if (!ov0_double_buffered(ov0))
            ov0_commit_pending(ov0);
    }
    return 1;
}

void
ati_ov0_reset(ati_ov0_t *ov0)
{
    const ati_ov0_chip_t *chip = ov0->chip;
    void                 *priv = ov0->priv;

    memset(ov0, 0, sizeof(*ov0));
    ov0->chip = chip;
    ov0->priv = priv;
    for (unsigned int i = 0; i < chip->nresets; i++)
        ov0->shadow[ATI_OV0_REG(chip->resets[i].off)] = ov0->active[ATI_OV0_REG(chip->resets[i].off)] = chip->resets[i].mask;
    /* The atomics are stored through their own interface rather than left
       to the memset: no register waits for a vertical blank after a
       reset, and the snapshot and the latched OV0_VBLANK_DURING_LOCK
       status start at 0 with the rest. */
    atomic_store_explicit(&ov0->vblank_seq, 0, memory_order_relaxed);
    atomic_store_explicit(&ov0->pending, 0, memory_order_relaxed);
    atomic_store(&ov0->flip_low, 0);
    /* No flip has occurred since the reset: the Radeon's
       OV0_FLIP_READBACK reads 0 (M6 RRG: OV0_REG_LOAD_CNTL, p. 2-228). */
    ov0->flip_taken = 0;
    ov0_update(ov0);
}

void
ati_ov0_init(ati_ov0_t *ov0, const ati_ov0_chip_t *chip, void *priv)
{
    ov0->chip = chip;
    ov0->priv = priv;
    ati_ov0_reset(ov0);
}

/* ------------------------------------------------------------------ */
/* Scaler.                                                             */
/* ------------------------------------------------------------------ */

/* Rebuild a .20 horizontal start from OV0_P1_H_ACCUM_INIT or
   OV0_P23_H_ACCUM_INIT. Bits [19:15] are the fraction that sets the
   filter blend for the first output pixel, already at their .20
   position. The integer part is OV0_PRESHIFT_P1_TO [31:28] (or
   OV0_PRESHIFT_P23_TO [30:28]), the number of source pixels the
   four-tap filter takes in before the first output pixel (Multimedia
   supplement: OV0_P1_H_ACCUM_INIT; M6 RRG: OV0_P1_H_ACCUM_INIT); it
   moves to bit 20 and up. int_mask is 0xf for P1 and 0x7 for P23. The
   DDX builds these registers from a 16.16 value (R128DisplayVideo422,
   RADEONDisplayVideo). The vertical start registers need no rebuild:
   their field at [25:15] or [24:15] is one fixed-point value already at
   its .20 position. */
static inline uint32_t
ov0_h_accum_init(uint32_t reg, uint32_t int_mask)
{
    return (((reg >> 28) & int_mask) << 20) | (reg & 0x000f8000);
}

/* Hard-coded filter coefficients, in the layout of OV0_FOUR_TAP_COEF_0
   to OV0_FOUR_TAP_COEF_4. The chip has a built-in set suitable for
   upscaling that OV0_FILTER_CNTL can pick per filter in place of the
   programmable one (Multimedia supplement: OV0_FILTER_CNTL; M6 RRG:
   OV0_FILTER_CNTL, p. 2-243; SDK: Calculating the Filter Coefficients,
   p. 7-22 / PDF 192), but no document gives its values. The model uses
   ATI's own upscaling set, the one the Rage 128's drivers program for
   scale ratios of 1:1 and up: a truncated sinc that is the identity at
   phase 0. */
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
   OV0_FOUR_TAP_COEF_0; M6 RRG: OV0_FOUR_TAP_COEF_0). The outer taps of
   ATI's sets are negative and their phase sums reach 32 only as two's
   complement, so the model reads the outer fields as signed and the
   middle ones as unsigned. With nearest, every phase takes phase 0's
   taps (see ov0_kernels). */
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
   (H_ALPHA, V_ALPHA) at 0 (Multimedia supplement: OV0_SCALE_CNTL; M6
   RRG: OV0_SCALE_CNTL, p. 2-229). The accumulators still step, so each
   output takes the phase-0 taps at its position's integer part: with
   HORZ_PICK_NEAREST set the guide starts the horizontal accumulator at
   3.0 plus half a step instead of 2.5 plus half a step, so that
   dropping the fraction lands on the nearest source pixel (SDK: Setting
   up the Horizontal Accumulator, p. 7-19 / PDF 189). */
static void
ov0_kernels(const ati_ov0_t *ov0, uint32_t scale, int four_y, int four_c, gfx3d_overlay_kernels_t *k)
{
    const uint32_t filt   = OV0_ACT(ov0, ATI_OV0_FILTER_CNTL) & 0xf;
    const int      h_near = !!(scale & ATI_OV0_HORZ_PICK_NEAREST);
    const int      v_near = !!(scale & ATI_OV0_VERT_PICK_NEAREST);
    uint32_t       coef[5];

    for (int n = 0; n < 5; n++)
        coef[n] = OV0_ACT(ov0, ATI_OV0_FOUR_TAP_COEF_0 + 4 * n);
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

/* The log2 spacing of a plane's horizontal taps from OV0_STEP_BY, the
   plane's fields at shift (0 for P1, 8 for P23): a code n of 1 or more
   decimates the source by 2^(n - 1) ahead of the H_INC scaler, and 0
   steps as 1 does (Multimedia supplement: OV0_STEP_BY). The Radeon's
   OV0_P1_PREDWNSC_RATIO (bit 4) and OV0_P23_PREDWNSC_RATIO (bit 12)
   pre-downscale the source 2:1 ahead of that (M6 RRG: OV0_STEP_BY, p.
   2-240). Whether the halving drops or averages pixels is not
   documented; a drop is modeled. */
static int
ov0_spacing(const ati_ov0_t *ov0, uint32_t step_reg, unsigned int shift)
{
    const int code = (int) ((step_reg >> shift) & 7);
    const int pre  = ov0->chip->predownscale && (step_reg & (0x10u << shift));

    return ((code > 1) ? code - 1 : 0) + pre;
}

ati_ov0_shown_t
ati_ov0_describe(const ati_ov0_t *ov0, const ati_ov0_scan_t *scan, gfx3d_overlay_t *o, gfx3d_overlay_kernels_t *k)
{
    const ati_ov0_chip_t *chip  = ov0->chip;
    const uint32_t        scale = OV0_ACT(ov0, ATI_OV0_SCALE_CNTL);
    const unsigned int    fmt   = ati_ov0_format(ov0);

    switch (fmt) {
        case ATI_OV0_SOURCE_15BPP:
        case ATI_OV0_SOURCE_16BPP:
        case ATI_OV0_SOURCE_32BPP:
        case ATI_OV0_SOURCE_YUV9:
        case ATI_OV0_SOURCE_YUV12:
        case ATI_OV0_SOURCE_VYUY422:
        case ATI_OV0_SOURCE_YVYU422:
            break;
        default:
            return ATI_OV0_UNKNOWN_FORMAT;
    }

    /* Destination window in screen pixels, x in the low half and y in the
       high half; OV0_Y_X_END is inclusive (see ati_ov0_window). The svga
       core has already gated the vertical range; x is clipped by the
       compose. */
    const uint32_t strt   = OV0_ACT(ov0, ATI_OV0_Y_X_START) & chip->window;
    const uint32_t end    = OV0_ACT(ov0, ATI_OV0_Y_X_END) & chip->window;
    const int      dst_x1 = (int) (strt & 0xffff);
    const int      dst_x2 = (int) (end & 0xffff) + 1;

    /* The vertical DDA's row (y_shift below). The drivers' V_INC settings
       show that the accumulator steps once per line the CRTC scans: the
       DDX doubles V_INC for an interlaced mode and halves it for a
       double-scanned one (R128DisplayVideo422, RADEONDisplayVideo), and
       the Rage 128's Windows 2000 driver doubles it when
       CRTC_INTERLACE_EN (RRG: CRTC_GEN_CNTL, p. 3-61 / PDF 79) is set
       (RE: ati2dvaa.dll @40c67). Under interlace the svga core draws one
       field per sweep and steps displine by 2, so the index is the line
       within the field and each field starts the accumulator over. Under
       CRTC_DBL_SCAN_EN displine already counts physical lines.

       Horizontal steps. OV0_H_INC holds OV0_P1_H_INC [13:0] for luma
       and OV0_P23_H_INC [29:16] for chroma, each a 2.12 number.
       OV0_STEP_BY holds OV0_P1_H_STEP_BY [2:0] and OV0_P23_H_STEP_BY
       [10:8], which with the Radeon's pre-downscale set how far apart
       the source pixels the scaler takes lie (see ov0_spacing). So the
       .20 step per output is H_INC << 8 in the pixels the decimation
       leaves, every 2^dsh source pixel, the filter taps 2^dsh source
       pixels apart. The scaler makes one output pixel per ECP clock,
       and ECP_DIV sets how many screen pixels each one is repeated
       across (RRG: VCLK_ECP_CNTL, p. 3-95 / PDF 113), so the DDX
       multiplies H_INC by 2^ECP_DIV (R128DisplayVideo422,
       RADEONDisplayVideo); each output is held for 2^ECP_DIV screen
       pixels (hold_log2 below), the ECP clocks counted from the
       window's first pixel, which is modeled. At 1:1 with ECP_DIV 0 the
       drivers write H_INC 0x1000, which gives 0x100000, 1.0. Bits of
       either register outside the documented fields are reserved and
       take no part. */
    const uint32_t h_inc_reg = OV0_ACT(ov0, ATI_OV0_H_INC);
    const uint32_t step_reg  = OV0_ACT(ov0, ATI_OV0_STEP_BY);
    const uint32_t v_inc     = OV0_ACT(ov0, ATI_OV0_V_INC); /* .20 */
    const uint32_t h_step_y  = (h_inc_reg & 0x3fff) << 8;
    const uint32_t h_step_c  = ((h_inc_reg >> 16) & 0x3fff) << 8;
    const int      four_y    = (step_reg & 7) == 0;
    const int      four_c    = ((step_reg >> 8) & 7) == 0;
    const int      dsh_y     = ov0_spacing(ov0, step_reg, 0);
    const int      dsh_c     = ov0_spacing(ov0, step_reg, 8);

    /* Horizontal DDA starts. The drivers load OV0_P1_H_ACCUM_INIT and
       OV0_P23_H_ACCUM_INIT with 2.5 plus half a source step, plus the
       first source pixel's position inside its fetch group and the
       fraction of the source left edge (SDK: Setting up the Horizontal
       Accumulator, p. 7-19 / PDF 189). The DDX does the same: it keeps
       the two low integer bits of the luma left edge and the low integer
       bit of the chroma left edge in the start (R128DisplayVideo422,
       RADEONDisplayVideo). The integer part is the number of source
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
    const uint32_t h_rel0_y = ov0_h_accum_init(OV0_ACT(ov0, ATI_OV0_P1_H_ACCUM_INIT), 0xf) - 0x300000u;
    const uint32_t h_rel0_c = ov0_h_accum_init(OV0_ACT(ov0, ATI_OV0_P23_H_ACCUM_INIT), 0x7) - 0x300000u;

    /* The first source pixel within the line's first octword (16 bytes)
       is OV0_P1_X_START [19:16], and the last is OV0_P1_X_END, counted
       from pixel 0 of that octword (Multimedia supplement:
       OV0_P1_X_START_END; M6 RRG: OV0_P1_X_START_END, p. 2-242). P2 and
       P3 have the same start field and an end field a bit narrower;
       chip->p1_end and p23_end give the ends' widths, and the bits around
       these fields are reserved and take no part.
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
       documented; the group origin is modeled.
       Planar chroma: P2 positions the Cb plane and P3 the Cr plane. The
       supplement requires the two to be programmed alike (Multimedia
       supplement: OV0_P3_X_START_END) and the DDX does so. The model runs
       one chroma DDA for both and clamps each plane to its own end. */
    const uint32_t p1_se  = OV0_ACT(ov0, ATI_OV0_P1_X_START_END);
    const uint32_t p2_se  = OV0_ACT(ov0, ATI_OV0_P2_X_START_END);
    const uint32_t p3_se  = OV0_ACT(ov0, ATI_OV0_P3_X_START_END);
    const int      p1_grp = ((fmt == ATI_OV0_SOURCE_15BPP) || (fmt == ATI_OV0_SOURCE_16BPP) || ((step_reg & 7) == 0)) ? 2 : 4;
    const int      p1_x0  = (int) ((p1_se >> 16) & 0x0f) & ~(p1_grp - 1);
    const int      p1_xe  = (int) (p1_se & chip->p1_end);
    const int      p2_x0  = (int) ((p2_se >> 16) & 0x0f) & ~1;
    const int      p2_xe  = (int) (p2_se & chip->p23_end);
    const int      p3_x0  = (int) ((p3_se >> 16) & 0x0f) & ~1;
    const int      p3_xe  = (int) (p3_se & chip->p23_end);

    /* Vertical DDA. OV0_V_INC is a 6.12 number at [25:8], so the whole
       register reads as a .20 value. The DDX loads OV0_P1_V_ACCUM_INIT
       with the source-top fraction plus 1.5 lines (R128DisplayVideo420,
       RADEONDisplayVideo); the integer part is the number of lines the
       chip loads into its line buffers before the first output line, and
       the fraction is the blend of source lines for it (Multimedia
       supplement: OV0_P1_V_ACCUM_INIT; M6 RRG: OV0_P1_V_ACCUM_INIT, p.
       2-232). The four-tap filter interpolates between its second and
       third lines, so with three lines in, the line the accumulator less
       3.0 names is the second tap; the two-tap blend, with two lines in,
       takes the accumulator less 2.0. This rule is modeled on the
       documented horizontal start (see above). At the DDX's 1.5 lines
       each output line of a 1:1 image falls halfway between two source
       lines. OV0_P1_ACTIVE_LINES_M1 [27:16] is the source height minus
       one. Planar chroma has its own start in the P23 registers, the way
       the DDX programs them, and steps at the rate the format subsamples
       it by: half the luma rate for YUV12 (4:2:0), a quarter for YUV9
       (4:1:0, a sample per 4 x 4 pixels). */
    uint32_t  v_acc0_y = OV0_ACT(ov0, ATI_OV0_P1_V_ACCUM_INIT) & 0x03ff8000;
    uint32_t  v_acc0_c = OV0_ACT(ov0, ATI_OV0_P23_V_ACCUM_INIT) & 0x01ff8000;
    const int src_h_y  = (int) ((OV0_ACT(ov0, ATI_OV0_P1_BLANK_LINES) >> 16) & 0xfff) + 1;
    const int src_h_c  = (int) ((OV0_ACT(ov0, ATI_OV0_P23_BLANK_LINES) >> 16) & 0x7ff) + 1;

    /* Source buffers. Each of OV0_VID_BUF0_BASE_ADRS to
       OV0_VID_BUF5_BASE_ADRS holds the address of the octword with the
       first pixel, and in bit 0 a pitch select that picks
       OV0_VID_BUF_PITCH1_VALUE over OV0_VID_BUF_PITCH0_VALUE (Multimedia
       supplement: OV0_VID_BUF0_BASE_ADRS; M6 RRG: OV0_VID_BUF0_BASE_ADRS,
       p. 2-234). The DDX sets it on the planar chroma buffers. The
       Radeon adds OV0_BASE_ADDR to every address (M6 RRG: OV0_BASE_ADDR,
       p. 2-234), which scan->base gives; the chip places the sums.

       OV0_SOFT_BUF_NUM, bits [2:0] of OV0_AUTO_FLIP_CNTL, picks the
       buffer: 0 to 5 for a packed surface, 0 or 3 for a planar one, whose
       next two registers hold U and V (Multimedia supplement:
       OV0_AUTO_FLIP_CNTRL). The scaler takes the number only when its
       internal OV0_SOFT_EOF_TOGGLE changes state, at an unlocked vertical
       blank, so the compositor reads the number the last toggle change
       submitted (see ov0_take_flip), not the register. The DDX leaves
       the number 0 and rewrites the first three registers for every
       image. The Rage 128's Windows 2000 driver alternates between sets 0
       and 3: it writes the new set's three registers, sets
       OV0_SOFT_BUF_NUM to 0 or 3 and toggles OV0_SOFT_EOF_TOGGLE (RE:
       ati2dvaa.dll @23d5f and @23e51), so its new buffer shows whole from
       the next frame. Tiled surfaces are not modeled.

       Deinterlacing picks which kept field is shown. The directive is the
       entry of OV0_DEINT_PAT the pattern pointer names (see
       ov0_take_flip). The directives: 0 weaves Next with Curr, 1 weaves
       Curr with Prev, 2 bobs Next and 3 bobs Curr (SDK: Autoflipping and
       Advanced Deinterlacing, p. 7-26 / PDF 196). The SDK has weave read
       whole frames from the frame buffer, with even and odd lines already
       interleaved there (SDK: Autoflipping and Advanced Deinterlacing, p.
       7-27 / PDF 197), and documents no line interleave of two field
       buffers, so directives 0 and 1 show Next and Curr as frames. That
       is modeled; with it, pattern 0, the reset value the DDX leaves in
       place, shows the newest buffer, and so does the Radeon's Windows 98
       driver's AAAAAh, every entry 2. No directive the model shows
       reads Prev, which only OV0_SUBMIT_HISTORY reports. A bobbed field labeled even
       by OV0_SOFT_BUF_ODD moves down half a source line when
       OV0_SHIFT_EVEN_DOWN is set, one labeled odd when OV0_SHIFT_ODD_DOWN
       is set (same SDK page; Multimedia supplement: OV0_AUTO_FLIP_CNTRL).
       The model starts the vertical accumulators half a luma line earlier
       for it, which is a quarter line of a planar chroma plane; the
       chroma amount is modeled. */
    const uint32_t flip  = OV0_ACT(ov0, ATI_OV0_AUTO_FLIP_CNTL);
    const uint32_t deint = OV0_ACT(ov0, ATI_OV0_DEINTERLACE_PATTERN) & ATI_OV0_DEINT_PAT;
    const uint32_t dir   = (deint >> (2 * ov0->pat_ptr)) & 3;
    const uint32_t field = (dir & 1) ? ov0->cur_sel : ov0->flip_sel;
    int            buf_n = (int) (field & ATI_OV0_SOFT_BUF_NUM);

    if ((dir >= 2) && (flip & ((field & ATI_OV0_SOFT_BUF_ODD) ? ATI_OV0_SHIFT_ODD_DOWN : ATI_OV0_SHIFT_EVEN_DOWN))) {
        v_acc0_y -= 0x80000;
        v_acc0_c -= 0x40000;
    }
    if (buf_n > 5)
        buf_n = 5;

    /* OV0_VID_BUF_PITCH0_VALUE and OV0_VID_BUF_PITCH1_VALUE hold the pitch
       in bytes from bit 4, a whole number of octwords, up to bit 25 on
       the Rage 128 and bit 19 on the Radeon (Multimedia supplement:
       OV0_VID_BUF_PITCH0_VALUE; M6 RRG: OV0_VID_BUF_PITCH0_VALUE, p.
       2-236); chip->pitch keeps the field at its byte position. */
    const uint32_t *bufs   = &ov0->active[ATI_OV0_REG(ATI_OV0_VID_BUF0_BASE_ADRS)];
    const uint32_t  buf0   = bufs[buf_n];
    const uint32_t  buf1   = bufs[(buf_n < 4) ? buf_n + 1 : 5];
    const uint32_t  buf2   = bufs[(buf_n < 3) ? buf_n + 2 : 5];
    const uint32_t  pitch0 = OV0_ACT(ov0, ATI_OV0_VID_BUF_PITCH0) & chip->pitch;
    const uint32_t  pitch1 = OV0_ACT(ov0, ATI_OV0_VID_BUF_PITCH1) & chip->pitch;
    const int       planar = (fmt == ATI_OV0_SOURCE_YUV9) || (fmt == ATI_OV0_SOURCE_YUV12);

    if (dst_x2 <= dst_x1)
        return ATI_OV0_EMPTY;

    memset(o, 0, sizeof(*o));
    /* The window in scan pixels: x_shift undoes a doubled presentation,
       where each pixel covers two columns. Each output line's DDA row is
       the line within an interlaced field. */
    o->x         = dst_x1 + scan->x_delay;
    o->y         = scan->y;
    o->width     = (unsigned int) (dst_x2 - dst_x1);
    o->height    = UINT32_MAX; /* the svga core gates the lines */
    o->x_shift   = scan->x_shift;
    o->y_shift   = scan->interlace ? 1 : 0;
    o->hold_log2 = scan->ecp_div;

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
       active line. The guides say the chip shows blank lines below the
       active lines, and above them as set by OV0_P1_BLNK_LN_AT_TOP_M1
       (Multimedia supplement: OV0_P1_BLANK_LINES_AT_TOP; M6 RRG, p.
       2-232), which the model does not do. Addresses wrap at the video
       memory's size. */
    /* Whether chroma steps along x on the P23 fields (see below). */
    const int packed = (fmt == ATI_OV0_SOURCE_VYUY422) || (fmt == ATI_OV0_SOURCE_YVYU422);
    const int p23_x  = planar || (chip->packed_p23 && packed);

    ov0_kernels(ov0, scale, four_y, planar ? four_c : four_y, k);
    k->x_spacing_log2[0]    = (unsigned int) dsh_y;
    k->x_spacing_log2[1]    = (unsigned int) (p23_x ? dsh_c : dsh_y);
    o->kernels              = k;
    o->source.buffer.offset = scan->base + (buf0 & chip->buf_addr);
    o->source.buffer.pitch  = (buf0 & 1) ? pitch1 : pitch0;
    o->source.wrap          = 1;
    o->src_x                = p1_x0;
    o->step_x               = (gfx3d_step_t) { h_rel0_y, h_step_y, 1u << 20, p1_xe, 1 };
    o->step_y               = (gfx3d_step_t) { v_acc0_y - (four_y ? 0x300000u : 0x200000u), v_inc, 1u << 20, src_h_y - 1, 1 };
    switch (fmt) {
        case ATI_OV0_SOURCE_15BPP:
            o->source.format = GFX3D_FMT_ARGB1555;
            break;
        case ATI_OV0_SOURCE_16BPP:
            o->source.format = GFX3D_FMT_RGB565;
            break;
        case ATI_OV0_SOURCE_32BPP:
            o->source.format = GFX3D_FMT_ARGB8888;
            break;
        case ATI_OV0_SOURCE_VYUY422: /* YUY2: Y0 U Y1 V */
        case ATI_OV0_SOURCE_YVYU422: /* UYVY: U Y0 V Y1 */
            /* One Cb and one Cr per two luma pixels, sited with the even
               pixel. On the Radeon (chip->packed_p23) the pairs step on
               the P23 fields, which its guide gives for U and V in YUV (M6
               RRG: OV0_H_INC, OV0_STEP_BY, p. 2-240), counted in pairs
               from the luma origin's pair and held at P2_X_END. Its
               P23_H_ACCUM_INIT says planar modes only (p. 2-242), but the
               DDX and the 7189 driver (trace) program it for packed
               sources too. On the Rage 128 the chroma position is half
               the luma position. */
            o->source.format = (fmt == ATI_OV0_SOURCE_VYUY422) ? GFX3D_FMT_YUYV : GFX3D_FMT_UYVY;
            if (p23_x)
                o->chroma_x = (gfx3d_step_t) { h_rel0_c, h_step_c, 1u << 20, p2_xe, 1 };
            else
                o->chroma_x = (gfx3d_step_t) { h_rel0_y, h_step_y, 1u << 21, p1_xe >> 1, 1 };
            break;
        default: /* YUV9 and YUV12: the U and V planes on the P23 DDA, each held at its own end */
            o->source.format    = (fmt == ATI_OV0_SOURCE_YUV9) ? GFX3D_FMT_YUV410 : GFX3D_FMT_YUV420;
            o->chroma[0].offset = scan->base + (buf1 & chip->buf_addr);
            o->chroma[0].pitch  = (buf1 & 1) ? pitch1 : pitch0;
            o->chroma[1].offset = scan->base + (buf2 & chip->buf_addr);
            o->chroma[1].pitch  = (buf2 & 1) ? pitch1 : pitch0;
            o->planar_steps     = 1;
            o->chroma_src_x[0]  = p2_x0;
            o->chroma_src_x[1]  = p3_x0;
            o->planar_x[0]      = (gfx3d_step_t) { h_rel0_c, h_step_c, 1u << 20, p2_xe, 1 };
            o->planar_x[1]      = (gfx3d_step_t) { h_rel0_c, h_step_c, 1u << 20, p3_xe, 1 };
            o->planar_y         = (gfx3d_step_t) { v_acc0_c - (four_c ? 0x300000u : 0x200000u),
                                                   v_inc >> ((fmt == ATI_OV0_SOURCE_YUV9) ? 2 : 1), 1u << 20, src_h_c - 1, 1 };
            break;
    }
    /* RGB15 and RGB16 widen each channel as PIX_EXPAND says, the bit the
       Mach64 family's SCALE_PIX_EXPAND (Mach64 RRG-G02700:
       OVERLAY_SCALE_CNTL, p. 5-8): set, "dynamic range correct", its top
       bits repeated below it; clear, zero low bits. The Radeon's guide
       has no such bit (M6 RRG: OV0_SCALE_CNTL, p. 2-229); its widening is
       not documented, and the repeat is modeled. */
    o->widen = (!chip->pix_expand || (scale & chip->pix_expand)) ? GFX3D_WIDEN_REPEAT : GFX3D_WIDEN_ZERO;
    return ATI_OV0_SHOWN;
}
