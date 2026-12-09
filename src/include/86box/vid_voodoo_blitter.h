/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation.
 *
 * Authors: Sarah Walker, <https://pcem-emulator.co.uk/>
 *
 *          Copyright 2008-2020 Sarah Walker.
 */
#ifndef VIDEO_VOODOO_BLITTER_H
#define VIDEO_VOODOO_BLITTER_H

void voodoo_v2_blit_start(voodoo_t *voodoo);
void voodoo_v2_blit_data(voodoo_t *voodoo, uint32_t data);
/* Draws the pixels of a CPU-to-screen blit's row that its data words brought and that wait for the row to end, by
   the registers as they are: before any register write but a data word, a launch among them. */
void voodoo_v2_blit_flush(voodoo_t *voodoo);
void voodoo_fastfill(voodoo_t *voodoo, voodoo_params_t *params);
/* The screen rows a FASTFILL covers, from low_y up to high_y: the clip's, turned over by fbzMode's Y origin. */
void voodoo_fastfill_rows(const voodoo_t *voodoo, const voodoo_params_t *params, int *low_y, int *high_y);
/* What a FASTFILL writes to the auxiliary buffer: zaColor's alpha to the alpha planes, else its depth. */
uint16_t voodoo_fastfill_aux(const voodoo_params_t *params);
/* The pixels a FASTFILL writes, which fbiPixelsOut counts. */
uint32_t voodoo_fastfill_pixels(const voodoo_t *voodoo, const voodoo_params_t *params);

#endif /*VIDEO_VOODOO_BLITTER_H*/
