/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          DeviceForm, one device's options as a dialog of the Hardware
 *          page, its fields drawn from the device's device_config_t list.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_DEVICEFORM_HPP
#define QT_HARDWARE_DEVICEFORM_HPP

#include "qt_hardware_clashes.hpp"
#include "qt_hardware_table.hpp"
#include "qt_quick_form.hpp"

#include <QByteArray>
#include <QList>

namespace hardware {

/* What a part's device asks the machine for, from its options as they
   stand: its IRQs, DMA channels and I/O addresses */
QList<Claim> claimsOf(const Host &host, const QString &part, const DeviceRef &ref);

}

class DeviceForm : public Form {
    Q_OBJECT

public:
    /* where says which slot or port it is in, for the subtitle */
    DeviceForm(hardware::Host &host, const hardware::DeviceRef &ref, const QString &where, QObject *parent = nullptr);

    void setValue(const QString &key, const QVariant &value) override;
    void act(const QString &key, const QString &action) override;
    void reset() override;
    void accept() override;

private:
    /* One option of the device, in the device's order */
    struct Option {
        const device_config_t *config;
        /* The fold it sits in: an Advanced or a driver compatibility page */
        QString fold;
        /* Behind the "I know what I'm doing" check */
        bool     guarded = false;
        QVariant stored;
        QVariant value;
    };

    QVariant stored(const device_config_t *config) const;
    QVariant byDefault(const device_config_t *config) const;
    QString  biosNow() const;
    void     update();

    hardware::Host     &host;
    hardware::DeviceRef ref;
    QByteArray          section;
    QList<Option>       options;
    /* The driver compatibility fields can be edited */
    bool unlocked = false;
};

#endif
