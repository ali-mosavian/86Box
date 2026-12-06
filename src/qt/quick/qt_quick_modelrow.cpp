/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          One row of a model, found by a key and kept up to date as the
 *          model changes. Beigebox.Ui's ModelRow, used where a view shows
 *          the picked machine or setup.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_modelrow.hpp"

ModelRow::ModelRow(QObject *parent)
    : QObject(parent)
{
}

void
ModelRow::setModel(QAbstractItemModel *model)
{
    if (model == source)
        return;

    if (source)
        disconnect(source, nullptr, this, nullptr);

    source = model;

    if (source) {
        /* Any change may move the row, or change what it holds */
        connect(source, &QAbstractItemModel::dataChanged, this, &ModelRow::refresh);
        connect(source, &QAbstractItemModel::rowsInserted, this, &ModelRow::refresh);
        connect(source, &QAbstractItemModel::rowsRemoved, this, &ModelRow::refresh);
        connect(source, &QAbstractItemModel::rowsMoved, this, &ModelRow::refresh);
        connect(source, &QAbstractItemModel::layoutChanged, this, &ModelRow::refresh);
        connect(source, &QAbstractItemModel::modelReset, this, &ModelRow::refresh);
        connect(source, &QObject::destroyed, this, &ModelRow::refresh);
    }

    refresh();
    emit modelChanged();
}

void
ModelRow::setKeyRole(const QString &name)
{
    if (name == keyName)
        return;

    keyName = name;
    refresh();
    emit keyChanged();
}

void
ModelRow::setKey(const QVariant &key)
{
    if (key == keyValue)
        return;

    keyValue = key;
    refresh();
    emit keyChanged();
}

void
ModelRow::refresh()
{
    int         row = -1;
    QVariantMap values;

    if (source && !keyName.isEmpty() && keyValue.isValid()) {
        const auto names = source->roleNames();
        const int  role  = names.key(keyName.toUtf8(), -1);

        for (int i = 0; (role >= 0) && (i < source->rowCount()); i++) {
            const QModelIndex index = source->index(i, 0);
            if (source->data(index, role) != keyValue)
                continue;

            row = i;
            for (auto it = names.constBegin(); it != names.constEnd(); ++it)
                values.insert(QString::fromUtf8(it.value()), source->data(index, it.key()));
            break;
        }
    }

    if ((row == found) && (values == current))
        return;

    found   = row;
    current = values;
    emit changed();
}
