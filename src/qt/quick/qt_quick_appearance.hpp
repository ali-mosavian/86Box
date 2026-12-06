/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Light or dark for the Qt Quick UI, from the color_scheme setting
 *          and, when it follows the system, the system's scheme. Theme.qml
 *          picks its colors by it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_APPEARANCE_HPP
#define QT_QUICK_APPEARANCE_HPP

#include <QObject>
#include <QtQml/qqmlregistration.h>

/* Tells the theme whether to draw light or dark. Every QML engine gets its
   own instance; all of them follow the one ColorSchemeSetting. */
class Appearance : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    /* The setting: 0 follows the system, 1 is light, 2 is dark */
    Q_PROPERTY(int scheme READ scheme WRITE setScheme NOTIFY changed)
    Q_PROPERTY(bool dark READ dark NOTIFY changed)

public:
    explicit Appearance(QObject *parent = nullptr);

    int  scheme() const;
    void setScheme(int scheme);
    bool dark() const { return isDark; }

    /* Reads the setting and the system's scheme again */
    Q_INVOKABLE void refresh();

    /* Whether the system asks for dark */
    static bool systemIsDark();

signals:
    void changed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool isDark = false;
};

#endif
