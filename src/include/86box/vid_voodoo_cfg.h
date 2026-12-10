/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          3DFX Voodoo emulation: the PCI configuration space of each
 *          chip, Voodoo Graphics to Voodoo3. It holds every register's
 *          value and the bits software writes; the chip's card file
 *          decodes the BARs it holds.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_VOODOO_CFG_H
#define VIDEO_VOODOO_CFG_H

#define VOODOO_CFG_INIT_ENABLE 0x40 /* SST-1, Voodoo2 */
#define VOODOO_CFG_STATUS      0x4c /* cfgStatus: the memory-mapped status register */

typedef struct voodoo_cfg_t {
    uint8_t value[256];
    uint8_t write[256]; /* the bits of each byte that software writes */
    uint8_t live;       /* the register read through status, 0 without one */
    uint8_t pm;         /* the power management capability, 0 without one */

    uint32_t (*status)(void *priv);
    void *priv;
} voodoo_cfg_t;

/* Voodoo Graphics' or Voodoo2's space; status computes the memory-mapped status register. */
void voodoo_cfg_init_sst(voodoo_cfg_t *cfg, int voodoo2, uint32_t (*status)(void *priv), void *priv);

/* Banshee's or Voodoo3's space, on AGP or PCI, with a ROM BAR or none. */
void voodoo_cfg_init_h3(voodoo_cfg_t *cfg, int voodoo3, int agp, int rom, uint32_t (*status)(void *priv), void *priv);

/* Sets a register software cannot write, as a board straps it (the subsystem IDs). */
void voodoo_cfg_set(voodoo_cfg_t *cfg, int addr, uint32_t value);

uint32_t voodoo_cfg_dword(const voodoo_cfg_t *cfg, int addr);

/* A byte of a len-byte configuration read. */
uint8_t voodoo_cfg_read(voodoo_cfg_t *cfg, int addr, int len);

/* Writes a byte; returns whether the register changed. */
int voodoo_cfg_write(voodoo_cfg_t *cfg, int addr, uint8_t val);

/* Whether a byte places the chip in an address space: the command register, a BAR or the ROM BAR. */
int voodoo_cfg_decodes(int addr);

#endif /*VIDEO_VOODOO_CFG_H*/
