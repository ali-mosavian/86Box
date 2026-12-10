/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The parts engine behind the Hardware page: a table of part
 *          descriptors and a draft of their values, fitted again after
 *          every change so each part only holds what the rest allows.
 *          It knows nothing of the emulator; qt_hardware_table.cpp
 *          fills it with the emulator's parts, the tests with fakes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_parts.hpp"

#include <QCoreApplication>
#include <QSet>

namespace parts {

namespace {

    /* Enough for any chain of parts that hang on each other */
    constexpr int fitPasses = 8;

    QString
    tr(const char *text)
    {
        return QCoreApplication::translate("Hardware", text);
    }

    bool
    same(const QVariant &a, const QVariant &b)
    {
        return (a.isValid() == b.isValid()) && (!a.isValid() || (like(a, b) == b));
    }

}

QVariantMap
Choice::map() const
{
    QVariantMap choice {
        { QStringLiteral("value"), value },
        { QStringLiteral("text"),  text  },
    };
    if (!detail.isEmpty())
        choice.insert(QStringLiteral("detail"), detail);
    if (!group.isEmpty())
        choice.insert(QStringLiteral("group"), group);
    if (!fits)
        choice.insert(QStringLiteral("fits"), false);
    return choice;
}

Part::Part(const QString &key, const QString &section, const QString &kind, const QString &label)
    : key(key)
    , section(section)
    , kind(kind)
{
    if (!label.isEmpty())
        this->label = [label](const Draft &) { return label; };
}

QVariant
like(const QVariant &value, const QVariant &model)
{
    if (!value.isValid() || !model.isValid() || (value.metaType() == model.metaType()))
        return value;

    QVariant converted = value;
    if (converted.convert(model.metaType()))
        return converted;
    return value;
}

bool
differsOnlyIn(const QVariantMap &a, const QVariantMap &b, const QStringList &keys)
{
    QStringList all = a.keys() + b.keys();
    for (const QString &key : std::as_const(all)) {
        if (!keys.contains(key) && !same(a.value(key), b.value(key)))
            return false;
    }
    return true;
}

void
Engine::add(const Part &part)
{
    index.insert(part.key, int(table.size()));
    table.append(part);
}

const Part *
Engine::part(const QString &key) const
{
    const int at = index.value(key, -1);
    return (at < 0) ? nullptr : &table.at(at);
}

void
Engine::load()
{
    values.clear();
    wishes.clear();
    for (const Part &part : std::as_const(table)) {
        if (part.read) {
            values.insert(part.key, part.read());
            wishes.insert(part.key, values.value(part.key));
        } else
            values.insert(part.key, part.byDefault);
    }
    fitAll();
}

QVariant
Engine::stored(const QString &key) const
{
    const Part *found = part(key);
    return (found && found->read) ? found->read() : QVariant();
}

bool
Engine::editable(const Part &part) const
{
    /* A hidden part can still be set from code, as to fill an empty slot */
    return !part.editable || part.editable(values);
}

bool
Engine::set(const QString &key, const QVariant &value)
{
    const Part *found = part(key);
    if (!found || !editable(*found))
        return false;

    const QVariant typed = like(value, values.value(key));
    wishes.insert(key, typed);
    values.insert(key, typed);
    fitAll();
    return true;
}

QVariant
Engine::fitted(const Part &part, const QVariant &wish) const
{
    if (part.fit)
        return part.fit(values, wish);
    if (!part.choices || part.lazy)
        return wish;

    const Choices offered   = part.choices(values);
    const Choice *first     = nullptr;
    const Choice *byDefault = nullptr;
    for (const Choice &choice : offered) {
        if (!choice.fits)
            continue;
        if (same(wish, choice.value))
            return choice.value;
        if (!first)
            first = &choice;
        if (!byDefault && part.byDefault.isValid() && same(part.byDefault, choice.value))
            byDefault = &choice;
    }
    if (byDefault)
        return byDefault->value;
    return first ? first->value : wish;
}

void
Engine::fitAll()
{
    for (int pass = 0; pass < fitPasses; pass++) {
        bool moved = false;
        for (const Part &part : std::as_const(table)) {
            const QVariant wish = wishes.contains(part.key) ? wishes.value(part.key) : values.value(part.key);
            const QVariant now  = fitted(part, wish);
            if (!same(now, values.value(part.key))) {
                values.insert(part.key, now);
                moved = true;
            }
        }
        if (!moved)
            return;
    }
}

void
Engine::fillUsual(const QString &chosen)
{
    for (const Part &part : std::as_const(table)) {
        if (!part.usual || (part.usualAfter != chosen))
            continue;
        const QVariant typed = like(part.usual(values), values.value(part.key));
        wishes.insert(part.key, typed);
        values.insert(part.key, typed);
    }
    fitAll();
}

QStringList
Engine::differing() const
{
    QStringList keys;
    for (const Part &part : std::as_const(table)) {
        if (part.read && !same(values.value(part.key), part.read()))
            keys.append(part.key);
    }
    return keys;
}

QStringList
Engine::differing(Apply apply) const
{
    QStringList keys;
    for (const QString &key : differing()) {
        if (applies(*part(key)) == apply)
            keys.append(key);
    }
    return keys;
}

Apply
Engine::applies(const Part &part) const
{
    return part.applies ? part.applies(values) : part.apply;
}

void
Engine::write(const QStringList &keys) const
{
    for (const Part &part : std::as_const(table)) {
        if (part.write && keys.contains(part.key))
            part.write(values.value(part.key));
    }
}

void
Engine::writeLive(const QStringList &keys) const
{
    for (const Part &part : std::as_const(table)) {
        const auto &write = part.live ? part.live : part.write;
        if (write && keys.contains(part.key))
            write(values.value(part.key));
    }
}

void
Engine::forget(const QStringList &keys)
{
    for (const QString &key : keys) {
        const QVariant now = stored(key);
        values.insert(key, now);
        wishes.insert(key, now);
    }
    fitAll();
}

void
Engine::restore(const Snapshot &snapshot)
{
    values = snapshot.values;
    wishes = snapshot.wishes;
}

QString
Engine::text(const QString &key, const QVariant &value) const
{
    const Part *found = part(key);
    if (!found)
        return value.toString();
    if (found->text)
        return found->text(values, value);
    if (found->choices) {
        for (const Choice &choice : found->choices(values)) {
            if (same(value, choice.value))
                return choice.text;
        }
    }
    if (value.typeId() == QMetaType::Bool)
        return value.toBool() ? tr("On") : tr("Off");
    return value.toString();
}

QString
Engine::label(const QString &key) const
{
    const Part *found = part(key);
    return (found && found->label) ? found->label(values) : key;
}

QString
Engine::change(const QString &key) const
{
    return tr("%1, from %2 to %3").arg(label(key), text(key, stored(key)), text(key, value(key)));
}

QVariantMap
Engine::row(const Part &part, bool running) const
{
    const QVariant value = values.value(part.key);

    QVariantMap row {
        { QStringLiteral("key"),     part.key                                },
        { QStringLiteral("section"), part.section                            },
        { QStringLiteral("kind"),    part.kind                               },
        { QStringLiteral("value"),   value                                   },
        { QStringLiteral("enabled"), !part.editable || part.editable(values) },
    };
    if (!part.fold.isEmpty())
        row.insert(QStringLiteral("fold"), part.fold);
    if (part.label)
        row.insert(QStringLiteral("label"), part.label(values));
    if (part.help)
        row.insert(QStringLiteral("help"), part.help(values));
    if (part.text || part.choices)
        row.insert(QStringLiteral("text"), text(part.key, value));
    if (part.lazy)
        row.insert(QStringLiteral("lazy"), true);
    else if (part.choices)
        row.insert(QStringLiteral("choices"), choices(part.key, true));

    if (part.kind == QLatin1String("fold")) {
        bool changed = false;
        for (const Part &inner : std::as_const(table)) {
            if ((inner.fold == part.key) && inner.byDefault.isValid() && (!inner.shown || inner.shown(values)) && !same(values.value(inner.key), inner.byDefault))
                changed = true;
        }
        row.insert(QStringLiteral("changed"), changed);
    }

    if (const Part *inner = this->part(part.check))
        row.insert(QStringLiteral("check"), this->row(*inner, running));
    if (const Part *inner = this->part(part.inlined))
        row.insert(QStringLiteral("inline"), this->row(*inner, running));

    if (part.extras) {
        const QVariantMap more = part.extras(values);
        for (auto it = more.cbegin(); it != more.cend(); ++it)
            row.insert(it.key(), it.value());
    }

    if (running && part.read && (applies(part) == Apply::Restart)) {
        const QVariant now = part.read();
        if (!same(value, now)) {
            row.insert(QStringLiteral("tag"), tr("After restart"));
            row.insert(QStringLiteral("tagKind"), QStringLiteral("wait"));
            row.insert(QStringLiteral("waiting"), true);
            row.insert(QStringLiteral("help"), tr("%1 now. %2 after the restart.").arg(text(part.key, now), text(part.key, value)));
        }
    }
    return row;
}

QList<QVariantMap>
Engine::rows(bool running) const
{
    QSet<QString> inside;
    for (const Part &part : std::as_const(table))
        inside << part.check << part.inlined;

    QList<QVariantMap> shown;
    for (const Part &part : std::as_const(table)) {
        if (!inside.contains(part.key) && (!part.shown || part.shown(values)))
            shown.append(row(part, running));
    }
    return shown;
}

QVariantList
Engine::choices(const QString &key, bool all) const
{
    QVariantList list;
    const Part  *found = part(key);
    if (!found || !found->choices)
        return list;
    for (const Choice &choice : found->choices(values)) {
        if (all || choice.fits)
            list.append(choice.map());
    }
    return list;
}

QStringList
FitMarks::note(const Engine &engine, const Draft &before, const QString &edited, const Marking &marking)
{
    marks.remove(edited);
    QStringList moved;
    for (const Part &part : engine.parts()) {
        /* Only parts the page shows as rows of their own */
        if ((part.key == edited) || !part.read || !part.label || part.label(engine.draft()).isEmpty()
            || (part.shown && !part.shown(engine.draft())))
            continue;
        const QVariant was = before.value(part.key);
        if (was == engine.value(part.key))
            continue;
        marks.insert(part.key, { marking, engine.text(part.key, was) });
        moved.append(part.key);
    }
    return moved;
}

void
FitMarks::apply(QList<QVariantMap> &rows) const
{
    for (QVariantMap &row : rows) {
        const auto mark = marks.constFind(row.value(QStringLiteral("key")).toString());
        if (mark == marks.constEnd())
            continue;
        row.insert(QStringLiteral("tag"), mark->marking.tag);
        row.insert(QStringLiteral("tagKind"), mark->marking.tagKind);
        if (!mark->marking.saysWas || mark->was.isEmpty())
            continue;
        const QString help = row.value(QStringLiteral("help")).toString();
        const QString was  = tr("Changed from %1.").arg(mark->was);
        row.insert(QStringLiteral("help"), help.isEmpty() ? was : help + QLatin1Char(' ') + was);
    }
}

}
