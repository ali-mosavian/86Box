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
#ifndef QT_QUICK_SCREENPICTURE_HPP
#define QT_QUICK_SCREENPICTURE_HPP

#include <QColor>
#include <QImage>
#include <QQuickPaintedItem>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

/* Shows a picture of a guest's screen, such as a screenshot or a drawing
   in SVG, whole and centered on black like a monitor shows it, in a box with
   round corners and a thin edge. Without a picture it is the black box. The
   file, on disk or in the resources, is read at the size shown. */
class ScreenPicture : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QUrl source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(qreal radius READ radius WRITE setRadius NOTIFY radiusChanged)
    Q_PROPERTY(QColor edgeColor READ edgeColor WRITE setEdgeColor NOTIFY edgeColorChanged)

public:
    explicit ScreenPicture(QQuickItem *parent = nullptr);

    QUrl   source() const { return file; }
    void   setSource(const QUrl &source);
    qreal  radius() const { return cornerRadius; }
    void   setRadius(qreal radius);
    QColor edgeColor() const { return edge; }
    void   setEdgeColor(const QColor &color);

    void paint(QPainter *painter) override;

signals:
    void sourceChanged();
    void radiusChanged();
    void edgeColorChanged();

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    /* The picture scaled to fit the box, read again when the box changes */
    QImage fitted();

    QUrl   file;
    qreal  cornerRadius = 0;
    QColor edge         = Qt::transparent;
    QImage cache;
};

#endif
