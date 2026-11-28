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

/* Register masks, resets, method processing and the colour pipeline follow envytools (hwtest/pgraph_state.cc,
 * hwtest/pgraph_mthd.cc, nvhw/pgraph.c, nvhw/pgraph_xy3.c). */

#include "nv3_pgraph.h"

namespace Nv3 {

namespace {

    const uint32_t CTX_SWITCH_MASK = 0x3FF3F71Fu;
    const uint32_t NOTIFY_PENDING  = 1u << 16;

    uint32_t WriteMask(uint32_t r, bool zx)
    {
        if (r >= PGRAPH_CTX_CACHE && r < PGRAPH_CTX_CACHE + 0x20)
            return CTX_SWITCH_MASK;
        if (r >= PGRAPH_VTX_X && r < PGRAPH_X_MISC)
            return 0xFFFFFFFFu;
        if (r >= PGRAPH_VTX_Z && r < PGRAPH_TLV_XY)
            return 0xFFFFFFu;
        if (r >= PGRAPH_SURF_OFFSET && r < PGRAPH_SURF_OFFSET + 0x10)
            return zx ? 0x7FFFF0u : 0x3FFFF0u;
        if (r >= PGRAPH_SURF_PITCH && r < PGRAPH_SURF_PITCH + 0x10)
            return 0x1FF0u;
        if (r >= PGRAPH_CLIPRECT_MIN0 && r < PGRAPH_CLIPRECT_CTRL)
            return 0xFFFFFFFFu;
        switch (r) {
            case PGRAPH_DEBUG_0:
                return 0x13311110u;
            case PGRAPH_DEBUG_1:
                return 0x10113301u;
            case PGRAPH_DEBUG_2:
                return 0x1133F111u;
            case PGRAPH_DEBUG_3:
                return 0x1173FF31u;
            case PGRAPH_INTR_EN:
                return 0x11111111u;
            case PGRAPH_INVALID_EN:
                return 0x00011111u;
            case PGRAPH_CTX_SWITCH:
                return CTX_SWITCH_MASK;
            case PGRAPH_CTX_CONTROL:
                return 0x11010003u;
            case PGRAPH_CTX_USER:
                return 0x7F1FE000u;
            case PGRAPH_X_MISC:
            case PGRAPH_Y_MISC:
                return 0x300000FFu;
            case PGRAPH_MISC24_0:
            case PGRAPH_MISC24_1:
                return 0xFFFFFFu;
            case PGRAPH_XY_MISC_0:
                return 0xF013FFFFu;
            case PGRAPH_XY_MISC_1:
            case PGRAPH_XY_MISC_1 + 4:
                return 0x0F177331u;
            case PGRAPH_XY_MISC_3:
                return 0x7F7F1111u;
            case PGRAPH_ICLIP_XMAX:
            case PGRAPH_ICLIP_YMAX:
            case PGRAPH_UCLIP_XMIN:
            case PGRAPH_UCLIP_YMIN:
            case PGRAPH_UCLIP_XMAX:
            case PGRAPH_UCLIP_YMAX:
            case PGRAPH_OCLIP_XMIN:
            case PGRAPH_OCLIP_YMIN:
            case PGRAPH_OCLIP_XMAX:
            case PGRAPH_OCLIP_YMAX:
                return 0x3FFFFu;
            case PGRAPH_SRC_CANVAS_MIN:
            case PGRAPH_SRC_CANVAS_MAX:
            case PGRAPH_DST_CANVAS_MIN:
            case PGRAPH_DST_CANVAS_MAX:
                return zx ? 0x7FFF07FFu : 0x3FFF07FFu;
            case PGRAPH_TLV_Z:
                return 0xFFFFu;
            case PGRAPH_PATT_MONO_RGB0:
            case PGRAPH_PATT_MONO_RGB1:
                return 0x3FFFFFFFu;
            case PGRAPH_PATT_MONO_A0:
            case PGRAPH_PATT_MONO_A1:
            case PGRAPH_ROP:
                return 0xFFu;
            case PGRAPH_PATTERN_SHAPE:
                return 0x3u;
            case PGRAPH_BITMAP_COLOR_0:
            case PGRAPH_CHROMA:
                return 0x7FFFFFFFu;
            case PGRAPH_BETA:
                return 0x7F800000u;
            case PGRAPH_D3D0_CONFIG:
                return 0xF77FBDF3u;
            case PGRAPH_CTX_SWITCH_B:
            case PGRAPH_CTX_SWITCH_I:
            case PGRAPH_DMA_INST:
                return 0xFFFFu;
            case PGRAPH_NOTIFY:
                return 0x00F1FFFFu;
            case PGRAPH_CTX_SWITCH_C:
                return 0x1FFFFu;
            case PGRAPH_CLIPRECT_CTRL:
                return 0x113u;
            case PGRAPH_FIFO:
                return 0x1u;
            case PGRAPH_SURF_FORMAT:
                return 0x7777u;
            case PGRAPH_STATUS:
            case PGRAPH_TRAPPED_ADDR:
            case PGRAPH_TRAPPED_DATA:
            case PGRAPH_TRAPPED_INST:
                return 0;
            case PGRAPH_D3D0_ALPHA:
                return 0xFFFu;
            case PGRAPH_DMA_INTR_EN:
                return 0x11111u;
            case PGRAPH_DMA_FLAGS:
                return 0x03010FFFu;
            case PGRAPH_DMA_PTE:
                return 0xFFFFF003u;
            case PGRAPH_DMA_PTE_TAG:
                return 0xFFFFF000u;
            case PGRAPH_M2MF_LINE_COUNT:
                return 0x7FFu;
            case PGRAPH_DMA_LIN_LIMIT:
                return 0x3FFFFFu;
            case PGRAPH_M2MF_FORMAT:
                return 0x707u;
            default:
                return 0xFFFFFFFFu;
        }
    }

} // namespace

void
Pgraph::reset()
{
    for (uint32_t &r : regs_)
        r = 0;
    reg(PGRAPH_FIFO)       = 1;
    reg(PGRAPH_D3D0_ALPHA) = 0x800;
    for (unsigned int i = 0; i < 4; i++)
        reg(PGRAPH_XY_CLIP + 4 * i) = 0x55555555u;
    orig_ctx_   = 0;
    poly_count_ = 0;
    color0_raw_ = 0;
    image_      = Image();
    deadline_ = 0;
    busy_units_ = 0;
    completion_count_ = 0;
}

void
Pgraph::resetState()
{
    reg(PGRAPH_BITMAP_COLOR_0) &= 0x3FFFFFFFu;
    reg(PGRAPH_DMA_INTR_EN) = 0;
    reg(PGRAPH_XY_MISC_0) &= 0x100000u;
    reg(PGRAPH_XY_MISC_1) &= 0x0F000000u;
    reg(PGRAPH_XY_MISC_1 + 4) &= 0x0F000000u;
    reg(PGRAPH_XY_MISC_3) &= ~0x1100u;
    reg(PGRAPH_X_MISC) &= 0x30000000u;
    reg(PGRAPH_Y_MISC) &= 0x30000000u;
    for (unsigned int i = 0; i < 4; i++) {
        reg(PGRAPH_SURF_OFFSET + 4 * i) = 0;
        reg(PGRAPH_XY_CLIP + 4 * i)     = 0x55555555u;
    }
    reg(PGRAPH_D3D0_CONFIG) = 0;
    reg(PGRAPH_MISC24_0)    = 0;
    reg(PGRAPH_MISC24_1)    = 0;
    reg(PGRAPH_VALID)       = 0;
    image_                  = Image();
}

void
Pgraph::volatileReset()
{
    reg(PGRAPH_XY_MISC_0) = 0;
    reg(PGRAPH_BITMAP_COLOR_0) &= 0x3FFFFFFFu;
    reg(PGRAPH_XY_MISC_1) &= ~0x001440FFu;
    reg(PGRAPH_XY_MISC_1 + 4) &= ~0x001440FEu;
    reg(PGRAPH_D3D0_ALPHA) = 0x800;
    reg(PGRAPH_MISC32_0) &= 0x00FF00FFu;
    reg(PGRAPH_XY_MISC_3) &= ~0x11u;
    reg(PGRAPH_X_MISC) = 0;
    reg(PGRAPH_Y_MISC) = 0;
    reg(PGRAPH_VALID) &= 0xF0000000u;
    for (unsigned int i = 0; i < 4; i++)
        reg(PGRAPH_XY_CLIP + 4 * i) = 0x55555555u;
}

uint32_t
Pgraph::read(uint32_t r) const
{
    r &= 0x1FFCu;
    if (r == PGRAPH_STATUS)
        return busy_units_ | (completion_count_ ? PGRAPH_STATUS_NOTIFY : 0u);
    return reg(r);
}

void
Pgraph::write(uint32_t r, uint32_t value)
{
    r &= 0x1FFCu;
    switch (r) {
        case PGRAPH_INTR:
        case PGRAPH_INVALID:
        case PGRAPH_DMA_INTR:
            reg(r) &= ~value;
            return;
        case PGRAPH_DEBUG_0:
            if (value & 1u)
                resetState();
            break;
        case PGRAPH_DEBUG_1:
            if (value & 0x10u)
                reg(PGRAPH_XY_MISC_1) &= ~1u;
            break;
        case PGRAPH_CTX_SWITCH:
            if ((value & 0x80000000u) && bit(PGRAPH_DEBUG_2, 28)) {
                volatileReset();
                reg(PGRAPH_DEBUG_1) |= 1u;
            } else
                reg(PGRAPH_DEBUG_1) &= ~1u;
            break;
        case PGRAPH_BETA:
            if (value & 0x80000000u)
                value = 0;
            break;
        default:
            if (r >= PGRAPH_CTX_CACHE && r < PGRAPH_CTX_CACHE + 0x20 && (reg(PGRAPH_FIFO) & 1u))
                return;
            break;
    }
    const uint32_t mask = WriteMask(r, zx_);
    reg(r)              = (reg(r) & ~mask) | (value & mask);
}

void
Pgraph::vblank()
{
    reg(PGRAPH_INTR) |= PGRAPH_INTR_VBLANK;
}

void
Pgraph::raise(uint32_t intr_bits)
{
    reg(PGRAPH_INTR) |= intr_bits;
    reg(PGRAPH_FIFO) &= ~1u;
}

bool
Pgraph::accept(uint32_t chid, uint32_t subc, uint32_t method, uint32_t data, uint32_t context)
{
    if (deadline_ || !(reg(PGRAPH_FIFO) & 1u))
        return false;
    const uint32_t current = (reg(PGRAPH_CTX_USER) >> 24) & 0x7fu;
    if (bit(PGRAPH_CTX_CONTROL, 16) && current == chid)
        return true;
    /* The resource manager must load a valid channel context, including
       when the requested channel number already matches an invalid latch. */
    reg(PGRAPH_TRAPPED_ADDR) = (method & 0x1ffcu) | ((subc & 7u) << 13)
                            | (context & 0x1f0000u) | ((chid & 0x7fu) << 24);
    reg(PGRAPH_TRAPPED_DATA) = data;
    reg(PGRAPH_TRAPPED_INST) = context & CTX_INSTANCE;
    raise(PGRAPH_INTR_CTX_SWITCH);
    return false;
}

void
Pgraph::trap(uint32_t mthd, uint32_t data)
{
    if (bit(PGRAPH_INVALID, 16))
        return;
    reg(PGRAPH_INVALID) |= PGRAPH_INVALID_METHOD;
    uint32_t       intr   = PGRAPH_INTR_INVALID;
    const uint32_t notify = reg(PGRAPH_NOTIFY);
    if (!bit(PGRAPH_INVALID, 4) && (notify & NOTIFY_PENDING) && ((notify >> 20) & 0xFu) != 0)
        intr |= PGRAPH_INTR_NOTIFY;
    raise(intr);
    (void) mthd;
    (void) data;
}

void
Pgraph::submit(uint32_t chid, uint32_t subc, uint32_t mthd, uint32_t data, uint32_t ctxw)
{
    const uint32_t c    = (ctxw >> 16) & 0x1Fu;
    const uint32_t inst = ctxw & CTX_INSTANCE;
    orig_ctx_           = reg(PGRAPH_CTX_SWITCH);

    reg(PGRAPH_TRAPPED_ADDR) = (mthd & 0x1FFCu) | (subc << 13) | (c << 16) | ((chid & 0x7Fu) << 24);
    reg(PGRAPH_TRAPPED_DATA) = data;
    reg(PGRAPH_TRAPPED_INST) = inst;

    if (subc != ((reg(PGRAPH_CTX_USER) >> 13) & 7u) || mthd == 0) {
        if (mthd == 0)
            reg(PGRAPH_CTX_CACHE + 4 * subc) = ramin_.read32(inst << 4) & CTX_SWITCH_MASK;
        reg(PGRAPH_CTX_USER) = (ctxw & 0x1F0000u) | (subc << 13) | ((chid & 0x7Fu) << 24);
        if (bit(PGRAPH_DEBUG_1, 20))
            reg(PGRAPH_CTX_SWITCH) = reg(PGRAPH_CTX_CACHE + 4 * subc);
        if (bit(PGRAPH_DEBUG_2, 28)) {
            volatileReset();
            reg(PGRAPH_DEBUG_1) |= 1u;
        } else
            reg(PGRAPH_DEBUG_1) &= ~1u;
        poly_count_ = 0;
        if (reg(PGRAPH_NOTIFY) & NOTIFY_PENDING) {
            reg(PGRAPH_INVALID) |= PGRAPH_INVALID_CTXSW_NT;
            raise(PGRAPH_INTR_INVALID);
        }
    }

    if (reg(PGRAPH_INVALID) == 0 && ((reg(PGRAPH_DEBUG_3) >> 20) & 3u) == 3u && mthd != 0) {
        reg(PGRAPH_INVALID) |= PGRAPH_INVALID_DATA;
        raise(PGRAPH_INTR_INVALID);
    }

    if (bit(PGRAPH_DEBUG_1, 16) && inst != reg(PGRAPH_CTX_SWITCH_I) && (c == CLASS_M2MF || c == CLASS_SIFM || c == CLASS_ITM || c == CLASS_D3D0 || mthd == 0x104)) {
        const uint32_t w1        = ramin_.read32((inst << 4) + 4);
        const uint32_t w2        = ramin_.read32((inst << 4) + 8);
        reg(PGRAPH_CTX_SWITCH_I) = inst;
        reg(PGRAPH_CTX_SWITCH_B) = w1 & 0xFFFFu;
        reg(PGRAPH_NOTIFY)       = (reg(PGRAPH_NOTIFY) & 0xF10000u) | (w1 >> 16);
        reg(PGRAPH_CTX_SWITCH_C) = w2 & 0x1FFFFu;
    }

    if (mthd == 0)
        return;

    if (mthd == 0x104) {
        notifyMethod(data);
        return;
    }

    if (!validData(c, mthd, data) && bit(PGRAPH_DEBUG_3, 20) && !bit(PGRAPH_INVALID, 16)) {
        reg(PGRAPH_INVALID) |= PGRAPH_INVALID_DATA;
        raise(PGRAPH_INTR_INVALID);
    }

    if (!method(c, mthd, data)) {
        trap(mthd, data);
        return;
    }
    completeNotify();
}

bool
Pgraph::method(uint32_t c, uint32_t mthd, uint32_t data)
{
    switch (c) {
        case CLASS_BETA:
        case CLASS_ROP:
        case CLASS_CHROMA:
        case CLASS_PLANE:
        case CLASS_CLIP:
        case CLASS_PATTERN:
        case CLASS_SURF:
            return methodState(c, mthd, data);
        case CLASS_GDI:
            return methodGdi(mthd, data);
        case CLASS_RECT:
            return methodSolid(c, mthd, data);
        case CLASS_BLIT:
            return methodImage(c, mthd, data);
        case CLASS_POINT:
        case CLASS_LINE:
        case CLASS_LIN:
        case CLASS_TRI:
        case CLASS_M2MF:
        case CLASS_SIFM:
        case CLASS_IFC:
        case CLASS_BITMAP:
        case CLASS_ITM:
        case CLASS_SIFC:
            flush3D();
            return method2D(c, mthd, data);
        case CLASS_D3D0:
            return methodD3D(mthd, data);
        case CLASS_ZPOINT:
            flush3D();
            return methodZpoint(mthd, data);
        default:
            return false;
    }
}

bool
Pgraph::validData(uint32_t c, uint32_t mthd, uint32_t data) const
{
    switch (c) {
        case CLASS_PATTERN:
            return mthd != 0x308 || data <= 2;
        case CLASS_SURF:
            return mthd != 0x300 || data == 0x1u || data == 0x01000000u || data == 0x01010000u || data == 0x01010001u;
        case CLASS_D3D0:
            if (mthd == 0x308)
                return (data & ~0xFF31FFFFu) == 0 && ((data >> 24) & 0xFu) <= 0xB && (data >> 28) <= 0xB;
            if (mthd == 0x314)
                return (data & 3u) <= 2 && ((data >> 12) & 3u) != 0 && ((data >> 16) & 0xFu) >= 1 && ((data >> 16) & 0xFu) <= 8 && ((data >> 20) & 7u) <= 4 && ((data >> 24) & 7u) <= 4;
            if (mthd == 0x318)
                return ((data >> 8) & 0xFu) >= 1 && ((data >> 8) & 0xFu) <= 8;
            return true;
        case CLASS_ZPOINT:
            return mthd != 0x304 || (data & 0xFFFFu) == 0;
        default:
            return true;
    }
}

void
Pgraph::notifyMethod(uint32_t data)
{
    if (data >= 0x10 && bit(PGRAPH_DEBUG_3, 20) && !bit(PGRAPH_INVALID, 16)) {
        reg(PGRAPH_INVALID) |= PGRAPH_INVALID_DATA;
        raise(PGRAPH_INTR_INVALID);
    }
    uint32_t &notify = reg(PGRAPH_NOTIFY);
    if (notify & NOTIFY_PENDING) {
        if (!bit(PGRAPH_INVALID, 16)) {
            reg(PGRAPH_INVALID) |= PGRAPH_INVALID_DOUBLE;
            raise(PGRAPH_INTR_INVALID);
        }
        return;
    }
    if (!bit(PGRAPH_INVALID, 16) && !bit(PGRAPH_INVALID, 4))
        notify = (notify & 0xFFFFu) | NOTIFY_PENDING | ((data & 0xFu) << 20);
}

void
Pgraph::chargeWork(uint64_t engine_cycles, uint64_t vram_bytes, uint32_t unit)
{
    if (!memory_clock_ || (!engine_cycles && !vram_bytes))
        return;

    /* NVIDIA's nominal 100 MHz / 100 Mpixel/s and 128-bit SDR bus.
       Compute and memory traffic can overlap. Costs within one method add. */
    constexpr uint64_t core_clock = 100000000;
    const uint64_t memory_clock = memory_clock_();
    const uint64_t scanout_cycles = (scanout_bandwidth_ + 15ull) / 16;
    // Ignore oversubscribed transient mode settings while the guest reprograms scanout.
    const uint64_t available_clock = scanout_cycles < memory_clock
        ? memory_clock - scanout_cycles : memory_clock;
    const uint64_t memory_cycles = (vram_bytes + 15) / 16;
    const uint64_t engine_ns = (engine_cycles * 1000000000 + core_clock - 1) / core_clock;
    const uint64_t memory_ns = available_clock
        ? (memory_cycles * 1000000000 + available_clock - 1) / available_clock : 0;
    if (!engine_ns && !memory_ns)
        return;
    busy_units_ |= PGRAPH_STATUS_BUSY | unit;
    if (!deadline_)
        deadline_ = host_.nanoseconds();
    deadline_ += std::max(engine_ns, memory_ns);
}

void
Pgraph::charge2D(uint64_t pixels, unsigned int source_bytes)
{
    if (!memory_clock_ || !pixels)
        return;
    uint32_t mask = (ctx() >> 20) & 0xfu;
    if (!mask)
        return;
    unsigned int bytes = source_bytes;
    const unsigned int op = (ctx() >> 24) & 31u;
    const uint8_t logic = xlatRop(op, (uint8_t) reg(PGRAPH_ROP));
    const bool read_destination = op > 0x17 || ((logic ^ (logic >> 1)) & 0x55u);
    for (unsigned int i = 0; i < 4; i++) {
        if (mask & (1u << i))
            bytes += cppOf(surfaceFormatOf(i)) * (read_destination ? 2 : 1);
    }
    chargeWork(pixels, pixels * bytes);
}

void
Pgraph::notifyCompletion(uint32_t instance, unsigned int slot, bool interrupt)
{
    if (deadline_)
        completions_[completion_count_++] = { instance, slot, interrupt };
    else {
        writeNotifierTo(instance, slot);
        if (interrupt)
            raise(PGRAPH_INTR_NOTIFY);
    }
}

bool
Pgraph::retire(uint64_t now)
{
    if (!deadline_ || now < deadline_)
        return false;
    deadline_ = 0;
    busy_units_ = 0;
    for (unsigned int i = 0; i < completion_count_; i++) {
        const Completion &completion = completions_[i];
        writeNotifierTo(completion.instance, completion.slot);
        if (completion.interrupt)
            raise(PGRAPH_INTR_NOTIFY);
    }
    completion_count_ = 0;
    return true;
}

void
Pgraph::writeNotifierTo(uint32_t instance, unsigned int slot)
{
    const Dma      dma  = dmaObject(instance);
    const uint64_t time = clock_ ? clock_() : 0;
    const uint32_t base = slot * 0x10u;
    if (!dma.ok) {
        reg(PGRAPH_DMA_INTR) |= 1u << 16;
        return;
    }
    uint8_t record[16] = {};
    for (unsigned int i = 0; i < 8; i++)
        record[i] = (uint8_t) (time >> (8 * i));

    /* Completion records are independent of render targets unless their DMA addresses overlap.
       The guest's VRAM access paths synchronize any pending drawing before returning data. */
    for (uint32_t done = 0; done < sizeof(record);) {
        const uint32_t offset = base + done;
        uint32_t address;
        bool in_vram;
        if (!dmaTranslate(dma, offset, true, address, in_vram)) {
            done++;
            continue;
        }

        uint32_t count = std::min<uint64_t>(sizeof(record) - done, uint64_t(dma.limit) - offset + 1);
        count = std::min(count, 0x1000u - (address & 0xfffu));
        if (in_vram) {
            count = std::min(count, vram_.size - address);
            flush3D(address, count);
            for (uint32_t i = 0; i < count; i++)
                vram_.write8(address + i, record[done + i]);
            if (renderer_)
                renderer_->cpuMemoryWritten(address, count);
        } else {
            for (uint32_t i = 0; i < count; i++)
                host_.systemWrite(address + i, record[done + i]);
        }
        done += count;
    }
}

void
Pgraph::completeNotify()
{
    uint32_t &notify = reg(PGRAPH_NOTIFY);
    if (!(notify & NOTIFY_PENDING))
        return;
    const unsigned int type = (notify >> 20) & 0xFu;
    notifyCompletion(notify & 0xffffu, type == 1 ? 0 : type, type == 1);
    notify &= ~(NOTIFY_PENDING | 0xF00000u);
}

Pgraph::Dma
Pgraph::dmaObject(uint32_t inst) const
{
    Dma d;
    d.inst  = inst & 0xFFFFu;
    d.flags = ramin_.read32(d.inst << 4);
    d.limit = ramin_.read32((d.inst << 4) + 4);
    d.ok    = d.inst != 0;
    return d;
}

bool
Pgraph::dmaTranslate(const Dma &dma, uint32_t offset, bool write, uint32_t &addr, bool &vram)
{
    if (!dma.ok) {
        reg(PGRAPH_DMA_INTR) |= 1u << 0;
        return false;
    }
    if (offset > dma.limit) {
        reg(PGRAPH_DMA_INTR) |= 1u << 12;
        return false;
    }
    const uint32_t a = offset + (dma.flags & 0xFFFu);
    uint32_t       phys;
    if (dma.flags & (1u << 16)) {
        const uint32_t pte = ramin_.read32((dma.inst << 4) + 8 + (a >> 12) * 4);
        if (!(pte & 1u)) {
            reg(PGRAPH_DMA_INTR) |= 1u << 4;
            return false;
        }
        if (write && !(pte & 2u)) {
            reg(PGRAPH_DMA_INTR) |= 1u << 8;
            return false;
        }
        phys = (pte & 0xFFFFF000u) | (a & 0xFFFu);
    } else
        phys = a;
    const unsigned int target = (dma.flags >> 24) & 3u;
    vram                      = target < 2;
    addr                      = vram ? (phys & (vram_.size - 1u)) : phys;
    return true;
}

uint8_t
Pgraph::dmaRead8(const Dma &dma, uint32_t offset)
{
    uint32_t addr;
    bool     in_vram;
    if (!dmaTranslate(dma, offset, false, addr, in_vram))
        return 0;
    if (!in_vram)
        return host_.systemRead(addr);
    flush3D();
    return vram_.read8(addr);
}

void
Pgraph::dmaWrite8(const Dma &dma, uint32_t offset, uint8_t value)
{
    flush3D();
    uint32_t addr;
    bool     in_vram;
    if (!dmaTranslate(dma, offset, true, addr, in_vram))
        return;
    if (in_vram)
        vram_.write8(addr, value);
    else
        host_.systemWrite(addr, value);
}


uint32_t
Pgraph::cppIn() const
{
    switch (ctx() & 7u) {
        case 1:
        case 2:
        case 7:
            return 4;
        case 3:
            return 1;
        case 4:
            return cls() == CLASS_D3D0 ? 1u : 4u;
        default:
            return 2;
    }
}

Pgraph::Color
Pgraph::expandColor(uint32_t color) const
{
    Color c;
    switch (ctx() & 7u) {
        case 0:
            c.a    = ((color >> 15) & 1u) * 0xFFu;
            c.r    = ((color >> 10) & 0x1Fu) * 0x20u;
            c.g    = ((color >> 5) & 0x1Fu) * 0x20u;
            c.b    = (color & 0x1Fu) * 0x20u;
            c.mode = Mode::RGB5;
            break;
        case 2:
            c.a    = ((color >> 30) & 3u) * 0x55u;
            c.r    = (color >> 20) & 0x3FFu;
            c.g    = (color >> 10) & 0x3FFu;
            c.b    = color & 0x3FFu;
            c.mode = Mode::RGB10;
            break;
        case 3:
            c.a = (color >> 8) & 0xFFu;
            c.r = c.g = c.b = (color & 0xFFu) << 2;
            c.mode          = Mode::Y8;
            break;
        case 4:
            c.a = (color >> 24) & 0xFFu;
            c.r = c.g = c.b = (color & 0xFFFFu) >> 6;
            c.mode          = Mode::Y16;
            break;
        default:
            c.a    = color >> 24;
            c.r    = ((color >> 16) & 0xFFu) << 2;
            c.g    = ((color >> 8) & 0xFFu) << 2;
            c.b    = (color & 0xFFu) << 2;
            c.mode = Mode::RGB8;
            break;
    }
    c.i   = color & 0xFFu;
    c.i16 = color & 0xFFFFu;
    if (!(ctx() & 8u))
        c.a = 0xFF;
    return c;
}

Pgraph::Color
Pgraph::expandSurface(unsigned int format, uint32_t pixel)
{
    Color c;
    c.i   = pixel & 0xFFu;
    c.i16 = pixel & 0xFFFFu;
    c.a   = 0xFF;
    switch (format & 3u) {
        case 1:
            c.mode = Mode::Y8;
            break;
        case 0:
        case 2:
            c.mode = (format & 3u) ? Mode::RGB5 : Mode::Y16;
            c.r    = ((pixel >> 10) & 0x1Fu) << 5;
            c.g    = ((pixel >> 5) & 0x1Fu) << 5;
            c.b    = (pixel & 0x1Fu) << 5;
            break;
        default:
            c.mode = Mode::RGB10;
            c.r    = (((pixel >> 16) & 0xFFu) << 2) | ((pixel >> 28) & 3u);
            c.g    = (((pixel >> 8) & 0xFFu) << 2) | ((pixel >> 26) & 3u);
            c.b    = ((pixel & 0xFFu) << 2) | ((pixel >> 24) & 3u);
            break;
    }
    return c;
}

uint8_t
Pgraph::xlatRop(unsigned int op, uint8_t rop)
{
    if (op == 0x17)
        return 0xCC;
    static const int sw_tab[6][3] = {
        { 0, 1, 2 },
        { 1, 0, 2 },
        { 0, 2, 1 },
        { 2, 0, 1 },
        { 1, 2, 0 },
        { 2, 1, 0 }
    };
    int sw[3];
    if (op < 8) {
        for (int i = 0; i < 3; i++)
            sw[i] = (op >> i) & 1;
    } else if (op < 0x10) {
        for (int i = 0; i < 3; i++)
            sw[i] = ((op >> i) & 1) + 1;
    } else if (op <= 0x15) {
        for (int i = 0; i < 3; i++)
            sw[i] = sw_tab[op - 0x10][i];
    } else
        return rop;

    uint8_t res = 0;
    if (op == 0) {
        res = (uint8_t) (((rop & 0x01) ? 0x11 : 0) | ((rop & 0x16) ? 0x44 : 0) | ((rop & 0x68) ? 0x22 : 0) | ((rop & 0x80) ? 0x88 : 0));
    } else if (op == 0xF) {
        res = (uint8_t) (((rop & 0x01) ? 0x03 : 0) | ((rop & 0x16) ? 0x0C : 0) | ((rop & 0x68) ? 0x30 : 0) | ((rop & 0x80) ? 0xC0 : 0));
    } else {
        for (int i = 0; i < 8; i++) {
            const int s = (((i >> sw[2]) & 1) << 2) | (((i >> sw[1]) & 1) << 1) | ((i >> sw[0]) & 1);
            if ((rop >> s) & 1)
                res |= (uint8_t) (1u << i);
        }
    }
    return res;
}

uint32_t
Pgraph::doRop(uint8_t rop, uint32_t dst, uint32_t src, uint32_t pat)
{
    switch (rop) {
        case 0x00: return 0;
        case 0xaa: return dst;
        case 0xcc: return src;
        case 0xf0: return pat;
        case 0xff: return UINT32_MAX;
        default: break;
    }

    const auto select = [](uint32_t mask, uint32_t low, uint32_t high) {
        return low ^ ((low ^ high) & mask);
    };
    const auto pair = [rop, dst, select](unsigned int bit) {
        return select(dst, 0u - ((rop >> bit) & 1u), 0u - ((rop >> (bit + 1)) & 1u));
    };
    return select(pat, select(src, pair(0), pair(2)), select(src, pair(4), pair(6)));
}

int
Pgraph::dither10to5(int val, int x, int y, bool green)
{
    static const int tab1[4][4] = {
        { 0, 1, 1, 0 },
        { 0, 0, 1, 0 },
        { 0, 0, 1, 1 },
        { 1, 1, 1, 1 }
    };
    const int step = (val >> 2) & 7;
    val >>= 5;
    const int w  = ((x ^ y) >> 1) & 1;
    int       z  = tab1[(y >> 2) & 3][(x >> 2) & 3] ^ (green ? 1 : 0);
    const int tx = x & 1, ty = y & 1;
    if (step & 1)
        z ^= w;
    int d;
    switch (step) {
        case 1:
            d = !tx && !ty && z;
            break;
        case 2:
            d = !(tx ^ ty) && (tx ^ z);
            break;
        case 3:
            d = !(tx ^ ty) && (!tx || z);
            break;
        case 4:
            d = !(tx ^ ty);
            break;
        case 5:
            d = !(tx ^ ty) || (tx && !ty && z);
            break;
        case 6:
            d = !(tx ^ ty) || (ty ^ z);
            break;
        case 7:
            d = tx || !ty || z;
            break;
        default:
            d = 0;
            break;
    }
    if (val < 0x1F)
        val += d;
    return val;
}

namespace {

