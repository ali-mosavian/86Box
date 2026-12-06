/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorComposite, the running machine's composite colours for
 *          the Qt Quick window, over the emulator's CGA composite decoder.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_COMPOSITE_HPP
#define QT_MACHINE_COMPOSITE_HPP

#include <array>

#include "qt_quick_compositecolours.hpp"

class EmulatorComposite final : public CompositeColours {
    Q_OBJECT

public:
    explicit EmulatorComposite(QObject *parent = nullptr);

    bool         available() const override;
    QVariantList colours() const override;
    void         set(const QString &name, double value) override;
    void         reset() override;
    void         keep() override;
    void         revert() override;

    /* The machine was built again, perhaps with other monitors */
    void hardwareUpdated();

private:
    std::array<int, 5> kept {};
};

#endif
