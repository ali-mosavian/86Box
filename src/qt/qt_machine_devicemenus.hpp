/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          DeviceMenus, the drive menus of the device strip as data, from
 *          what a kind of drive offers and the state it is in, and a
 *          light from an indicator's flags. Knows nothing of the emulator,
 *          so the tests build every menu; MachineDevices shows them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_DEVICEMENUS_HPP
#define QT_MACHINE_DEVICEMENUS_HPP

#include <QCoreApplication>
#include <QStringList>
#include <QVariantList>

class DeviceMenus {
    Q_DECLARE_TR_FUNCTIONS(DeviceMenus)

public:
    /* What a kind of drive offers beyond inserting and ejecting */
    enum Feature {
        InsertProtected = 1 << 0,
        NewImage        = 1 << 1,
        Folder          = 1 << 2,
        HostDrive       = 1 << 3,
        ProtectToggle   = 1 << 4,
        ExactCopy       = 1 << 5,
        CdAudio         = 1 << 6,
        BlankDisc       = 1 << 7,
        Deck            = 1 << 8,
        History         = 1 << 9,
    };

    /* A kind of drive's words and features; its first entry is every
       drive's Insert an image… (Phrases) */
    struct Drive {
        QString     iconName;
        int         features = 0;
        QStringList filters;
        QString     newText;
        QString     folderText;
        QString     hostText;
        QString     ejectText;
    };

    /* The state of one drive */
    struct State {
        bool        empty          = true;
        bool        writeProtected = false;
        QStringList history;
        QStringList hostDrives;
        bool        audio     = false;
        bool        recording = false;
        /* A kind's own entries: first, and last before ejecting; only,
           when they are the whole menu */
        QVariantList first;
        QVariantList last;
        QVariantList only;
    };

    /* The menu of a drive, as Devices describes menus */
    static QVariantList driveMenu(const Drive &drive, const State &state);

    /* A Devices light and its word from an indicator's flags */
    static int     light(uint32_t flags);
    static QString word(int light);

    /* A disk's size, as the Library writes it */
    static QString diskSize(quint64 bytes);

    /* An action entry; more holds its other keys */
    static QVariantMap entry(const QString &id, const QString &text, const QString &iconName = {},
                             const QVariantMap &more = {});
    static QVariantMap separator();
    /* A used-lately list of images, newest first, with the way to clear it */
    static QVariantMap history(const QStringList &images);
};

#endif
