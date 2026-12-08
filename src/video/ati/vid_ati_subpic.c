/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The DVD subpicture unit the ATI Rage 128 Pro and the Radeon
 *          share, at 540h to 588h beside the OV0 overlay (vid_ati_ov0.c):
 *          its registers, the palette behind SUBPIC_PALETTE_INDEX and
 *          SUBPIC_PALETTE_DATA, the set in force, and that set as gfx3d's
 *          subpicture, which gfx3d blends into the overlay's YUV pixels.
 *          A chip gives its fields in an ati_subpic_chip_t, latches the
 *          set in force when its scaler takes its registers, and calls
 *          ati_subpic_describe for each overlay line.
 *
 *          The unit is a 2 bpp DVD subpicture decoder with button
 *          highlight and a scaler [1]. The register names are the M6
 *          guide's [3], the only document that lays the block out; its
 *          offsets and its colour, contrast and rectangle fields are the
 *          ones the Rage 128 model took from ATI's Rage 128 DVD driver.
 *
 *          The compositor is a model of the result: it takes the nearest
 *          subpicture pixel, where the GCS lists a two-tap scaler [1] and
 *          the M6 guide a blend or replicate mode for each axis [3]; it
 *          does not run the line change (SUBPIC_LC0_OFFSET and
 *          SUBPIC_LC1_OFFSET) or the odd field.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 VR / RAGE 128 GL Graphics
 *              Controller Specifications", GCS-C04100 Rev 0.05, November
 *              1998 (the subpicture unit). Cited as "GCS: ...".
 *
 *          [2] ATI Technologies, "RAGE 128 Register Reference Supplement:
 *              Multimedia Registers", 1999. It has no page numbers; cited
 *              as "Multimedia supplement: <register>".
 *
 *          [3] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: SUBPIC_CNTL to
 *              SUBPIC_V_ACCUM_INIT (pp. 2-265 to 2-273), OV0_REG_LOAD_CNTL
 *              (p. 2-228).
 *
 * Authors: skiretic (the Rage 128 subpicture this block was taken from),
 *          Ali Mosavian.
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>
#include "vid_ati.h"

#define REG(off) ATI_SUBPIC_REG(off)

/* The display area and the highlight rectangle: x [9:0], y [25:16] [3]. */
#define COORD 0x3ff

void
ati_subpic_init(ati_subpic_t *sp, const ati_subpic_chip_t *chip)
{
    memset(sp, 0, sizeof(*sp));
    sp->chip = chip;
    for (int i = 0; i < ATI_SUBPIC_REGS; i++)
        sp->keep[i] = 0xffffffff;
    for (unsigned int i = 0; i < chip->nfields; i++)
        sp->keep[REG(chip->fields[i].off)] = chip->fields[i].mask;
}

/* Reads return the programmed value: ATI's Rage 128 DVD driver
   read-modify-writes SUBPIC_CNTL around each update, so a read that
   returned anything else would make it drop the display enable. A
   chip's strobe bits read back clear, as taken. SUBPIC_PALETTE_DATA
   reads the entry SUBPIC_PALETTE_INDEX picks. */
int
ati_subpic_read(const ati_subpic_t *sp, uint32_t off, uint32_t *val)
{
    if ((off < ATI_SUBPIC_BASE) || (off > ATI_SUBPIC_LAST))
        return 0;
    if (off == ATI_SUBPIC_PALETTE_DATA)
        *val = sp->pal[sp->regs[REG(ATI_SUBPIC_PALETTE_INDEX)] & 0xf];
    else if (off == ATI_SUBPIC_CNTL)
        *val = sp->regs[REG(ATI_SUBPIC_CNTL)] & ~sp->chip->strobe;
    else
        *val = sp->regs[REG(off)];
    return 1;
}

int
ati_subpic_write(ati_subpic_t *sp, uint32_t off, uint32_t val, uint32_t mask)
{
    uint32_t idx;

    if ((off < ATI_SUBPIC_BASE) || (off > ATI_SUBPIC_LAST))
        return 0;
    idx           = REG(off);
    sp->regs[idx] = (sp->regs[idx] & ~mask) | (val & mask & sp->keep[idx]);
    if (off == ATI_SUBPIC_PALETTE_DATA)
        sp->pal[sp->regs[REG(ATI_SUBPIC_PALETTE_INDEX)] & 0xf] = sp->regs[idx];
    return 1;
}

