/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          CompositeColours, part of the running Machine: how a composite
 *          monitor decodes a CGA card's colour, tuned while the machine
 *          runs. The app implements it over the emulator; the tests on a
 *          fake.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_COMPOSITECOLOURS_HPP
#define QT_QUICK_COMPOSITECOLOURS_HPP

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class CompositeColours : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine gives its composite colours")

    /* Whether a screen is a composite monitor, so there are any */
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    /* { name, text, from, to, value, standard } each, standard the value a
       real monitor starts at */
    Q_PROPERTY(QVariantList colours READ colours NOTIFY coloursChanged)

public:
    explicit CompositeColours(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    virtual bool         available() const = 0;
    virtual QVariantList colours() const   = 0;

    Q_INVOKABLE virtual void set(const QString &name, double value) = 0;
    /* Back to the standard values */
    Q_INVOKABLE virtual void reset() = 0;
    /* Keeps them as they are now, or goes back to those before the last
       keep */
    Q_INVOKABLE virtual void keep()   = 0;
    Q_INVOKABLE virtual void revert() = 0;

signals:
    void availableChanged();
    void coloursChanged();
};

#endif
