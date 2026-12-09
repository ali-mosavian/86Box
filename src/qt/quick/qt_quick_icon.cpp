/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A line icon drawn from the SVGs in quick/icons in any color.
 *          Beigebox.Ui's Icon, used by buttons, rows, fields and menus.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_icon.hpp"

#include <QFile>
#include <QHash>
#include <QPainter>

namespace {

const QString iconPath = QStringLiteral(":/qt/qml/Beigebox/Ui/icons/%1.svg");

/* The shapes of an icon: what its file has inside the root <svg> element. The
   root's own styling is only there to view the file; the Icon draws with its
   own. Read once. */
QByteArray
iconShapes(const QString &name)
{
    static QHash<QString, QByteArray> cache;

    auto it = cache.constFind(name);
    if (it != cache.constEnd())
        return *it;

    QByteArray shapes;
    QFile      file(iconPath.arg(name));
    if (file.open(QIODevice::ReadOnly)) {
        const QByteArray source = file.readAll();
        const qsizetype  root   = source.indexOf("<svg");
        const qsizetype  open   = source.indexOf('>', root);
        const qsizetype  close  = source.lastIndexOf("</svg>");
        if ((root >= 0) && (open > root) && (close > open))
            shapes = source.mid(open + 1, close - open - 1).trimmed();
    }
    cache.insert(name, shapes);
    return shapes;
}

}

Icon::Icon(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setImplicitSize(16, 16);
    setAntialiasing(true);
}

void
Icon::setName(const QString &name)
{
    if (name == iconName)
        return;

    iconName = name;
    reload();
    emit nameChanged();
}

void
Icon::setColor(const QColor &color)
{
    if (color == iconColor)
        return;

    iconColor = color;
    reload();
    emit colorChanged();
}

void
Icon::setSmall(bool small)
{
    if (small == isSmall)
        return;

    isSmall = small;
    setImplicitSize(small ? 12 : 16, small ? 12 : 16);
    reload();
    emit smallChanged();
}

void
Icon::setFilled(bool filled)
{
    if (filled == isFilled)
        return;

    isFilled = filled;
    reload();
    emit filledChanged();
}

bool
Icon::exists(const QString &name)
{
    return !iconShapes(name).isEmpty();
}

void
Icon::reload()
{
    const QByteArray shapes = iconShapes(iconName);

    if (shapes.isEmpty() && !iconName.isEmpty())
        qWarning("Icon: there is no icon named \"%s\"", qPrintable(iconName));

    /* Lines on a 24 unit grid, 1.6 units wide; 2 units in a small icon, so
       its lines stay a pixel wide at 12 px */
    const QString    color = iconColor.name(QColor::HexRgb);
    const QByteArray svg   = QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" fill=\"%4\" fill-opacity=\"%2\" "
                                            "stroke=\"%1\" stroke-opacity=\"%2\" stroke-width=\"%3\" "
                                            "stroke-linecap=\"round\" stroke-linejoin=\"round\">")
                               .arg(color)
                               .arg(iconColor.alphaF())
                               .arg(isSmall ? 2.0 : 1.6)
                               .arg(isFilled ? color : QStringLiteral("none"))
                               .toLatin1()
        + shapes + "</svg>";

    renderer.load(shapes.isEmpty() ? QByteArray() : svg);
    update();
}

void
Icon::paint(QPainter *painter)
{
    if (!renderer.isValid())
        return;

    painter->setRenderHint(QPainter::Antialiasing);
    renderer.render(painter, QRectF(0, 0, width(), height()));
}
