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

/* Pusher checks and RAMRO format follow envytools hwtest/pfifo.cc; the puller follows
 * envytools docs/hw/fifo/puller.rst. */

#include "nv3_pfifo.h"
#include "nv3_regs.h"

namespace Nv3 {

namespace {

    enum RunoutReason : unsigned int {
        ILLEGAL_ACCESS     = 0,
        NO_CACHE_AVAILABLE = 1,
        CACHE_RAN_OUT      = 2,
        FREE_COUNT_OVERRUN = 3,
        RESERVED_ACCESS    = 5
    };

    const unsigned int MaxPullsPerCall = 1u << 20; /* bounds a puller that keeps feeding itself */

} // namespace

uint32_t
Pfifo::grayNext(uint32_t ptr, unsigned int bits)
{
    uint32_t tmp = ptr >> 2;
    if (tmp == 1u << (bits - 1))
        return 0;
    for (unsigned int bit = bits - 1; bit > 0; bit--) {
        if (tmp == 1u << (bit - 1))
            return ptr ^ (1u << (2 + bit));
        if (tmp & (1u << bit))
            tmp ^= 3u << (bit - 1);
    }
    return ptr ^ 4u;
}

uint32_t
Pfifo::grayToLinear(uint32_t ptr, unsigned int bits)
{
    uint32_t res = 0, tmp = ptr >> 2;
    for (unsigned int bit = bits - 1; bit > 0; bit--) {
        if (tmp & (1u << bit)) {
            tmp ^= 3u << (bit - 1);
            res ^= 4u << bit;
        }
    }
    if (tmp & 1u)
        res ^= 4u;
    return res;
}

void
Pfifo::reset()
{
    wait_retry_ = intr_ = intr_en_ = config_0_ = 0;
    ramht_                                     = 0;
    ramfc_                                     = 0x1C00;
    ramro_                                     = 0x1E00;
    runout_put_ = runout_get_ = 0;
    caches_ = cache_error_ = 0;
    cache0_push0_ = cache0_chid_ = cache0_put_ = cache0_get_ = cache0_pull0_ = 0;
    cache0_ctx_ = cache0_addr_ = cache0_data_ = 0;
    cache1_push0_ = cache1_push1_ = cache1_put_ = cache1_get_ = 0;
    cache1_pull0_ = cache1_pull1_ = 0;
    for (uint32_t &c : cache1_ctx_)
        c = 0;
    for (uint32_t &d : cache1_dma_)
        d = 0;
    cache1_runout_ = false;
}

unsigned int
Pfifo::cache1Slot(uint32_t pointer) const
{
    // ZX publishes a seven-bit Gray pointer but exposes only 64 entry registers.
    // Fold the ring phase in binary order before encoding the register index.
    const unsigned int index = (grayToLinear(pointer, pointerBits()) >> 2) & (cache1Entries() - 1u);
    return index ^ (index >> 1);
}

unsigned int
Pfifo::cache1FreeEntries() const
{
    const unsigned int get      = grayToLinear(cache1_get_, pointerBits());
    const unsigned int put      = grayToLinear(cache1_put_, pointerBits());
    const unsigned int occupied = ((put - get) & pointerMask()) >> 2;
    const unsigned int capacity = cache1Entries() - 1u;
    return occupied < capacity ? capacity - occupied : 0;
}

uint32_t
Pfifo::freeCount(uint32_t chid) const
{
    if (cache1_runout_)
        return 0;
    if (chid != (cache1_push1_ & 0x7Fu) || !(cache1_push0_ & 1u))
        return ramroEmpty() ? (cache1Entries() - 1u) * 4u : 0;
    return cache1FreeEntries() * 4u;
}

uint32_t &
Pfifo::dmaReg(uint32_t reg)
{
    return cache1_dma_[(reg - PFIFO_CACHE1_DMA_ST) >> 2];
}

uint32_t
Pfifo::read(uint32_t reg)
{
    if (reg >= PFIFO_CACHE1_CTX && reg < PFIFO_CACHE1_CTX + 0x80)
        return (reg & 0xF) ? 0 : cache1_ctx_[(reg - PFIFO_CACHE1_CTX) >> 4];
    const uint32_t entries = zx_ ? PFIFO_CACHE1_ENT_ZX : PFIFO_CACHE1_ENTRIES;
    if (reg >= entries && reg < entries + cache1Entries() * 8u) {
        const uint32_t i = (reg - entries) >> 3;
        return (reg & 4u) ? cache1_data_[i] : cache1_addr_[i];
    }
    if (reg >= PFIFO_CACHE1_DMA_ST && reg <= PFIFO_CACHE1_PT_INST)
        return dmaReg(reg);

    switch (reg) {
        case PFIFO_WAIT_RETRY:
            return wait_retry_;
        case PFIFO_CACHE_ERROR:
            return cache_error_;
        case PFIFO_INTR_0:
            return intr_;
        case PFIFO_INTR_EN_0:
            return intr_en_;
        case PFIFO_CONFIG_0:
            return config_0_;
        case PFIFO_RAMHT:
            return ramht_;
        case PFIFO_RAMFC:
            return ramfc_;
        case PFIFO_RAMRO:
            return ramro_;
        case PFIFO_RUNOUT_STATUS:
            {
                uint32_t v = ramroEmpty() ? 0x10u : 0x01u;
                if (runout_get_ == ((runout_put_ + 8u) & (ramroSize() - 8u)))
                    v |= 0x100u;
                return v;
            }
        case PFIFO_RUNOUT_PUT:
            return runout_put_;
        case PFIFO_RUNOUT_GET:
            return runout_get_;
        case PFIFO_CACHES:
            return caches_;
        case PFIFO_DEVICE:
            return cache1_push1_ & 0x7Fu;
        case PFIFO_CACHE0_PUSH0:
            return cache0_push0_;
        case PFIFO_CACHE0_PUSH1:
            return cache0_chid_;
        case PFIFO_CACHE0_PUT:
            return cache0_put_;
        case PFIFO_CACHE0_STATUS:
            return (cache0_put_ == cache0_get_) ? 0x10u : 0x100u;
        case PFIFO_CACHE0_PULL0:
            return cache0_pull0_;
        case PFIFO_CACHE0_GET:
            return cache0_get_;
        case PFIFO_CACHE0_CTX:
            return cache0_ctx_;
        case PFIFO_CACHE0_ADDR:
            return cache0_addr_;
        case PFIFO_CACHE0_DATA:
            return cache0_data_;
        case PFIFO_CACHE1_PUSH0:
            return cache1_push0_;
        case PFIFO_CACHE1_PUSH1:
            return cache1_push1_;
        case PFIFO_CACHE1_PUT:
            return cache1_put_;
        case PFIFO_CACHE1_GET:
            return cache1_get_;
        case PFIFO_CACHE1_STATUS:
            {
                uint32_t v = cache1_runout_ ? 1u : 0u;
                if (cache1Empty())
                    v |= 0x10u;
                if (!cache1FreeEntries())
                    v |= 0x100u;
                return v;
            }
        case PFIFO_CACHE1_PULL0:
            return cache1_pull0_;
        case PFIFO_CACHE1_PULL1:
            return cache1_pull1_;
        default:
            return 0;
    }
}

void
Pfifo::write(uint32_t reg, uint32_t value)
{
    if (reg >= PFIFO_CACHE1_CTX && reg < PFIFO_CACHE1_CTX + 0x80) {
        if (!(reg & 0xF))
            cache1_ctx_[(reg - PFIFO_CACHE1_CTX) >> 4] = value & 0xFFFFFFu;
        return;
    }
    const uint32_t entries = zx_ ? PFIFO_CACHE1_ENT_ZX : PFIFO_CACHE1_ENTRIES;
    if (reg >= entries && reg < entries + cache1Entries() * 8u) {
        const uint32_t i = (reg - entries) >> 3;
        if (reg & 4u)
            cache1_data_[i] = value;
        else
            cache1_addr_[i] = value & 0xFFFCu;
        return;
    }
    if (reg >= PFIFO_CACHE1_DMA_ST && reg <= PFIFO_CACHE1_PT_INST) {
        dmaReg(reg) = value;
        return;
    }

    switch (reg) {
        case PFIFO_WAIT_RETRY:
            wait_retry_ = value & 0xFFu;
            break;
        case PFIFO_INTR_0:
            intr_ &= ~value;
            break;
        case PFIFO_INTR_EN_0:
            intr_en_ = value & 0x11111u;
            break;
        case PFIFO_CONFIG_0:
            config_0_ = value & 0xFC0300u;
            break;
        case PFIFO_RAMHT:
            ramht_ = value & 0x3F000u;
            break;
        case PFIFO_RAMFC:
            ramfc_ = value & 0xFE00u;
            break;
        case PFIFO_RAMRO:
            ramro_ = value & 0x1FE00u;
            break;
        case PFIFO_RUNOUT_PUT:
            runout_put_ = value & 0x1FF8u & (ramroSize() - 8u);
            break;
        case PFIFO_RUNOUT_GET:
            runout_get_ = value & 0x3FF8u & (ramroSize() - 8u);
            /* the cache can run again once software has drained the error log */
            if (ramroEmpty())
                cache1_runout_ = false;
            break;
        case PFIFO_CACHES:
            caches_ = value & 1u;
            break;
        case PFIFO_CACHE0_PUSH0:
            cache0_push0_ = value & 1u;
            break;
        case PFIFO_CACHE0_PUSH1:
            cache0_chid_ = value & 0x7Fu;
            break;
        case PFIFO_CACHE0_PUT:
            cache0_put_ = value & 4u;
            break;
        case PFIFO_CACHE0_PULL0:
            cache0_pull0_ = value & 1u;
            break;
        case PFIFO_CACHE0_GET:
            cache0_get_ = value & 4u;
            break;
        case PFIFO_CACHE0_CTX:
            cache0_ctx_ = value & 0xFFFFFFu;
            break;
        case PFIFO_CACHE0_ADDR:
            cache0_addr_ = value & 0xFFFCu;
            break;
        case PFIFO_CACHE0_DATA:
            cache0_data_ = value;
            break;
        case PFIFO_CACHE1_PUSH0:
            cache1_push0_ = value & 1u;
            break;
        case PFIFO_CACHE1_PUSH1:
            cache1_push1_ = value & 0x17Fu;
            break;
        case PFIFO_CACHE1_PUT:
            cache1_put_    = value & pointerMask();
            cache1_runout_ = false;
            break;
        case PFIFO_CACHE1_GET:
            cache1_get_ = value & pointerMask();
            break;
        case PFIFO_CACHE1_PULL0:
            cache1_pull0_ = value & 1u;
            break;
        case PFIFO_CACHE1_PULL1:
            cache1_pull1_ = value & 0x10u;
            break;
        default:
            break;
    }
}

Pfifo::Lookup
Pfifo::lookup(uint32_t handle, uint32_t chid) const
{
    const uint32_t size   = 0x1000u << ((ramht_ >> 16) & 3u);
    const uint32_t base   = ramht_ & 0xF000u;
    const uint32_t bucket = size / 256u;
    const uint32_t hash   = ((handle ^ (handle >> 8) ^ (handle >> 16) ^ (handle >> 24)) & 0xFFu) ^ (chid & 0x7Fu);
    for (uint32_t off = 0; off < bucket; off += 8) {
        const uint32_t entry = base + hash * bucket + off;
        const uint32_t ctx   = ramin_.read32(entry + 4);
        if (ramin_.read32(entry) == handle && ((ctx >> 24) & 0x7Fu) == (chid & 0x7Fu))
            return { true, ctx };
    }
    return { false, 0 };
}

void
Pfifo::runout(uint32_t addr, uint32_t value, unsigned int reason, bool type_read, unsigned int byte_enables,
              bool interrupt)
{
    const uint32_t chid = (addr >> 16) & 0x7Fu;
    if (chid == (cache1_push1_ & 0x7Fu))
        cache1_runout_ = true;
    if (interrupt)
        intr_ |= PFIFO_INTR_RUNOUT;
    const uint32_t next = (runout_put_ + 8u) & (ramroSize() - 8u);
    if (next == runout_get_) {
        if (interrupt)
            intr_ |= PFIFO_INTR_RUNOUT_OVF;
        return;
    }
    if (interrupt) {
        const uint32_t w     = (addr & 0x7FFFFFu) | (type_read ? 1u << 23 : 0u) | ((~byte_enables & 0xFu) << 24) | (reason << 28);
        const uint32_t entry = (ramro_ & 0xFE00u) + runout_put_;
        ramin_.write32(entry, w);
        ramin_.write32(entry + 4, value);
    }
    runout_put_ = next;
}

void
Pfifo::switchChannel(uint32_t chid)
{
    const uint32_t old = cache1_push1_ & 0x7Fu;
    const uint32_t fc  = ramfc_ & 0xFE00u;
    for (unsigned int i = 0; i < 8; i++) {
        if (i == 0 || (cache1_pull1_ & 0x10u))
            ramin_.write32(fc + old * 0x20u + i * 4u, cache1_ctx_[i]);
    }
    cache1_push1_ = (cache1_push1_ & ~0x7Fu) | (chid & 0x7Fu);
    for (unsigned int i = 0; i < 8; i++)
        cache1_ctx_[i] = ramin_.read32(fc + chid * 0x20u + i * 4u) & 0xFFFFFFu;
    cache1_pull1_ &= ~0x10u;
}

void
Pfifo::userWrite(uint32_t offset, uint32_t value, unsigned int byte_enables)
{
    const uint32_t addr = offset & 0x7FFFFCu;
    const uint32_t chid = (addr >> 16) & 0x7Fu;
    const uint32_t mthd = addr & 0x1FFCu;
    int            err  = -1;
    bool           intr = true;

    if ((addr & 0x1FF0u) == 0x20u) {
        /* NV1 password area */
        if (byte_enables != 0xF)
            err = ILLEGAL_ACCESS;
        else if (chid != (cache1_push1_ & 0x7Fu) && (!caches_ || !ramroEmpty() || !cache1Empty()))
            err = ILLEGAL_ACCESS;
        intr = false;
    } else if ((addr & 0x1FF0u) == 0x10u && (byte_enables == 0x3 || byte_enables == 0xC || byte_enables == 0xF))
        err = RESERVED_ACCESS;
    else if (byte_enables != 0xF)
        err = ILLEGAL_ACCESS;
    else if ((mthd & 0x1F00u) == 0 && mthd != 0)
        err = RESERVED_ACCESS;
    else if (!(cache1_push0_ & 1u))
        err = NO_CACHE_AVAILABLE;
    else if (chid == cache0_chid_ && (cache0_push0_ & 1u))
        err = NO_CACHE_AVAILABLE;
    else if (chid != (cache1_push1_ & 0x7Fu)) {
        if (!ramroEmpty() || !caches_ || !cache1Empty())
            err = NO_CACHE_AVAILABLE;
        else
            switchChannel(chid);
    } else if (cache1_runout_)
        err = CACHE_RAN_OUT;
    else if (!cache1FreeEntries())
        err = FREE_COUNT_OVERRUN;

    if (err >= 0) {
        runout(addr, value, (unsigned int) err, false, byte_enables, intr);
        return;
    }
    pushCache1(addr, value);
    pull();
}

void
Pfifo::pushCache1(uint32_t address, uint32_t data)
{
    const uint32_t slot = cache1Slot(cache1_put_);
    cache1_addr_[slot]  = address & 0xfffcu;
    cache1_data_[slot]  = data;
    cache1_put_         = grayNext(cache1_put_, pointerBits());
}

bool
Pfifo::pushDmaWord()
{
    uint32_t &control = dmaReg(PFIFO_CACHE1_DMA_CTRL);
    if (!(control & 1u) || (intr_ & PFIFO_INTR_DMA_PTE))
        return false;

    uint32_t &state     = dmaReg(PFIFO_CACHE1_DMA_ST);
    uint32_t &remaining = dmaReg(PFIFO_CACHE1_DMA_COUNT);
    if (remaining < 4 || dmaReg(PFIFO_CACHE1_DMA_TGT) != 2) {
        control &= ~1u;
        if (remaining >= 4)
            state |= 1u << 30;
        else
            state &= ~(1u << 30);
        intr_ |= PFIFO_INTR_DMA_PUSHER;
        return true;
    }

    const uint32_t count = (state >> 18) & 0x7ffu;
    if (count && !cache1FreeEntries())
        return false;

    uint32_t      &get  = dmaReg(PFIFO_CACHE1_DMA_GET);
    uint32_t      &tag  = dmaReg(PFIFO_CACHE1_TLB_TAG);
    uint32_t      &pte  = dmaReg(PFIFO_CACHE1_TLB_PTE);
    const uint32_t page = get & 0xfffff000u;
    if (tag != page) {
        // The resource manager puts the object adjustment in GET.
        pte = ramin_.read32(dmaReg(PFIFO_CACHE1_PT_INST) + ((get >> 12) * 4u));
        tag = page;
    }
    if (!(pte & 1u)) {
        tag = 0xffffffffu;
        intr_ |= PFIFO_INTR_DMA_PTE;
        return false;
    }

    const uint32_t address = (pte & 0xfffff000u) | (get & 0xfffu);
    uint8_t bytes[4];
    host_.systemReadBlock(address, bytes, sizeof(bytes));
    const uint32_t word = uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) |
                          (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
    get += 4;
    remaining -= 4;

    if (!count) {
        state = word & 0x1ffcfffc;
    } else {
        const uint32_t method = state & 0x1ffcu;
        pushCache1(state, word);
        state = (state & ~0x1ffc1ffcu) | ((count - 1u) << 18) | ((method + 4u) & 0x1ffcu);
    }
    return true;
}

uint32_t
Pfifo::userRead(uint32_t offset)
{
    const uint32_t addr = offset & 0x7FFFFFu;
    const uint32_t chid = (addr >> 16) & 0x7Fu;
    if ((addr & 0x1FFCu) == 0x10u)
        return freeCount(chid);
    runout(addr & ~3u, 0, ILLEGAL_ACCESS, true, 0xF, true);
    return 0;
}

void
Pfifo::cacheError(uint32_t pull_status, bool cache1)
{
    intr_ |= PFIFO_INTR_CACHE_ERROR;
    cache_error_ |= cache1 ? 0x10u : 0x01u;
    if (cache1)
        cache1_pull0_ |= pull_status;
    else
        cache0_pull0_ |= pull_status;
}

bool
Pfifo::pullCache0()
{
    if (!(cache0_pull0_ & 1u) || cache0_put_ == cache0_get_ || (intr_ & PFIFO_INTR_CACHE_ERROR))
        return false;
    const uint32_t chid = cache0_chid_;
    const uint32_t subc = (cache0_addr_ >> 13) & 7u;
    const uint32_t mthd = cache0_addr_ & 0x1FFCu;
    uint32_t       ctx  = cache0_ctx_;
    if (mthd == 0) {
        const Lookup l = lookup(cache0_data_, chid);
        if (!l.found) {
            cacheError(PFIFO_PULL0_HASH_FAIL, false);
            return false;
        }
        ctx = l.ctx & 0xFFFFFFu;
    }
    if (!(ctx & CTX_ENGINE)) {
        cacheError(PFIFO_PULL0_SOFTWARE, false);
        return false;
    }
    if (!sink_.accept(chid, subc, mthd, cache0_data_, ctx))
        return false;
    sink_.submit(chid, subc, mthd, mthd == 0 ? ctx : cache0_data_, ctx);
    cache0_ctx_ = ctx;
    cache0_get_ ^= 4u;
    return true;
}

bool
Pfifo::pullCache1()
{
    if (!(cache1_pull0_ & 1u) || cache1Empty() || (intr_ & PFIFO_INTR_CACHE_ERROR))
        return false;
    const uint32_t slot = cache1Slot(cache1_get_);
    const uint32_t chid = cache1_push1_ & 0x7Fu;
    const uint32_t subc = (cache1_addr_[slot] >> 13) & 7u;
    const uint32_t mthd = cache1_addr_[slot] & 0x1FFCu;
    const uint32_t data = cache1_data_[slot];

    if (mthd == 0) {
        const Lookup l = lookup(data, chid);
        if (!l.found) {
            cacheError(PFIFO_PULL0_HASH_FAIL, true);
            return false;
        }
        if (!(l.ctx & CTX_ENGINE)) {
            cacheError(PFIFO_PULL0_SOFTWARE, true);
            return false;
        }
        if (!sink_.accept(chid, subc, mthd, data, l.ctx))
            return false;
        const uint32_t ctx = l.ctx & 0xFFFFFFu;
        sink_.submit(chid, subc, 0, ctx, ctx);
        cache1_ctx_[subc] = ctx;
        cache1_pull1_ |= 0x10u;
    } else {
        const uint32_t ctx = cache1_ctx_[subc];
        if (!(ctx & CTX_ENGINE)) {
            cacheError(PFIFO_PULL0_SOFTWARE, true);
            return false;
        }
        if (!sink_.accept(chid, subc, mthd, data, ctx))
            return false;
        sink_.submit(chid, subc, mthd, data, ctx);
    }
    cache1_get_ = grayNext(cache1_get_, pointerBits());
    return true;
}

void
Pfifo::pull()
{
    for (unsigned int n = 0; n < MaxPullsPerCall; n++) {
        if (!pullCache0() && !pullCache1() && !pushDmaWord())
            return;
    }
}

} // namespace Nv3
