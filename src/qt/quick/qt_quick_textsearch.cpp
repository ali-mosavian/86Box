/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The one rule the UI finds things by what the user types.
 *          SortFilterModel and the command palette match with it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_textsearch.hpp"

#include <QJSValue>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

TextSearch::TextSearch(QObject *parent)
    : QObject(parent)
{
}

bool
TextSearch::matches(const QString &text, const QString &search, bool regex)
{
    if (regex && !search.trimmed().isEmpty()) {
        const QRegularExpression pattern(search, QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
        if (pattern.isValid())
            return pattern.match(text).hasMatch();
    }
    const QStringList words = search.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return std::all_of(words.cbegin(), words.cend(), [&text](const QString &word) { return text.contains(word, Qt::CaseInsensitive); });
}

QString
TextSearch::textOf(const QVariant &value)
{
    /* QML passes its arrays and objects as script values */
    if (value.metaType() == QMetaType::fromType<QJSValue>())
        return textOf(value.value<QJSValue>().toVariant());

    QStringList lines;
    switch (value.typeId()) {
        case QMetaType::QVariantMap:
            for (const QVariant &entry : value.toMap())
                lines << textOf(entry);
            break;
        case QMetaType::QVariantList:
            for (const QVariant &item : value.toList())
                lines << textOf(item);
            break;
        default:
            lines << value.toString();
    }
    return lines.join(QLatin1Char('\n'));
}
