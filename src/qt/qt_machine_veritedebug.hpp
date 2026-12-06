/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorVeriteDebug: the Rendition Vérité's developer options
 *          over the card's debug hooks, in a build made with
 *          RDV2X_DEBUG_MENU. The machine's tools hold it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_VERITEDEBUG_HPP
#define QT_MACHINE_VERITEDEBUG_HPP

#include "qt_quick_veritedebug.hpp"

class EmulatorVeriteDebug final : public VeriteDebug {
    Q_OBJECT

public:
    explicit EmulatorVeriteDebug(QObject *parent = nullptr);

    QVariantList dynarec() const override;
    QVariantList clocks() const override;
    bool         multipassDepth() const override;
    void         setMultipassDepth(bool allowed) override;
    void         setDynarec(const QVariantMap &values) override;
    void         setClocks(const QVariantMap &values) override;
    void         logStatistics() override;
};

#endif
