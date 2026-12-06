/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MediaHistory, a drive's used-lately images, newest first, in
 *          the slots the machine's configuration keeps for it. Without
 *          widgets; MachineDevices lists and fills it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_HISTORY_HPP
#define QT_MACHINE_HISTORY_HPP

#include <QStringList>

#include <functional>

class MediaHistory {
public:
    using Read  = std::function<QString(int slot)>;
    using Write = std::function<void(int slot, const QString &image)>;

    MediaHistory() = default;
    MediaHistory(int slotCount, Read read, Write write);

    /* The images, newest first, without empty slots and files that are gone */
    QStringList images() const;
    /* Puts an image first, once; the oldest falls off the end */
    void add(const QString &image);
    void clear();
    bool valid() const { return slotCount > 0; }

    /* An image's file, without the wp:// that marks it write-protected */
    static QString fileOf(const QString &image);
    /* Whether the image is still there; a host drive always is */
    static bool exists(const QString &image);

private:
    void write(const QStringList &images);

    int   slotCount = 0;
    Read  reader;
    Write writer;
};

#endif
