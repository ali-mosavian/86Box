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
#ifndef QT_QUICK_ICON_HPP
#define QT_QUICK_ICON_HPP

#include <QColor>
#include <QQuickPaintedItem>
#include <QSvgRenderer>
#include <QtQml/qqmlregistration.h>

/* Draws one of the line icons in quick/icons, in any color. The files give
   the shapes on a 24 unit grid; the Icon sets how they are stroked. */
class Icon : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString name READ name WRITE setName NOTIFY nameChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    Q_PROPERTY(bool small READ small WRITE setSmall NOTIFY smallChanged)
    /* Its shapes filled in its color too, as a starred star */
    Q_PROPERTY(bool filled READ filled WRITE setFilled NOTIFY filledChanged)

public:
    explicit Icon(QQuickItem *parent = nullptr);

    QString name() const { return iconName; }
    void    setName(const QString &name);
    QColor  color() const { return iconColor; }
    void    setColor(const QColor &color);
    bool    small() const { return isSmall; }
    void    setSmall(bool small);
    bool    filled() const { return isFilled; }
    void    setFilled(bool filled);

    void paint(QPainter *painter) override;

    /* Whether an icon of that name exists */
    Q_INVOKABLE static bool exists(const QString &name);

signals:
    void nameChanged();
    void colorChanged();
    void smallChanged();
    void filledChanged();

private:
    void reload();

    QString      iconName;
    QColor       iconColor = Qt::black;
    bool         isSmall   = false;
    bool         isFilled  = false;
    QSvgRenderer renderer;
};

#endif
