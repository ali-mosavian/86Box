/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A soft shadow under a rounded card, drawn as a CSS box-shadow
 *          is. PopoverFrame puts two under every popover and menu.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_boxshadow.hpp"

#include <QPainter>
#include <QPainterPath>

#include <cmath>
#include <vector>

namespace {

/* One pass of a box blur over rows (step 1) or columns (step = width) */
void
boxBlur(std::vector<float> &src, std::vector<float> &dst, int lines, int length, int lineStep, int step, int radius)
{
    const float scale = 1.0f / (float) (2 * radius + 1);

    for (int line = 0; line < lines; line++) {
        const int base = line * lineStep;
        float     sum  = 0;

        /* Pixels outside the image count as clear */
        for (int i = 0; i <= radius && i < length; i++)
            sum += src[base + i * step];

        for (int i = 0; i < length; i++) {
            dst[base + i * step] = sum * scale;

            const int in  = i + radius + 1;
            const int out = i - radius;
            if (in < length)
                sum += src[base + in * step];
            if (out >= 0)
                sum -= src[base + out * step];
        }
    }

    src.swap(dst);
}

/* Blurs a coverage mask close to a Gaussian of the given deviation, with three
   box blurs each way */
void
gaussianBlur(std::vector<float> &mask, int width, int height, qreal sigma)
{
    if (sigma <= 0)
        return;

    /* Box sizes whose three passes add up to the Gaussian's variance */
    const int    passes = 3;
    const double ideal  = std::sqrt((12.0 * sigma * sigma / passes) + 1.0);
    int          lower  = (int) std::floor(ideal);
    if ((lower % 2) == 0)
        lower--;
    const int upper   = lower + 2;
    const int toLower = (int) std::round((12.0 * sigma * sigma - passes * lower * lower - 4.0 * passes * lower - 3.0 * passes) / (-4.0 * lower - 4.0));

    std::vector<float> scratch(mask.size());
    for (int pass = 0; pass < passes; pass++) {
        const int radius = (((pass < toLower) ? lower : upper) - 1) / 2;
        boxBlur(mask, scratch, height, width, width, 1, radius);
        boxBlur(mask, scratch, width, height, 1, width, radius);
    }
}

}

BoxShadow::BoxShadow(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
}

void
BoxShadow::setRadius(qreal radius)
{
    if (qFuzzyCompare(radius, cornerRadius))
        return;
    cornerRadius = radius;
    changeShape();
}

void
BoxShadow::setBlur(qreal blur)
{
    if (qFuzzyCompare(blur, blurRadius))
        return;
    blurRadius = qMax<qreal>(0, blur);
    changeShape();
}

void
BoxShadow::setOffsetY(qreal offsetY)
{
    if (qFuzzyCompare(offsetY, offset))
        return;
    offset = offsetY;
    changeShape();
}

void
BoxShadow::setColor(const QColor &color)
{
    if (color == shadowColor)
        return;
    shadowColor = color;
    changeShape();
}

qreal
BoxShadow::reach() const
{
    return std::ceil(blurRadius + std::abs(offset));
}

void
BoxShadow::changeShape()
{
    cache = QImage();
    update();
    emit shapeChanged();
}

void
BoxShadow::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        cache = QImage();
        update();
    }
}

void
BoxShadow::paint(QPainter *painter)
{
    const int   width  = (int) std::ceil(this->width());
    const int   height = (int) std::ceil(this->height());
    const qreal margin = reach();

    if ((width <= 0) || (height <= 0) || (shadowColor.alpha() == 0))
        return;

    if (cache.isNull()) {
        /* The card's coverage, moved down by the offset */
        QImage shape(width, height, QImage::Format_Alpha8);
        shape.fill(0);
        {
            QPainter     shapePainter(&shape);
            QPainterPath path;
            path.addRoundedRect(QRectF(margin, margin + offset, width - 2 * margin, height - 2 * margin),
                                cornerRadius, cornerRadius);
            shapePainter.setRenderHint(QPainter::Antialiasing);
            shapePainter.fillPath(path, Qt::black);
        }

        std::vector<float> mask((size_t) width * height);
        for (int y = 0; y < height; y++) {
            const uchar *line = shape.constScanLine(y);
            for (int x = 0; x < width; x++)
                mask[(size_t) y * width + x] = line[x] / 255.0f;
        }

        /* CSS blurs with a Gaussian of half the blur radius */
        gaussianBlur(mask, width, height, blurRadius / 2.0);

        cache             = QImage(width, height, QImage::Format_ARGB32_Premultiplied);
        const float red   = shadowColor.redF();
        const float green = shadowColor.greenF();
        const float blue  = shadowColor.blueF();
        const float alpha = shadowColor.alphaF();
        for (int y = 0; y < height; y++) {
            auto *line = reinterpret_cast<QRgb *>(cache.scanLine(y));
            for (int x = 0; x < width; x++) {
                const float a = qBound(0.0f, mask[(size_t) y * width + x], 1.0f) * alpha;
                line[x]       = qRgba(qRound(red * a * 255), qRound(green * a * 255), qRound(blue * a * 255), qRound(a * 255));
            }
        }
    }

    painter->drawImage(QPointF(0, 0), cache);
}
