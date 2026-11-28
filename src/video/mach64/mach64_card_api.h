/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          C interface to the Mach64 card: the register file, its drawing
 *          engines and the CRTC it describes. The card knows nothing of the
 *          emulator; the device that hosts it supplies the bus, the DAC and
 *          the screen through mach64_card_host_t.
 */
#ifndef VIDEO_MACH64_CARD_API_H
#define VIDEO_MACH64_CARD_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mach64_card_t mach64_card_t;

typedef enum mach64_model_t {
    MACH64_MODEL_RAGE_PRO
} mach64_model_t;

typedef struct mach64_card_host_t {
    void *priv;

    /* CRTC scan line, 0 at the first displayed line, and whether it is in vertical blank. */
    unsigned int (*scanline)(void *priv);
    int (*vertical_blanking)(void *priv);

    /* Palette DAC by RS: 0 write index, 1 data, 2 pixel mask, 3 read index. */
    uint8_t (*dac_read)(void *priv, unsigned int rs);
    void (*dac_write)(void *priv, unsigned int rs, uint8_t val);
    int (*dac_8bit)(void *priv);
    void (*set_dac_8bit)(void *priv, int enable);
    /* The DAC as ARGB8888. */
    const uint32_t *(*palette)(void *priv);

    /* The display, or where the card decodes memory and I/O, changed. */
    void (*display_changed)(void *priv);
    void (*decoding_changed)(void *priv);

    void (*set_interrupt)(void *priv, int asserted);

    /* 3D drawing now waits in the renderer until mach64_card_synchronize. */
    void (*drawing_deferred)(void *priv);

    /* Bus mastering: allowed by the PCI command register, and dwords of guest physical memory. */
    int (*bus_master_enabled)(void *priv);
    uint32_t (*read_system)(void *priv, uint32_t addr);
    void (*write_system)(void *priv, uint32_t addr, uint32_t val);
} mach64_card_host_t;

/* The card's identity, as PCI configuration space and the BIOS see it. */
typedef struct mach64_chip_t {
    const char *name;
    uint16_t    pci_device;
    uint8_t     revision;
    int         has_aux_aperture; /* the 4 KB register aperture of BAR 2 */
    int         has_block_io;     /* relocatable I/O through BAR 1 */
    int         has_sparse_io;    /* the fixed ports (index << 10) | base */
    int         has_bus_master;
} mach64_chip_t;

/* What the accelerator CRTC shows; see Mach64::Display. */
typedef struct mach64_display_t {
    int      extended;
    int      blanked;
    unsigned bpp;
    unsigned h_total, h_disp;
    unsigned v_total, v_disp, v_sync;
    int      interlaced;
    int      double_scan;
    int      vga_full_memory; /* VGA modes scan all of video memory, not the first 256 KB */
    uint32_t start;
    uint32_t pitch;
    double   pixel_clock;
    int      low_nibble_first; /* 4 bpp: the left pixel of a byte is its low nibble */
    double   vga_clock[4]; /* Hz of VCLK0-3, which GENMO[3:2] picks in VGA modes; 0 when not programmed */
} mach64_display_t;

/* The hardware cursor's place on the screen, in pixels. */
typedef struct mach64_cursor_t {
    int      enabled;
    unsigned x, y;
    unsigned width, height;
} mach64_cursor_t;

/* The overlay window on the screen, in pixels. */
typedef struct mach64_overlay_t {
    int      enabled;
    unsigned x, y;
    unsigned width, height;
} mach64_overlay_t;

/* How the card decodes memory and ports. */
typedef struct mach64_decoding_t {
    uint32_t aperture_size;     /* bytes of each half of the linear aperture */
    int      vga_aperture;      /* the VGA window pages linear video memory and ends in the register blocks */
    uint32_t vga_read_page[2];  /* bytes of video memory at A0000h and A8000h for reads */
    uint32_t vga_write_page[2]; /* and writes */
    int      vga_dac;           /* the VGA ports reach the DAC */
    int      rom_enabled;
} mach64_decoding_t;

/* gpu: draw 3D on the host GPU when it can, else on the CPU. */
mach64_card_t *mach64_card_create(mach64_model_t model, const mach64_card_host_t *host, int gpu);
void           mach64_card_close(mach64_card_t *card);
/* Power-on state, over size bytes of video memory at vram (a power of two). */
void mach64_card_reset(mach64_card_t *card, uint8_t *vram, uint32_t size);

void mach64_card_chip(const mach64_card_t *card, mach64_chip_t *chip);
void mach64_card_display(const mach64_card_t *card, mach64_display_t *display);
void mach64_card_decoding(const mach64_card_t *card, mach64_decoding_t *decoding);
void mach64_card_cursor(mach64_card_t *card, mach64_cursor_t *cursor);
void mach64_card_overlay(const mach64_card_t *card, mach64_overlay_t *overlay);

/* An access of width bytes (1, 2 or 4) at byte offset & 3 of the dword register at index: 0x000-0x0FF is
   block 0, 0x100-0x1FF block 1. */
uint32_t mach64_card_read(mach64_card_t *card, unsigned int index, uint32_t offset, int width);
void     mach64_card_write(mach64_card_t *card, unsigned int index, uint32_t offset, uint32_t val, int width);

/* Register index of a byte in an address window, or -1 when it holds none: the fixed ports, the linear
   aperture, the top of the VGA window (offset from B0000h) and the BAR 2 aperture. */
int mach64_card_sparse_index(const mach64_card_t *card, uint16_t port);
int mach64_card_aperture_index(const mach64_card_t *card, uint32_t offset);
int mach64_card_vga_window_index(const mach64_card_t *card, uint32_t offset);
int mach64_card_aux_index(const mach64_card_t *card, uint32_t offset);

void mach64_card_aperture_moved(mach64_card_t *card, uint32_t base);

/* The ATI extended VGA registers: index at 1CEh, data at 1CFh. */
uint8_t mach64_card_ati_index(const mach64_card_t *card);
void    mach64_card_set_ati_index(mach64_card_t *card, uint8_t index);
uint8_t mach64_card_ati_read(mach64_card_t *card);
void    mach64_card_ati_write(mach64_card_t *card, uint8_t val);

/* CRTC events: a scan line began, vertical blank began. */
void mach64_card_scanline_started(mach64_card_t *card, unsigned int line);
void mach64_card_vblank_started(mach64_card_t *card);

/* Puts deferred 3D drawing into video memory: all of it, or what covers what scan-out shows (the frame and
   the cursor image and the overlay's source). The latter returns whether other drawing still waits. */
void mach64_card_synchronize(mach64_card_t *card);
int  mach64_card_synchronize_scan_out(mach64_card_t *card);

/* Draw row y of the overlay and of the hardware cursor over a scan line of XRGB8888 pixels. */
void mach64_card_draw_overlay(const mach64_card_t *card, uint32_t *line, unsigned int y, unsigned int width);
void mach64_card_draw_cursor(mach64_card_t *card, uint32_t *line, unsigned int y, unsigned int width);

#ifdef __cplusplus
}
#endif

#endif
