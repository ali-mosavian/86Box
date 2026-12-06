/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Storage section of the Hardware page: the drives, with
 *          their Change… dialogs and the discs that change while the
 *          machine runs, and the controllers they plug into.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_driveforms.hpp"
#include "qt_hardware_fieldform.hpp"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QFileInfo>
#include <QUrl>

#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/machine.h>
#include <86box/timer.h>
#include <86box/plat.h>
#include <86box/config.h>
#include <86box/fdd.h>
#include <86box/fdc_ext.h>
#include <86box/fat_image.h>
#include <86box/cdrom.h>
#include <86box/cdrom_interface.h>
#include <86box/hdc.h>
#include <86box/hdc_ide.h>
#include <86box/scsi.h>
#include <86box/cassette.h>
#include <86box/ui.h>
#include <86box/runctl.h>
}

namespace hardware {

namespace {

    using parts::Apply;
    using parts::Choice;
    using parts::Choices;
    using parts::Draft;
    using parts::Part;

    QString
    tr(const char *text, int n = -1)
    {
        return QCoreApplication::translate("Hardware", text, nullptr, n);
    }

    const QString section     = QStringLiteral("storage");
    const QString controllers = QStringLiteral("storage.controllers");

    /* A row's button or menu entry */
    QVariantMap
    entry(const QString &key, const QString &text, bool enabled = true)
    {
        return {
            { QStringLiteral("key"),     key     },
            { QStringLiteral("text"),    text    },
            { QStringLiteral("enabled"), enabled }
        };
    }

    /* Remove, saying the drive's image stays where it is */
    QVariantMap
    removeEntry(bool enabled, bool hasImage)
    {
        QVariantMap remove = entry(QStringLiteral("remove"), tr("Remove"), enabled);
        if (hasImage)
            remove.insert(QStringLiteral("subtext"), tr("The image file stays"));
        return remove;
    }

    QString
    hdcKey(int i)
    {
        return QStringLiteral("hdc.%1").arg(i);
    }

    QString
    scsiKey(int i)
    {
        return QStringLiteral("scsi.%1").arg(i);
    }

