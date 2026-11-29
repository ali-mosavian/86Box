/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Mach64 overlay and front-end scaler. Not modelled, for want of a
 *          description: the Rage Pro's SCALER_COLOUR_CNTL, SCALER_H_COEFF0-4
 *          peaking filter, OVERLAY_EXCLUSIVE_* and SCALE_GAMMA_SEL.
 */
#include <algorithm>
#include <iterator>

#include "mach64_overlay.h"

#include "mach64_regs.h"

namespace Mach64 {

namespace {

const unsigned kMaxWidth = 2048;

uint32_t
LoadPixel(const uint8_t *vram, uint32_t mask, uint32_t addr, unsigned bytes)
{
    uint32_t v = 0;

    for (unsigned i = 0; i < bytes; i++)
        v |= (uint32_t) vram[(addr + i) & mask] << (8 * i);
    return v;
}

/* A component of bits wide at its top bits; dynamic range correction repeats its top bits below it, else zero. */
unsigned
Expand(uint32_t value, unsigned bits, bool range)
{
    unsigned v = (value & ((1u << bits) - 1u)) << (8 - bits);

    return range ? v | (v >> bits) : v;
}

/* RGB sources go through the scaler as 565 or 1555, a888 too (PRG-215R3 table 8-1). */
uint32_t
UnpackRgb(uint32_t p, unsigned format, bool range)
{
    unsigned r, g, b;

    switch (format) {
        case SCALER_RGB15:
            r = Expand(p >> 10, 5, range);
            g = Expand(p >> 5, 5, range);
            b = Expand(p, 5, range);
            break;
        case SCALER_RGB16:
            r = Expand(p >> 11, 5, range);
            g = Expand(p >> 5, 6, range);
            b = Expand(p, 5, range);
            break;
        default:
            r = Expand(p >> 19, 5, range);
            g = Expand(p >> 10, 6, range);
            b = Expand(p >> 3, 5, range);
            break;
    }
    return (r << 16) | (g << 8) | b;
}

int
Clamp8(int v)
{
    return std::min(255, std::max(0, v));
}

/* CCIR-601 YUV to RGB at a red colour temperature of 9300K, or 6500K (PRG-215R3 8.4.5). */
uint32_t
YuvToRgb(int y, int u, int v, bool cool)
{
    const int y9 = 9 * y;
    const int r  = cool ? (2 * y9 + 25 * v - 3488) / 16 : (y9 + 25 * v - 3344) / 8;
    const int g  = (8 * y9 - 52 * v - 25 * u + 8704) / 64;
    const int b  = (y9 + 16 * u - 2192) / 8;

    return ((uint32_t) Clamp8(r) << 16) | ((uint32_t) Clamp8(g) << 8) | (uint32_t) Clamp8(b);
}

/* The blender's 5-bit alpha from an accumulator's top fraction bits; a next fetch two or more ahead blends
   50-50 (PRG-215R3 8.4.4). */
unsigned
Alpha(uint32_t acc, uint32_t next_acc)
{
    if ((next_acc >> 12) >= (acc >> 12) + 2)
        return 16;
    return (acc >> 7) & 31u;
}

unsigned
Blend(unsigned a, unsigned b, unsigned alpha)
{
    return (a * (32 - alpha) + b * alpha + 16) >> 5;
}

/* Subsampling of the chroma: log2 of the luma pixels and lines a U and V cover. */
unsigned
ChromaShiftX(unsigned format)
{
    return format == SCALER_YUV9 ? 2 : 1;
}

unsigned
ChromaShiftY(unsigned format)
{
    switch (format) {
        case SCALER_YUV9:
            return 2;
        case SCALER_YUV12:
            return 1;
        default:
            return 0;
    }
}

bool
IsYuv(unsigned format)
{
    return format >= SCALER_YUV9 && format <= SCALER_YVYU422;
}

unsigned
SourceBytes(unsigned format)
{
    switch (format) {
        case SCALER_RGB32:
            return 4;
        case SCALER_YUV9:
        case SCALER_YUV12:
            return 1;
        default:
            return 2;
    }
}

/* One line of a YUV source: luma per pixel, chroma per subsampled pixel. */
struct YuvLine {
    uint8_t y[kMaxWidth], u[kMaxWidth], v[kMaxWidth];
};

void
ReadYuvLine(const OverlayFrame &f, const uint8_t *vram, uint32_t mask, unsigned line, unsigned chroma_line,
            YuvLine &out)
{
    const unsigned w  = std::min(f.width, kMaxWidth);
    const unsigned cw = (w + (1u << ChromaShiftX(f.format)) - 1) >> ChromaShiftX(f.format);

    if (f.format == SCALER_VYUY422 || f.format == SCALER_YVYU422) {
        const uint32_t row = f.offset + line * f.pitch * 2;
        const unsigned yb  = f.format == SCALER_VYUY422 ? 0 : 1;
        const unsigned cb  = 1 - yb;

        for (unsigned x = 0; x < w; x++)
            out.y[x] = vram[(row + 2 * x + yb) & mask];
        for (unsigned c = 0; c < cw; c++) {
            out.u[c] = vram[(row + 4 * c + cb) & mask];
            out.v[c] = vram[(row + 4 * c + cb + 2) & mask];
        }
        return;
    }
    const unsigned cpitch = f.pitch >> ChromaShiftX(f.format);

    for (unsigned x = 0; x < w; x++)
        out.y[x] = vram[(f.offset + line * f.pitch + x) & mask];
    for (unsigned c = 0; c < cw; c++) {
        out.u[c] = vram[(f.offset_u + chroma_line * cpitch + c) & mask];
        out.v[c] = vram[(f.offset_v + chroma_line * cpitch + c) & mask];
    }
}

void
BlendYuvLines(YuvLine &a, const YuvLine &b, unsigned w, unsigned cw, unsigned y_alpha, unsigned c_alpha)
{
    for (unsigned x = 0; x < w; x++)
        a.y[x] = Blend(a.y[x], b.y[x], y_alpha);
    for (unsigned c = 0; c < cw; c++) {
        a.u[c] = Blend(a.u[c], b.u[c], c_alpha);
        a.v[c] = Blend(a.v[c], b.v[c], c_alpha);
    }
}

/* Source line of an accumulator, the last one past the end (RRG-G02700 5-12). */
unsigned
LineOf(uint32_t acc, unsigned count)
{
    return std::min(acc >> 12, count ? count - 1 : 0);
}

/* The scaler's output across the window for screen row y, before keying. */
void
ScaleLine(const OverlayFrame &f, const uint8_t *vram, uint32_t mask, unsigned y, uint32_t *out, unsigned count)
{
    const uint32_t v_acc  = (y - f.y0) * f.v_inc;
    const uint32_t v_next = v_acc + f.v_inc;
    const unsigned w      = std::min(f.width, kMaxWidth);
    const unsigned step   = 1u << f.ecp_shift;

    if (!IsYuv(f.format)) {
        const unsigned bytes = SourceBytes(f.format);
        const uint32_t row   = f.offset + LineOf(v_acc, f.height) * f.pitch * bytes;

        for (unsigned i = 0; i < count; i++) {
            const uint32_t x = LineOf((i / step) * f.h_inc, w);
            out[i]           = UnpackRgb(LoadPixel(vram, mask, row + x * bytes, bytes), f.format, f.range_expand);
        }
        return;
    }

    const unsigned cx = ChromaShiftX(f.format), cy = ChromaShiftY(f.format);
    const unsigned cw = (w + (1u << cx) - 1) >> cx, ch = (f.height + (1u << cy) - 1) >> cy;
    YuvLine        cur, next;

    ReadYuvLine(f, vram, mask, LineOf(v_acc, f.height), LineOf(v_acc >> cy, ch), cur);
    if (!f.v_replicate) {
        ReadYuvLine(f, vram, mask, LineOf(v_next, f.height), LineOf(v_next >> cy, ch), next);
        BlendYuvLines(cur, next, w, cw, Alpha(v_acc, v_next), Alpha(v_acc >> cy, v_next >> cy));
    }
    for (unsigned i = 0; i < count; i += step) {
        const uint32_t h_acc  = (i / step) * f.h_inc;
        const uint32_t h_next = h_acc + f.h_inc;
        const unsigned x = LineOf(h_acc, w);
        const unsigned c = LineOf(h_acc >> cx, cw), cn = std::min(c + 1, cw - 1);
        unsigned       luma = cur.y[x], u = cur.u[c], v = cur.v[c];

        if (!f.h_replicate) {
            luma = Blend(luma, cur.y[std::min(x + 1, w - 1)], Alpha(h_acc, h_next));
            u    = Blend(u, cur.u[cn], Alpha(h_acc >> cx, h_next >> cx));
            v    = Blend(v, cur.v[cn], Alpha(h_acc >> cx, h_next >> cx));
        }
        if (f.signed_uv) {
            u ^= 0x80u;
            v ^= 0x80u;
        }
        const uint32_t rgb = YuvToRgb(luma, u, v, f.cool);
        for (unsigned j = i; j < std::min(i + step, count); j++)
            out[j] = rgb;
    }
}

/* The graphics pixel under the overlay, as the display stores it. */
uint32_t
GraphicsPixel(const Display &d, const uint8_t *vram, uint32_t mask, unsigned x, unsigned y)
{
    const uint32_t row = d.start + y * d.pitch;

    if (!d.extended)
        return 0;
    switch (d.bpp) {
        case 4:
            return (vram[(row + x / 2) & mask] >> ((x & 1) ? 0 : 4)) & 15u;
        case 8:
            return vram[(row + x) & mask];
        case 15:
        case 16:
            return LoadPixel(vram, mask, row + 2 * x, 2);
        case 24:
            return LoadPixel(vram, mask, row + 3 * x, 3);
        default:
            return LoadPixel(vram, mask, row + 4 * x, 4) & 0xFFFFFFu;
    }
}

/* VIDEO_KEY_FN and GRAPHICS_KEY_FN: false, true, not equal, equal under the mask (RRG-G02700 5-3). */
bool
Keyed(unsigned fn, uint32_t pixel, uint32_t key, uint32_t mask)
{
    const bool equal = ((pixel ^ key) & mask & 0xFFFFFFu) == 0;

    switch (fn) {
        case 1:
            return true;
        case 4:
            return !equal;
        case 5:
            return equal;
        default:
            return false;
    }
}

/* OVERLAY_CMP_MIX: the function of the graphics and video comparisons that shows video. */
bool
ShowsVideo(unsigned mix, bool gr, bool vid)
{
    switch (mix & 15u) {
        case 0x0:
            return gr;
        case 0x1:
            return false;
        case 0x2:
            return true;
        case 0x3:
            return !gr;
        case 0x4:
            return !vid;
        case 0x5:
            return vid != gr;
        case 0x6:
            return !gr != vid;
        case 0x7:
            return vid;
        case 0x8:
            return !gr || !vid;
        case 0x9:
            return gr || !vid;
        case 0xA:
            return !gr || vid;
        case 0xB:
            return gr || vid;
        case 0xC:
            return gr && vid;
        case 0xD:
            return !gr && vid;
        case 0xE:
            return gr && !vid;
        default:
            return !gr && !vid;
    }
}

} // namespace

void
Overlay::reset()
{
    std::fill(std::begin(regs_), std::end(regs_), 0u);
    window_[0] = window_[1] = 0;
    locked_                 = false;
    buffer_                 = 0;
}

bool
Overlay::handles(unsigned int reg)
{
    return (reg >= OVERLAY_Y_X_START && reg <= TRIG_CNTL) || reg == OVERLAY_EXCLUSIVE_HORZ ||
           reg == OVERLAY_EXCLUSIVE_VERT || (reg >= SCALER_COLOUR_CNTL && reg <= SCALER_H_COEFF4) ||
           (reg >= SCALER_BUF0_OFFSET_U && reg <= SCALER_BUF1_OFFSET_V);
}

uint32_t
Overlay::reg(unsigned int index) const
{
    return regs_[(index - OVERLAY_Y_X_START) & 0x7Fu];
}

uint32_t
Overlay::read(unsigned int index, unsigned int scanline, unsigned int ecp_shift) const
{
    switch (index) {
        case OVERLAY_SCALE_CNTL:
            return reg(index) & ~SCALE_BANDWIDTH; /* the scaler keeps up */
        case SCALER_THRESHOLD:
            return (reg(index) & ~SCALER_SOURCE_LINE_MASK) | sourceLine(scanline, ecp_shift);
        case TRIG_CNTL:
            return (reg(index) & CAPTURE_EN) | (buffer_ ? OVL_CUR_BUF : 0u) |
                   (reading(scanline, ecp_shift) ? OVL_BUF_STATUS : 0u);
        default:
            return reg(index);
    }
}

void
Overlay::write(unsigned int index, uint32_t value, uint32_t byte_mask)
{
    uint32_t &r = regs_[(index - OVERLAY_Y_X_START) & 0x7Fu];

    r = (r & ~byte_mask) | (value & byte_mask);
    if ((index == OVERLAY_Y_X_START || index == OVERLAY_Y_X_END) && (byte_mask & OVERLAY_Y_X_LOCK))
        locked_ = (value & OVERLAY_Y_X_LOCK) != 0;
}

void
Overlay::verticalSync()
{
    if (!locked_) {
        window_[0] = reg(OVERLAY_Y_X_START);
        window_[1] = reg(OVERLAY_Y_X_END);
    }
}

void
Overlay::frameEnded()
{
    if (!(reg(CAPTURE_CONFIG) & SCALER_BUF_MODE))
        buffer_ = (reg(CAPTURE_CONFIG) & SCALER_BUF_NEXT) ? 1 : 0;
}

OverlayFrame
Overlay::frame(unsigned int ecp_shift) const
{
    const uint32_t cntl = reg(OVERLAY_SCALE_CNTL);
    const uint32_t key  = reg(OVERLAY_KEY_CNTL);
    const uint32_t inc  = reg(OVERLAY_SCALE_INC);
    const uint32_t hw   = reg(SCALER_HEIGHT_WIDTH);
    OverlayFrame   f;

    f.enabled       = (cntl & (OVERLAY_EN | SCALE_EN)) == (OVERLAY_EN | SCALE_EN);
    f.x0            = (window_[0] >> 16) & 0x7FFu;
    f.y0            = window_[0] & 0x7FFu;
    f.x1            = (window_[1] >> 16) & 0x7FFu;
    f.y1            = window_[1] & 0x7FFu;
    f.offset        = reg(buffer_ ? SCALER_BUF1_OFFSET : SCALER_BUF0_OFFSET) & 0xFFFFFFu;
    f.offset_u      = reg(buffer_ ? SCALER_BUF1_OFFSET_U : SCALER_BUF0_OFFSET_U) & 0xFFFFFFu;
    f.offset_v      = reg(buffer_ ? SCALER_BUF1_OFFSET_V : SCALER_BUF0_OFFSET_V) & 0xFFFFFFu;
    f.pitch         = reg(SCALER_BUF_PITCH) & 0xFFFu;
    f.width         = (hw >> 16) & 0x3FFu;
    f.height        = hw & 0x3FFu;
    f.format        = (reg(VIDEO_FORMAT) >> SCALER_IN_SHIFT) & 15u;
    f.h_inc         = inc >> 16;
    f.v_inc         = inc & 0xFFFFu;
    f.ecp_shift     = ecp_shift;
    f.h_replicate   = !IsYuv(f.format) || (cntl & SCALE_HORZ_MODE);
    f.v_replicate   = !IsYuv(f.format) || (cntl & SCALE_VERT_MODE);
    f.range_expand  = (cntl & SCALE_PIX_EXPAND) != 0;
    f.cool          = (cntl & SCALE_Y2R_TEMP) != 0;
    f.signed_uv     = (cntl & SCALE_SIGNED_UV) != 0;
    f.video_fn      = key & 7u;
    f.graphics_fn   = (key >> 4) & 7u;
    f.mix           = (key >> 8) & 15u;
    f.video_key     = reg(OVERLAY_VIDEO_KEY_CLR);
    f.video_mask    = reg(OVERLAY_VIDEO_KEY_MSK);
    f.graphics_key  = reg(OVERLAY_GRAPHICS_KEY_CLR);
    f.graphics_mask = reg(OVERLAY_GRAPHICS_KEY_MSK);
    if (!f.width || !f.height || f.x1 < f.x0 || f.y1 < f.y0 || !(f.format == SCALER_RGB15 || f.format == SCALER_RGB16 ||
                                                               f.format == SCALER_RGB32 || IsYuv(f.format)))
        f.enabled = false;
    return f;
}

/* SCALER_SOURCE_LINE counts down from the last source line to 0 as the scaler reads the window. */
uint32_t
Overlay::sourceLine(unsigned int scanline, unsigned int ecp_shift) const
{
    const OverlayFrame f = frame(ecp_shift);

    if (!f.height)
        return 0;
    if (scanline < f.y0)
        return f.height - 1;
    if (scanline > f.y1)
        return 0;
    return f.height - 1 - LineOf((scanline - f.y0) * f.v_inc, f.height);
}

bool
Overlay::reading(unsigned int scanline, unsigned int ecp_shift) const
{
    const OverlayFrame f = frame(ecp_shift);

    return f.enabled && scanline >= f.y0 && scanline <= f.y1;
}

Span
OverlayBytes(const OverlayFrame &frame)
{
    Span span;

    if (!frame.enabled)
        return span;
    span.offset = frame.offset;
    span.size   = frame.pitch * SourceBytes(frame.format) * frame.height;
    if (ChromaShiftY(frame.format)) {
        const uint32_t end = std::max({ frame.offset + span.size, frame.offset_u + span.size, frame.offset_v + span.size });

        span.offset = std::min({ frame.offset, frame.offset_u, frame.offset_v });
        span.size   = end - span.offset;
    }
    return span;
}

void
DrawOverlayLine(const OverlayFrame &frame, const Display &display, const uint8_t *vram, uint32_t vram_mask,
                uint32_t *line, unsigned int y, unsigned int width)
{
    if (!frame.enabled || y < frame.y0 || y > frame.y1 || frame.x0 >= width)
        return;
    const unsigned count = std::min({ frame.x1, width - 1, frame.x0 + kMaxWidth - 1 }) - frame.x0 + 1;
    uint32_t       video[kMaxWidth];

    ScaleLine(frame, vram, vram_mask, y, video, count);
    for (unsigned i = 0; i < count; i++) {
        const unsigned x   = frame.x0 + i;
        const bool     vid = Keyed(frame.video_fn, video[i], frame.video_key, frame.video_mask);
        const bool     gr  = Keyed(frame.graphics_fn, GraphicsPixel(display, vram, vram_mask, x, y), frame.graphics_key,
                                   frame.graphics_mask);

        if (ShowsVideo(frame.mix, gr, vid))
            line[x] = video[i];
    }
}

} // namespace Mach64
