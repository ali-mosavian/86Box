/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MenuBarKeys, the keys that open a window's menu bar from the
 *          keyboard, as Windows and GNOME have them: Alt pressed and let
 *          go with nothing in between, or F10. The Library's window opens
 *          its first menu on them; a machine's window, whose keys are the
 *          guest's, does not use it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MENUBARKEYS_HPP
#define QT_QUICK_MENUBARKEYS_HPP

#include <QObject>
#include <QPointer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

class MenuBarKeys : public QObject {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)

public:
    explicit MenuBarKeys(QObject *parent = nullptr);

    QWindow *window() const { return target; }
    void     setWindow(QWindow *window);
    bool     enabled() const { return on; }
    void     setEnabled(bool enabled);

signals:
    void windowChanged();
    void enabledChanged();
    /* The user asked for the menu bar */
    void activated();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QPointer<QWindow> target;
    bool              on = true;
    /* Alt is down with nothing else pressed since */
    bool altAlone = false;
};

#endif
