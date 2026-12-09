/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          DeviceMenus, the drive menus of the device strip as data, and
 *          lights from indicator flags. Knows nothing of the emulator.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_devicemenus.hpp"

#include "qt_machine_history.hpp"
#include "qt_quick_devices.hpp"
#include "qt_quick_format.hpp"
#include "qt_quick_phrases.hpp"

#include <QFileInfo>

extern "C" {
#include <86box/indicator.h>
}

QVariantMap
DeviceMenus::entry(const QString &id, const QString &text, const QString &iconName, const QVariantMap &more)
{
    QVariantMap result = more;
    result.insert(QStringLiteral("id"), id);
    result.insert(QStringLiteral("text"), text);
    if (!iconName.isEmpty())
        result.insert(QStringLiteral("iconName"), iconName);
    return result;
}

QVariantMap
DeviceMenus::separator()
{
    return {
        { QStringLiteral("kind"), QStringLiteral("separator") }
    };
}

QVariantMap
DeviceMenus::history(const QStringList &images)
{
    QVariantList items;
    for (const QString &image : images) {
        items.append(QVariantMap {
            { QStringLiteral("text"), QFileInfo(MediaHistory::fileOf(image)).fileName() },
            { QStringLiteral("file"), image                                             },
        });
    }

    return {
        { QStringLiteral("kind"), QStringLiteral("history") },
        { QStringLiteral("id"), QStringLiteral("history") },
        { QStringLiteral("text"), tr("Used lately") },
        { QStringLiteral("items"), items },
        { QStringLiteral("clear"),
         entry(QStringLiteral("clearHistory"), tr("Clear the used-lately lists…"), QStringLiteral("trash"),
         { { QStringLiteral("subtext"), tr("For every drive of this machine.") },
                  { QStringLiteral("ask"), QStringLiteral("confirm") },
                  { QStringLiteral("confirm"), tr("Clear the used-lately lists of every drive of this machine?") } }) },
    };
}

