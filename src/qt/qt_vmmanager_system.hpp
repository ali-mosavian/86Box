/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          One machine of the VM manager: its configuration, its process
 *          and its state. Both managers show machines through it.
 *
 * Authors: cold-brewed
 *
 *          Copyright 2024 cold-brewed
 */
#ifndef QT_VMMANAGER_SYSTEM_H
#define QT_VMMANAGER_SYSTEM_H

#include <QFileInfo>
#include <QDir>
#include <QProcess>
#include <QLocalServer>
#include <QObject>
#include <QtGui/qwindowdefs.h>
#include "qt_vmmanager_serversocket.hpp"
#include "qt_vmmanager_config.hpp"
#include "qt_vmmanager_runstate.hpp"

// This macro helps give us the required `qHash()` function in order to use the
// enum as a hash key
#define QHASH_FOR_CLASS_ENUM(T)                                                       \
    inline uint qHash(const T &t, uint seed)                                          \
    {                                                                                 \
        return ::qHash(static_cast<typename std::underlying_type<T>::type>(t), seed); \
    }

namespace VMManager {
Q_NAMESPACE
namespace Display {
    Q_NAMESPACE
    enum class Name {
        Machine,
        CPU,
        Memory,
        Video,
        Disks,
        Floppy,
        CD,
        RDisk,
        MO,
        Tape,
        SCSIController,
        StorageController,
        MidiOut,
        Joystick,
        Serial,
        Parallel,
        Audio,
        Voodoo,
        NIC,
        Keyboard,
        Mouse,
        Tablet,
        IsaRtc,
        IsaMem,
        IsaRom,
        Unknown
    };
    Q_ENUM_NS(Name)
    QHASH_FOR_CLASS_ENUM(Name)
}
}

class VMManagerSystem : public QObject {
    Q_OBJECT

public:
    typedef QHash<VMManager::Display::Name, QString> display_table_t;
    typedef QHash<QString, QHash<QString, QString>>  config_hash_t;

    // Between the entries of a list in the display table
    inline static const QString listSeparator = QStringLiteral(";");

    // The settings in a configuration file, by section and key
    static config_hash_t readConfig(const QString &file);
    // What a configuration holds, in words for the user
    static display_table_t describe(const config_hash_t &config);

    using ProcessStatus = VMManagerRunState::ProcessStatus;

    explicit VMManagerSystem(const QString &sysconfig_file);
    // Default constructor will generate a temporary filename as the config file
    // but it will not be valid (isValid() will return false)
    VMManagerSystem()
        : VMManagerSystem(generateTemporaryFilename())
    {
    }

    ~VMManagerSystem() override;

    // Load previously known VMs from vmm.ini cache (fast path, no recursive scan)
    static QVector<VMManagerSystem *> loadFromCache();
    static QStringList                cachedConfigPaths();
    static QString                    generateTemporaryFilename();

    QFileInfo   config_file;
    QString     config_name;
    QString     config_dir;
    QString     shortened_dir;
    QString     uuid;
    QString     displayName;
    QString     notes;
    QString     icon;
    /* Starred by the user as a favourite */
    bool favourite = false;
    QStringList searchTerms;

    config_hash_t config_hash;

    [[nodiscard]] QString                                 getAll(const QString &category) const;
    [[nodiscard]] QHash<QString, QString>                 getCategory(const QString &category) const;
    [[nodiscard]] QHash<QString, QHash<QString, QString>> getConfigHash() const;

    void setDisplayName(const QString &newDisplayName);
    void setNotes(const QString &newNotes);
    void setFavourite(bool newFavourite);

    [[nodiscard]] bool   isValid() const;
    [[nodiscard]] bool   isProcessRunning() const;
    [[nodiscard]] qint64 processId() const;
    // True while the process was launched only to show the settings dialog
    [[nodiscard]] bool isSettingsOnly() const;
    // What its process is doing
    [[nodiscard]] const VMManagerRunState &runState() const { return run; }
public slots:
    void launch86Box(bool settings = false, const QString &place = {});
    /* Its Hardware page, at a place (HardwarePlace as text) when one is
       given */
    void launchSettings(const QString &place = {});
    void startButtonPressed();
    void restartButtonPressed();
    void pauseButtonPressed();
    void shutdownRequestButtonPressed();
    void shutdownForceButtonPressed();
    void cadButtonPressed();
    void reloadConfig();
    /* Its settings file changed, written by its process, the Hardware page
       or anything else: reads it again and says so */
    void configurationChangeReceived();
    /* Puts an image in a drive, by its id, or the first that takes it when
       none is named: in the settings of a machine that is off, or by asking
       a running one, which with no image asks with the drive's own
       chooser. False when no drive takes it. */
    bool insertImage(const QString &drive, const QString &image);
    void sendGlobalConfigurationChanged();
    // Ends a stuck process at once, which can lose the machine's data; its
    // end is then not taken for a crash
    void kill();
    // Deletes the machine's NVRAM (the nvr folder) while it is off, so the
    // firmware starts from its defaults; false when that failed
    bool wipeNvram();

public:
    QDateTime timestamp();
    void      setIcon(const QString &newIcon);

    QProcess *process = new QProcess();

    bool window_obscured;

    QString       getDisplayValue(VMManager::Display::Name key);
    [[nodiscard]] display_table_t getDisplayTable() const { return display_table; }
    QFileInfoList getScreenshots();

    inline bool operator==(const VMManagerSystem &rhs) const
    {
        return config_file.filePath() == rhs.config_file.filePath();
    }

    static QString
                                processStatusToString(VMManagerSystem::ProcessStatus status);
    [[nodiscard]] QString       getProcessStatusString() const;
    [[nodiscard]] ProcessStatus getProcessStatus() const;

signals:
    void windowStatusChanged();
    void itemDataChanged();
    void clientProcessStatusChanged();
    void configurationChanged(VMManagerSystem *sysconfig);
    void globalConfigurationChanged();
    void windowActivated();
    // The running machine asks for the manager's window
    void managerRequested();
    // Its process ended unexpectedly, in words for the user
    void crashed(const QString &message);

private:
    void loadSettings();
    void saveSettings();
    void generateSearchTerms();
    void updateTimestamp();

    display_table_t display_table;

    QFileInfo main_binary;

    // QDir application_temp_directory;
    // QDir standard_temp_directory;
    // QDir app_data_directory;
    QDir screenshot_directory;

    QString   unique_name;
    QDateTime lastUsedTimestamp;

    VMManagerServerSocket            *socket_server;
    VMManagerServerSocket::ServerType socket_server_type;

    // Configuration file settings
    VMManagerConfig *config_settings;

    WId id;

    bool              serverIsRunning;
    VMManagerRunState run;
    bool startServer();

    bool has86BoxBinary();
    void find86BoxBinary();
    void setupPaths();
    void setupVars();
    void setProcessEnvVars();

    void dataReceived();
    void windowStatusChangeReceived(int status);
    void runningStatusChangeReceived(VMManagerProtocol::RunningState state);
    void processStatusChanged();
    void statusRefresh();
};

#endif // QT_VMMANAGER_SYSTEM_H
