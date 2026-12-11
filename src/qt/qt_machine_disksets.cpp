/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Disk sets for the device strip, kept as settings: for a drive
 *          floppy:0, floppy_0_name, floppy_0_at and floppy_0_disk_01 on.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_disksets.hpp"

#include <QDir>
#include <QFileInfo>

namespace {

QString
keyOf(const QString &drive, const QString &what)
{
    return QString(drive).replace(QLatin1Char(':'), QLatin1Char('_')) + QLatin1Char('_') + what;
}

QString
diskKey(const QString &drive, int disk)
{
    return keyOf(drive, QStringLiteral("disk_%1").arg(disk + 1, 2, 10, QLatin1Char('0')));
}

/* The same file whether or not it went in write-protected */
QString
fileOf(const QString &image)
{
    return image.startsWith(QStringLiteral("wp://")) ? image.mid(5) : image;
}

} // namespace

DiskSets::DiskSets(Read read, Write write)
    : reader(std::move(read))
    , writer(std::move(write))
{
}

DiskSets::Set
DiskSets::of(const QString &drive) const
{
    Set set;
    for (int disk = 0; disk < MaxDisks; disk++) {
        const QString image = reader(diskKey(drive, disk));
        if (image.isEmpty())
            break;
        set.images.append(image);
    }
    if (set.images.size() < 2)
        return {};
    set.name     = reader(keyOf(drive, QStringLiteral("name")));
    bool      ok = false;
    const int at = reader(keyOf(drive, QStringLiteral("at"))).toInt(&ok);
    set.at       = ok ? qBound(-1, at, int(set.images.size()) - 1) : -1;
    return set;
}

void
DiskSets::make(const QString &drive, const QStringList &images)
{
    const int old = int(of(drive).images.size());
    if (images.size() < 2) {
        write(drive, {}, old);
        return;
    }
    Set set;
    set.images = images.mid(0, MaxDisks);
    set.name   = QFileInfo(fileOf(images.first())).dir().dirName();
    set.at     = 0;
    write(drive, set, old);
}

void
DiskSets::add(const QString &drive, const QStringList &images)
{
    Set       set = of(drive);
    const int old = int(set.images.size());
    if (!set.valid()) {
        make(drive, images);
        return;
    }
    for (const QString &image : images) {
        if (!set.images.contains(image))
            set.images.append(image);
    }
    set.images = set.images.mid(0, MaxDisks);
    write(drive, set, old);
}

QString
DiskSets::next(const QString &drive)
{
    Set set = of(drive);
    if (!set.hasNext())
        return {};
    set.at++;
    write(drive, set, int(set.images.size()));
    return set.images.at(set.at);
}

void
DiskSets::follow(const QString &drive, const QString &image)
{
    Set set = of(drive);
    if (!set.valid())
        return;
    const QString file = fileOf(image);
    for (int disk = 0; disk < set.images.size(); disk++) {
        if (fileOf(set.images.at(disk)) == file) {
            if (disk != set.at) {
                set.at = disk;
                write(drive, set, int(set.images.size()));
            }
            return;
        }
    }
    end(drive);
}

void
DiskSets::end(const QString &drive)
{
    write(drive, {}, int(of(drive).images.size()));
}

/* Writes the set over the one before, which had oldCount disks */
void
DiskSets::write(const QString &drive, const Set &set, int oldCount)
{
    for (int disk = 0; disk < qMax(oldCount, int(set.images.size())); disk++)
        writer(diskKey(drive, disk), set.images.value(disk));
    writer(keyOf(drive, QStringLiteral("name")), set.valid() ? set.name : QString());
    writer(keyOf(drive, QStringLiteral("at")), set.valid() ? QString::number(set.at) : QString());
}
