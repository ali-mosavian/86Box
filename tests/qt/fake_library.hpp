/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A Library in memory, for the tests of the Library window: the
 *          test adds machines and setups, and sees what was asked of them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef FAKE_LIBRARY_HPP
#define FAKE_LIBRARY_HPP

#include "qt_quick_library.hpp"

#include <QDateTime>
#include <QStandardItemModel>

/* Machines for the Library window, in memory, and the actions asked of them */
class FakeLibrary final : public Library {
public:
    FakeLibrary()
    {
        rows.setItemRoleNames(Library::roleNames());
        setupRows.setItemRoleNames(Library::setupRoleNames());
    }

    /* Adds a machine, its roles by their QML names */
    void add(const QVariantMap &machine) { append(rows, machine); }
    /* Adds a ready-made setup, its roles by their QML names */
    void addSetup(const QVariantMap &setup) { append(setupRows, setup); }
    /* A machine's state changes, as its process tells */
    void setStatus(const QString &id, int status)
    {
        const auto found = rows.match(rows.index(0, 0), rows.roleNames().key("id"), id, 1, Qt::MatchExactly);
        if (!found.isEmpty())
            rows.setData(found.first(), status, rows.roleNames().key("status"));
    }

    QAbstractItemModel *machines() const override { return const_cast<QStandardItemModel *>(&rows); }
    QAbstractItemModel *setups() const override { return const_cast<QStandardItemModel *>(&setupRows); }
    bool                searching() const override { return false; }
    bool                removesToTrash() const override { return toTrash; }
    bool                regexSearch() const override { return regex; }
    bool                asksBeforeQuitting() const override { return asksToQuit; }
    QVariantMap         keptWindow() const override { return kept; }
    /* Says the place as "keepWindow x,y wxh maximized|windowed list n" */
    void keepWindow(const QRect &place, bool maximized, int listWidth) override
    {
        asked << QStringLiteral("keepWindow %1,%2 %3x%4 %5 list %6")
                     .arg(place.x())
                     .arg(place.y())
                     .arg(place.width())
                     .arg(place.height())
                     .arg(maximized ? QStringLiteral("maximized") : QStringLiteral("windowed"))
                     .arg(listWidth);
    }
    QString lastSelectedId() const override { return last; }
    void    setLastSelectedId(const QString &id) override
    {
        if (id != last) {
            last = id;
            emit lastSelectedIdChanged();
        }
    }

    void start(const QString &id) override { asked << "start " + id; }
    /* Says "editHardware id", then the part when one is named */
    void editHardware(const QString &id, const QString &part) override { asked << ("editHardware " + id + (part.isEmpty() ? QString() : QLatin1Char(' ') + part)); }
    /* Says "insertImage id drive file", - for none */
    void insertImage(const QString &id, const QString &drive, const QUrl &image) override
    {
        asked << QStringLiteral("insertImage %1 %2 %3").arg(id, drive.isEmpty() ? QStringLiteral("-") : drive,
                                                              image.isEmpty() ? QStringLiteral("-") : image.toLocalFile());
    }
    void dropImage(const QString &id, const QUrl &image) override { asked << QStringLiteral("dropImage %1 %2").arg(id, image.toLocalFile()); }
    void pauseOrResume(const QString &id) override { asked << "pauseOrResume " + id; }
    void restart(const QString &id) override { asked << "restart " + id; }
    void sendCtrlAltDel(const QString &id) override { asked << "sendCtrlAltDel " + id; }
    void turnOff(const QString &id) override { asked << "turnOff " + id; }
    void kill(const QString &id) override { asked << "kill " + id; }
    void wipeNvram(const QString &id) override { asked << "wipeNvram " + id; }
    void rename(const QString &id, const QString &name) override { asked << "rename " + id + " to " + name; }
    void remove(const QString &id) override { asked << "remove " + id; }
    void openFolder(const QString &id) override { asked << "openFolder " + id; }
    /* Says "setFavourite id true|false", and keeps it as the app does */
    void setFavourite(const QString &id, bool favourite) override
    {
        asked << QStringLiteral("setFavourite %1 %2").arg(id, favourite ? QStringLiteral("true") : QStringLiteral("false"));
        const auto found = rows.match(rows.index(0, 0), rows.roleNames().key("id"), id, 1, Qt::MatchExactly);
        if (!found.isEmpty())
            rows.setData(found.first(), favourite, rows.roleNames().key("favourite"));
    }
    void openScreenshots(const QString &id) override { asked << "openScreenshots " + id; }
    void openPrinterFolder(const QString &id) override { asked << "openPrinterFolder " + id; }
    void keepPicture(const QString &id) override { asked << "keepPicture " + id; }
    void takePictureAgain(const QString &id) override { asked << "takePictureAgain " + id; }
    void usePicture(const QString &id, const QUrl &file) override { asked << "usePicture " + id + " " + file.toLocalFile(); }
    void copyPicture(const QUrl &file) override { asked << "copyPicture " + file.toLocalFile(); }
    void showFile(const QUrl &file) override { asked << "showFile " + file.toLocalFile(); }
    void importMachines(const QUrl &folder) override { asked << "importMachines " + folder.toLocalFile(); }
    /* Says the plan as "create" or "customise", then key=value by key */
    void create(const QVariantMap &plan, bool customise) override
    {
        QString said = customise ? QStringLiteral("customise") : QStringLiteral("create");
        for (auto it = plan.constBegin(); it != plan.constEnd(); ++it)
            said += QStringLiteral(" %1=%2").arg(it.key(), it.value().toString());
        asked << said;
    }
    /* Understands a text with a [Machine] line; its board is "From text" */
    QVariantMap readSettings(const QString &text) const override
    {
        if (!text.contains(QStringLiteral("[Machine]")))
            return {};
        const QVariantMap board {
            { "name",  "Board"            },
            { "value", "From text board" }
        };
        return {
            { "hardware", QVariantList { board } },
            { "checks",   QVariantList {}        }
        };
    }
    /* Each file holds "[Machine]" and its own path */
    QString settingsTextOf(const QUrl &file) const override { return QStringLiteral("[Machine]\n; ") + file.toLocalFile(); }
    QString defaultName(const QVariantMap &plan) const override
    {
        if (const QString name = nameOf(rows, plan.value("machine")); !name.isEmpty())
            return name + " copy";
        if (const QString name = nameOf(setupRows, plan.value("setup")); !name.isEmpty())
            return name;
        return QStringLiteral("New machine");
    }

