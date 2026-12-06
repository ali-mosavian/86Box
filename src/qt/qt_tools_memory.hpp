/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The memory of the machine this process runs, for the memory
 *          viewer: read through the debugger core, which never calls a
 *          device's handlers, while the emulator is held.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_TOOLS_MEMORY_HPP
#define QT_TOOLS_MEMORY_HPP

#include "qt_quick_memory.hpp"

#include <QTimer>

class AppGuestMemory final : public GuestMemory {
    Q_OBJECT

public:
    explicit AppGuestMemory(QObject *parent = nullptr);

    QString      machineName() const override;
    bool         running() const override { return wasRunning; }
    bool         read(Space space, quint32 address, quint32 length, quint8 *data, quint8 *classes) override;
    QList<Range> ranges(Space space) override;

private:
    /* Holds the emulator for a read, unless it is busy or resetting */
    static bool hold();

    QTimer watch;
    bool   wasRunning = false;
};

#endif
