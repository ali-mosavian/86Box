/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MonitorFrames, the frames of one of the emulator's monitors for
 *          the Qt Quick machine window: filled by the emulator's blit, with
 *          the raw screenshots the emulator asks for on the way, and the
 *          size they are shown at given back for the mouse.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_FRAMES_HPP
#define QT_MACHINE_FRAMES_HPP

#include "qt_quick_framesource.hpp"

class MonitorFrames final : public FrameSource {
    Q_OBJECT

public:
    explicit MonitorFrames(int monitor, QObject *parent = nullptr);

    int monitor() const { return index; }

    /* Takes the part of the monitor's picture the emulator drew, on the
       emulator's blit thread */
    void blit(int x, int y, int width, int height);

protected:
    void shownSizeChanged(const QSizeF &size) override;

private:
    const int index;
};

#endif
