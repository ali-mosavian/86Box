/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          VeriteDebug, the Rendition Vérité's developer options in a build
 *          made with them: the dynarec's options and the card's clocks,
 *          each a form of fields, a blending switch and the dynarec's
 *          statistics. The machine's tools give it; the Tools menu shows
 *          it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_VERITEDEBUG_HPP
#define QT_QUICK_VERITEDEBUG_HPP

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class VeriteDebug : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine's tools give it")

    /* The fields of a form, each { name, text, kind, value, standard } with
       kind "check" or "number"; a number has from, to and decimals, and may
       have a unit and the words zero stands for */
    Q_PROPERTY(QVariantList dynarec READ dynarec NOTIFY optionsChanged)
    Q_PROPERTY(QVariantList clocks READ clocks NOTIFY optionsChanged)
    /* Lets multipass blending take one depth step */
    Q_PROPERTY(bool multipassDepth READ multipassDepth WRITE setMultipassDepth NOTIFY optionsChanged)

public:
    explicit VeriteDebug(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    virtual QVariantList dynarec() const                 = 0;
    virtual QVariantList clocks() const                  = 0;
    virtual bool         multipassDepth() const          = 0;
    virtual void         setMultipassDepth(bool allowed) = 0;

    /* Sets a form's fields by their names, as the form gives them */
    Q_INVOKABLE virtual void setDynarec(const QVariantMap &values) = 0;
    Q_INVOKABLE virtual void setClocks(const QVariantMap &values)  = 0;
    /* Writes the dynarec's statistics to the log */
    Q_INVOKABLE virtual void logStatistics() = 0;

signals:
    void optionsChanged();
};

#endif
