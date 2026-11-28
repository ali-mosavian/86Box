/*
 *  Copyright (C) 2026  The DOSBox-X Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

#include "mach64_3d.h"

#include <string.h>

#include <algorithm>

namespace Mach64
{

namespace
{

/* Vertex registers: S, T, W, SPEC_ARGB, Z, ARGB, X_Y, then a copy of ONE_OVER_AREA, per vertex */
const unsigned int kVertexRegs = 8;
const unsigned int kVertexX_Y  = 6;

const float kSetupPixelCenter = 0.0f; /* integer coordinates are pixel centres, as in Direct3D */
const float kSpanPixelCenter  = 0.5f;
const int   kQuadraticSegment = 16; /* pixels between exact S/T values when they curve along a row */

int SignExtend(uint32_t v, unsigned int bits)
{
    const uint32_t m = 1u << (bits - 1);
    v &= (m << 1) - 1;
    return (int)((v ^ m) - m);
}

float Float(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

bool IsTrigger(unsigned int reg)
{
    return reg == ONE_OVER_AREA || reg == ONE_OVER_AREA + kVertexRegs || reg == ONE_OVER_AREA + 2 * kVertexRegs ||
           reg == ONE_OVER_AREA_UC;
}

/* Colour interpolators: S.8.12 in bits 24:4, so the 8-bit value sits in 23:16 */
double Color(uint32_t reg)
{
    return SignExtend(reg, 25) / 65536.0;
}

/* Z interpolators: S.16.12 in bits 28:0, a 16-bit depth in 27:12; the pipeline takes depth in 0-1 */
double Depth(uint32_t reg)
{
    return SignExtend(reg, 29) / (4096.0 * 65535.0);
}

/* 3D Rage S and T: bit 16 is 1/1024 of the map, so 2^26 spans it */
const double kRageTexUnit = 67108864.0;

/* Rage Pro S, T and W: 2^24 times 2^-exponent is 1 (DirectFB's programming, the only one known) */
double ProStw(uint32_t reg, unsigned int exponent)
{
    return (double)(int32_t)reg * (double)(1u << exponent) / 16777216.0;
}

/** value(u, r) = start + x_inc u + y_inc r, u and r the steps in DST_X_DIR and DST_Y_DIR from the first pixel. */
struct Linear
{
    double start = 0, x_inc = 0, y_inc = 0;

    double at(double u, double r) const
    {
        return start + x_inc * u + y_inc * r;
    }
};

/* 3D Rage S and T as forward differences: per X step S += x_inc and x_inc += x_inc2; per Y step S += y_inc,
 * y_inc += y_inc2 and x_inc += xy_inc2. */
struct Quadratic
{
    double start = 0, x_inc = 0, y_inc = 0, x_inc2 = 0, y_inc2 = 0, xy_inc2 = 0;

    double at(double u, double r) const
    {
        return start + y_inc * r + y_inc2 * r * (r - 1) / 2 + (x_inc + xy_inc2 * r) * u + x_inc2 * u * (u - 1) / 2;
    }
};

/* Scaler accumulators: signed 4.12 source pixels in bits 20:4 */
int ScalerAccumulator(uint32_t reg)
{
    return SignExtend(reg >> 4, 17);
}

/* Texture coordinate of a scaler accumulator. Linear filtering blends from the pixel under it, half a texel on;
 * half a DDA step in, float rounding cannot cross a texel edge the accumulator sits on. */
double ScalerCoord(double acc, unsigned int log2_size, bool linear)
{
    return (acc / 4096.0 + (linear ? 0.5 : 0.0) + 1.0 / 8192.0) / (double)(1u << log2_size);
}

Linear ColorPlane(const uint32_t* reg, unsigned int x_inc, unsigned int y_inc, unsigned int start)
{
    Linear l;
    l.start = Color(reg[start]);
    l.x_inc = Color(reg[x_inc]);
    l.y_inc = Color(reg[y_inc]);
    return l;
}

} // namespace

struct Engine3D::Interpolators
{
    int       x0 = 0, y0 = 0, xdir = 1, ydir = 1;
    Linear    r, g, b, a, z, sr, sg, sb;
    bool      perspective = false;
    Quadratic s, t;      /* 3D Rage, and the scaler */
    Linear    sw, tw, w; /* Rage Pro: S and T times W, and W */
    bool      scaling = false;
    int       vacc = 0, v_inc = 0; /* SCALE_VACC at the first row, and its step */

    bool curved() const
    {
        return !perspective && (s.x_inc2 != 0 || t.x_inc2 != 0);
    }

