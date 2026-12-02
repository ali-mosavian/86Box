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

/* NV3 PFIFO: the PIO and DMA pushers, CACHE0 and CACHE1, RAMHT lookup, RAMRO error log, RAMFC channel
 * switching and the puller feeding PGRAPH. */

#ifndef DOSBOX_NV3_PFIFO_H
#define DOSBOX_NV3_PFIFO_H

#include <stdint.h>

#include "nv3_memory.h"

namespace Nv3 {

/** The engine the puller feeds (PGRAPH). */
class MethodSink {
public:
    virtual ~MethodSink() = default;

    /** Whether a method of the channel can be taken now; false stalls the puller. */
    virtual bool accept(uint32_t chid, uint32_t subc, uint32_t method, uint32_t data, uint32_t context) = 0;

    /** Executes a method. ctx is the RAMHT context of the object bound to the subchannel. */
    virtual void submit(uint32_t chid, uint32_t subc, uint32_t mthd, uint32_t data, uint32_t ctx) = 0;
};

class Pfifo {
public:
    Pfifo(const Ramin &ramin, MethodSink &sink, Host &host)
        : ramin_(ramin)
        , sink_(sink)
        , host_(host)
    {
    }

    /** NV3T (RIVA 128ZX) has a 64-entry CACHE1. */
    void setZX(bool zx)
    {
        zx_ = zx;
    }
    void reset();

    uint32_t read(uint32_t reg);
    void     write(uint32_t reg, uint32_t value);

    /**
     * \brief A write to the USER area.
     *
     * \param offset        offset from the start of the area (BAR0 0x800000)
     * \param byte_enables  bytes of the aligned dword written, bit 0 for the lowest
     */
    void     userWrite(uint32_t offset, uint32_t value, unsigned int byte_enables);
    uint32_t userRead(uint32_t offset);

    /** Runs the pullers until the caches are empty or something stops them. */
    void pull();

    bool interruptPending() const
    {
        return (intr_ & intr_en_) != 0;
    }

    /** Number of free CACHE1 entries times four, as read from USER FREE. */
    uint32_t freeCount(uint32_t chid) const;

    unsigned int cache1Entries() const
    {
        return zx_ ? 64u : 32u;
    }
    static uint32_t grayNext(uint32_t ptr, unsigned int bits);
    static uint32_t grayToLinear(uint32_t ptr, unsigned int bits);

private:
    struct Lookup {
        bool     found;
        uint32_t ctx;
    };

    unsigned int pointerBits() const
    {
        return zx_ ? 7u : 5u;
    }
    uint32_t pointerMask() const
    {
        return ((1u << pointerBits()) - 1u) << 2;
    }
    unsigned int cache1Slot(uint32_t pointer) const;
    unsigned int cache1FreeEntries() const;
    uint32_t     ramroSize() const
    {
        return (ramro_ & 0x10000u) ? 0x2000u : 0x200u;
    }
    bool ramroEmpty() const
    {
        return runout_get_ == runout_put_;
    }
    bool cache1Empty() const
    {
        return cache1_get_ == cache1_put_;
    }

    Lookup    lookup(uint32_t handle, uint32_t chid) const;
    void      runout(uint32_t addr, uint32_t value, unsigned int reason, bool type_read, unsigned int byte_enables,
                     bool interrupt);
    void      switchChannel(uint32_t chid);
    void      pushCache1(uint32_t address, uint32_t data);
    bool      pushDmaWord();
    uint32_t &dmaReg(uint32_t reg);
    bool      pullCache1();
    bool      pullCache0();
    void      cacheError(uint32_t pull_status, bool cache1);

    const Ramin &ramin_;
    MethodSink  &sink_;
    Host        &host_;
    bool         zx_ = false;

    uint32_t wait_retry_ = 0, intr_ = 0, intr_en_ = 0, config_0_ = 0;
    uint32_t ramht_ = 0, ramfc_ = 0, ramro_ = 0;
    uint32_t runout_put_ = 0, runout_get_ = 0;
    uint32_t caches_ = 0, cache_error_ = 0;

    uint32_t cache0_push0_ = 0, cache0_chid_ = 0, cache0_put_ = 0, cache0_get_ = 0, cache0_pull0_ = 0;
    uint32_t cache0_ctx_ = 0, cache0_addr_ = 0, cache0_data_ = 0;

    uint32_t cache1_push0_ = 0, cache1_push1_ = 0, cache1_put_ = 0, cache1_get_ = 0;
    uint32_t cache1_pull0_ = 0, cache1_pull1_ = 0;
    uint32_t cache1_ctx_[8]   = {};
    uint32_t cache1_addr_[64] = {};
    uint32_t cache1_data_[64] = {};
    uint32_t cache1_dma_[9]   = {}; /* 0x3218-0x3238 */
    bool     cache1_runout_   = false;
};

} // namespace Nv3

#endif
