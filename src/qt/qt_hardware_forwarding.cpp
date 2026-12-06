/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Port forwarding of a SLiRP connection for the Hardware page:
 *          the rules the emulator keeps per network card or PC Card, the
 *          row that counts them and the dialog that lists them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_forwarding.hpp"

#include "qt_hardware_fieldform.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cstdio>
#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/timer.h>
#include <86box/network.h>
}

namespace hardware {

namespace {

    using parts::Draft;
    using parts::Part;

    QString
    tr(const char *text, int n = -1)
    {
        return QCoreApplication::translate("Hardware", text, nullptr, n);
    }

    QByteArray
    forwardingSection(int nic)
    {
        char name[40];
        snprintf(name, sizeof(name), NET_SLIRP_FWD_SECTION, nic + 1);
        return QByteArray(name);
    }

    QVariantMap
    forwardingRule(const QString &protocol, int external, int internal)
    {
        return {
            { QStringLiteral("protocol"), protocol },
            { QStringLiteral("external"), external },
            { QStringLiteral("internal"), internal }
        };
    }

    /* The rules as the old dialog read them, the way net_slirp.c does: a
       rule with one port set forwards it to itself, and the list ends at
       the first index with no ports */
    QVariantList
    forwardingNow(int nic)
    {
        const QByteArray section = forwardingSection(nic);
        char             tcp[]   = "tcp";
        QVariantList     rules;
        for (int i = 0; i < NET_SLIRP_FWD_MAX; i++) {
            const QByteArray protocolKey = QByteArray::number(i) + "_protocol";
            const QByteArray externalKey = QByteArray::number(i) + "_external";
            const QByteArray internalKey = QByteArray::number(i) + "_internal";
            const bool       udp         = !strcmp(config_get_string(section.constData(), protocolKey.constData(), tcp), "udp");
            int              external    = config_get_int(section.constData(), externalKey.constData(), 0);
            int              internal    = config_get_int(section.constData(), internalKey.constData(), 0);
            if ((external <= 0) && (internal <= 0))
                break;
            if (external <= 0)
                external = internal;
            else if (internal <= 0)
                internal = external;
            rules.append(forwardingRule(udp ? QStringLiteral("udp") : QStringLiteral("tcp"), external, internal));
        }
        return rules;
    }

    /* Rewrites the section, so removed rules and any past a gap go */
    void
    writeForwarding(int nic, const QVariantList &rules)
    {
        const QByteArray section = forwardingSection(nic);
        for (int i = 0; i < NET_SLIRP_FWD_MAX; i++) {
            config_delete_var(section.constData(), (QByteArray::number(i) + "_protocol").constData());
            config_delete_var(section.constData(), (QByteArray::number(i) + "_external").constData());
            config_delete_var(section.constData(), (QByteArray::number(i) + "_internal").constData());
        }
        for (int i = 0; i < std::min(int(rules.size()), NET_SLIRP_FWD_MAX); i++) {
            const QVariantMap rule = rules[i].toMap();
            config_set_string(section.constData(), (QByteArray::number(i) + "_protocol").constData(),
                              (rule.value(QStringLiteral("protocol")).toString() == QLatin1String("udp")) ? "udp" : "tcp");
            config_set_int(section.constData(), (QByteArray::number(i) + "_external").constData(), rule.value(QStringLiteral("external")).toInt());
            config_set_int(section.constData(), (QByteArray::number(i) + "_internal").constData(), rule.value(QStringLiteral("internal")).toInt());
        }
        if (rules.isEmpty()) {
            if (ini_section_t found = config_find_section(section.constData()))
                ini_delete_section_if_empty(config_get_ini(), found);
        }
    }

    QVariantList
    forwardingFrom(const QVariantList &rows)
    {
        QVariantList rules;
        for (const QVariant &row : rows) {
            const QVariantMap map = row.toMap();
            rules.append(forwardingRule((map.value(QStringLiteral("protocol")).toString() == QLatin1String("udp")) ? QStringLiteral("udp") : QStringLiteral("tcp"),
                                        map.value(QStringLiteral("external")).toInt(), map.value(QStringLiteral("internal")).toInt()));
        }
        return rules;
    }

    /* Port forwarding…: ports of this computer that lead into the machine */
    Form *
    forwardingForm(Host &host, const QString &key, const QString &owner)
    {
        const QVariantMap values {
            { QStringLiteral("rules"), host.draft().value(key).toList() }
        };

        auto fields = [](const QVariantMap &values) {
            QVariantMap protocol = column(QStringLiteral("protocol"), tr("Protocol"), QStringLiteral("choice"), 100, QStringLiteral("tcp"));
            protocol.insert(QStringLiteral("choices"), choiceMaps({
                                                           { QStringLiteral("tcp"), tr("TCP") },
                                                           { QStringLiteral("udp"), tr("UDP") }
            }));
            QVariantMap external = column(QStringLiteral("external"), tr("Port of this computer"), QStringLiteral("number"), 150, 8080);
            QVariantMap internal = column(QStringLiteral("internal"), tr("Port of the machine"), QStringLiteral("number"), 150, 80);
            for (QVariantMap *port : { &external, &internal }) {
                port->insert(QStringLiteral("min"), 1);
                port->insert(QStringLiteral("max"), 65535);
            }
            return QList<QVariantMap> {
                listField(QStringLiteral("rules"), values.value(QStringLiteral("rules")).toList(), { protocol, external, internal }, tr("Add a port"), tr("No ports lead into the machine."))
            };
        };
        auto keep = [&host, key](const QVariantMap &values) {
            host.set(key, forwardingFrom(values.value(QStringLiteral("rules")).toList()));
            return QString();
        };

        auto *form = new FieldForm(tr("Port forwarding"), owner, values, fields, keep, host.owner());
        form->setCheck([](const QVariantMap &values) {
            const QVariantList rules = forwardingFrom(values.value(QStringLiteral("rules")).toList());
            if (rules.size() > NET_SLIRP_FWD_MAX)
                return tr("Up to %1 ports.").arg(NET_SLIRP_FWD_MAX);
            for (const QVariant &rule : rules) {
                for (const char *port : { "external", "internal" }) {
                    const int number = rule.toMap().value(QLatin1String(port)).toInt();
                    if ((number < 1) || (number > 65535))
                        return tr("Ports go from 1 to 65535.");
                }
            }
            return QString();
        });
        return form;
    }

}

void
addForwarding(Table &table, Host &host, const QString &key, const QString &section, int nic, const QString &owner,
              const std::function<bool(const Draft &)> &shown, const std::function<void(Part &)> &tailor)
{
    Part forwarding(key, section, QStringLiteral("summary"), tr("Port forwarding"));
    forwarding.byDefault = QVariantList();
    forwarding.read      = [nic] { return forwardingNow(nic); };
    forwarding.write     = [nic](const QVariant &v) { writeForwarding(nic, v.toList()); };
    forwarding.shown     = shown;
    forwarding.help      = [key](const Draft &draft) {
        const int n = int(draft.value(key).toList().size());
        return n ? tr("%n port(s) of this computer lead into the machine.", n) : tr("No ports of this computer lead into the machine.");
    };
    forwarding.extras = [](const Draft &) { return actionsOf(QStringLiteral("edit"), tr("Port forwarding…")); };
    if (tailor)
        tailor(forwarding);
    table.parts.add(forwarding);
    table.actions.insert(key, [&host, key, owner](const QString &) -> Form * { return forwardingForm(host, key, owner); });
}

}
