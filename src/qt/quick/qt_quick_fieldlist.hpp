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
#ifndef QT_QUICK_FIELDLIST_HPP
#define QT_QUICK_FIELDLIST_HPP

#include <QAbstractListModel>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

/* A list of fields, each a map with at least a "key". QML reads a row as
   "key" and "field", the whole map. replace() takes the new rows and tells
   the views only what changed: rows that went, came or differ, so a view
   keeps its items, their focus and its scroll position. What a field's map
   holds is described in qt_quick_form.hpp. */
class FieldList : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("A page or a form gives its fields")

    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        Key = Qt::UserRole + 1,
        Field,
    };
    Q_ENUM(Role)

    explicit FieldList(QObject *parent = nullptr);

    int                    rowCount(const QModelIndex &parent = {}) const override;
    QVariant               data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(fields.size()); }
    /* The rows now, in order */
    const QList<QVariantMap> &rows() const { return fields; }
    /* The field with a key, or an empty map */
    Q_INVOKABLE QVariantMap field(const QString &key) const;
    /* The row of a key, or -1 */
    Q_INVOKABLE int indexOf(const QString &key) const;
    /* The field in a row, or an empty map */
    Q_INVOKABLE QVariantMap at(int row) const { return ((row >= 0) && (row < fields.size())) ? fields.at(row) : QVariantMap(); }

    /* Takes the new rows, telling the views what changed */
    void replace(const QList<QVariantMap> &rows);

signals:
    void countChanged();

private:
    QList<QVariantMap> fields;
};

#endif