/* The registers and the palette go into force together. The scaler's
   registers and the subpicture's are taken at the vertical blank
   ([2]: OV0_REG_LOAD_CNTL; [3]: OV0_REG_LOAD_CNTL, p. 2-228), and ATI's
   Rage 128 driver rewrites the pixel data pointer and flips its double
   buffer mid-frame, so reading the registers live on each line would
   tear the subtitle. */
void
ati_subpic_latch(ati_subpic_t *sp)
{
    memcpy(sp->active, sp->regs, sizeof(sp->active));
    memcpy(sp->apal, sp->pal, sizeof(sp->apal));
}

/* A palette entry as gfx3d takes it: Y [23:16], Cb [15:8], Cr [7:0]. */
static uint32_t
subpic_entry(const ati_subpic_chip_t *chip, uint32_t e)
{
    if (!chip->cb_low)
        return e;
    return (e & 0xffff0000) | ((e & 0xff) << 8) | ((e >> 8) & 0xff);
}

/* The set in force as gfx3d's subpicture, its pixel data at video memory
   offset base plus the buffer's offset; none while SUBPIC_ON is clear or
   the pitch is 0.
   - Pixels are 2 bpp, least significant pair first: pixel n of a byte is
     bits [2n+1:2n]. This order decodes a captured Rage 128 subtitle
     correctly; most significant first decodes solid menu rectangles the
     same way but garbles text.
   - The buffer offset points at the display area's first row, not at row
     0: the Rage 128 driver's buffer holds exactly the display area's rows
     and other data follows it.
   - The steps and starts are 16.16 fixed point ([3] gives them as
     integer and fraction fields at [19:16] or [26:16] and [15:4]).
   - Pixel class n (background, pattern, emphasis 1 and 2) takes the
     palette entry at bits [19+4n:16+4n] of SUBPIC_DEFCOLCON and the
     contrast at [3+4n:4n] [3], 0 to 15 a linear blend from the video to
     the entry; inside the button highlight SUBPIC_BTN_HLI_COLCON stands
     in for it. */
void
ati_subpic_describe(const ati_subpic_t *sp, uint32_t base, gfx3d_subpicture_t *out)
{
    const ati_subpic_chip_t *chip  = sp->chip;
    const uint32_t          *r     = sp->active;
    const uint32_t           cntl  = r[REG(ATI_SUBPIC_CNTL)];
    const uint32_t           pitch = r[REG(ATI_SUBPIC_PITCH)] & chip->pitch;
    const uint32_t           start = r[REG(ATI_SUBPIC_Y_X_START)];
    const uint32_t           end   = r[REG(ATI_SUBPIC_Y_X_END)];

    memset(out, 0, sizeof(*out));
    if (!(cntl & ATI_SUBPIC_ON) || !pitch)
        return;
    out->enable         = 1;
    out->pixels.offset  = base + r[REG((cntl & chip->buf_select) ? ATI_SUBPIC_BUF1_OFFSET : ATI_SUBPIC_BUF0_OFFSET)];
    out->pixels.pitch   = pitch;
    out->wrap           = 1;
    out->x_phase        = r[REG(ATI_SUBPIC_H_ACCUM_INIT)];
    out->x_step         = r[REG(ATI_SUBPIC_H_INC)];
    out->y_phase        = r[REG(ATI_SUBPIC_V_ACCUM_INIT)];
    out->y_step         = r[REG(ATI_SUBPIC_V_INC)];
    out->left           = (int) (start & COORD);
    out->top            = (int) ((start >> 16) & COORD);
    out->right          = (int) (end & COORD);
    out->bottom         = (int) ((end >> 16) & COORD);
    out->color_contrast = r[REG(ATI_SUBPIC_DEFCOLCON)];
    if (!chip->hli_on || (cntl & chip->hli_on)) {
        const uint32_t hls = r[REG(ATI_SUBPIC_BTN_HLI_Y_X_START)];
        const uint32_t hle = r[REG(ATI_SUBPIC_BTN_HLI_Y_X_END)];

        out->highlight = r[REG(ATI_SUBPIC_BTN_HLI_COLCON)];
        out->hl_left   = (int) (hls & COORD);
        out->hl_top    = (int) ((hls >> 16) & COORD);
        out->hl_right  = (int) (hle & COORD);
        out->hl_bottom = (int) ((hle >> 16) & COORD);
    }
    for (int i = 0; i < 16; i++)
        out->palette[i] = subpic_entry(chip, sp->apal[i]);
}
