/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Reads a machine's drives and the images in them from its
 *          configuration. The Library's drive list and disk sizes, the
 *          store's blank disks and the image checks build on it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_DRIVES_HPP
#define QT_VMMANAGER_DRIVES_HPP

#include "qt_vmmanager_parts.hpp"

#include <QDir>
#include <QList>
#include <QString>

namespace MachineDrives {

using Config = MachineParts::Config;

struct Drive {
    /* "hdd", "cd", "floppy" or "removable" */
    QString kind;
    /* What the user calls it, numbered when there are more of its kind */
    QString name;
    /* The image in it as the configuration names it, empty for none */
    QString image;
    /* That image's full path */
    QString path;
    /* A hard disk's shape, when the configuration says; else all 0 */
    struct Geometry {
        int sectors   = 0;
        int heads     = 0;
        int cylinders = 0;
    } geometry;
    /* How much the drive holds, when the configuration says; else 0 */
    qint64 capacity = 0;
    /* Its id in a running machine's strip, such as "floppy:0"; empty for
       a hard disk, which has none */
    QString id;
    /* Where the configuration keeps its image: the section and the key */
    QString section;
    QString imageKey;
};

/* The drives a configuration gives a machine: hard disks, CD-ROM drives,
   floppy drives, then other removable drives. Images named without a folder
   are in machineDir, as the emulator reads them. */
QList<Drive> read(const Config &config, const QDir &machineDir);

/* The drives whose image is named but not there */
QList<Drive> missingImages(const QList<Drive> &drives);

/* How much the hard disks among drives hold together, in bytes */
qint64 hardDiskBytes(const QList<Drive> &drives);

/* A configuration's text by section and key, as the emulator writes it */
Config parse(const QString &text);

/* Whether an image file is a hard disk's, by its kind: VHD, HDI, HDX,
   NHD, HDD, or a raw image larger than any floppy */
bool isHardDiskImage(const QString &path);

/* The configuration's text with an image in the drive with that id, or
   with none named in the first drive that takes it: a disc image in the
   first CD-ROM drive, any other in the first floppy drive. Empty when the
   machine has no such drive. */
QString withImage(const QString &text, const QString &image, const QString &drive = {});
}

#endif
