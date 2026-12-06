/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The ready-made setups a new machine can start from, a
 *          configuration and a picture each in setups/. VMManagerSetups
 *          lists them for the Library's first run and new machine dialog.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_SETUPS_HPP
#define QT_VMMANAGER_SETUPS_HPP

#include "qt_vmmanager_hardware.hpp"

#include <QAbstractListModel>
#include <QList>
#include <QUrl>

/* A ready-made machine: a configuration each, with a name, a year and a
   picture of its screen. A new setup is one more line in the table and its
   two files in setups/, <id>.cfg and <id>.svg. */
struct Setup {
    const char *id;
    /* Its name and what the user needs to bring, translated in the "Setup"
       context */
    const char *name;
    const char *note;
    int         year;
    /* The parts its one line names */
    MachineHardware::Kind highlights[3];
    /* The one to offer first */
    bool suggested;

    static const QList<Setup> &all();
    /* The setup with that id, or null */
    static const Setup *find(const QString &id);

    QString configFile() const;
    QUrl    picture() const;
    QString translatedName() const;
    QString translatedNote() const;
    /* Its configuration, as a new machine gets it */
    QString config() const;
};

/* The setups with the roles the Library names */
class VMManagerSetups final : public QAbstractListModel {
    Q_OBJECT

public:
    explicit VMManagerSetups(QObject *parent = nullptr);

    int                    rowCount(const QModelIndex &parent = {}) const override;
    QVariant               data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /* Every row may say something new, as after the ROM set changed */
    void refresh();

private:
    /* Each setup's configuration, read once */
    QList<MachineHardware::Source> sources;
};

#endif
