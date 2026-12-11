/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MonitorFrames: the emulator's monitor pictures for the Qt Quick
 *          machine window.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_frames.hpp"

#include "qt_quick_lagmeter.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/video.h>
}

MonitorFrames::MonitorFrames(int monitor, QObject *parent)
    : FrameSource(parent)
    , index(monitor)
{
}

void
MonitorFrames::blit(int x, int y, int width, int height)
{
    const bitmap_t *buffer = monitors[index].target_buffer;
    if (!buffer || (x < 0) || (y < 0) || (width <= 0) || (height <= 0) || ((x + width) > buffer->w)
        || ((y + height) > buffer->h)) {
        video_blit_complete_monitor(index);
        return;
    }

    QImage &frame = backFrame(QSize(width, height));
    for (int row = 0; row < height; ++row)
        video_copy(frame.scanLine(row), &buffer->line[y + row][x], size_t(width) * sizeof(uint32_t));

    /* A raw screenshot the emulator asked for is of exactly this */
    if (monitors[index].mon_screenshots_raw)
        video_screenshot_monitor(reinterpret_cast<uint32_t *>(frame.bits()), 0, 0, int(frame.bytesPerLine() / sizeof(uint32_t)), index);

    /* What the lag meter watches is read before the frame goes */
    LagMeter               *meter = LagMeter::active();
    const bool              timed = meter && meter->watches(this);
    const LagMeter::Samples shows = timed ? LagMeter::samples(frame) : LagMeter::Samples {};

    video_blit_complete_monitor(index);
    const quint64 number = publish();
    if (timed)
        meter->published(number, LagMeter::now(), shows);
}

void
MonitorFrames::shownSizeChanged(const QSizeF &size)
{
    /* The emulator scales the mouse's movement by it */
    monitors[index].mon_picture_x = size.width();
    monitors[index].mon_picture_y = size.height();
}