    uint32_t Downconvert(Pgraph::Mode mode, uint32_t v)
    {
        if (mode == Pgraph::Mode::Y8)
            return (v >> 2) & 0xFFu;
        if (mode == Pgraph::Mode::RGB5 || mode == Pgraph::Mode::Y16)
            return (((v >> 25) & 0x1Fu) << 10) | (((v >> 15) & 0x1Fu) << 5) | ((v >> 5) & 0x1Fu);
        return v & 0x3FFFFFFFu;
    }

    uint32_t UpconvertSimple(uint32_t c)
    {
        return (((c >> 10) & 0x1Fu) << 25) | (((c >> 5) & 0x1Fu) << 15) | ((c & 0x1Fu) << 5);
    }

    uint32_t BlendFactor(uint32_t a, uint32_t b)
    {
        if (b == 0xFF)
            return a;
        if (a == 0xFF)
            return b;
        return ((a >> 4) * (b >> 3)) >> 1;
    }

    uint32_t DoBlend(uint32_t factor, uint32_t dst, uint32_t src)
    {
        factor >>= 3;
        if (factor == 0x1F)
            return src;
        if (!factor)
            return dst;
        uint32_t out = 0;
        for (unsigned int sh = 0; sh < 30; sh += 10) {
            const uint32_t d = (dst >> sh) & 0x3FFu, s = (src >> sh) & 0x3FFu;
            out |= ((((d >> 2) * (0x20u - factor) + (s >> 2) * factor) >> 3) & 0x3FFu) << sh;
        }
        return out;
    }

} // namespace

uint32_t
Pgraph::rop(int x, int y, uint32_t pixel, const Color &s, unsigned int surface_format) const
{
    const uint32_t     cx       = ctx();
    const bool         bd       = (cx >> 9) & 1u;
    const unsigned int op       = (cx >> 24) & 0x1Fu;
    const bool         blend_en = op > 0x17;
    const unsigned int fmt      = surface_format & 3u;

    Mode mode;
    if (fmt == 1)
        mode = Mode::Y8;
    else if (fmt == 3)
        mode = Mode::RGB10;
    else if (fmt == 0 && s.mode == Mode::Y16)
        mode = Mode::Y16;
    else if (s.mode == Mode::RGB5)
        mode = Mode::RGB5;
    else
        mode = Mode::RGB10;

    if (!s.a)
        return pixel;

    uint32_t src, dst, mask;
    switch (mode) {
        case Mode::Y8:
            mask = 0xFF;
            src  = s.i;
            dst  = pixel & mask;
            break;
        case Mode::Y16:
            mask = 0xFFFF;
            src  = s.i16;
            dst  = pixel & mask;
            break;
        case Mode::RGB5:
            mask = 0x7FFF;
            src  = (((s.r >> 5) & 0x1Fu) << 10) | (((s.g >> 5) & 0x1Fu) << 5) | ((s.b >> 5) & 0x1Fu);
            dst  = pixel & mask;
            break;
        default:
            mask = 0x3FFFFFFF;
            src  = (s.r << 20) | (s.g << 10) | s.b;
            if (fmt == 3) {
                dst = ((pixel >> 24) & 3u) | ((pixel & 0xFFu) << 2) | (((pixel >> 26) & 3u) << 10) | (((pixel >> 8) & 0xFFu) << 12) | (((pixel >> 28) & 3u) << 20) | (((pixel >> 16) & 0xFFu) << 22);
            } else {
                dst = (((pixel >> 10) & 0x1Fu) * 0x20u << 20) | (((pixel >> 5) & 0x1Fu) * 0x20u << 10) | ((pixel & 0x1Fu) * 0x20u);
            }
            break;
    }

    /* pattern */
    int bidx;
    switch (reg(PGRAPH_PATTERN_SHAPE) & 3u) {
        case 0:
            bidx = (x & 7) | ((y & 7) << 3);
            break;
        case 1:
            bidx = x & 0x3F;
            break;
        case 2:
            bidx = y & 0x3F;
            break;
        default:
            bidx = (y & 0x3F) | (x & 0x3C);
            break;
    }
    const unsigned int pbit = (reg(PGRAPH_PATT_MONO_BMP0 + 4 * (bidx >> 5)) >> (bidx & 31)) & 1u;
    const uint32_t     pat  = Downconvert(mode, reg(PGRAPH_PATT_MONO_RGB0 + 8 * pbit));
    const uint32_t     pa   = reg(PGRAPH_PATT_MONO_A0 + 8 * pbit) & 0xFFu;
    if (op >= 9 && op < 0x16 && !pa)
        return pixel;

    uint32_t res;
    if (!blend_en) {
        const uint8_t r = xlatRop(op, (uint8_t) reg(PGRAPH_ROP));
        if (r == 0xAA && bit(PGRAPH_DEBUG_0, 20) && !((cx >> 14) & 1u))
            return pixel;
        res = doRop(r, dst, src, pat) & mask;
        if (((cx >> 13) & 1u) && bit(PGRAPH_CHROMA, 30) && Downconvert(mode, reg(PGRAPH_CHROMA)) == res)
            return pixel;
    } else {
        const uint32_t beta = (reg(PGRAPH_BETA) >> 23) & 0xFFu;
        uint32_t       factor;
        if (op == 0x19) {
            if (!beta)
                return pixel;
            factor = BlendFactor(s.a, beta);
        } else if (op == 0x1A) {
            if (beta == 0xFF)
                return pixel;
            factor = BlendFactor(s.a, 0xFF - beta);
        } else
            factor = s.a; /* 0x1D, and the unmodelled blend ops */
        uint32_t other = dst;
        if (mode == Mode::RGB5) {
            src   = UpconvertSimple(src);
            other = UpconvertSimple(other);
        } else {
            src = (src & ~0x300C03u) | ((src >> 8) & 3u) | (((src >> 18) & 3u) << 10) | (((src >> 28) & 3u) << 20);
        }
        res = DoBlend(factor, other, src);
    }

    if (fmt != 3 && (mode == Mode::RGB10 || blend_en)) {
        res = ((uint32_t) dither10to5((int) ((res >> 22) & 0xFFu) << 2, x, y, false) << 10) | ((uint32_t) dither10to5((int) ((res >> 12) & 0xFFu) << 2, x, y, true) << 5) | (uint32_t) dither10to5((int) ((res >> 2) & 0xFFu) << 2, x, y, false);
    }
    switch (fmt) {
        case 1:
            return res;
        case 0:
        case 2:
            return mode == Mode::Y16 ? res : (((uint32_t) bd << 15) | res);
        default:
            return ((uint32_t) bd << 31) | (((res >> 20) & 3u) << 28) | (((res >> 10) & 3u) << 26) | ((res & 3u) << 24) | (((res >> 22) & 0xFFu) << 16) | (((res >> 12) & 0xFFu) << 8) | ((res >> 2) & 0xFFu);
    }
}

bool
Pgraph::methodState(uint32_t c, uint32_t mthd, uint32_t data)
{
    switch (c) {
        case CLASS_BETA:
            if (mthd != 0x300)
                return false;
            reg(PGRAPH_BETA) = (data & 0x80000000u) ? 0 : (data & 0x7F800000u);
            return true;
        case CLASS_ROP:
            if (mthd != 0x300)
                return false;
            reg(PGRAPH_ROP) = data & 0xFFu;
            return true;
        case CLASS_CHROMA:
            {
                if (mthd != 0x304)
                    return false;
                const Color k      = expandColor(data);
                reg(PGRAPH_CHROMA) = ((k.a != 0) ? 1u << 30 : 0u) | (k.r << 20) | (k.g << 10) | k.b;
                return true;
            }
        case CLASS_PLANE:
            return mthd == 0x304;
        case CLASS_CLIP:
            if (mthd != 0x300 && mthd != 0x304)
                return false;
            setClip(0, mthd == 0x300 ? 0 : 2, data);
            return true;
        case CLASS_PATTERN:
            switch (mthd) {
                case 0x308:
                    reg(PGRAPH_PATTERN_SHAPE) = data & 3u;
                    return true;
                case 0x310:
                case 0x314:
                    {
                        const Color    k                   = expandColor(data);
                        const uint32_t i                   = (mthd - 0x310) / 4;
                        reg(PGRAPH_PATT_MONO_RGB0 + 8 * i) = (k.r << 20) | (k.g << 10) | k.b;
                        reg(PGRAPH_PATT_MONO_A0 + 8 * i)   = k.a;
                        return true;
                    }
                case 0x318:
                case 0x31C:
                    {
                        uint32_t v = data;
                        if (orig_ctx_ & (1u << 8)) {
                            v = 0;
                            for (unsigned int i = 0; i < 32; i++)
                                v |= ((data >> i) & 1u) << (i ^ 7u);
                        }
                        reg(PGRAPH_PATT_MONO_BMP0 + (mthd - 0x318)) = v;
                        return true;
                    }
                default:
                    return false;
            }
        case CLASS_SURF:
            {
                const uint32_t s = (ctx() >> 16) & 3u;
                switch (mthd) {
                    case 0x300:
                        surfaceFormat(data);
                        return true;
                    case 0x308:
                        reg(PGRAPH_SURF_PITCH + 4 * s) = data & 0x1FF0u;
                        return true;
                    case 0x30C:
                        reg(PGRAPH_SURF_OFFSET + 4 * s) = data & surfaceOffsetMask();
                        return true;
                    default:
                        return false;
                }
            }
        default:
            return false;
    }
}

void
Pgraph::surfaceFormat(uint32_t data)
{
    const uint32_t s = (ctx() >> 16) & 3u;
    uint32_t       f = 1;
    if (data & 1u)
        f = 0;
    if (!(data & 0x10000u))
        f = 2;
    if (!(data & 0x1000000u))
        f = 3;
    uint32_t &sf = reg(PGRAPH_SURF_FORMAT);
    sf           = (sf & ~(0xFu << (4 * s))) | ((f | 4u) << (4 * s));
}

void
Pgraph::setClip(unsigned int which, unsigned int idx, uint32_t value)
{
    uint32_t      &valid = reg(PGRAPH_VALID);
    uint32_t      &misc  = reg(PGRAPH_XY_MISC_1 + 4 * which);
    const uint32_t vmin  = which ? PGRAPH_OCLIP_XMIN : PGRAPH_UCLIP_XMIN;
    const uint32_t vmax  = which ? PGRAPH_OCLIP_XMAX : PGRAPH_UCLIP_XMAX;
    misc &= ~0x00177000u;
    if (idx) {
        const bool n = (valid >> (28 + which)) & 1u;
        valid &= ~(1u << (28 + which));
        setBits(PGRAPH_VALID, 1u << (30 + which), !n);
        misc &= ~0x330u;
    } else {
        valid &= ~(1u << 19);
        valid |= 1u << (28 + which);
        valid &= ~(1u << (30 + which));
    }
    if (which)
        valid |= 1u << 20;

    const uint32_t cmin = reg(PGRAPH_DST_CANVAS_MIN), cmax = reg(PGRAPH_DST_CANVAS_MAX);
    for (unsigned int axis = 0; axis < 2; axis++) {
        const uint32_t v16  = (value >> (16 * axis)) & 0xFFFFu;
        int32_t       &base = (int32_t &) reg(PGRAPH_VTX_X + 0x80 * axis + 4 * 13);
        int64_t        coord;
        if (idx == 2) {
            coord = (int64_t) base + (int64_t) v16;
            if (coord > 0x7FFFFFFF)
                coord = 0x7FFFFFFF;
        } else
            coord = (int16_t) v16;
        base = (int32_t) coord;

        const uint32_t old_max   = reg(vmax + 4 * axis);
        reg(vmin + 4 * axis)     = old_max;
        reg(vmax + 4 * axis)     = (uint32_t) coord & 0x3FFFFu;
        const int     canvas_min = (int) ((cmin >> (16 * axis)) & (axis ? 0x7FFFu : 0x7FFu));
        const int     canvas_max = (int) ((cmax >> (16 * axis)) & (axis ? 0x7FFFu : 0x7FFu));
        const int32_t vtx0       = ((int32_t) (old_max << 14)) >> 14;
        const int32_t vtx1       = (int32_t) coord;
        if (idx) {
            if (vtx0 > canvas_max || vtx1 < canvas_min)
                misc |= 1u << (8 + axis);
            if (!(vtx0 < canvas_min))
                misc |= 1u << (12 + 4 * axis);
            if (!(vtx1 > canvas_max))
                misc |= 1u << (13 + 4 * axis);
        }
    }
}

} // namespace Nv3
