/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineMouse, part of the running Machine: whether the machine
 *          holds the mouse and how it is freed, and how the pointer
 *          reaches the guest, as a mouse or a tablet. The app implements
 *          it over the emulator; the tests on a fake.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MACHINEMOUSE_HPP
#define QT_QUICK_MACHINEMOUSE_HPP

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class MachineMouse : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine gives its mouse")

    Q_PROPERTY(bool captured READ captured NOTIFY capturedChanged)
    /* Whether the pointer or the keys can be captured at all */
    Q_PROPERTY(bool canCapture READ canCapture NOTIFY abilitiesChanged)
    /* What follows the keys that free the mouse, in words: "frees it", or
       with a mouse button that does too, "or the middle button frees it" */
    Q_PROPERTY(QString releaseHint READ releaseHint NOTIFY abilitiesChanged)
    Q_PROPERTY(Mode mode READ mode WRITE setMode NOTIFY optionsChanged)
    Q_PROPERTY(bool canMouse READ canMouse NOTIFY abilitiesChanged)
    Q_PROPERTY(bool canTablet READ canTablet NOTIFY abilitiesChanged)
    Q_PROPERTY(TabletTool tabletTool READ tabletTool WRITE setTabletTool NOTIFY optionsChanged)
    Q_PROPERTY(bool hasTabletTool READ hasTabletTool NOTIFY abilitiesChanged)
    /* Whether the mouse's movement reaches the guest every frame */
    Q_PROPERTY(bool everyFrame READ everyFrame WRITE setEveryFrame NOTIFY optionsChanged)

public:
    enum Mode {
        Mouse,
        Tablet,
        /* A tablet, with the pointer a crosshair */
        TabletCross,
    };
    Q_ENUM(Mode)

    enum TabletTool {
        Pen,
        Puck,
    };
    Q_ENUM(TabletTool)

    explicit MachineMouse(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    virtual bool       captured() const               = 0;
    virtual bool       canCapture() const             = 0;
    virtual QString    releaseHint() const            = 0;
    virtual Mode       mode() const                   = 0;
    virtual void       setMode(Mode mode)             = 0;
    virtual bool       canMouse() const               = 0;
    virtual bool       canTablet() const              = 0;
    virtual TabletTool tabletTool() const             = 0;
    virtual void       setTabletTool(TabletTool tool) = 0;
    virtual bool       hasTabletTool() const          = 0;
    virtual bool       everyFrame() const             = 0;
    virtual void       setEveryFrame(bool on)         = 0;

    Q_INVOKABLE virtual void release() = 0;

signals:
    void capturedChanged();
    void abilitiesChanged();
    void optionsChanged();
};

#endif
