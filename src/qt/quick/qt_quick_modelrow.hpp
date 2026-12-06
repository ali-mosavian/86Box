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
#ifndef QT_QUICK_MODELROW_HPP
#define QT_QUICK_MODELROW_HPP

#include <QAbstractItemModel>
#include <QPointer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

/* The values of one row of a model, by role name: the row whose key role
   holds key. It follows that row as the model sorts, filters and changes,
   and is empty while no row matches. */
class ModelRow : public QObject {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QAbstractItemModel *model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QString keyRole READ keyRole WRITE setKeyRole NOTIFY keyChanged)
    Q_PROPERTY(QVariant key READ key WRITE setKey NOTIFY keyChanged)
    /* The row in the model, or -1 */
    Q_PROPERTY(int row READ row NOTIFY changed)
    Q_PROPERTY(QVariantMap values READ values NOTIFY changed)

public:
    explicit ModelRow(QObject *parent = nullptr);

    QAbstractItemModel *model() const { return source; }
    void                setModel(QAbstractItemModel *model);
    QString             keyRole() const { return keyName; }
    void                setKeyRole(const QString &name);
    QVariant            key() const { return keyValue; }
    void                setKey(const QVariant &key);
    int                 row() const { return found; }
    QVariantMap         values() const { return current; }

signals:
    void modelChanged();
    void keyChanged();
    void changed();

private:
    void refresh();

    QPointer<QAbstractItemModel> source;
    QString                      keyName;
    QVariant                     keyValue;
    int                          found = -1;
    QVariantMap                  current;
};

#endif
