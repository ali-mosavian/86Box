/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          FieldList, the rows of a page or a form as the Qt Quick UI
 *          draws them: one map of a field's values per row, found by its
 *          key. The Hardware page and every Form hold their fields in one.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_fieldlist.hpp"

#include <QSet>

namespace {

QString
keyOf(const QVariantMap &field)
{
    return field.value(QStringLiteral("key")).toString();
}

}

FieldList::FieldList(QObject *parent)
    : QAbstractListModel(parent)
{
}

int
FieldList::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(fields.size());
}

QVariant
FieldList::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || (index.row() >= fields.size()))
        return {};

    const QVariantMap &field = fields.at(index.row());
    switch (role) {
        case Key:
            return keyOf(field);
        case Field:
            return field;
        default:
            return {};
    }
}

QHash<int, QByteArray>
FieldList::roleNames() const
{
    return {
        { Key,   "key"   },
        { Field, "field" },
    };
}

QVariantMap
FieldList::field(const QString &key) const
{
    const int row = indexOf(key);
    return (row < 0) ? QVariantMap() : fields.at(row);
}

int
FieldList::indexOf(const QString &key) const
{
    for (int row = 0; row < fields.size(); row++) {
        if (keyOf(fields.at(row)) == key)
            return row;
    }
    return -1;
}

void
FieldList::replace(const QList<QVariantMap> &rows)
{
    const int before = count();

    QStringList   newKeys;
    QSet<QString> newSet;
    for (const QVariantMap &row : rows) {
        newKeys.append(keyOf(row));
        newSet.insert(newKeys.last());
    }

    /* The rows that stay must keep their order among the new ones, and no
       key may be there twice; otherwise the views start again */
    QStringList kept;
    for (const QVariantMap &field : std::as_const(fields)) {
        if (newSet.contains(keyOf(field)))
            kept.append(keyOf(field));
    }
    int next = 0;
    for (const QString &key : std::as_const(newKeys)) {
        if ((next < kept.size()) && (kept.at(next) == key))
            next++;
    }
    if ((next != kept.size()) || (newSet.size() != newKeys.size()) || (QSet<QString>(kept.cbegin(), kept.cend()).size() != kept.size())) {
        beginResetModel();
        fields = rows;
        endResetModel();
        if (count() != before)
            emit countChanged();
        return;
    }

    /* Rows that went, from the end, a run at a time */
    for (int last = int(fields.size()) - 1; last >= 0; last--) {
        if (newSet.contains(keyOf(fields.at(last))))
            continue;
        int first = last;
        while ((first > 0) && !newSet.contains(keyOf(fields.at(first - 1))))
            first--;
        beginRemoveRows({}, first, last);
        fields.erase(fields.begin() + first, fields.begin() + last + 1);
        endRemoveRows();
        last = first;
    }

    /* Rows that came, and rows that differ */
    for (int row = 0; row < rows.size(); row++) {
        if ((row < fields.size()) && (keyOf(fields.at(row)) == newKeys.at(row))) {
            if (fields.at(row) != rows.at(row)) {
                fields[row] = rows.at(row);
                emit dataChanged(index(row), index(row));
            }
            continue;
        }
        beginInsertRows({}, row, row);
        fields.insert(row, rows.at(row));
        endInsertRows();
    }

    if (count() != before)
        emit countChanged();
}
