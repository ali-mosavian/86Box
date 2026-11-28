/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Mach64 overlay and the front-end scaler that feeds it: scaled
 *          video from memory in a window of the screen, keyed against the
 *          graphics. ATI RRG-G02700 chapter 5 and PRG-215R3 chapter 8.
 */
#ifndef VIDEO_MACH64_OVERLAY_H
#define VIDEO_MACH64_OVERLAY_H

#include <stdint.h>

#include "mach64_crtc.h"

namespace Mach64 {

/* Scaler source formats, SCALER_IN of VIDEO_FORMAT. */
enum ScalerFormat : unsigned int {
    SCALER_RGB15   = 3,
    SCALER_RGB16   = 4,
    SCALER_RGB32   = 6,
    SCALER_YUV9    = 9,  /* planar, U and V a quarter of Y each way */
    SCALER_YUV12   = 10, /* planar, U and V half of Y each way */
    SCALER_VYUY422 = 11, /* bytes Y0 U Y1 V */
    SCALER_YVYU422 = 12  /* bytes U Y0 V Y1 */
};

/* A frame of the overlay as the registers describe it. */
struct OverlayFrame {
    bool     enabled = false;
    unsigned x0 = 0, y0 = 0, x1 = 0, y1 = 0; /* inclusive screen pixels */
    uint32_t offset   = 0;                   /* bytes: the source, or its Y plane */
    uint32_t offset_u = 0, offset_v = 0;
    unsigned pitch  = 0; /* pixels */
    unsigned width  = 0; /* source pixels */
    unsigned height = 0;
    unsigned format = 0;
    uint32_t h_inc = 0, v_inc = 0; /* source steps per scaler step, 4.12 */
    unsigned ecp_shift   = 0;      /* log2 of the screen pixels a scaler step covers */
    bool     h_replicate = false;
    bool     v_replicate = false;
    bool     range_expand = false; /* SCALE_PIX_EXPAND */
    bool     cool         = false; /* SCALE_Y2R_TEMP: 9300K instead of 6500K red */
    bool     signed_uv    = false;
    unsigned video_fn = 0, graphics_fn = 0, mix = 0;
    uint32_t video_key = 0, video_mask = 0, graphics_key = 0, graphics_mask = 0;
};

class Overlay {
public:
    void reset();

    /* Whether the register index belongs to the overlay or the scaler that feeds it. */
    static bool handles(unsigned int reg);

    /* scanline: where the display is, for the scaler's status; ecp_shift: log2 of the display clocks per scaler
       clock, ECP_DIV of PLL_VCLK_CNTL. */
    uint32_t read(unsigned int reg, unsigned int scanline, unsigned int ecp_shift) const;
    void     write(unsigned int reg, uint32_t value, uint32_t byte_mask);

    /* The window takes the coordinates written since, unless they are locked. */
    void verticalSync();
    /* The scaler finished the window: a single buffered scaler moves to SCALER_BUF_NEXT. */
    void frameEnded();

    OverlayFrame frame(unsigned int ecp_shift) const;

private:
    uint32_t reg(unsigned int index) const;
    uint32_t sourceLine(unsigned int scanline, unsigned int ecp_shift) const;
    bool     reading(unsigned int scanline, unsigned int ecp_shift) const;

    uint32_t regs_[0x80] = {}; /* block 1 from 1_00 */
    uint32_t window_[2]  = {}; /* OVERLAY_Y_X_START and _END as the hardware sees them */
    bool     locked_     = false;
    unsigned buffer_     = 0; /* the buffer the scaler reads */
};

/* The bytes of video memory the frame reads. */
Span OverlayBytes(const OverlayFrame &frame);

/* Draws row y of the screen's overlay over line, XRGB8888 pixels of a screen width wide, keyed against the
   graphics the display shows in vram. */
void DrawOverlayLine(const OverlayFrame &frame, const Display &display, const uint8_t *vram, uint32_t vram_mask,
                     uint32_t *line, unsigned int y, unsigned int width);

} // namespace Mach64

#endif
