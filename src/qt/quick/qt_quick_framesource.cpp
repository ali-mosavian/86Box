/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          FrameSource: the swap of a monitor's frames between the thread
 *          that draws them and the threads that show them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_framesource.hpp"

#include <QMetaMethod>
#include <QMutexLocker>

FrameSource::FrameSource(QObject *parent)
    : QObject(parent)
{
}

QImage
FrameSource::frame(quint64 *number)
{
    pending = false;
    QMutexLocker locked(&lock);
    if (number)
        *number = frontNumber;
    return front;
}

QSize
FrameSource::size() const
{
    QMutexLocker locked(&lock);
    return frontSize;
}

void
FrameSource::setShownSize(const QSizeF &size)
{
    {
        QMutexLocker locked(&lock);
        if (shown == size)
            return;
        shown = size;
    }
    shownSizeChanged(size);
}

QSizeF
FrameSource::shownSize() const
{
    QMutexLocker locked(&lock);
    return shown;
}

void
FrameSource::askForPicture(int tag)
{
    if (isSignalConnected(QMetaMethod::fromSignal(&FrameSource::pictureWanted)))
        emit pictureWanted(tag);
    else
        emit pictureTaken(frame(), tag);
}

void
FrameSource::takePicture(const QImage &picture, int tag)
{
    emit pictureTaken(picture, tag);
}

QImage &
FrameSource::backFrame(const QSize &size, QImage::Format format)
{
    /* A frame someone still holds gets a new one rather than a copy: the
       producer draws all of it anyway */
    if (back.size() != size || back.format() != format || !back.isDetached())
        back = QImage(size, format);
    return back;
}

quint64
FrameSource::publish()
{
    bool    resized;
    quint64 number;
    {
        QMutexLocker locked(&lock);
        front.swap(back);
        resized   = front.size() != frontSize;
        frontSize = front.size();
        number    = ++frontNumber;
    }
    if (resized)
        emit sizeChanged();
    if (!pending.exchange(true))
        emit frameReady();
    return number;
}

void
FrameSource::shownSizeChanged(const QSizeF &)
{
}
