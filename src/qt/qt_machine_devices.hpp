/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineDevices, the running machine's devices for the device
 *          strip: a row for each drive (from the drive descriptors), each
 *          hard disk bus, network card, the sound, the board's LEDs, the
 *          keyboard's lights, the CPU mode and the screen. It reads the
 *          lights from the emulator's indicators only while the strip is
 *          shown, and puts images in, takes them out and makes new ones.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_DEVICES_HPP
#define QT_MACHINE_DEVICES_HPP

#include "qt_machine_disksets.hpp"
#include "qt_machine_images.hpp"
#include "qt_machine_lights.hpp"
#include "qt_machine_rate.hpp"
#include "qt_quick_devices.hpp"

#include <QTimer>

class MachineSound;
struct DriveKind;

class MachineDevices : public Devices {
    Q_OBJECT

public:
    explicit MachineDevices(QObject *parent = nullptr);

    /* Reads every row again, for a machine whose devices changed */
    void refresh();
    /* Reads the lights now, as the strip does while it is shown */
    void readLights();
    /* The machine's own line beside the strip, such as a POST code */
    void showStatusText(const QString &text) { setStatusText(text); }
    /* The machine plays no sound for now, as during fast forward */
    void setSilenced(bool silenced);

    void        invoke(int row, const QString &entry, const QVariantMap &args = {}) override;
    bool        insert(int row, const QUrl &file) override;
    QVariantMap imageForm(int row, const QString &entry) override;
    void        makeImage(int row, const QString &entry, const QVariantMap &values) override;
    void        cancelMaking() override;
    QString     imageFolder() const override;

protected:
    void watchingSet(bool watching) override;

private:
    /* What a row shows */
    struct Source {
        enum Type { DriveRow,
                    Bus,
                    Network,
                    Sound,
                    Led,
                    Key,
                    Cpu,
                    Screen } type;
        int      kind  = -1; /* the drive kind, the bus or the key */
        int      index = -1;
        int      count = 1;
        uint32_t flags = 0;
        int      light = -1; /* the indicator watched, if any */
    };

    QVariantMap rowOf(const Source &source) const;
    QVariantMap driveRow(const Source &source) const;
    void        refreshRow(int row);
    void        refreshSound();
    void        refreshPorts();
    void        checkStart();
    void        madeImage(bool ok, const QString &file);

    QList<Source> sources;
    QTimer          lightTimer;
    QTimer          rateTimer;
    IndicatorLights indicators;
    SteadyRate      refreshRate;
    MachineSound *machineSound = nullptr;
    bool            silent       = false;
    /* The folder of the image used last, for the chooser */
    QString         lastFolder;
    ImageJob      job;
    DiskSets        sets;
    struct {
        int         row = -1;
        QString     entry;
        QVariantMap values;
        bool        cancelled = false;
    } making;
};

#endif
