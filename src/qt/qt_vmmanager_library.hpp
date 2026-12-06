/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          VMManagerLibrary, the app's Library: the VM manager's machines
 *          and setups as models, and what QML asks done with them, carried
 *          out through VMManagerStore. qt_quick.cpp gives it to the Library
 *          window.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_LIBRARY_HPP
#define QT_VMMANAGER_LIBRARY_HPP

#include "qt_quick_library.hpp"

#include <QIdentityProxyModel>

class VMManagerModel;
class VMManagerSetups;
class VMManagerStore;
class VMManagerSystem;

/* The VM manager's model with the roles the Library names, each read from
   the machine's VMManagerSystem */
class VMManagerRows final : public QIdentityProxyModel {
    Q_OBJECT

public:
    explicit VMManagerRows(VMManagerModel *manager, QObject *parent = nullptr);

    QHash<int, QByteArray> roleNames() const override;
    QVariant               data(const QModelIndex &index, int role) const override;

    /* Every row may say something new, as after the ROM set changed */
    void refresh();

private:
    VMManagerModel *manager;
};

/* The Library on the VM manager's store: its machines and what the window
   can do with them */
class VMManagerLibrary final : public Library {
    Q_OBJECT

public:
    explicit VMManagerLibrary(VMManagerStore *store, QObject *parent = nullptr);

    QAbstractItemModel *machines() const override { return rows; }
    bool                searching() const override;
    bool                removesToTrash() const override;
    bool                regexSearch() const override;
    bool                asksBeforeQuitting() const override;
    QVariantMap         keptWindow() const override;
    void                keepWindow(const QRect &place, bool maximized, int listWidth) override;
    QString             lastSelectedId() const override;
    void                setLastSelectedId(const QString &id) override;
    QAbstractItemModel *setups() const override;

    void start(const QString &id) override;
    void editHardware(const QString &id) override;
    void pauseOrResume(const QString &id) override;
    void restart(const QString &id) override;
    void sendCtrlAltDel(const QString &id) override;
    void turnOff(const QString &id) override;
    void kill(const QString &id) override;
    void wipeNvram(const QString &id) override;
    void rename(const QString &id, const QString &name) override;
    void remove(const QString &id) override;
    void openFolder(const QString &id) override;
    void openScreenshots(const QString &id) override;
    void openPrinterFolder(const QString &id) override;
    void importMachines(const QUrl &folder) override;

    void    create(const QVariantMap &plan, bool customise) override;
    QString defaultName(const QVariantMap &plan) const override;

    /* Checks every machine again, as after the ROM set changed */
    void recheck();

private:
    /* The machine with that id, or null after a failure was reported */
    VMManagerSystem *machine(const QString &id);
    /* Reports a change that took a while */
    void finished(VMManagerSystem *system, const QString &error);
    /* Copies a machine, to show as name; with customise, opens the copy's
       hardware */
    void copy(VMManagerSystem *system, const QString &name, bool customise);
    /* Makes a machine from a configuration, empty for none, to show as name;
       with customise, in its settings */
    void make(const QString &name, const QString &config, bool customise);

    VMManagerStore          *store;
    VMManagerRows           *rows;
    mutable VMManagerSetups *setupRows = nullptr;
};

#endif