    QStringList asked;
    QString     last;
    bool        toTrash    = true;
    bool        regex      = false;
    bool        asksToQuit = false;
    QVariantMap kept;

private:
    /* The name in a model's row with that id, or nothing */
    static QString nameOf(const QStandardItemModel &model, const QVariant &id)
    {
        const auto found = model.match(model.index(0, 0), model.roleNames().key("id"), id, 1, Qt::MatchExactly);
        return found.isEmpty() ? QString() : found.first().data(model.roleNames().key("name")).toString();
    }

    static void append(QStandardItemModel &model, const QVariantMap &values)
    {
        auto *row = new QStandardItem;
        for (auto it = values.constBegin(); it != values.constEnd(); ++it)
            row->setData(it.value(), model.roleNames().key(it.key().toUtf8()));
        model.appendRow(row);
    }

    QStandardItemModel rows;
    QStandardItemModel setupRows;
};

/* A machine as the Library gives it */
inline QVariantMap
machine(const QString &id, const QString &name, const QVariantMap &more = {})
{
    const QVariantMap board {
        { "name",   "Board"         },
        { "value",  name + " board" },
        { "detail", "i440BX"        },
        { "part",   "machine"       }
    };
    const QVariantMap memory {
        { "name",  "Memory" },
        { "value", "128 MB" }
    };
    const QVariantMap graphics {
        { "name",   "Graphics"                                                       },
        { "value",  "Cirrus Logic GD5446, 3Dfx Voodoo Graphics, IBM 8514/A Graphics" },
        { "detail", "PCI"                                                            },
    };
    const QVariantMap disk {
        { "kind",   "hdd"       },
        { "name",   "Hard disk" },
        { "image",  "c.img"     },
        { "detail", "2.0 GB"    }
    };
    const QVariantMap rom {
        { "ok",   true           },
        { "text", "ROMs present" }
    };

    QVariantMap machine {
        { "id",          id                                       },
        { "name",        name                                     },
        { "status",      Library::Off                             },
        { "lastUsed",    QDateTime()                              },
        { "spec",        "Pentium II 450 MHz · 128 MB"           },
        { "problem",     QString()                                },
        { "notice",      QString()                                },
        { "screenshots", 0                                        },
        { "favourite",   false                                    },
        { "hardware",    QVariantList { board, memory, graphics } },
        { "drives",      QVariantList { disk }                    },
        { "checks",      QVariantList { rom }                     },
    };
    machine.insert(more);
    return machine;
}

#endif
