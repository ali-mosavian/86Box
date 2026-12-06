/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator's parts as one table for the Hardware page: the
 *          sections in page order and the helpers their files share.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_table.hpp"
#include "qt_hardware_words.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/runctl.h>
}

namespace hardware {

namespace {

    QString
    tr(const char *text)
    {
        return QCoreApplication::translate("Hardware", text);
    }

}

void
Table::section(const QString &key, const QString &label)
{
    sections.append(QVariantMap {
        { QStringLiteral("key"),   key   },
        { QStringLiteral("label"), label }
    });
}

void
build(Table &table, Host &host)
{
    addSystem(table, host);
    addDisplay(table, host);
    addSound(table, host);
    addNetwork(table, host);
    addInput(table, host);
    addStorage(table, host);
    addPorts(table, host);
    addOther(table, host);
}

void
liveChange(Host &host, const std::function<void()> &change, const std::function<void()> &effect)
{
    if (!host.running()) {
        change();
        return;
    }
    runctl_pause_wait(RUN_PAUSE_SYNC);
    change();
    if (effect)
        effect();
    runctl_resume(RUN_PAUSE_SYNC);
}

QString
deviceName(const device_t *device, const char *internalName)
{
    if (!internalName && device)
        internalName = device->internal_name;
    if (internalName && !strcmp(internalName, "none"))
        return tr("None");
    if (internalName && !strcmp(internalName, "internal"))
        return tr("Internal device");
    if (!device)
        return {};

    char name[512] = { 0 };
    device_get_name(device, 0, name);
    return QCoreApplication::translate("", name);
}

void
inMachineFolder(QList<QVariantMap> &fields)
{
    const QString folder = QString::fromUtf8(usr_path);
    for (QVariantMap &field : fields) {
        const QString kind = field.value(QStringLiteral("kind")).toString();
        if ((kind == QLatin1String("file")) || (kind == QLatin1String("list")))
            field.insert(QStringLiteral("folder"), folder);
    }
}

QString
busName(const device_t *device)
{
    const char *bus = device ? device_get_bus_name(device) : nullptr;
    return bus ? busWords(QString::fromUtf8(bus)) : QString();
}

parts::Choices
deviceChoices(const DeviceList &list, const std::function<bool(int)> &listed, const std::function<bool(int)> &fits, bool grouped)
{
    parts::Choices choices;
    for (int i = 0;; i++) {
        const char *internal = list.internalName(i);
        if (!internal || !internal[0])
            break;
        if (listed && !listed(i))
            continue;
        const device_t *device = list.device ? list.device(i) : nullptr;
        parts::Choice   choice { i, deviceName(device, internal) };
        if (grouped && strcmp(internal, "none") && strcmp(internal, "internal"))
            choice.group = busName(device);
        choice.fits = !fits || fits(i);
        choices.append(choice);
    }

    /* A group's entries together, the groups in the order they first come */
    QStringList order;
    for (const parts::Choice &choice : std::as_const(choices)) {
        if (!order.contains(choice.group))
            order.append(choice.group);
    }
    std::stable_sort(choices.begin(), choices.end(), [&order](const parts::Choice &a, const parts::Choice &b) {
        return order.indexOf(a.group) < order.indexOf(b.group);
    });
    return choices;
}

int
number(const parts::Draft &draft, const QString &key)
{
    bool      ok    = false;
    const int value = draft.value(key).toInt(&ok);
    return ok ? value : -1;
}

QVariantMap
button(const QString &key, const QString &text)
{
    return {
        { QStringLiteral("key"),  key  },
        { QStringLiteral("text"), text }
    };
}

QVariantMap
actionsOf(const QString &key, const QString &text)
{
    return {
        { QStringLiteral("actions"), QVariantList { button(key, text) } }
    };
}

QVariantList
choiceMaps(const parts::Choices &choices)
{
    QVariantList maps;
    for (const parts::Choice &choice : choices)
        maps.append(choice.map());
    return maps;
}

QVariantMap
column(const QString &key, const QString &label, const QString &kind, int width, const QVariant &byDefault)
{
    QVariantMap map {
        { QStringLiteral("key"),   key   },
        { QStringLiteral("label"), label },
        { QStringLiteral("kind"),  kind  },
        { QStringLiteral("width"), width }
    };
    if (byDefault.isValid())
        map.insert(QStringLiteral("byDefault"), byDefault);
    return map;
}

QVariantMap
listField(const QString &key, const QVariantList &rows, const QVariantList &columns, const QString &addText, const QString &empty)
{
    return {
        { QStringLiteral("key"),     key                    },
        { QStringLiteral("kind"),    QStringLiteral("list") },
        { QStringLiteral("value"),   rows                   },
        { QStringLiteral("columns"), columns                },
        { QStringLiteral("addText"), addText                },
        { QStringLiteral("empty"),   empty                  }
    };
}
}
