/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: what the Banshee's and the Voodoo 3's
 *          video-in port stores into video memory.
 *
 * Authors: Cacodemon345
 *          Ali Mosavian
 *
 *          Copyright 2026 Cacodemon345.
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_VOODOO_VIN_H
#define VIDEO_VOODOO_VIN_H

/* Stores a row the video-in port captured, count bytes, into its buffer at row_base: in rows, or in tiles of 128 bytes
   by 32 rows, the row's next 128 bytes a tile (4 KB) on. Bytes past video memory are dropped; line is the display line
   the row dirties. */
void voodoo_vin_store_row(voodoo_t *voodoo, uint32_t row_base, int tiled, const uint8_t *bytes, uint32_t count, uint32_t line);

#endif /*VIDEO_VOODOO_VIN_H*/
