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
#ifndef QT_QUICK_SORTFILTERMODEL_HPP
#define QT_QUICK_SORTFILTERMODEL_HPP

#include <QCollator>
#include <QSortFilterProxyModel>
#include <QtQml/qqmlregistration.h>

/* Sorts and filters another model by its roles, named as QML names them.
   Without a filter role or a search it keeps every row; without a sort role
   it keeps the source's order. Strings sort the way people read them,
   numbers in them by their value; other values by their type's order. */
class SortFilterModel : public QSortFilterProxyModel {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString sortRoleName READ sortRoleName WRITE setSortRoleName NOTIFY sortRoleNameChanged)
    /* When the sort role holds maps, the entry of them to sort by */
    Q_PROPERTY(QString sortKey READ sortKey WRITE setSortKey NOTIFY sortKeyChanged)
    Q_PROPERTY(bool descending READ descending WRITE setDescending NOTIFY descendingChanged)
    /* Keeps the rows whose filter role holds filterValue, or with
       invertFilter those whose role holds anything else */
    Q_PROPERTY(QString filterRoleName READ filterRoleName WRITE setFilterRoleName NOTIFY filterRoleNameChanged)
    Q_PROPERTY(QVariant filterValue READ filterValue WRITE setFilterValue NOTIFY filterValueChanged)
    Q_PROPERTY(bool invertFilter READ invertFilter WRITE setInvertFilter NOTIFY invertFilterChanged)
    /* Keeps the rows whose search roles together match searchText, as
       TextSearch matches; a regular expression with searchRegex */
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(bool searchRegex READ searchRegex WRITE setSearchRegex NOTIFY searchRegexChanged)
    Q_PROPERTY(QStringList searchRoleNames READ searchRoleNames WRITE setSearchRoleNames NOTIFY searchRoleNamesChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    explicit SortFilterModel(QObject *parent = nullptr);

    QString  sortRoleName() const { return sortName; }
    void     setSortRoleName(const QString &name);
    QString  sortKey() const { return sortEntry; }
    void     setSortKey(const QString &key);
    bool     descending() const { return isDescending; }
    void     setDescending(bool descending);
    QString  filterRoleName() const { return filterName; }
    void     setFilterRoleName(const QString &name);
    QVariant filterValue() const { return wanted; }
    void     setFilterValue(const QVariant &value);
    bool        invertFilter() const { return isInverted; }
    void        setInvertFilter(bool invert);
    QString     searchText() const { return search; }
    void        setSearchText(const QString &text);
    bool        searchRegex() const { return isRegex; }
    void        setSearchRegex(bool regex);
    QStringList searchRoleNames() const { return searchNames; }
    void        setSearchRoleNames(const QStringList &names);
    int         count() const { return rowCount(); }

    /* The first row whose role holds value, or -1 */
    Q_INVOKABLE int indexOf(const QString &role, const QVariant &value) const;
    /* The value of a role in a row */
    Q_INVOKABLE QVariant get(int row, const QString &role) const;

signals:
    void sortRoleNameChanged();
    void sortKeyChanged();
    void descendingChanged();
    void filterRoleNameChanged();
    void filterValueChanged();
    void invertFilterChanged();
    void searchTextChanged();
    void searchRegexChanged();
    void searchRoleNamesChanged();
    void countChanged();

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    /* The number of the role a name stands for in the source, or -1 */
    int  role(const QString &name) const;
    /* What a source row sorts by: its sort role, or the sort key's entry */
    QVariant sortValue(const QModelIndex &sourceIndex) const;
    void apply();

    QString     sortName;
    QString     sortEntry;
    QString     filterName;
    QVariant    wanted;
    bool        isDescending = false;
    bool        isInverted   = false;
    QString     search;
    bool        isRegex = false;
    QStringList searchNames;
    QList<int>  searchRoles;
    QCollator   collator;
};

#endif
