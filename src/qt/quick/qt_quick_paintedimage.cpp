/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Beigebox.Ui's PaintedImage, an image handed over as a QImage.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_paintedimage.hpp"

#include <QPainter>

PaintedImage::PaintedImage(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
}

void
PaintedImage::setImage(const QImage &image)
{
    picture = image;
    emit imageChanged();
    update();
}

qreal
PaintedImage::aspect() const
{
    return picture.isNull() ? 0 : qreal(picture.height()) / qreal(picture.width());
}

void
PaintedImage::paint(QPainter *painter)
{
    if (picture.isNull())
        return;

    const QSizeF size = QSizeF(picture.size()).scaled(QSizeF(width(), height()), Qt::KeepAspectRatio);
    const QRectF place((width() - size.width()) / 2, (height() - size.height()) / 2, size.width(), size.height());
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(place, picture);
}
