/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A stand-in for the debugger core, the blit lock and the I/O
 *          ports, for the tests of the debugger's logic. See
 *          debugger_core_stubs.hpp.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "debugger_core_stubs.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <gtest/gtest.h>

extern "C" {
#include <86box/debugger.h>
#include <86box/mem.h>
}

namespace stub {

uint8_t           memory[4096];
int               state, lockDepth, ioWidth, ioWrites, ioReads, steps, memoryReads, memoryWrites;
uint32_t          ioValue;
uint16_t          ioPort;
bool              busy;
QVector<uint32_t> breakpoints;

}

using namespace stub;

extern "C" {

int            dopause;
mem_mapping_t *read_mapping[MEM_MAPPINGS_NO], *write_mapping[MEM_MAPPINGS_NO];

static mem_mapping_t mapping;

uint32_t
mem_view_read(int view, uint32_t address, int width)
{
    EXPECT_GT(lockDepth, 0);
    EXPECT_EQ(view, MEM_VIEW_CPU);
    EXPECT_EQ(width, 1);
    ++memoryReads;
    return memory[address & 4095];
}

void
mem_view_write(int view, uint32_t address, uint32_t value, int width)
{
    EXPECT_GT(lockDepth, 0);
    EXPECT_EQ(view, MEM_VIEW_CPU);
    EXPECT_EQ(width, 1);
    ++memoryWrites;
    memory[address & 4095] = value;
}

int
startblit_timeout(int)
{
    if (busy)
        return 0;
    ++lockDepth;
    return 1;
}

void
endblit(void)
{
    --lockDepth;
}

int
debugger_resetting(void)
{
    return 0;
}

void
debugger_attach(int attach)
{
    if (attach)
        state = DEBUGGER_RUN;
}

int
debugger_get_state(void)
{
    return state;
}

int
debugger_stopped(void)
{
    return state == DEBUGGER_BREAK;
}

int
debugger_stopped_partial(void)
{
    return 0;
}

void
debugger_pause(void)
{
    state = DEBUGGER_BREAK;
}

void
debugger_continue(void)
{
    state = DEBUGGER_RUN;
}

void
debugger_step(int count)
{
    steps = count;
    state = DEBUGGER_STEP;
}

int
debugger_stop_reason(void)
{
    return DEBUGGER_STOP_PAUSE;
}

uint32_t
debugger_stop_count(void)
{
    return 0;
}

void
debugger_cpu_format(char *buf, int size)
{
    std::snprintf(buf, size, "EAX 12345678");
}

int
debugger_register(const char *, uint32_t *, uint32_t *)
{
    return 0;
}

int
debugger_register_write(const char *, uint32_t)
{
    return 0;
}

int
debugger_selector_base(uint16_t selector, uint32_t *base)
{
    *base = selector << 4;
    return 1;
}

int
debugger_translate(uint32_t linear, uint32_t *physical)
{
    *physical = linear;
    return 1;
}

void
debugger_mem_read(int, uint32_t address, uint32_t length, uint8_t *data, uint8_t *cls)
{
    for (uint32_t i = 0; i < length; ++i) {
        const uint64_t at = uint64_t(address) + i;
        data[i]           = at < 4096 ? memory[at] : 0xff;
        cls[i]            = at < 4096 ? DEBUGGER_MEM_RAM : DEBUGGER_MEM_UNMAPPED;
    }
}

int
debugger_mem_write(int, uint32_t address, uint8_t value)
{
    EXPECT_GT(lockDepth, 0);
    if (address >= 4096)
        return 0;
    memory[address] = value;
    return 1;
}

int
debugger_breakpoint_present(uint32_t address)
{
    return breakpoints.contains(address);
}

int
debugger_breakpoint_toggle(uint32_t address)
{
    if (breakpoints.removeOne(address))
        return 0;
    if (breakpoints.size() == DEBUGGER_MAX_BREAKPOINTS)
        return -1;
    breakpoints.append(address);
    return 1;
}

int
debugger_breakpoints(uint32_t *list, int max)
{
    const int count = std::min(max, int(breakpoints.size()));
    std::copy_n(breakpoints.begin(), count, list);
    return count;
}

void
debugger_breakpoints_clear(void)
{
    breakpoints.clear();
}

static uint32_t
ioAccess(uint16_t port, int width)
{
    EXPECT_GT(lockDepth, 0);
    ioPort  = port;
    ioWidth = width;
    return 0x12345678;
}

uint8_t
inb(uint16_t port)
{
    ++ioReads;
    return ioAccess(port, 1);
}

uint16_t
inw(uint16_t port)
{
    ++ioReads;
    return ioAccess(port, 2);
}

uint32_t
inl(uint16_t port)
{
    ++ioReads;
    return ioAccess(port, 4);
}

void
outb(uint16_t port, uint8_t value)
{
    ++ioWrites;
    ioAccess(port, 1);
    ioValue = value;
}

void
outw(uint16_t port, uint16_t value)
{
    ++ioWrites;
    ioAccess(port, 2);
    ioValue = value;
}

void
outl(uint16_t port, uint32_t value)
{
    ++ioWrites;
    ioAccess(port, 4);
    ioValue = value;
}
}

void
stub::reset()
{
    busy      = false;
    lockDepth = ioReads = ioWrites = ioWidth = steps = memoryReads = memoryWrites = 0;
    state                                                                         = DEBUGGER_RUN;
    breakpoints.clear();
    std::memset(memory, 0, sizeof(memory));
    std::fill(std::begin(read_mapping), std::end(read_mapping), nullptr);
    std::fill(std::begin(write_mapping), std::end(write_mapping), nullptr);
    read_mapping[0] = &mapping;
}
