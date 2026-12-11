/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          A model sorted and filtered by role names. Beigebox.Ui's
 *          SortFilterModel, under the Library's lists, table, palette and
 *          dialogs.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_sortfiltermodel.hpp"

#include "qt_quick_textsearch.hpp"

SortFilterModel::SortFilterModel(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    setDynamicSortFilter(true);

    /* Role numbers come from the source's role names */
    connect(this, &QAbstractProxyModel::sourceModelChanged, this, &SortFilterModel::apply);
    connect(this, &QAbstractItemModel::modelReset, this, &SortFilterModel::apply);

    for (const auto signal : { &QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved })
        connect(this, signal, this, &SortFilterModel::countChanged);
    connect(this, &QAbstractItemModel::modelReset, this, &SortFilterModel::countChanged);
    connect(this, &QAbstractItemModel::layoutChanged, this, &SortFilterModel::countChanged);
}

void
SortFilterModel::setSortRoleName(const QString &name)
{
    if (name == sortName)
        return;

    sortName = name;
    apply();
    emit sortRoleNameChanged();
}

void
SortFilterModel::setSortKey(const QString &key)
{
    if (key == sortEntry)
        return;

    sortEntry = key;
    apply();
    emit sortKeyChanged();
}

void
SortFilterModel::setDescending(bool descending)
{
    if (descending == isDescending)
        return;

    isDescending = descending;
    apply();
    emit descendingChanged();
}

void
SortFilterModel::setFilterRoleName(const QString &name)
{
    if (name == filterName)
        return;

    filterName = name;
    apply();
    emit filterRoleNameChanged();
}

void
SortFilterModel::setFilterValue(const QVariant &value)
{
    if (value == wanted)
        return;

    wanted = value;
    invalidateFilter();
    emit filterValueChanged();
}

void
SortFilterModel::setInvertFilter(bool invert)
{
    if (invert == isInverted)
        return;

    isInverted = invert;
    invalidateFilter();
    emit invertFilterChanged();
}

void
SortFilterModel::setSearchText(const QString &text)
{
    if (text == search)
        return;

    search = text;
    invalidateFilter();
    emit searchTextChanged();
}

void
SortFilterModel::setSearchRegex(bool regex)
{
    if (regex == isRegex)
        return;

    isRegex = regex;
    invalidateFilter();
    emit searchRegexChanged();
}

void
SortFilterModel::setSearchRoleNames(const QStringList &names)
{
    if (names == searchNames)
        return;

    searchNames = names;
    apply();
    emit searchRoleNamesChanged();
}

int
SortFilterModel::indexOf(const QString &name, const QVariant &value) const
{
    const int number = role(name);
    if (number < 0)
        return -1;

    for (int row = 0; row < rowCount(); row++)
        if (data(index(row, 0), number) == value)
            return row;

    return -1;
}

QVariant
SortFilterModel::get(int row, const QString &name) const
{
    const int number = role(name);
    if ((number < 0) || (row < 0) || (row >= rowCount()))
        return {};

    return data(index(row, 0), number);
}

bool
SortFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    const QModelIndex row = sourceModel()->index(sourceRow, 0, sourceParent);
    if ((filterRole() >= 0) && ((sourceModel()->data(row, filterRole()) == wanted) == isInverted))
        return false;

    QStringList texts;
    for (const int number : searchRoles)
        texts << TextSearch::textOf(sourceModel()->data(row, number));
    return TextSearch::matches(texts.join(QLatin1Char('\n')), search, isRegex);
}

bool
SortFilterModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    const QVariant a = sortValue(left);
    const QVariant b = sortValue(right);
    if ((a.typeId() == QMetaType::QString) || (b.typeId() == QMetaType::QString))
        return collator.compare(a.toString(), b.toString()) < 0;
    return QVariant::compare(a, b) == QPartialOrdering::Less;
}

QVariant
SortFilterModel::sortValue(const QModelIndex &sourceIndex) const
{
    const QVariant value = sourceModel()->data(sourceIndex, sortRole());
    return sortEntry.isEmpty() ? value : value.toMap().value(sortEntry);
}

int
SortFilterModel::role(const QString &name) const
{
    if (name.isEmpty() || !sourceModel())
        return -1;

    return roleNames().key(name.toUtf8(), -1);
}

void
SortFilterModel::apply()
{
    setFilterRole(role(filterName));
    setSortRole(role(sortName));
    searchRoles.clear();
    for (const QString &name : searchNames)
        if (const int number = role(name); number >= 0)
            searchRoles << number;
    invalidateFilter();

    /* Column -1 keeps the source's order */
    sort((sortRole() < 0) ? -1 : 0, isDescending ? Qt::DescendingOrder : Qt::AscendingOrder);
    emit countChanged();
}
