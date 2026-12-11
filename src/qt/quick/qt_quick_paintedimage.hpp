/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Beigebox.Ui's PaintedImage: draws an image an interface hands
 *          over as a QImage, scaled to fit with its proportions kept and
 *          centred. The MIDI display shows a synth's screen with it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_PAINTEDIMAGE_HPP
#define QT_QUICK_PAINTEDIMAGE_HPP

#include <QImage>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

class PaintedImage : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QImage image READ image WRITE setImage NOTIFY imageChanged)
    /* Whether there is no image to draw */
    Q_PROPERTY(bool empty READ empty NOTIFY imageChanged)
    /* The image's height for a width, for laying it out */
    Q_PROPERTY(qreal aspect READ aspect NOTIFY imageChanged)

public:
    explicit PaintedImage(QQuickItem *parent = nullptr);

    QImage image() const { return picture; }
    void   setImage(const QImage &image);
    bool   empty() const { return picture.isNull(); }
    qreal  aspect() const;

    void paint(QPainter *painter) override;

signals:
    void imageChanged();

private:
    QImage picture;
};

#endif
