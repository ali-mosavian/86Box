/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineTools, part of the running Machine: the tools for looking
 *          into it, such as the slow CPU, a trace, an NMI and its slots.
 *          The app implements it over the emulator; the tests on a fake.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MACHINETOOLS_HPP
#define QT_QUICK_MACHINETOOLS_HPP

#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include "qt_quick_veritedebug.hpp"

class MachineTools : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine gives its tools")

    /* The CPU runs every instruction one by one, slow but exact */
    Q_PROPERTY(bool slowCpu READ slowCpu WRITE setSlowCpu NOTIFY slowCpuChanged)
    Q_PROPERTY(bool canSlowCpu READ canSlowCpu NOTIFY abilitiesChanged)
    Q_PROPERTY(bool tracing READ tracing WRITE setTracing NOTIFY tracingChanged)
    Q_PROPERTY(bool canTrace READ canTrace CONSTANT)
    /* The buses whose slots can be listed, such as "PCI" */
    Q_PROPERTY(QStringList slotBuses READ slotBuses NOTIFY abilitiesChanged)
    /* The Vérité's developer options; null in a build without them */
    Q_PROPERTY(VeriteDebug *verite READ verite CONSTANT)

public:
    explicit MachineTools(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    virtual bool        slowCpu() const       = 0;
    virtual void        setSlowCpu(bool slow) = 0;
    virtual bool        canSlowCpu() const    = 0;
    virtual bool        tracing() const       = 0;
    virtual void        setTracing(bool on)   = 0;
    virtual bool        canTrace() const      = 0;
    virtual QStringList slotBuses() const     = 0;
    virtual VeriteDebug *verite() const { return nullptr; }

    Q_INVOKABLE virtual void sendNmi() = 0;

signals:
    void slowCpuChanged();
    void tracingChanged();
    void abilitiesChanged();
};

#endif
