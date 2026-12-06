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
#ifndef QT_QUICK_BOXSHADOW_HPP
#define QT_QUICK_BOXSHADOW_HPP

#include <QColor>
#include <QImage>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

/* The shadow of a card with rounded corners, blurred and moved down like
   "box-shadow: 0 offsetY blur color". The item draws outside the card, so
   place it with anchors.fill on the card and anchors.margins set to -reach. */
class BoxShadow : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(qreal radius READ radius WRITE setRadius NOTIFY shapeChanged)
    Q_PROPERTY(qreal blur READ blur WRITE setBlur NOTIFY shapeChanged)
    Q_PROPERTY(qreal offsetY READ offsetY WRITE setOffsetY NOTIFY shapeChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY shapeChanged)
    /* How far the shadow reaches past the card on any side */
    Q_PROPERTY(qreal reach READ reach NOTIFY shapeChanged)

public:
    explicit BoxShadow(QQuickItem *parent = nullptr);

    qreal  radius() const { return cornerRadius; }
    void   setRadius(qreal radius);
    qreal  blur() const { return blurRadius; }
    void   setBlur(qreal blur);
    qreal  offsetY() const { return offset; }
    void   setOffsetY(qreal offsetY);
    QColor color() const { return shadowColor; }
    void   setColor(const QColor &color);
    qreal  reach() const;

    void paint(QPainter *painter) override;

signals:
    void shapeChanged();

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    void changeShape();

    qreal  cornerRadius = 0;
    qreal  blurRadius   = 0;
    qreal  offset       = 0;
    QColor shadowColor  = Qt::transparent;
    QImage cache;
};

#endif