    /* Opens the folder a file is in, in the host's file manager */
    void
    openFolder(Host &host, const QString &file)
    {
        const QString folder = QFileInfo(fullPath(file)).absolutePath();
        if (file.isEmpty() || !QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
            host.fail(tr("The folder could not be opened."));
    }

    /* ---- Discs that change while the machine runs ---- */

    /* Whether the running machine has the drive, so its disc changes at
       once: CD and floppy drives */
    bool
    live(DriveKind kind, int slot)
    {
        return ((kind == DriveKind::Cd) || (kind == DriveKind::Floppy)) && hasDrive(kind, readDrive(kind, slot));
    }

    /* The disc in a drive as the emulator holds it, without the
       write-protect prefix; empty when there is none */
    QString
    discOf(DriveKind kind, int slot)
    {
        QString path;
        if (kind == DriveKind::Cd) {
            if (cdrom_is_empty(uint8_t(slot)))
                return {};
            path = QString::fromUtf8(cdrom[slot].image_path);
        } else {
            if (drives[slot].empty || !drives[slot].image_path[0])
                return {};
            path = QString::fromUtf8(drives[slot].image_path);
        }
        if (path.startsWith(QLatin1String("wp://")))
            path = path.mid(5);
        return path;
    }

    bool
    hostDrive(const QString &path)
    {
        return path.startsWith(QLatin1String("ioctl://"));
    }

    QString
    discName(const QString &path)
    {
        if (path.isEmpty())
            return tr("empty");
        if (hostDrive(path))
            return tr("host drive %1").arg(path.mid(8));
        const QString name = QFileInfo(path).fileName();
        return name.isEmpty() ? path : name;
    }

    /* As the old media menu: a folder or an archive, or the file kinds the
       drive reads */
    const QStringList archives {
        QStringLiteral("7z"), QStringLiteral("cab"), QStringLiteral("cpio"), QStringLiteral("lha"), QStringLiteral("lzh"),
        QStringLiteral("rar"), QStringLiteral("tar"), QStringLiteral("taz"), QStringLiteral("tb2"), QStringLiteral("tbz"),
        QStringLiteral("tbz2"), QStringLiteral("tgz"), QStringLiteral("tlz"), QStringLiteral("txz"), QStringLiteral("tz2"),
        QStringLiteral("tzst"), QStringLiteral("xar"), QStringLiteral("zip"), QStringLiteral("tar.bz2"), QStringLiteral("tar.gz"),
        QStringLiteral("tar.lz"), QStringLiteral("tar.lzma"), QStringLiteral("tar.xz"), QStringLiteral("tar.z"), QStringLiteral("tar.zst")
    };

    /* "Text (*.a *.A)": the old dialogs listed the capitals too on hosts
       whose names tell them apart */
    QString
    filter(const QString &text, const QStringList &suffixes)
    {
        QStringList globs;
        for (const QString &suffix : suffixes) {
            if (suffix == QLatin1String("*")) {
                globs.append(suffix);
                continue;
            }
#ifndef Q_OS_WINDOWS
            globs.append(QStringLiteral("*.") + suffix.toUpper());
#endif
            globs.append(QStringLiteral("*.") + suffix);
        }
        globs.removeDuplicates();
        return QStringLiteral("%1 (%2)").arg(text, globs.join(QLatin1Char(' ')));
    }

    QStringList
    cdFilters()
    {
        const QStringList images { QStringLiteral("iso"), QStringLiteral("cue"), QStringLiteral("toc"), QStringLiteral("ccd"), QStringLiteral("mds"),
                                   QStringLiteral("mdx"), QStringLiteral("b5t"), QStringLiteral("b6t"), QStringLiteral("nrg"), QStringLiteral("aaruf"),
                                   QStringLiteral("aaruformat"), QStringLiteral("aif"), QStringLiteral("chd") };
        return { filter(tr("CD-ROM images"), images), filter(tr("Archives"), archives), filter(tr("All files"), { QStringLiteral("*") }) };
    }

    QStringList
    floppyFilters()
    {
        const QStringList all { QStringLiteral("0??"), QStringLiteral("1??"), QStringLiteral("??0"), QStringLiteral("86f"), QStringLiteral("bin"),
                                QStringLiteral("cq?"), QStringLiteral("d??"), QStringLiteral("flp"), QStringLiteral("hdm"), QStringLiteral("im?"),
                                QStringLiteral("json"), QStringLiteral("td0"), QStringLiteral("*fd?"), QStringLiteral("mfm"), QStringLiteral("xdf") };
        const QStringList basic { QStringLiteral("0??"), QStringLiteral("1??"), QStringLiteral("??0"), QStringLiteral("bin"), QStringLiteral("cq?"),
                                  QStringLiteral("d??"), QStringLiteral("flp"), QStringLiteral("hdm"), QStringLiteral("im?"), QStringLiteral("xdf"),
                                  QStringLiteral("*fd?") };
        return { filter(tr("All images"), all + archives),
                 filter(tr("Advanced sector images"), { QStringLiteral("imd"), QStringLiteral("json"), QStringLiteral("td0") }),
                 filter(tr("Basic sector images"), basic),
                 filter(tr("Flux images"), { QStringLiteral("fdi") }),
                 filter(tr("Surface images"), { QStringLiteral("86f"), QStringLiteral("mfm") }),
                 filter(tr("Archives"), archives),
                 filter(tr("All files"), { QStringLiteral("*") }) };
    }

    /* Why a folder or an archive could not go in, as the media menu said */
    QString
    folderError(int result)
    {
        switch (result) {
            case FAT_IMAGE_UNSUPPORTED:
                return tr("The selected drive does not support folder mounting.");
            case FAT_IMAGE_FULL:
                return tr("The contents don't fit on any medium the drive takes, or a file is 4 GB or larger.");
            case FAT_IMAGE_ROOT_FULL:
                return tr("There are too many files in the top folder for the root directory of the medium.");
            case FAT_IMAGE_WRITE_ERROR:
                return tr("The temporary image could not be written.");
            case FAT_IMAGE_NO_MEMORY:
                return tr("There is not enough memory to build the image.");
            default:
                return tr("The folder or archive could not be read.");
        }
    }

    /* Why files were left out of a folder or an archive that went in */
    QString
    leftOutWarning(int leftOut, const QString &space)
    {
        QStringList reasons;
        if (leftOut & FAT_IMAGE_LEFT_OUT_SPACE)
            reasons << space;
        if (leftOut & FAT_IMAGE_LEFT_OUT_ROOT)
            reasons << folderError(FAT_IMAGE_ROOT_FULL);
        if (leftOut & FAT_IMAGE_LEFT_OUT_READ)
            reasons << tr("Unable to read file");
        return reasons.join(QStringLiteral("\n\n"));
    }

    /* Puts a disc in a CD drive, as the media menu did; why it failed, or
       nothing */
    QString
    mountCd(int i, const QString &file)
    {
        QByteArray fn       = file.toUtf8();
        const int  wasEmpty = cdrom_is_empty(uint8_t(i));

        cdrom_exit(uint8_t(i));
        memset(cdrom[i].image_path, 0, sizeof(cdrom[i].image_path));
#ifdef Q_OS_WINDOWS
        if (fn.endsWith('/'))
            fn[fn.size() - 1] = '\\';
#else
        if (fn.endsWith('\\'))
            fn[fn.size() - 1] = '/';
#endif
        cdrom_load(&cdrom[i], fn.constData(), 1);

        /* Signal the change to the machine; an empty drive goes straight to
           UNIT ATTENTION */
        if (cdrom[i].insert) {
            cdrom[i].insert(cdrom[i].priv);
            if (wasEmpty)
                cdrom[i].insert(cdrom[i].priv);
        }

        const bool in = cdrom[i].image_path[0] != '\0';
        ui_sb_update_icon_state(SB_CDROM | i, in ? 0 : 1);
        ui_sb_update_tip(SB_CDROM | i);
        config_save();
        return in ? QString() : tr("The disc image could not be opened.");
    }

    void
    ejectCd(int i)
    {
        cdrom_eject(uint8_t(i));
        ui_sb_update_tip(SB_CDROM | i);
    }

    /* Puts a disk in a floppy drive, as the media menu did; why it failed,
       or nothing. warning gets what a folder left out. */
    QString
    mountFloppy(int i, const QString &file, bool wp, QString &warning)
    {
        fdd_drive_t     *drv      = &drives[i];
        const bool       prefixed = file.startsWith(QLatin1String("wp://"));
        const QByteArray source   = (prefixed ? file.mid(5) : file).toUtf8();
        int              leftOut  = 0;
        const QString    space    = tr("The contents exceed the capacity of the configured floppy drive.");

        if (!source.isEmpty() && fat_image_is_source(source.constData())) {
            runctl_pause_wait(RUN_PAUSE_SYNC);
            const int result = fdd_mount_folder(drv, source.constData(), (wp || prefixed) ? 1 : 0, &leftOut);
            runctl_resume(RUN_PAUSE_SYNC);
            if (result == FAT_IMAGE_FULL)
                return space;
            if (result != FAT_IMAGE_OK)
                return folderError(result);
        } else {
            /* The CPU thread can poll any disk image while it is in */
            runctl_pause_wait(RUN_PAUSE_SYNC);
            fdd_close(drv);
            drv->read_only   = wp ? 1 : 0;
            QByteArray bytes = file.toUtf8();
            if (!bytes.isEmpty()) {
                if (prefixed)
                    drv->read_only = 1;
                else if (drv->read_only)
                    bytes.prepend("wp://");
                fdd_load(drv, bytes.data());
            }
            runctl_resume(RUN_PAUSE_SYNC);
        }
        ui_sb_update_icon_state(SB_FLOPPY | i, drv->empty);
        ui_sb_update_icon_wp(SB_FLOPPY | i, drv->writeprot);
        ui_sb_update_tip(SB_FLOPPY | i);
        config_save();

        if (leftOut)
            warning = leftOutWarning(leftOut, space);
        return drv->image_path[0] ? QString() : tr("The disk image could not be opened.");
    }

    void
    ejectFloppy(int i)
    {
        runctl_pause_wait(RUN_PAUSE_SYNC);
        fdd_close(&drives[i]);
        runctl_resume(RUN_PAUSE_SYNC);
        ui_sb_update_icon_state(SB_FLOPPY | i, 1);
        ui_sb_update_tip(SB_FLOPPY | i);
        config_save();
    }

    /* Insert… or Change disc…: the file, and for a floppy whether it is
       write-protected */
    Form *
    discForm(Host &host, DriveKind kind, int slot)
    {
        const bool        cd  = kind == DriveKind::Cd;
        const QString     now = discOf(kind, slot);
        const QVariantMap values {
            { QStringLiteral("file"), hostDrive(now) ? QString() : now },
            { QStringLiteral("wp"),   !cd && drives[slot].read_only    }
        };

        auto *form = new FieldForm(
            cd ? tr("Insert a disc") : tr("Insert a disk"), driveLabel(kind, slot, host.draft()), values,
            [cd](const QVariantMap &v) {
                QList<QVariantMap> fields {
                    { { QStringLiteral("key"), QStringLiteral("file") },
                     { QStringLiteral("kind"), QStringLiteral("file") },
                     { QStringLiteral("label"), tr("Image") },
                     { QStringLiteral("value"), v.value(QStringLiteral("file")) },
                     { QStringLiteral("mode"), QStringLiteral("open") },
                     { QStringLiteral("filters"), cd ? cdFilters() : floppyFilters() },
                     { QStringLiteral("help"), tr("A folder or an archive works too.") } }
                };
                if (!cd)
                    fields.append({
                        { QStringLiteral("key"),       QStringLiteral("wp")                   },
                        { QStringLiteral("kind"),      QStringLiteral("check")                },
                        { QStringLiteral("checkText"), tr("Write-protected")                  },
                        { QStringLiteral("value"),     v.value(QStringLiteral("wp")).toBool() }
                    });
                return fields;
            },
            [&host, cd, slot](const QVariantMap &v) -> QString {
                const QString file = v.value(QStringLiteral("file")).toString().trimmed();
                QString       warning;
                const QString error = cd ? mountCd(slot, file) : mountFloppy(slot, file, v.value(QStringLiteral("wp")).toBool(), warning);
                host.refresh();
                if (!error.isEmpty())
                    return error;
                if (!warning.isEmpty())
                    host.fail(warning);
                return {};
            },
            host.owner());
        form->setCheck([](const QVariantMap &v) {
            return v.value(QStringLiteral("file")).toString().trimmed().isEmpty() ? tr("Choose an image.") : QString();
        });
        form->setAcceptText(tr("Insert"));
        return form;
    }

    /* ---- Drives ---- */

    /* A drive's row: Change… and the ⋯ menu; while the machine runs, a
       hard disk is in use and a CD or floppy disc changes at once */
    QVariantMap
    driveExtras(const Host &host, DriveKind kind, int slot, const Draft &draft)
    {
        QVariantMap extras {
            { QStringLiteral("mono"), true }
        };
        QVariantList  actions;
        QVariantList  menu;
        const QString key    = driveKey(kind, slot);
        const bool    disk   = kind == DriveKind::HardDisk;
        const bool    fixed  = (kind == DriveKind::Floppy) && !floppiesFree(draft);
        const QString file   = draft.value(key).toMap().value(QStringLiteral("file")).toString();
        const QString folder = tr("Open the image's folder");

        if (host.running() && disk) {
            extras.insert(QStringLiteral("tag"), tr("In use until the machine is off"));
            extras.insert(QStringLiteral("tagKind"), QStringLiteral("neutral"));
            actions << entry(QStringLiteral("change"), tr("Change…"), false);
            menu << entry(QStringLiteral("folder"), folder, !file.isEmpty());
        } else if (host.running() && live(kind, slot)) {
            const QString disc = discOf(kind, slot);
            extras.insert(QStringLiteral("tag"), tr("Changes at once"));
            extras.insert(QStringLiteral("tagKind"), QStringLiteral("live"));
            if (disc.isEmpty())
                actions << entry(QStringLiteral("disc"), tr("Insert…"));
            else
                actions << entry(QStringLiteral("disc"), (kind == DriveKind::Cd) ? tr("Change disc…") : tr("Change disk…"))
                        << entry(QStringLiteral("eject"), tr("Eject"));
            menu << entry(QStringLiteral("change"), tr("Drive settings…"));
            menu << removeEntry(!fixed, !disc.isEmpty() && !hostDrive(disc));
            if (!disc.isEmpty() && !hostDrive(disc))
                menu << entry(QStringLiteral("disc-folder"), tr("Open the disc's folder"));
        } else {
            if (disk && madeEmpty(file)) {
                extras.insert(QStringLiteral("tag"), tr("New and empty"));
                extras.insert(QStringLiteral("tagKind"), QStringLiteral("neutral"));
            }
            actions << entry(QStringLiteral("change"), tr("Change…"));
            menu << removeEntry(!fixed, !file.isEmpty());
            if (disk) {
                menu << entry(QStringLiteral("folder"), folder, !file.isEmpty());
                menu << entry(QStringLiteral("copy"), tr("Make a copy"), !file.isEmpty());
            }
        }
        extras.insert(QStringLiteral("actions"), actions);
        extras.insert(QStringLiteral("menu"), menu);
        return extras;
    }

    void
    addDrive(Table &table, Host &host, DriveKind kind, int slot)
    {
        const QString key = driveKey(kind, slot);

        Part part(key, section, QStringLiteral("drive"));
        part.read  = [kind, slot] { return QVariant(readDrive(kind, slot)); };
        part.write = [kind, slot](const QVariant &v) { writeDrive(kind, slot, v.toMap()); };
        /* A change of only the settings a drive takes while running goes in
           at once */
        if (const QStringList settings = liveSettings(kind); !settings.isEmpty()) {
            part.applies = [kind, slot, key, settings](const Draft &draft) {
                return parts::differsOnlyIn(readDrive(kind, slot), draft.value(key).toMap(), settings) ? Apply::Live : Apply::Restart;
            };
            part.live = [&host, kind, slot](const QVariant &v) {
                liveChange(host, [kind, slot, drive = v.toMap()] { writeLiveSettings(kind, slot, drive); });
            };
        }
        if (kind == DriveKind::Floppy)
            part.fit = [slot](const Draft &draft, const QVariant &wish) { return QVariant(fitFloppy(draft, slot, wish.toMap())); };
        /* A drive the machine has stays in view while its removal waits for
           the restart */
        part.shown = [&host, kind, slot, key](const Draft &draft) {
            return hasDrive(kind, draft.value(key).toMap()) || (host.running() && hasDrive(kind, readDrive(kind, slot)));
        };
        part.label = [kind, slot](const Draft &draft) { return driveLabel(kind, slot, draft); };
        part.text  = [kind](const Draft &, const QVariant &value) { return driveSummary(kind, value.toMap()); };
        part.help  = [&host, kind, slot, key](const Draft &draft) {
            QString text = driveSummary(kind, draft.value(key).toMap());
            if (host.running() && live(kind, slot))
                text += QStringLiteral(" · ") + discName(discOf(kind, slot));
            /* As the old dialog said once a disk was made */
            if ((kind == DriveKind::HardDisk) && madeEmpty(draft.value(key).toMap().value(QStringLiteral("file")).toString()))
                text += QStringLiteral(" · ") + tr("Partition and format it in the machine");
            return text;
        };
        part.extras = [&host, kind, slot](const Draft &draft) { return driveExtras(host, kind, slot, draft); };
        table.parts.add(part);

        table.actions.insert(key, [&host, kind, slot, key](const QString &action) -> Form * {
            const QVariantMap drive = host.draft().value(key).toMap();
            if (action == QLatin1String("change"))
                return driveForm(host, kind, slot);
            if (action == QLatin1String("remove")) {
                /* A floppy drive slot keeps its map, with no kind of drive */
                QVariantMap none;
                if (kind == DriveKind::Floppy) {
                    none = drive;
                    none.insert(QStringLiteral("type"), 0);
                }
                host.set(key, none);
            } else if (action == QLatin1String("folder"))
                openFolder(host, drive.value(QStringLiteral("file")).toString());
            else if (action == QLatin1String("copy"))
                return copyImageForm(host, fullPath(drive.value(QStringLiteral("file")).toString()));
            else if (action == QLatin1String("disc"))
                return discForm(host, kind, slot);
            else if (action == QLatin1String("eject")) {
                if (kind == DriveKind::Cd)
                    ejectCd(slot);
                else
                    ejectFloppy(slot);
                host.refresh();
            } else if (action == QLatin1String("disc-folder"))
                openFolder(host, discOf(kind, slot));
            return nullptr;
        });
    }

    /* ---- Controllers ---- */

    bool
    internalEntry(const char *name)
    {
        return name && !strcmp(name, "internal");
    }

    Choices
    fdcChoices(const Draft &draft)
    {
        const int m = boardOf(draft);
        return deviceChoices({ fdc_card_get_internal_name, fdc_card_getdevice }, [](int c) { return fdc_card_available(c) != 0; }, [m](int c) { return device_is_valid(fdc_card_getdevice(c), m) != 0; });
    }

    Choices
    cdInterfaceChoices(const Draft &draft)
    {
        const int m = boardOf(draft);
        return deviceChoices({ cdrom_interface_get_internal_name, cdrom_interface_get_device }, [](int c) { return cdrom_interface_available(c) != 0; }, [m](int c) { return device_is_valid(cdrom_interface_get_device(c), m) != 0; });
    }

    /* A slot's disk controllers: the board's own only in the first, and
       only on a board that has one */
    Choices
    hdcChoices(int slot, const Draft &draft)
    {
        const int m = boardOf(draft);
        return deviceChoices({ hdc_get_internal_name, hdc_get_device }, [slot](int c) { return hdc_available(c) && (!internalEntry(hdc_get_internal_name(c)) || (slot == 0)); }, [m](int c) { return device_is_valid(hdc_get_device(c), m) && (!internalEntry(hdc_get_internal_name(c)) || machine_has_flags(m, MACHINE_HDC)); });
    }

    /* The SCSI chip a board has of its own, if any */
    const device_t *
    boardScsi(int m)
    {
        return machine_has_flags(m, MACHINE_SCSI) ? machine_get_scsi_device(m) : nullptr;
    }

    /* A slot's SCSI cards: the board's own chip only in the first, named */
    Choices
    scsiChoices(int slot, const Draft &draft)
    {
        const int       m        = boardOf(draft);
        const device_t *internal = boardScsi(m);
        Choices         choices  = deviceChoices({ scsi_card_get_internal_name, scsi_card_getdevice }, [slot](int c) { return scsi_card_available(c) && ((c != SCSI_CARD_INTERNAL) || (slot == 0)); }, [m, internal](int c) { return device_is_valid(scsi_card_getdevice(c), m) && ((c != SCSI_CARD_INTERNAL) || (internal != nullptr)); });
        if (internal) {
            for (Choice &choice : choices) {
                if (choice.value.toInt() == SCSI_CARD_INTERNAL)
                    choice.text = QStringLiteral("%1 (%2)").arg(choice.text, deviceName(internal));
            }
        }
        return choices;
    }

    int
    fittingCount(const Choices &choices)
    {
        int count = 0;
        for (const Choice &choice : choices)
            count += choice.fits ? 1 : 0;
        return count;
    }

    /* The controllers in view, in page order: the disk controllers, then
       the SCSI cards. They are numbered together. */
    QStringList
    shownControllers(const Draft &draft)
    {
        QStringList keys;
        for (int i = 0; i < HDC_MAX; i++) {
            if ((i == 0) || (number(draft, hdcKey(i)) > 0))
                keys << hdcKey(i);
        }
        for (int i = 0; i < SCSI_CARD_MAX; i++) {
            if ((number(draft, scsiKey(i)) > 0))
                keys << scsiKey(i);
        }
        return keys;
    }

    QString
    controllerLabel(const QString &key, const Draft &draft)
    {
        return tr("Hard disk controller %1").arg(shownControllers(draft).indexOf(key) + 1);
    }

    /* The first slot of a kind of controller with nothing in it */
    QString
    freeController(bool scsi, const Draft &draft)
    {
        const int count = scsi ? SCSI_CARD_MAX : HDC_MAX;
        for (int i = 0; i < count; i++) {
            const QString key = scsi ? scsiKey(i) : hdcKey(i);
            if (number(draft, key) <= 0)
                return key;
        }
        return {};
    }

    Choices
    controllerChoices(const QString &key, const Draft &draft)
    {
        const bool scsi = key.startsWith(QLatin1String("scsi."));
        const int  slot = key.mid(key.indexOf(QLatin1Char('.')) + 1).toInt();
        Choices    out;
        for (const Choice &choice : scsi ? scsiChoices(slot, draft) : hdcChoices(slot, draft)) {
            if (choice.value.toInt() > 0)
                out.append(choice);
        }
        return out;
    }

    /* Add a controller: which kind, then which card */
    Form *
    controllerForm(Host &host)
    {
        const auto firstOf = [&host](const QString &kind) {
            const QString key = freeController(kind == QLatin1String("scsi"), host.draft());
            for (const Choice &choice : controllerChoices(key, host.draft())) {
                if (choice.fits)
                    return choice.value.toInt();
            }
            return 0;
        };
        const QString     start = freeController(false, host.draft()).isEmpty() ? QStringLiteral("scsi") : QStringLiteral("hdc");
        const QVariantMap values {
            { QStringLiteral("kind"), start          },
            { QStringLiteral("card"), firstOf(start) }
        };

        auto *form = new FieldForm(
            tr("Add a controller"), tr("Up to four of each kind."), values,
            [&host](const QVariantMap &v) {
                const QString kind = v.value(QStringLiteral("kind")).toString();
                const QString key  = freeController(kind == QLatin1String("scsi"), host.draft());
                QVariantList  kinds;
                for (const bool scsi : { false, true }) {
                    Choice choice { scsi ? QStringLiteral("scsi") : QStringLiteral("hdc"), scsi ? tr("SCSI card") : tr("Disk controller") };
                    choice.fits = !freeController(scsi, host.draft()).isEmpty();
                    kinds.append(choice.map());
                }
                QVariantList cards;
                for (const Choice &choice : controllerChoices(key, host.draft()))
                    cards.append(choice.map());
                return QList<QVariantMap> {
                    { { QStringLiteral("key"), QStringLiteral("kind") },
                     { QStringLiteral("kind"), QStringLiteral("segmented") },
                     { QStringLiteral("label"), tr("Kind") },
                     { QStringLiteral("value"), kind },
                     { QStringLiteral("choices"), kinds } },
                    { { QStringLiteral("key"), QStringLiteral("card") },
                     { QStringLiteral("kind"), QStringLiteral("choice") },
                     { QStringLiteral("label"), tr("Card") },
                     { QStringLiteral("value"), v.value(QStringLiteral("card")) },
                     { QStringLiteral("choices"), cards } }
                };
            },
            [&host](const QVariantMap &v) -> QString {
                const QString key = freeController(v.value(QStringLiteral("kind")).toString() == QLatin1String("scsi"), host.draft());
                if (key.isEmpty())
                    return tr("All four are in use.");
                host.set(key, v.value(QStringLiteral("card")).toInt());
                return {};
            },
            host.owner());
        form->setFollow([firstOf](const QString &key, QVariantMap &v) {
            if (key == QLatin1String("kind"))
                v.insert(QStringLiteral("card"), firstOf(v.value(QStringLiteral("kind")).toString()));
        });
        form->setCheck([&host](const QVariantMap &v) {
            const QString key = freeController(v.value(QStringLiteral("kind")).toString() == QLatin1String("scsi"), host.draft());
            if (key.isEmpty())
                return tr("All four are in use.");
            for (const Choice &choice : controllerChoices(key, host.draft())) {
                if (choice.fits && (choice.value.toInt() == v.value(QStringLiteral("card")).toInt()))
                    return QString();
            }
            return tr("Pick a card.");
        });
        form->setAcceptText(tr("Add the controller"));
        return form;
    }

    void
    addControllers(Table &table, Host &host)
    {
        Part fold(controllers, section, QStringLiteral("fold"), tr("Controllers"));
        fold.help = [](const Draft &) { return tr("What the drives plug into"); };
        table.parts.add(fold);

        Part fdc(QStringLiteral("fdc"), section, QStringLiteral("choice"), tr("Floppy controller"));
        fdc.fold    = controllers;
        fdc.read    = [] { return fdc_current[0]; };
        fdc.write   = [](const QVariant &v) { fdc_current[0] = v.toInt(); };
        fdc.choices = fdcChoices;
        fdc.help    = [](const Draft &draft) {
            return internalEntry(fdc_card_get_internal_name(std::max(0, number(draft, QStringLiteral("fdc"))))) ? tr("Built into the board") : QString();
        };
        table.parts.add(fdc);
        table.devices.insert(fdc.key, [](const Draft &draft) { return DeviceRef { fdc_card_getdevice(std::max(0, number(draft, QStringLiteral("fdc")))), 0 }; });

        Part cdi(QStringLiteral("cdrom.interface"), section, QStringLiteral("choice"), tr("CD-ROM controller"));
        cdi.fold    = controllers;
        cdi.read    = [] { return cdrom_interface_current; };
        cdi.write   = [](const QVariant &v) { cdrom_interface_current = v.toInt(); };
        cdi.choices = cdInterfaceChoices;
        cdi.help    = [](const Draft &) { return tr("For drives with an interface card of their own, such as Mitsumi or Panasonic."); };
        table.parts.add(cdi);
        table.devices.insert(cdi.key, [](const Draft &draft) {
            return DeviceRef { cdrom_interface_get_device(std::max(0, number(draft, QStringLiteral("cdrom.interface")))), 0 };
        });

        for (int i = 0; i < HDC_MAX; i++) {
            const QString key = hdcKey(i);
            Part          hdc(key, section, QStringLiteral("choice"));
            hdc.fold     = controllers;
            hdc.label    = [key](const Draft &draft) { return controllerLabel(key, draft); };
            hdc.read     = [i] { return hdc_current[i]; };
            hdc.write    = [i](const QVariant &v) { hdc_current[i] = v.toInt(); };
            hdc.choices  = [i](const Draft &draft) { return hdcChoices(i, draft); };
            hdc.editable = [i](const Draft &draft) { return fittingCount(hdcChoices(i, draft)) > 1; };
            hdc.shown    = [i, key](const Draft &draft) { return (i == 0) || (number(draft, key) > 0); };
            hdc.help     = [key](const Draft &draft) {
                return internalEntry(hdc_get_internal_name(std::max(0, number(draft, key)))) ? tr("Built into the board") : QString();
            };
            if (i > 0)
                hdc.extras = [](const Draft &) { return QVariantMap {
                                                     { QStringLiteral("removable"), true }
 }; };
            table.parts.add(hdc);
            table.devices.insert(key, [key, i](const Draft &draft) { return DeviceRef { hdc_get_device(std::max(0, number(draft, key))), i + 1 }; });
            table.actions.insert(key, [&host, key](const QString &action) -> Form * {
                if (action == QLatin1String("remove"))
                    host.set(key, 0);
                return nullptr;
            });
        }

        for (int i = 0; i < SCSI_CARD_MAX; i++) {
            const QString key = scsiKey(i);
            Part          scsi(key, section, QStringLiteral("choice"));
            scsi.fold     = controllers;
            scsi.label    = [key](const Draft &draft) { return controllerLabel(key, draft); };
            scsi.read     = [i] { return scsi_card_current[i]; };
            scsi.write    = [i](const QVariant &v) { scsi_card_current[i] = v.toInt(); };
            scsi.choices  = [i](const Draft &draft) { return scsiChoices(i, draft); };
            scsi.editable = [i](const Draft &draft) { return fittingCount(scsiChoices(i, draft)) > 1; };
            scsi.shown    = [key](const Draft &draft) { return (number(draft, key) > 0); };
            scsi.help     = [key](const Draft &draft) {
                return (number(draft, key) == SCSI_CARD_INTERNAL) ? tr("SCSI, built into the board") : tr("SCSI card");
            };
            scsi.extras = [](const Draft &) { return QVariantMap {
                                                  { QStringLiteral("removable"), true }
 }; };
            table.parts.add(scsi);
            table.devices.insert(key, [key, i](const Draft &draft) {
                const int card = std::max(0, number(draft, key));
                return DeviceRef { (card == SCSI_CARD_INTERNAL) ? boardScsi(boardOf(draft)) : scsi_card_getdevice(card), i + 1 };
            });
            table.actions.insert(key, [&host, key](const QString &action) -> Form * {
                if (action == QLatin1String("remove"))
                    host.set(key, 0);
                return nullptr;
            });
        }

        Part add(QStringLiteral("storage.controller.add"), section, QStringLiteral("button"), tr("Add a controller"));
        add.fold   = controllers;
        add.shown  = [](const Draft &draft) { return !freeController(false, draft).isEmpty() || !freeController(true, draft).isEmpty(); };
        add.help   = [](const Draft &) { return tr("Up to four of each kind."); };
        add.extras = [](const Draft &) {
            return QVariantMap {
                { QStringLiteral("text"),     tr("Add a controller") },
                { QStringLiteral("action"),   QStringLiteral("add")  },
                { QStringLiteral("iconName"), QStringLiteral("plus") }
            };
        };
        table.parts.add(add);
        table.actions.insert(add.key, [&host](const QString &) { return controllerForm(host); });

        Part turbo(QStringLiteral("ide.turbo"), section, QStringLiteral("check"), tr("Turbo IDE"));
        turbo.fold      = controllers;
        turbo.apply     = Apply::Live;
        turbo.byDefault = false;
        turbo.read      = [] { return ide_turbo != 0; };
        turbo.write     = [&host](const QVariant &v) {
            const int on = v.toBool() ? 1 : 0;
            liveChange(host, [on] { ide_turbo = on; }, ide_turbo_update);
        };
        turbo.help = [](const Draft &) { return tr("Removes the IDE transfer speed limit. The drives' own timings still apply."); };
        table.parts.add(turbo);

        Part cassette(QStringLiteral("cassette"), section, QStringLiteral("check"), tr("Cassette deck"));
        cassette.fold      = controllers;
        cassette.byDefault = false;
        cassette.read      = [] { return cassette_enable != 0; };
        cassette.write     = [](const QVariant &v) { cassette_enable = v.toBool() ? 1 : 0; };
        cassette.fit       = [](const Draft &draft, const QVariant &wish) -> QVariant {
            return machine_has_bus(boardOf(draft), MACHINE_BUS_CASSETTE) && wish.toBool();
        };
        cassette.editable = [](const Draft &draft) { return machine_has_bus(boardOf(draft), MACHINE_BUS_CASSETTE) != 0; };
        cassette.help     = [](const Draft &) { return tr("For boards with a cassette port."); };
        cassette.extras   = [](const Draft &draft) {
            if (machine_has_bus(boardOf(draft), MACHINE_BUS_CASSETTE))
                return QVariantMap {};
            return QVariantMap {
                  { QStringLiteral("tag"), tr("Not on this board") }
            };
        };
        table.parts.add(cassette);
    }

}

void
addStorage(Table &table, Host &host)
{
    table.section(section, tr("Storage"));
    table.parts.add(ideConflictNote(QStringLiteral("storage.ide.conflict"), section));

    for (const DriveSlots &kinds : driveKinds()) {
        for (int i = 0; i < kinds.count; i++)
            addDrive(table, host, kinds.kind, i);
    }

    Part add(QStringLiteral("storage.add"), section, QStringLiteral("button"), tr("Add a drive"));
    add.help   = [](const Draft &) { return tr("Hard disk, CD, floppy, ZIP, Jaz, SyQuest, magneto-optical, tape or MD DATA."); };
    add.extras = [](const Draft &) {
        return QVariantMap {
            { QStringLiteral("text"),     tr("Add a drive")      },
            { QStringLiteral("action"),   QStringLiteral("add")  },
            { QStringLiteral("iconName"), QStringLiteral("plus") }
        };
    };
    table.parts.add(add);
    table.actions.insert(add.key, [&host](const QString &) { return addDriveForm(host); });

    addControllers(table, host);
}

}