    Gfx3D::Attributes at(double x, double y) const
    {
        const double      u = (x - x0) * xdir, v = (y - y0) * ydir;
        Gfx3D::Attributes p;
        p.r   = (float)r.at(u, v);
        p.g   = (float)g.at(u, v);
        p.b   = (float)b.at(u, v);
        p.a   = (float)a.at(u, v);
        p.z   = (float)z.at(u, v);
        p.sr  = (float)sr.at(u, v);
        p.sg  = (float)sg.at(u, v);
        p.sb  = (float)sb.at(u, v);
        p.fog = p.a / 255.0f; /* fogging takes its factor from the alpha interpolator */
        if(perspective)
        {
            const double ww = w.at(u, v);
            p.w             = (float)ww;
            p.s             = (float)(ww != 0 ? sw.at(u, v) / ww : sw.at(u, v));
            p.t             = (float)(ww != 0 ? tw.at(u, v) / ww : tw.at(u, v));
        }
        else
        {
            p.s = (float)s.at(u, v);
            p.t = (float)t.at(u, v);
        }
        return p;
    }
};

Engine3D::Engine3D(const GuiEngine& gui, PaletteSource palette) : gui_(gui), palette_(std::move(palette))
{
}

Engine3D::~Engine3D() = default;

void Engine3D::setMemory(uint8_t* vram, uint32_t size, const Gfx3D::RendererFactory& make_renderer)
{
    Gfx3D::Memory mem;
    mem.base  = vram;
    mem.size  = size;
    renderer_ = make_renderer(mem);
}

void Engine3D::reset()
{
    memset(reg_, 0, sizeof(reg_));
    interp_.reset();
    span_drawable_ = false;
}

void Engine3D::synchronize()
{
    if(renderer_)
        renderer_->synchronize();
}

bool Engine3D::synchronize(uint32_t offset, uint32_t size)
{
    return renderer_ && renderer_->synchronize(offset, size);
}

bool Engine3D::deferred() const
{
    return renderer_ && renderer_->deferred();
}

bool Engine3D::fill(const Gfx3D::Fill& fill)
{
    return renderer_ && renderer_->fill(fill);
}

bool Engine3D::rage_pro() const
{
    return generation_ >= Generation::GTPro;
}

bool Engine3D::handles(unsigned int reg)
{
    return (reg >= Z_OFF_PITCH && reg <= SECONDARY_T_START) || (reg >= TEX_0_OFF && reg <= SCALE_3D_CNTL) ||
           (reg >= TEX_PALETTE_INDEX && reg <= ALPHA_FOG_START) || (reg >= VERTEX_1_S && reg <= VERTEX_2_SECONDARY_W);
}

/* Aliases: the scaler names at 7Bh-7Dh, and the Rage Pro vertex block 1ABh-1BFh that groups the three vertices
 * by attribute (S, T, W of each, then SPEC, Z, ARGB, X_Y). */
unsigned int Engine3D::canonical(unsigned int reg)
{
    switch(reg)
    {
    case S_Y_INC_ALIAS:
        return S_Y_INC;
    case RED_X_INC_ALIAS:
        return RED_X_INC;
    case GREEN_X_INC_ALIAS:
        return GREEN_X_INC;
    default:
        break;
    }
    const unsigned int grouped = 0x1ABu, by_attribute = 0x1B4u, end = 0x1C0u;
    if(reg >= grouped && reg < by_attribute)
    {
        const unsigned int i = reg - grouped;
        return VERTEX_1_S + (i / 3) * kVertexRegs + i % 3;
    }
    if(reg >= by_attribute && reg < end)
    {
        const unsigned int i = reg - by_attribute;
        return VERTEX_1_S + (i % 3) * kVertexRegs + 3 + i / 3;
    }
    return reg;
}

uint32_t Engine3D::read(unsigned int reg) const
{
    return reg_[canonical(reg)];
}

void Engine3D::write(unsigned int reg, uint32_t value, uint32_t byte_mask)
{
    uint32_t& r = reg_[canonical(reg)];
    r           = (r & ~byte_mask) | (value & byte_mask);
    if(IsTrigger(reg) && rage_pro())
        drawSetupTriangle();
}

PipelineInputs Engine3D::inputs() const
{
    PipelineInputs in;
    in.reg = [this](unsigned int r)
    {
        return handles(r) ? reg_[canonical(r)] : gui_.read(r);
    };
    in.scissors = DecodeScissors(gui_.read(SC_LEFT_RIGHT), gui_.read(SC_TOP_BOTTOM), generation_ >= Generation::GTB);
    in.rage_pro = rage_pro();
    in.palette  = palette_;
    return in;
}

/* ---- 3D Rage interpolators: drawing engine rectangles and trapezoids ---- */

