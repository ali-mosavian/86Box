/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Disk sets for the device strip: the disks of one program,
 *          such as six setup floppies, in order for one drive, and which
 *          of them went in last. The emulator knows nothing of them; the
 *          strip puts the disks in with the drive's usual mount, and the
 *          sets are kept in the machine's configuration.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_DISKSETS_HPP
#define QT_MACHINE_DISKSETS_HPP

#include <QStringList>

#include <functional>

class DiskSets {
public:
    /* Reads and writes a setting by its key; writing an empty value
       removes the setting */
    using Read  = std::function<QString(const QString &key)>;
    using Write = std::function<void(const QString &key, const QString &value)>;

    struct Set {
        QString     name;
        QStringList images;
        /* The disk that went in last, -1 before the first */
        int at = -1;

        bool valid() const { return !images.isEmpty(); }
        /* Whether a disk comes after the one that went in last */
        bool hasNext() const { return at + 1 < images.size(); }
    };

    /* The most disks a set keeps */
    static constexpr int MaxDisks = 99;

    DiskSets(Read read, Write write);

    /* The set of a drive, by the drive's row id such as floppy:0 */
    Set of(const QString &drive) const;
    /* Makes a set of the images, in their order, named after their folder;
       the first goes in first. Fewer than two images make no set. */
    void make(const QString &drive, const QStringList &images);
    /* Puts more images at the end of the set */
    void add(const QString &drive, const QStringList &images);
    /* The image that goes in next, which becomes the last one in; empty
       at the end of the set */
    QString next(const QString &drive);
    /* An image went into the drive: one of the set's becomes the last one
       in; any other ends the set */
    void follow(const QString &drive, const QString &image);
    void end(const QString &drive);

private:
    void write(const QString &drive, const Set &set, int oldCount);

    Read  reader;
    Write writer;
};

#endif
