/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MediaHistory, a drive's used-lately images in the slotCount the
 *          machine's configuration keeps for it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_history.hpp"

#include <QFileInfo>

MediaHistory::MediaHistory(int slotCount, Read read, Write write)
    : slotCount(slotCount)
    , reader(std::move(read))
    , writer(std::move(write))
{
}

QString
MediaHistory::fileOf(const QString &image)
{
    return image.startsWith(QStringLiteral("wp://")) ? image.mid(5) : image;
}

bool
MediaHistory::exists(const QString &image)
{
    return image.startsWith(QStringLiteral("ioctl://")) || QFileInfo::exists(fileOf(image));
}

QStringList
MediaHistory::images() const
{
    QStringList found;
    for (int i = 0; i < slotCount; i++) {
        const QString image = reader(i);
        if (!image.isEmpty() && exists(image))
            found.append(image);
    }
    return found;
}

void
MediaHistory::add(const QString &image)
{
    if (!valid() || image.isEmpty())
        return;

    QStringList next { image };
    for (const QString &old : images()) {
        if (fileOf(old) != fileOf(image))
            next.append(old);
    }
    write(next);
}

void
MediaHistory::clear()
{
    write({});
}

void
MediaHistory::write(const QStringList &images)
{
    for (int i = 0; i < slotCount; i++)
        writer(i, images.value(i));
}