void Engine3D::begin(int x, int y)
{
    span_drawable_ = renderer_ && DecodeState(inputs(), span_state_);

    Interpolators& in   = *(interp_ = std::unique_ptr<Interpolators>(new Interpolators()));
    const uint32_t cntl = gui_.read(DST_CNTL);
    in.x0               = x;
    in.y0               = y;
    in.xdir             = (cntl & DST_X_DIR) ? 1 : -1;
    in.ydir             = (cntl & DST_Y_DIR) ? 1 : -1;
    in.r                = ColorPlane(reg_, RED_X_INC, RED_Y_INC, RED_START);
    in.g                = ColorPlane(reg_, GREEN_X_INC, GREEN_Y_INC, GREEN_START);
    in.b                = ColorPlane(reg_, BLUE_X_INC, BLUE_Y_INC, BLUE_START);
    in.a                = ColorPlane(reg_, ALPHA_FOG_X_INC, ALPHA_FOG_Y_INC, ALPHA_FOG_START);
    in.z.start          = Depth(reg_[Z_START]);
    in.z.x_inc          = Depth(reg_[Z_X_INC]);
    in.z.y_inc          = Depth(reg_[Z_Y_INC]);
    in.scaling          = ((reg_[SCALE_3D_CNTL] >> SCALE_3D_FCN_SHIFT) & 3u) == SCALE_3D_FCN_SCALE;
    in.perspective      = rage_pro() && !in.scaling;
    span_state_.perspective = in.perspective;
    if(in.scaling)
    {
        /* 4.12 increments in bits 19:4; the Rage Pro's have 8 integer bits */
        const uint32_t        inc    = rage_pro() ? 0xFFFFFu : 0xFFFFu;
        const Gfx3D::Texture& tex    = span_state_.texture;
        const bool            linear = tex.mag_filter == Gfx3D::Filter::Linear;
        const double          w = (double)(1u << tex.log2_width), h = (double)(1u << tex.log2_height);
        in.vacc                      = ScalerAccumulator(reg_[SCALE_VACC]);
        in.v_inc                     = (int)((reg_[canonical(SCALE_Y_INC)] >> 4) & inc);
        in.s.start                   = ScalerCoord(ScalerAccumulator(reg_[SCALE_HACC]), tex.log2_width, linear);
        in.s.x_inc                   = ((reg_[canonical(SCALE_X_INC)] >> 4) & inc) / 4096.0 / w;
        in.t.start                   = ScalerCoord(in.vacc, tex.log2_height, linear);
        in.t.y_inc                   = in.v_inc / 4096.0 / h;
    }
    else if(in.perspective)
    {
        in.sr                  = ColorPlane(reg_, SPECULAR_RED_X_INC, SPECULAR_RED_Y_INC, SPECULAR_RED_START);
        in.sg                  = ColorPlane(reg_, SPECULAR_GREEN_X_INC, SPECULAR_GREEN_Y_INC, SPECULAR_GREEN_START);
        in.sb                  = ColorPlane(reg_, SPECULAR_BLUE_X_INC, SPECULAR_BLUE_Y_INC, SPECULAR_BLUE_START);
        const uint32_t     exp = reg_[STW_EXP];
        const unsigned int se = exp & 0x1Fu, te = (exp >> 8) & 0x1Fu, we = (exp >> 16) & 0x1Fu;
        in.sw = { ProStw(reg_[S_START], se), ProStw(reg_[S_X_INC], se), ProStw(reg_[S_Y_INC], se) };
        in.tw = { ProStw(reg_[T_START], te), ProStw(reg_[T_X_INC], te), ProStw(reg_[T_Y_INC], te) };
        in.w  = { ProStw(reg_[W_START], we), ProStw(reg_[W_X_INC], we), ProStw(reg_[W_Y_INC], we) };
    }
    else
    {
        const uint32_t start = 0x03FFFFE0u; /* S_START and T_START: 10.11 in bits 25:5 */
        in.s = { (reg_[S_START] & start) / kRageTexUnit,        SignExtend(reg_[S_XINC_START], 28) / kRageTexUnit,
                 SignExtend(reg_[S_Y_INC], 28) / kRageTexUnit,  SignExtend(reg_[S_X_INC2], 27) / kRageTexUnit,
                 SignExtend(reg_[S_Y_INC2], 27) / kRageTexUnit, SignExtend(reg_[S_XY_INC2], 27) / kRageTexUnit };
        in.t = { (reg_[T_START] & start) / kRageTexUnit,        SignExtend(reg_[T_XINC_START], 28) / kRageTexUnit,
                 SignExtend(reg_[T_Y_INC], 28) / kRageTexUnit,  SignExtend(reg_[T_X_INC2], 27) / kRageTexUnit,
                 SignExtend(reg_[T_Y_INC2], 27) / kRageTexUnit, SignExtend(reg_[T_XY_INC2], 27) / kRageTexUnit };
    }
}

