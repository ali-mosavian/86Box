/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The VM manager's machines and the changes made to them: create,
 *          copy, add, remove. One store is shared by the widget manager and
 *          the Qt Quick Library.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_VMMANAGER_STORE_HPP
#define QT_VMMANAGER_STORE_HPP

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class VMManagerModel;
class VMManagerSystem;
#ifdef DISCORD
class VMManagerDiscord;
#endif

/* The machines in the machine folder, and the changes made to them: create,
   add, duplicate, remove. One per process, so every window works on the same
   machine objects. It shows nothing: callers ask the user and report errors,
   which it gives in words for the user. */
class VMManagerStore final : public QObject {
    Q_OBJECT

public:
    /* Says how a change that takes a while went: the machine it made, or null
       and why not. No reason means the user stopped it. */
    using Done = std::function<void(VMManagerSystem *system, const QString &error)>;

    static VMManagerStore *instance();

    VMManagerModel *model() const { return machines; }
    /* Whether it is looking through the machine folder */
    bool scanning() const { return isScanning; }

    /* Lists the machines known from last time, then looks through the machine
       folder for others. Loads once; later calls do nothing. A machine named
       selectName is announced as the model's restored selection. */
    void load(const QString &selectName = {});
    /* Forgets every machine and loads again, as for a new machine folder */
    void reload(const QString &selectName = {});
    /* Looks through the machine folder again, for machines added or gone */
    void rescan();
    /* Applies changed preferences to what follows the machines */
    void preferencesChanged();
    /* The global settings were saved: by a running machine when by is given,
       else in this process. Loads them again when another process saved
       them, passes them on to the other running machines and announces
       settingsChanged. */
    void settingsSaved(const VMManagerSystem *by = nullptr);

    /* The machine whose configuration file this is, or null */
    VMManagerSystem *find(const QString &configFile) const;

    /* Makes the folder dir/name for a new machine, with config as its
       configuration when given and blank images for the hard disks it names
       in the folder. Returns the configuration file's path, or an empty
       string with the reason in error. */
    QString createFolder(const QString &dir, const QString &name, const QString &config, QString *error) const;
    /* Makes a machine in dir/name, with config as its configuration when
       given, and opens its settings to finish it. Closing the settings without
       saving leaves no machine. done is called unless context is gone. */
    void create(const QString &dir, const QString &name, const QString &displayName, const QString &config, QObject *context, const Done &done);
    /* Lists a machine from its configuration file, under displayName when
       given. Returns it, or null when the file is no machine. */
    VMManagerSystem *add(const QString &configFile, const QString &displayName = {});
    /* Lists every machine in a folder and the folders in it. Returns the
       machines it found, those listed before included. */
    QList<VMManagerSystem *> addFrom(const QString &folder);
    /* Copies a machine to folderName in the machine folder, in the background,
       and lists the copy as displayName. done is called unless context is gone. */
    void duplicate(VMManagerSystem *system, const QString &folderName, const QString &displayName, QObject *context, const Done &done);
    /* Deletes a machine's folder, or moves it to the trash as the preferences
       say, and forgets the machine. Returns false with the reason in error. */
    bool remove(VMManagerSystem *system, QString *error);

    /* A folder name in the machine folder no machine uses, made from a name
       to show: without what a folder name cannot hold, numbered when that
       is taken */
    QString freeFolderName(const QString &wanted) const;

signals:
    void scanningChanged();
    /* The global settings in memory changed; windows follow them */
    void settingsChanged();
    /* A running machine asks for the manager's window */
    void windowRequested();
    /* A machine's process ended unexpectedly, in words for the user */
    void machineCrashed(const QString &message);

private:
    explicit VMManagerStore(QObject *parent = nullptr);

    void setScanning(bool scanning);

    VMManagerModel *machines;
#ifdef DISCORD
    VMManagerDiscord *discord;
#endif
    bool loaded     = false;
    bool isScanning = false;
};

#endif
