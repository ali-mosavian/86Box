/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A picture of a guest's screen: whole, on black, in a box with
 *          round corners. Beigebox.Ui's ScreenPicture, shown in machine
 *          rows, the table and the details.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_screenpicture.hpp"

#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QSvgRenderer>
#include <QtQml/qqmlfile.h>

namespace {

/* A picture file read at the size that fits box: an SVG drawn at that size,
   any other picture read scaled. Null when it can't be read. */
QImage
readFitted(const QString &path, const QSize &box)
{
    if (path.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
        QSvgRenderer svg(path);
        if (!svg.isValid())
            return {};

        QImage image(svg.defaultSize().scaled(box, Qt::KeepAspectRatio), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        svg.render(&painter);
        return image;
    }

    QImageReader reader(path);
    const QSize  whole = reader.size();
    if (whole.isValid())
        reader.setScaledSize(whole.scaled(box, Qt::KeepAspectRatio));
    return reader.read();
}

}

ScreenPicture::ScreenPicture(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
}

void
ScreenPicture::setSource(const QUrl &source)
{
    if (source == file)
        return;

    file  = source;
    cache = {};
    update();
    emit sourceChanged();
}

void
ScreenPicture::setRadius(qreal radius)
{
    if (qFuzzyCompare(radius, cornerRadius))
        return;

    cornerRadius = radius;
    update();
    emit radiusChanged();
}

void
ScreenPicture::setEdgeColor(const QColor &color)
{
    if (color == edge)
        return;

    edge = color;
    update();
    emit edgeColorChanged();
}

void
ScreenPicture::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size())
        cache = {};
}

QImage
ScreenPicture::fitted()
{
    const qreal ratio = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const QSize box   = (size() * ratio).toSize();

    const QString path = QQmlFile::urlToLocalFileOrQrc(file);
    if (!cache.isNull() || path.isEmpty() || box.isEmpty())
        return cache;

    cache = readFitted(path, box);
    if (cache.isNull())
        qWarning("ScreenPicture: could not read %s", qPrintable(path));
    cache.setDevicePixelRatio(ratio);
    return cache;
}

void
ScreenPicture::paint(QPainter *painter)
{
    const QRectF box(0, 0, width(), height());

    QPainterPath shape;
    shape.addRoundedRect(box, cornerRadius, cornerRadius);

    painter->setRenderHint(QPainter::Antialiasing);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->fillPath(shape, Qt::black);

    const QImage picture = fitted();
    if (!picture.isNull()) {
        const QSizeF shown = picture.deviceIndependentSize();
        painter->save();
        painter->setClipPath(shape);
        painter->drawImage(QPointF((width() - shown.width()) / 2, (height() - shown.height()) / 2), picture);
        painter->restore();
    }

    /* The edge sets the screen apart from a dark page */
    painter->setPen(QPen(edge, 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), cornerRadius - 0.5, cornerRadius - 0.5);
}
