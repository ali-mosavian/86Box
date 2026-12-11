/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the card test's stand-ins for the 86Box services keep.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef TESTS_VID_ATI_MACH64_CARD_HOST_H
#define TESTS_VID_ATI_MACH64_CARD_HOST_H

typedef struct card_host_t {
    const device_t *board;    /* the board being made, whose config answers */
    char            rom[256]; /* the ROM image init asked for */
    int             rom_size;
    char            nvr[256];                       /* the NVR file init asked for */
    int             svga_dac_cursor;                /* svga_init was given no CRTC cursor */
    uint32_t        io_ports[8];                    /* the ports given handlers outside the card's own */
    uint8_t (*io_in[8])(uint16_t port, void *priv); /* and their byte handlers */
    void (*io_out[8])(uint16_t port, uint8_t val, void *priv);
    void       *io_priv[8];
    int         io_count;
    int         ddc_bus;       /* what the DDC bus's handle points at */
    int         ddc_sets;      /* the times the card drove the DDC bus */
    uint8_t     svga_in;       /* what the VGA core answers */
    uint16_t    svga_out_addr; /* the last write the card passed to it */
    uint8_t     svga_out_val;
    int         inta;           /* the card's PCI interrupt line */
    int         vga_ports;      /* the VGA's ports at 3C0h are the card's */
    int         recalcs;        /* the times the VGA core recalculated the timings */
    int         render_threads; /* the board's render_threads; 0: its default */
    int         memory;         /* the board's memory in MB; 0: its default */
    const char *bios;           /* the board's bios_ver; NULL: its default */
    int         agp_plain;      /* bus memory is plain, as agp_shift bytes on in it */
    uint32_t    agp_shift;
    uint8_t     system_memory[0x10000]; /* what the bus master reads and writes, from bus address 0 */
} card_host_t;

extern card_host_t card_host;

#endif /*TESTS_VID_ATI_MACH64_CARD_HOST_H*/
