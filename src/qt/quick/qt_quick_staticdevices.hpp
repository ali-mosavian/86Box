/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          StaticDevices, a Devices whose rows are given as a list, for
 *          the device gallery and the tests. It does nothing with what is
 *          picked: it only says what was asked.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_STATICDEVICES_HPP
#define QT_QUICK_STATICDEVICES_HPP

#include "qt_quick_devices.hpp"

class StaticDevices : public Devices {
    Q_OBJECT
    QML_ELEMENT

    /* The rows, as Devices describes them */
    Q_PROPERTY(QVariantList list READ list WRITE setList NOTIFY listChanged)
    /* imageForm's answers, by entry id */
    Q_PROPERTY(QVariantMap forms READ forms WRITE setForms NOTIFY formsChanged)
    /* imageFolder's answer */
    Q_PROPERTY(QString startFolder MEMBER folder NOTIFY startFolderChanged)

public:
    explicit StaticDevices(QObject *parent = nullptr);

    QVariantList list() const { return rowList; }
    void         setList(const QVariantList &rows);
    QVariantMap  forms() const { return formMap; }
    void         setForms(const QVariantMap &forms);

    void        invoke(int row, const QString &entry, const QVariantMap &args = {}) override;
    bool        insert(int row, const QUrl &file) override;
    QVariantMap imageForm(int row, const QString &entry) override;
    void        makeImage(int row, const QString &entry, const QVariantMap &values) override;
    void        cancelMaking() override;
    QString     imageFolder() const override { return folder; }

    /* Changes some roles of a row, as an implementation would */
    Q_INVOKABLE void change(int row, const QVariantMap &values);
    Q_INVOKABLE void showStatus(const QString &text);
    Q_INVOKABLE void showMaking(bool making, qreal progress, const QString &text);
    Q_INVOKABLE void tell(const QString &problem);
    /* Sets what there is to start from, as setStart */
    Q_INVOKABLE void showStart(int row, const QString &filled);

signals:
    void listChanged();
    void formsChanged();
    void startFolderChanged();
    void invoked(int row, const QString &entry, const QVariantMap &args);
    void inserted(int row, const QString &file);
    void makeAsked(int row, const QString &entry, const QVariantMap &values);
    void cancelAsked();

private:
    QVariantList rowList;
    QVariantMap  formMap;
    QString      folder;
};

#endif
