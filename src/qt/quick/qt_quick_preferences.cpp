/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          AppPreferences, what the Preferences page shows: one table of
 *          preference descriptors as rows, the sections they are in and
 *          the shortcuts. The app fills the table over its global
 *          settings; the tests over values in memory.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_preferences.hpp"
#include "qt_quick_shortcuts.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QUrl>

#include <algorithm>

namespace {

QString
translated(const char *text)
{
    return (text && *text) ? QCoreApplication::translate("Preferences", text) : QString();
}

/* A map with the texts under keys translated */
QVariantMap
translatedTexts(QVariantMap map, const QStringList &keys)
{
    for (const QString &key : keys)
        if (map.contains(key))
            map.insert(key, translated(map.value(key).toString().toUtf8().constData()));
    return map;
}

/* The actions with their texts translated, a question's too */
QVariantList
translatedActions(const QVariantList &actions)
{
    QVariantList shown;
    for (const QVariant &action : actions) {
        QVariantMap map = translatedTexts(action.toMap(), { QStringLiteral("text") });
        if (map.contains(QStringLiteral("ask")))
            map.insert(QStringLiteral("ask"), translatedTexts(map.value(QStringLiteral("ask")).toMap(), { QStringLiteral("title"), QStringLiteral("text"), QStringLiteral("button") }));
        shown.append(map);
    }
    return shown;
}

/* The fields after a choice, as the row shows them */
QVariantList
fieldList(const Preference &preference)
{
    QVariantList list;
    for (const PreferenceField &field : preference.fields)
        list.append(QVariantMap {
            { QStringLiteral("name"),   translated(field.name)   },
            { QStringLiteral("unit"),   translated(field.unit)   },
            { QStringLiteral("before"), translated(field.before) },
            { QStringLiteral("from"),   field.from               },
            { QStringLiteral("to"),     field.to                 },
            { QStringLiteral("step"),   field.step               },
            { QStringLiteral("when"),   preference.fieldsWhen    },
            { QStringLiteral("hide"),   preference.hideFields    },
        });
    return list;
}
}

PreferenceModel::PreferenceModel(const QList<Preference> &table, QObject *parent)
    : QAbstractListModel(parent)
    , table(table)
{
    for (const Preference &preference : table)
        shown.append(read(preference));
}

PreferenceModel::Shown
PreferenceModel::read(const Preference &preference) const
{
    QVariantList numbers;
    for (const PreferenceField &field : preference.fields)
        numbers.append(field.read ? field.read() : 0);
    return {
        preference.read ? preference.read() : QVariant(),
        preference.enabled ? preference.enabled() : true,
        preference.status ? preference.status() : QVariantMap(),
        preference.actions ? translatedActions(preference.actions()) : QVariantList(),
        numbers,
        preference.choices ? preference.choices() : QVariantList(),
    };
}

int
PreferenceModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(table.size());
}

QVariant
PreferenceModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};

    const Preference &preference = table.at(index.row());
    const Shown      &now        = shown.at(index.row());
    switch (role) {
        case Key:
            return preference.key;
        case Section:
            return preference.section;
        case Label:
            return translated(preference.label);
        case Detail:
            return translated(preference.detail);
        case Kind:
            return int(preference.kind);
        case Choices:
            return now.choices;
        case Value:
            return now.value;
        case DefaultValue:
            return preference.defaultValue;
        case Enabled:
            return now.enabled;
        case DisabledNote:
            return now.enabled ? QString() : translated(preference.disabledNote);
        case Range:
            return preference.range;
        case Placeholder:
            return translated(preference.placeholder);
        case Actions:
            return now.actions;
        case Status:
            return now.status;
        case Fields:
            return fieldList(preference);
        case FieldValues:
            return now.fieldValues;
        case Search:
            {
                QStringList texts { translated(preference.label), translated(preference.detail) };
                for (const QVariant &choice : now.choices)
                    texts << choice.toMap().value(QStringLiteral("text")).toString();
                return texts.join(QLatin1Char('\n'));
            }
        default:
            return {};
    }
}

QHash<int, QByteArray>
PreferenceModel::roleNames() const
{
    return {
        { Key,          "key"          },
        { Section,      "section"      },
        { Label,        "label"        },
        { Detail,       "detail"       },
        { Kind,         "kind"         },
        { Choices,      "choices"      },
        { Value,        "value"        },
        { DefaultValue, "defaultValue" },
        { Enabled,      "editable"     },
        { DisabledNote, "disabledNote" },
        { Range,        "range"        },
        { Placeholder,  "placeholder"  },
        { Actions,      "actions"      },
        { Status,       "status"       },
        { Fields,       "fields"       },
        { FieldValues,  "fieldValues"  },
        { Search,       "search"       },
    };
}