/* A vertex on pixel boundaries; its attributes are those the hardware gives the pixel whose centre it would be. */
Gfx3D::Vertex Engine3D::spanVertex(float x, float y) const
{
    Gfx3D::Vertex v;
    v.x    = x;
    v.y    = y;
    v.attr = interp_->at(x - kSpanPixelCenter, y - kSpanPixelCenter);
    return v;
}

/* Each row becomes a one pixel tall quad whose edges lie half a pixel from every sample point, so coverage does
 * not depend on the renderer's fill rule. Attributes are exact at the corners; S and T that curve along the row
 * are split into short segments. */
void Engine3D::span(int y, int x0, int x1)
{
    if(!interp_)
        return;
    if(interp_->scaling) /* SCALE_VACC counts the rows drawn */
        reg_[SCALE_VACC] =
            ((uint32_t)(interp_->vacc + ((y - interp_->y0) * interp_->ydir + 1) * interp_->v_inc) << 4) & 0x1FFFF0u;
    if(!span_drawable_)
        return;
    const int step = interp_->curved() ? kQuadraticSegment : std::max(x1 - x0, 1);
    for(int a = x0; a < x1; a += step)
    {
        const int           b  = std::min(a + step, x1);
        const Gfx3D::Vertex tl = spanVertex((float)a, (float)y), tr = spanVertex((float)b, (float)y);
        const Gfx3D::Vertex bl = spanVertex((float)a, (float)(y + 1)), br = spanVertex((float)b, (float)(y + 1));
        renderer_->drawTriangle(span_state_, tl, tr, bl, kSpanPixelCenter);
        renderer_->drawTriangle(span_state_, tr, br, bl, kSpanPixelCenter);
    }
}

/* ---- Rage Pro setup engine ---- */

/* X_Y in quarter pixels; Z with the 16-bit depth in 31:16; S, T, W as floats, S and T times W with
 * TEX_ST_DIRECT; SPEC_ARGB alpha is the fog factor. */
Gfx3D::Vertex Engine3D::setupVertex(unsigned int n) const
{
    const uint32_t* r  = &reg_[VERTEX_1_S + n * kVertexRegs];
    const uint32_t  xy = r[kVertexX_Y];
    Gfx3D::Vertex   v;
    v.x = (int16_t)(xy >> 16) / 4.0f;
    v.y = (int16_t)(xy & 0xFFFFu) / 4.0f;

    float w = Float(r[2]);
    if(w == 0.0f)
        w = 1.0f;
    v.attr.w = w;
    v.attr.s = Float(r[0]);
    v.attr.t = Float(r[1]);
    if(reg_[TEX_CNTL] & TEX_ST_DIRECT)
    {
        v.attr.s /= w;
        v.attr.t /= w;
    }
    v.attr.z         = (float)(r[4] / (65536.0 * 65535.0));
    const uint32_t c = r[5], spec = r[3];
    v.attr.a   = (float)(c >> 24);
    v.attr.r   = (float)((c >> 16) & 0xFFu);
    v.attr.g   = (float)((c >> 8) & 0xFFu);
    v.attr.b   = (float)(c & 0xFFu);
    v.attr.sr  = (float)((spec >> 16) & 0xFFu);
    v.attr.sg  = (float)((spec >> 8) & 0xFFu);
    v.attr.sb  = (float)(spec & 0xFFu);
    v.attr.fog = (float)(spec >> 24) / 255.0f;
    return v;
}

void Engine3D::drawSetupTriangle()
{
    const uint32_t setup = reg_[SETUP_CNTL];
    if(!renderer_ || (setup & (DONT_START_TRI | DONT_START_ANY)))
        return;
    Gfx3D::State st;
    if(!DecodeState(inputs(), st))
        return;
    st.perspective = true;

    Gfx3D::Vertex      v[3] = { setupVertex(0), setupVertex(1), setupVertex(2) };
    const unsigned int flat = (setup >> FLAT_SHADE_SHIFT) & 3u;
    if(flat)
        for(Gfx3D::Vertex& each : v)
        {
            const Gfx3D::Attributes& c = v[flat - 1].attr;
            each.attr.r                = c.r;
            each.attr.g                = c.g;
            each.attr.b                = c.b;
            each.attr.a                = c.a;
            each.attr.sr               = c.sr;
            each.attr.sg               = c.sg;
            each.attr.sb               = c.sb;
        }
    renderer_->drawTriangle(st, v[0], v[1], v[2], kSetupPixelCenter);
}

} // namespace Mach64
