/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          FrameSource, the pictures one guest monitor draws, as the Qt
 *          Quick UI shows them: the newest frame and its size. The app
 *          fills one per monitor from the emulator's blit; GuestScreen
 *          draws it and says back at what size.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_FRAMESOURCE_HPP
#define QT_QUICK_FRAMESOURCE_HPP

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QSize>
#include <QSizeF>
#include <QtQml/qqmlregistration.h>

#include <atomic>

/* The frames of one guest monitor. A producer thread fills the back frame
   and publishes it; any thread takes the newest one. The frames share their
   pixels, so taking one copies nothing, and the producer draws over a frame
   again once nobody holds it any more.

   It is also the way back from whatever shows the frames: the size they are
   shown at, and a picture of them as shown, for screenshots. */
class FrameSource : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its monitors' frames")

    /* The newest frame's size in guest pixels */
    Q_PROPERTY(QSize size READ size NOTIFY sizeChanged)

public:
    explicit FrameSource(QObject *parent = nullptr);

    /* The newest frame; any thread. A null image until the first one. With
       number, also its number: frames are numbered from 1 as published. */
    QImage frame(quint64 *number = nullptr);
    QSize  size() const;

    /* What shows the frames tells the size it shows them at, in device-
       independent pixels */
    void   setShownSize(const QSizeF &size);
    QSizeF shownSize() const;

    /* Asks for a picture of the frames as they are shown. What shows them
       answers with takePicture(); with nothing showing them, the newest frame
       is the answer. tag comes back with it, to tell requests apart. */
    void askForPicture(int tag);
    /* The answer to askForPicture() */
    void takePicture(const QImage &picture, int tag);

signals:
    /* A new frame is there to take. Emitted on the producer's thread, once
       until a frame is taken. */
    void frameReady();
    void sizeChanged();
    /* What shows the frames should answer with takePicture() */
    void pictureWanted(int tag);
    void pictureTaken(const QImage &picture, int tag);

protected:
    /* The producer's frame to draw into, of that size and format, all of
       which it draws; drawn over in place when nobody else holds it */
    QImage &backFrame(const QSize &size, QImage::Format format = QImage::Format_RGB32);
    /* Makes the back frame the newest one; its number */
    quint64 publish();
    /* Called when the shown size changes; the app keeps the emulator's mouse
       scaling to it */
    virtual void shownSizeChanged(const QSizeF &size);

private:
    mutable QMutex    lock;
    QImage            front;
    QImage            back;
    QSize             frontSize;
    quint64           frontNumber = 0;
    QSizeF            shown;
    std::atomic<bool> pending { false };
};

#endif