int
PreferenceModel::row(const QString &key) const
{
    for (int i = 0; i < table.size(); i++)
        if (table.at(i).key == key)
            return i;
    return -1;
}

bool
PreferenceModel::set(const QString &key, const QVariant &picked)
{
    /* A path picked in a dialog comes as a URL */
    const QVariant value = (picked.typeId() == QMetaType::QUrl) ? QVariant(picked.toUrl().toLocalFile()) : picked;
    const int      at    = row(key);
    if ((at < 0) || !table.at(at).write || !shown.at(at).enabled || (shown.at(at).value == value))
        return false;

    table.at(at).write(value);
    /* A change can change others, such as a choice that only counts while a
       box is ticked */
    reload();
    return true;
}

void
PreferenceModel::act(const QString &key, const QString &action, const QUrl &picked)
{
    const int at = row(key);
    if ((at < 0) || !table.at(at).act)
        return;

    table.at(at).act(action, picked);
    reload();
}

bool
PreferenceModel::setField(const QString &key, int field, int value)
{
    const int at = row(key);
    if ((at < 0) || (field < 0) || (field >= table.at(at).fields.size()))
        return false;

    const Preference      &preference = table.at(at);
    const PreferenceField &number     = preference.fields.at(field);
    const int              kept       = std::clamp(value, number.from, number.to);
    if (!number.write || !shown.at(at).enabled || (shown.at(at).value != preference.fieldsWhen)
        || (shown.at(at).fieldValues.value(field).toInt() == kept))
        return false;

    number.write(kept);
    reload();
    return true;
}

void
PreferenceModel::resetAll()
{
    /* Another process may have changed some */
    reload();
    for (int i = 0; i < table.size(); i++) {
        const Preference &preference = table.at(i);
        if (preference.defaultValue.isValid() && preference.write && shown.at(i).enabled && (shown.at(i).value != preference.defaultValue))
            preference.write(preference.defaultValue);
    }
    reload();
}

void
PreferenceModel::reload()
{
    for (int i = 0; i < table.size(); i++) {
        const Shown now = read(table.at(i));
        if (now == shown.at(i))
            continue;
        shown[i] = now;
        emit dataChanged(index(i), index(i), { Value, Enabled, DisabledNote, Status, Actions, FieldValues, Choices, Search });
    }
}

void
PreferenceModel::retranslate()
{
    /* What a row shows keeps its texts translated */
    for (int i = 0; i < table.size(); i++)
        shown[i] = read(table.at(i));
    if (!table.isEmpty())
        emit dataChanged(index(0), index(int(table.size()) - 1));
}

AppPreferences::AppPreferences(const QList<Section> &sections, const QList<Preference> &table, Shortcuts *shortcuts,
                               const QString &shortcutsSection, QObject *parent)
    : QObject(parent)
    , sectionList(sections)
    , model(new PreferenceModel(table, this))
    , keys(shortcuts)
    , keysSection(shortcutsSection)
{
    if (keys) {
        if (!keys->parent())
            keys->setParent(this);
        connect(keys, &Shortcuts::changed, this, &AppPreferences::changed);
    }
    QCoreApplication::instance()->installEventFilter(this);
}

QVariantList
AppPreferences::sections() const
{
    QVariantList list;
    for (const Section &section : sectionList)
        list.append(QVariantMap {
            { QStringLiteral("id"),    section.id                },
            { QStringLiteral("title"), translated(section.title) }
        });
    return list;
}

bool
AppPreferences::set(const QString &key, const QVariant &value)
{
    if (!model->set(key, value))
        return false;
    emit changed();
    return true;
}

void
AppPreferences::act(const QString &key, const QString &action, const QUrl &picked)
{
    model->act(key, action, picked);
}

bool
AppPreferences::setField(const QString &key, int field, int value)
{
    if (!model->setField(key, field, value))
        return false;
    emit changed();
    return true;
}

void
AppPreferences::resetAll()
{
    model->resetAll();
    if (keys)
        keys->resetAll();
    emit changed();
}

void
AppPreferences::reload()
{
    model->reload();
    if (keys)
        keys->reload();
}

bool
AppPreferences::eventFilter(QObject *watched, QEvent *event)
{
    if ((watched == QCoreApplication::instance()) && (event->type() == QEvent::LanguageChange)) {
        model->retranslate();
        if (keys)
            keys->retranslate();
        emit sectionsChanged();
    }
    return QObject::eventFilter(watched, event);
}
