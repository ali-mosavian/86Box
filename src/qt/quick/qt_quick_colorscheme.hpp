/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The color_scheme setting, with a signal for its changes.
 *          Appearance follows it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_COLORSCHEME_HPP
#define QT_QUICK_COLORSCHEME_HPP

#include <QObject>

/* The one place the UI reads and changes the color_scheme setting. Every QML
   engine's Appearance and the widget UI listen to it, so a change reaches
   every window at once. */
class ColorSchemeSetting : public QObject {
    Q_OBJECT

public:
    enum Scheme {
        System = 0,
        Light  = 1,
        Dark   = 2
    };
    Q_ENUM(Scheme)

    static ColorSchemeSetting *instance();

    /* The setting; anything out of range counts as following the system */
    Scheme scheme() const;

    /* Changes the setting for this run; saving the configuration is up to
       the caller */
    void setScheme(int scheme);
    /* Announces the setting again, after a change made around it, such as
       loading the configuration again */
    void refresh();

signals:
    void changed();

private:
    ColorSchemeSetting() = default;
};

#endif
