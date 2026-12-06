/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The memory viewer's reads of this process's machine. Each read
 *          holds the emulator as the old viewer did: it waits a quarter of
 *          a second at most, and leaves memory alone while a hard reset
 *          frees it. debugger_mem_read classes what only a device could
 *          answer for instead of reading it, so no read has side effects.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_tools_memory.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/debugger.h>
#include <86box/mem.h>
#include <86box/plat.h>

int startblit_timeout(int timeout_ms);
}

static_assert((int(GuestMemory::Unmapped) == DEBUGGER_MEM_UNMAPPED) && (int(GuestMemory::Ram) == DEBUGGER_MEM_RAM)
                  && (int(GuestMemory::Rom) == DEBUGGER_MEM_ROM) && (int(GuestMemory::Inaccessible) == DEBUGGER_MEM_INACCESSIBLE)
                  && (int(GuestMemory::Video) == DEBUGGER_MEM_VIDEO),
              "the viewer's classes are the debugger's");
static_assert((int(GuestMemory::Physical) == DEBUGGER_SPACE_PHYSICAL) && (int(GuestMemory::Linear) == DEBUGGER_SPACE_LINEAR),
              "the viewer's spaces are the debugger's");

AppGuestMemory::AppGuestMemory(QObject *parent)
    : GuestMemory(parent)
    , wasRunning(!dopause)
{
    /* The emulator says nothing when it pauses; the viewer looks */
    connect(&watch, &QTimer::timeout, this, [this] {
        if (wasRunning != !dopause) {
            wasRunning = !dopause;
            emit runningChanged();
        }
    });
    watch.start(250);
}

QString
AppGuestMemory::machineName() const
{
    return QString::fromUtf8(vm_name);
}

bool
AppGuestMemory::hold()
{
    if (!startblit_timeout(250))
        return false;
    if (debugger_resetting()) {
        endblit();
        return false;
    }
    return true;
}

bool
AppGuestMemory::read(Space space, quint32 address, quint32 length, quint8 *data, quint8 *classes)
{
    if (!hold())
        return false;
    debugger_mem_read(space, address, length, data, classes);
    endblit();
    return true;
}

QList<GuestMemory::Range>
AppGuestMemory::ranges(Space space)
{
    QList<Range> found;
    if (!hold())
        return found;

    /* A page is mapped when something reads or writes it; in the linear
       space, when its page walk ends in memory the viewer can read */
    const auto add = [&found](quint64 page, bool mapped) {
        if (!mapped)
            return;
        if (!found.isEmpty() && (quint64(found.last().start) + found.last().length == page))
            found.last().length += MEM_GRANULARITY_SIZE;
        else
            found.append({ quint32(page), MEM_GRANULARITY_SIZE });
    };
    if (space == Physical) {
        for (quint64 page = 0; page < MEM_MAPPINGS_NO; page++)
            add(page << MEM_GRANULARITY_BITS, (read_mapping[page] != nullptr) || (write_mapping[page] != nullptr));
    } else {
        for (quint64 page = 0; page < MemoryView::addressSpace; page += MEM_GRANULARITY_SIZE) {
            quint8 byte = 0;
            quint8 kind = Unmapped;
            debugger_mem_read(space, quint32(page), 1, &byte, &kind);
            add(page, readable(kind));
        }
    }
    endblit();
    return found;
}
