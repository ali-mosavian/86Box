/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          PointerWatch: whether the pointer is over a window and where,
 *          from the window's own events. It takes no part in what the
 *          window's items do with the pointer, as a hover handler over
 *          them would. TopEdgeReveal follows it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_POINTERWATCH_HPP
#define QT_QUICK_POINTERWATCH_HPP

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

class PointerWatch : public QObject {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    /* Whether the pointer is over the window */
    Q_PROPERTY(bool inside READ inside NOTIFY insideChanged)
    /* Where in the window the pointer was last */
    Q_PROPERTY(QPointF position READ position NOTIFY positionChanged)

public:
    explicit PointerWatch(QObject *parent = nullptr);

    QWindow *window() const { return target; }
    void     setWindow(QWindow *window);
    bool     inside() const { return in; }
    QPointF  position() const { return at; }

signals:
    void windowChanged();
    void insideChanged();
    void positionChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void setInside(bool inside);
    void setPosition(const QPointF &position);

    QPointer<QWindow> target;
    bool              in = false;
    QPointF           at;
};

#endif