QVariantList
DeviceMenus::driveMenu(const Drive &drive, const State &state)
{
    const auto has    = [&drive](Feature feature) { return (drive.features & feature) != 0; };
    const auto askFor = [&drive](const QString &ask) {
        return QVariantMap {
            { QStringLiteral("ask"),     ask           },
            { QStringLiteral("filters"), drive.filters }
        };
    };
    const QVariantMap whenLoaded {
        { QStringLiteral("enabled"), !state.empty }
    };

    if (!state.only.isEmpty())
        return state.only;

    QVariantList menu = state.first;
    menu.append(entry(QStringLiteral("insert"), Phrases::insertImage(), drive.iconName, askFor(QStringLiteral("open"))));
    if (has(InsertProtected))
        menu.append(entry(QStringLiteral("insertProtected"), tr("Insert write-protected…"), QStringLiteral("lock"),
                          askFor(QStringLiteral("open"))));
    if (has(History) && !state.history.isEmpty())
        menu.append(history(state.history));

    QVariantList making;
    if (has(NewImage))
        making.append(entry(QStringLiteral("new"), drive.newText, QStringLiteral("plus"),
                            {
                                { QStringLiteral("ask"), QStringLiteral("image") }
        }));
    if (has(Folder))
        making.append(entry(QStringLiteral("folder"), drive.folderText, QStringLiteral("folder"),
                            {
                                { QStringLiteral("ask"), QStringLiteral("folder") }
        }));
    if (has(HostDrive) && !state.hostDrives.isEmpty()) {
        QVariantList hosts;
        for (const QString &host : state.hostDrives)
            hosts.append(entry(QStringLiteral("host"), QString(host).remove(QStringLiteral("ioctl://")), {
            },
                               { { QStringLiteral("mono"), true }, { QStringLiteral("args"), QVariantMap { { QStringLiteral("file"), host } } } }));
        making.append(QVariantMap {
            { QStringLiteral("kind"),     QStringLiteral("submenu") },
            { QStringLiteral("text"),     drive.hostText            },
            { QStringLiteral("iconName"), QStringLiteral("hdd")     },
            { QStringLiteral("entries"),  hosts                     }
        });
    }
    if (has(BlankDisc)) {
        const QVariantMap disabled {
            { QStringLiteral("ask"),     QStringLiteral("image") },
            { QStringLiteral("enabled"), state.empty             }
        };
        making.append(QVariantMap {
            { QStringLiteral("kind"),     QStringLiteral("submenu")                                                                                                                         },
            { QStringLiteral("text"),     tr("New blank disc")                                                                                                                              },
            { QStringLiteral("iconName"), QStringLiteral("plus")                                                                                                                            },
            { QStringLiteral("detail"),   tr("CD-R, CD-RW")                                                                                                                                 },
            { QStringLiteral("entries"),  QVariantList { entry(QStringLiteral("blankCdr"), tr("CD-R…"), {}, disabled), entry(QStringLiteral("blankCdrw"), tr("CD-RW…"), {}, disabled) } }
        });
    }
    if (!making.isEmpty()) {
        menu.append(separator());
        menu.append(making);
    }

    if (has(Deck)) {
        menu.append(separator());
        menu.append(QVariantMap {
            { QStringLiteral("kind"),    QStringLiteral("choice")                 },
            { QStringLiteral("id"),      QStringLiteral("mode")                   },
            { QStringLiteral("text"),    tr("The deck is set to")                 },
            { QStringLiteral("choices"), QStringList { tr("Play"), tr("Record") } },
            { QStringLiteral("current"), state.recording ? 1 : 0                  }
        });
        menu.append(entry(QStringLiteral("rewind"), tr("Rewind to the start"), QStringLiteral("rewind"), whenLoaded));
        menu.append(entry(QStringLiteral("end"), tr("Wind to the end"), QStringLiteral("ff"), whenLoaded));
    }

    QVariantList keeping;
    if (has(ProtectToggle))
        keeping.append(entry(QStringLiteral("protect"), tr("Write-protected"), {
        },
                             { { QStringLiteral("kind"), QStringLiteral("check") }, { QStringLiteral("checked"), state.writeProtected }, { QStringLiteral("enabled"), !state.empty } }));
    if (has(ExactCopy))
        keeping.append(entry(QStringLiteral("export"), tr("Save an exact copy…"), QStringLiteral("download"),
                             {
                                 { QStringLiteral("detail"),  tr("86F")                                    },
                                 { QStringLiteral("ask"),     QStringLiteral("save")                       },
                                 { QStringLiteral("filters"), QStringList { tr("Surface images (*.86f)") } },
                                 { QStringLiteral("enabled"), !state.empty                                 }
        }));
    if (has(CdAudio))
        keeping.append(entry(QStringLiteral("audio"), tr("Play CD audio"), {
        },
                             { { QStringLiteral("kind"), QStringLiteral("check") }, { QStringLiteral("checked"), state.audio } }));
    if (!keeping.isEmpty()) {
        menu.append(separator());
        menu.append(keeping);
    }
    if (!state.last.isEmpty()) {
        menu.append(separator());
        menu.append(state.last);
    }

    menu.append(separator());
    menu.append(entry(QStringLiteral("eject"), drive.ejectText.isEmpty() ? tr("Eject") : drive.ejectText,
                      QStringLiteral("eject"), whenLoaded));
    return menu;
}

int
DeviceMenus::light(uint32_t flags)
{
    if (flags & IND_WRITE)
        return Devices::Writing;
    if (flags & IND_READ)
        return Devices::Reading;
    if (flags & IND_ACTIVE)
        return Devices::Active;
    if (flags & IND_EMPTY)
        return Devices::Empty;
    return Devices::Idle;
}

QString
DeviceMenus::diskSize(quint64 bytes)
{
    return Format::bytes(qint64(bytes));
}

QString
DeviceMenus::word(int light)
{
    switch (light) {
        case Devices::Empty:
            return tr("Empty");
        case Devices::Reading:
            return tr("Reading");
        case Devices::Writing:
            return tr("Writing");
        case Devices::Active:
            return tr("Active");
        case Devices::Idle:
            return tr("Idle");
        default:
            return {};
    }
}
