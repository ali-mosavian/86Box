/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          A machine's memory in the test's own bytes, for the memory
 *          viewer's tests: RAM from 0, a ROM at the top of the first
 *          megabyte, a stretch only a device answers for, and nothing
 *          elsewhere. The test can make it busy and pause it, and sees
 *          each read.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef FAKE_MEMORY_HPP
#define FAKE_MEMORY_HPP

#include "qt_quick_memory.hpp"

#include <cstring>

class FakeMemory final : public GuestMemory {
public:
    static constexpr quint32 ramSize           = 0xa0000;
    static constexpr quint32 inaccessibleStart = 0xa0000;
    static constexpr quint32 inaccessibleEnd   = 0xb0000;
    static constexpr quint32 videoStart        = 0xb0000;
    static constexpr quint32 videoEnd          = 0xc0000;
    static constexpr quint32 romStart          = 0xf0000;
    static constexpr quint32 romEnd            = 0x100000;

    FakeMemory()
        : ram(int(ramSize), 0)
        , video(int(videoEnd - videoStart), 0)
        , rom(int(romEnd - romStart), char(0xea))
    {
    }

    QString machineName() const override { return QStringLiteral("MS-DOS 6.22"); }
    bool    running() const override { return isRunning; }

    bool read(Space space, quint32 address, quint32 length, quint8 *data, quint8 *classes) override
    {
        reads++;
        lastSpace = space;
        if (busy)
            return false;
        for (quint32 i = 0; i < length; i++) {
            const quint64 at   = quint64(address) + i;
            quint8        kind = Unmapped;
            quint8        byte = 0xff;
            if (at < ramSize) {
                kind = Ram;
                byte = quint8(ram[int(at)]);
            } else if ((at >= inaccessibleStart) && (at < inaccessibleEnd)) {
                kind = Inaccessible;
            } else if ((at >= videoStart) && (at < videoEnd)) {
                kind = Video;
                byte = quint8(video[int(at - videoStart)]);
            } else if ((at >= romStart) && (at < romEnd)) {
                kind = Rom;
                byte = quint8(rom[int(at - romStart)]);
            }
            data[i]    = byte;
            classes[i] = kind;
        }
        return true;
    }

    QList<Range> ranges(Space) override
    {
        if (busy)
            return {};
        return {
            { 0,          inaccessibleEnd       },
            { videoStart, videoEnd - videoStart },
            { romStart,   romEnd - romStart     },
        };
    }

    /* Writes bytes as the guest would */
    void poke(quint32 address, const QByteArray &bytes)
    {
        for (int i = 0; i < bytes.size(); i++) {
            const quint32 at = address + quint32(i);
            if (at < ramSize)
                ram[int(at)] = bytes[i];
            else if ((at >= videoStart) && (at < videoEnd))
                video[int(at - videoStart)] = bytes[i];
        }
    }

    void setRunning(bool running)
    {
        isRunning = running;
        emit runningChanged();
    }

    QByteArray ram;
    QByteArray video;
    QByteArray rom;
    bool       busy      = false;
    bool       isRunning = true;
    int        reads     = 0;
    Space      lastSpace = Physical;
};

#endif
