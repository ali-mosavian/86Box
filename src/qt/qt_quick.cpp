/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Starts the Qt Quick UI: the Library window, which qt_main opens
 *          as the VM manager, the developer galleries, the Hardware page, and the windows a
 *          machine's process opens, such as Preferences, About, the memory
 *          viewer and the slot list.
 *          It joins the app's VMManagerLibrary, UserRomSet, global settings
 *          and update check to the Beigebox.Ui module.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick.hpp"

#include "qt_about_updates.hpp"
#include "qt_hardware_page.hpp"
#include "qt_hardware_place.hpp"
#include "qt_models_common.hpp"
#include "qt_languages.hpp"
#include "qt_preferences_table.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_format.hpp"
#include "qt_quick_preferences.hpp"
#include "qt_quick_snapshot.hpp"
#include "qt_quick_windowframe.hpp"
#include "qt_tools_memory.hpp"
#include "qt_tools_slots.hpp"
#include "qt_userromset.hpp"
#include "qt_util.hpp"
#include "qt_vmmanager_config.hpp"
#include "qt_vmmanager_library.hpp"
#include "qt_vmmanager_model.hpp"
#include "qt_vmmanager_store.hpp"

#include <QDesktopServices>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QKeyEvent>
#include <QPointer>
#include <QQuickWindow>
#include <QSysInfo>
#include <QUrl>
#include <QtQml/QQmlExtensionPlugin>
#if QT_CONFIG(vulkan)
#    include <QVulkanFunctions>
#    include <QVulkanInstance>
#endif

#include <vector>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/midi.h>
#include <86box/plat.h>
#include <86box/version.h>
}

/* Beigebox.Ui is a static plugin, linked in */
Q_IMPORT_QML_PLUGIN(Beigebox_UiPlugin)

namespace quick {

namespace {

    /* Gives times and sizes in the UI's language, not in the C locale the
       emulator keeps as the default */
    void
    applyLanguage()
    {
        char code[64];
        plat_ui_language(code, sizeof(code));
        Format::setLocale(QLocale(QString::fromUtf8(code)));
    }

    /* Sets up an engine for the app's Qt Quick windows. The first call also
       takes the UI's language, hands color scheme changes made in them to
       Qt, and gives the windows' frames the Window frame setting, read as
       each window opens. */
    void
    setupEngine(QQmlEngine *engine)
    {
        static const bool following = [] {
            applyLanguage();
            NativeFrame::readSettingWith([] { return window_frame; });
#ifdef HAS_COLOR_SCHEME_HINT
            QObject::connect(ColorSchemeSetting::instance(), &ColorSchemeSetting::changed, qApp, [] { util::applyColorScheme(); });
#endif
            return true;
        }();
        Q_UNUSED(following);

        bbquick::setupEngine(engine);
    }

    /* Saves a picture of its window on each F12, as <name>-<n>.png. A
       filter on the window's keys, as a QShortcut only fires in widget
       windows in a QApplication. */
    class SnapshotKey final : public QObject {
    public:
        SnapshotKey(QQuickWindow *window, const QString &folder, const QString &name)
            : QObject(window)
            , name(name)
        {
            snapshot.setWindow(window);
            snapshot.setFolder(folder);
            window->installEventFilter(this);
        }

        bool eventFilter(QObject *, QEvent *event) override
        {
            if ((event->type() != QEvent::KeyPress) || (static_cast<QKeyEvent *>(event)->key() != Qt::Key_F12))
                return false;

            snapshot.take(QStringLiteral("%1-%2").arg(name).arg(++taken));
            return true;
        }

    private:
        Snapshot snapshot;
        QString  name;
        int      taken = 0;
    };

    /* Developer switch: with BEIGEBOX_UI_SNAPSHOTS=<folder>, F12 saves a
       picture of the window there, for scripts that check how it looks */
    void
    snapshotOnKey(QQuickWindow *window, const QString &type)
    {
        if (const QString folder = qEnvironmentVariable("BEIGEBOX_UI_SNAPSHOTS"); !folder.isEmpty())
            new SnapshotKey(window, folder, type);
    }

    /* Keeps the engine's windows and what follows the machines in step with
       the global settings when they change */
    void
    followSettings(QQmlEngine *engine, VMManagerStore *store)
    {
        QObject::connect(store, &VMManagerStore::settingsChanged, engine, [engine, store] {
            store->preferencesChanged();
            applySettings(engine);
        });
    }

    /* The MIDI out devices this build has, by internal name */
    QVariantList
    midiDevices()
    {
        QVariantList list;
        for (const auto &midi : Models::Devices(midi_out_device_getdevice, midi_out_device_get_internal_name, midi_out_device_available, 0))
            if (midi.available)
                list.append(QVariantMap {
                    { QStringLiteral("value"), QString::fromUtf8(midi_out_device_get_internal_name(midi.id)) },
                    { QStringLiteral("text"),  midi.name                                                     },
                });
        return list;
    }

    /* The GPUs Vulkan draws with, asked once: Vulkan takes a while to ask */
    QStringList
    graphicsProcessors()
    {
        static const QStringList names = [] {
            QStringList found;
#if QT_CONFIG(vulkan)
            QVulkanInstance instance;
            instance.setApiVersion(QVersionNumber(1, 0));
            if (instance.create()) {
                QVulkanFunctions *vulkan = instance.functions();
                uint32_t          count  = 0;
                vulkan->vkEnumeratePhysicalDevices(instance.vkInstance(), &count, nullptr);
                std::vector<VkPhysicalDevice> devices(count);
                vulkan->vkEnumeratePhysicalDevices(instance.vkInstance(), &count, devices.data());
                for (VkPhysicalDevice device : devices) {
                    VkPhysicalDeviceProperties properties;
                    vulkan->vkGetPhysicalDeviceProperties(device, &properties);
                    found << QString::fromUtf8(properties.deviceName);
                }
            }
#endif
            return found;
        }();
        return names;
    }

    /* Preferences over the global settings, each saved as it changes, with
       what the process gives in hooks */
    AppPreferences *
    makePreferences(PreferenceTable::Hooks hooks, QObject *parent)
    {
        hooks.openFolder         = [](const QString &folder) { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); };
        hooks.romFolder          = UserRomSet::folder();
        hooks.midiDevices        = midiDevices;
        hooks.graphicsProcessors = graphicsProcessors;
        return new AppPreferences(PreferenceTable::sections(), PreferenceTable::preferences(hooks),
                                  new Shortcuts(PreferenceTable::shortcutGroups(), PreferenceTable::keyBindings()),
                                  PreferenceTable::shortcutsSection(), parent);
    }

    /* What About shows of this build */
    AboutInfo *
    makeAbout(QObject *parent)
    {
        AboutInfo::Facts facts;
        facts.productName = QStringLiteral(EMU_DISPLAY_NAME);
        facts.version     = QStringLiteral(EMU_VERSION EMU_VERSION_SUFFIX);
#ifdef EMU_BUILD
        facts.build = QStringLiteral(EMU_BUILD);
#endif
#ifdef EMU_GIT_HASH
        facts.gitHash = QStringLiteral(EMU_GIT_HASH);
#endif
#ifdef USE_DYNAREC
        facts.dynarec = true;
#endif
        facts.architecture     = QSysInfo::buildCpuArchitecture();
        facts.bits             = QSysInfo::WordSize;
        facts.documentationUrl = QStringLiteral(EMU_DOCUMENTATION_URL);
        facts.whatsNewUrl      = QStringLiteral(EMU_RELEASES_URL);
        facts.upstreamAuthors  = QStringLiteral("Miran Grča (OBattler), RichardG867, Jasmine Iwanek, skiretic, TC1995, Dizzy, Clara, Hinoserm, "
                                                 "win2kgamer, wnt50, lemondrops, Lili, coldbrewed, Teemu Korhonen (Manaatti), Joakim L. Gilje, "
                                                 "Adrien Moulin (elyosh), Daniel Balsom (gloriouscow), Cacodemon345, Fred N. van Kempen (waltje), "
                                                 "Tiseno100, reenigne");
        return new AboutInfo(facts, parent);
    }

    /* The check for a newer version: the latest release of the repository
       the build names. None for a build that names none. */
    Updates *
    makeUpdates(QObject *parent)
    {
#ifdef APP_UPDATE_CHECK
        auto *config  = new VMManagerConfig(VMManagerConfig::ConfigType::General);
        auto *updates = new AppUpdates(QStringLiteral(EMU_VERSION), QUrl(QStringLiteral(EMU_UPDATES_API_URL)), QUrl(QStringLiteral(EMU_RELEASES_URL)),
                                       config->settings, parent);
        /* The settings live as long as the check */
        QObject::connect(updates, &QObject::destroyed, [config] { delete config; });
        return updates;
#else
        Q_UNUSED(parent);
        return nullptr;
#endif
    }

    /* Opens a window of its own for a machine's process, or brings it to
       the front when it is open. The window gets its own engine, gone when
       the window closes; make adds what the window shows to the engine and
       returns its initial properties. */
    void
    openOwnWindow(QPointer<QQuickWindow> &shown, const QByteArray &type, const std::function<QVariantMap(QQmlApplicationEngine *)> &make)
    {
        if (shown) {
            shown->show();
            shown->raise();
            shown->requestActivate();
            return;
        }

        auto *engine = new QQmlApplicationEngine;
        shown        = loadWindow(engine, type, make(engine));
        if (!shown) {
            delete engine;
            return;
        }

        QObject::connect(shown, &QWindow::visibleChanged, engine, [engine](bool visible) {
            if (!visible)
                engine->deleteLater();
        });
        shown->show();
        shown->requestActivate();
    }

    /* Opens the Hardware page's window at a place: a section, a part with
       its list open, or the dialog that adds a file as a drive */
    void
    showPlace(QQuickWindow *window, const HardwarePlace &place)
    {
        if (!window)
            return;
        switch (place.kind) {
            case HardwarePlace::Kind::Top:
                break;
            case HardwarePlace::Kind::Section:
                QMetaObject::invokeMethod(window, "showSection", Q_ARG(QVariant, place.value));
                break;
            case HardwarePlace::Kind::List:
                QMetaObject::invokeMethod(window, "openList", Q_ARG(QVariant, place.value));
                break;
            case HardwarePlace::Kind::File:
                QMetaObject::invokeMethod(window, "addFile", Q_ARG(QVariant, QUrl::fromLocalFile(place.value)));
                break;
        }
    }

    /* Shows a section of a window opened by openOwnWindow, by its
       showSection, whether the window was open or not; nothing for none */
    void
    showSection(QQuickWindow *window, const QString &section)
    {
        if (window && !section.isEmpty())
            QMetaObject::invokeMethod(window, "showSection", Q_ARG(QVariant, section));
    }
}

QQuickWindow *
loadWindow(QQmlApplicationEngine *engine, const QByteArray &type, const QVariantMap &properties)
{
    /* Importing the module by name registers its C++ types */
    setupEngine(engine);
    engine->setInitialProperties(properties);
    const qsizetype loaded = engine->rootObjects().size();
    engine->loadData("import Beigebox.Ui\n" + type + " {}\n");

    const QList<QObject *> roots  = engine->rootObjects();
    auto                  *window = roots.size() > loaded ? qobject_cast<QQuickWindow *>(roots.last()) : nullptr;
    if (window)
        snapshotOnKey(window, QString::fromLatin1(type));
    return window;
}

void
applySettings(QQmlEngine *engine)
{
    Languages::loadTranslators(QCoreApplication::instance());
    Languages::reloadStrings();
    applyLanguage();
    ColorSchemeSetting::instance()->refresh();
    engine->retranslate();
}

int
runGallery()
{
    QQmlApplicationEngine engine;

    /* Developer switch: a folder to save pictures of the gallery in */
    QVariantMap properties;
    properties.insert(QStringLiteral("snapshotFolder"), qEnvironmentVariable("BEIGEBOX_UI_SNAPSHOTS"));

    /* BEIGEBOX_UI_GALLERY=devices shows the device strip's gallery */
    const QByteArray type = (qgetenv("BEIGEBOX_UI_GALLERY") == "devices") ? "DeviceGallery" : "Gallery";
    if (!loadWindow(&engine, type, properties))
        return 1;

    return QGuiApplication::exec();
}

int
runLibrary()
{
    VMManagerStore *store = VMManagerStore::instance();
    store->load();

    VMManagerLibrary      library(store);
    UserRomSet            romSet(QUrl(QStringLiteral(EMU_ROMS_API_URL)));
    QQmlApplicationEngine engine;
    followSettings(&engine, store);

    /* Machines that missed their ROM may have it now */
    QObject::connect(&romSet, &RomSet::stateChanged, &library, [&library, &romSet] {
        if (romSet.state() == RomSet::Ready)
            library.recheck();
    });

    /* Preferences: the running machines take each change at once, and the
       page shows changes a machine made. Running machines keep the machine
       folder as it is. The check for updates shows in Preferences, in About
       and in the library's foot. */
    PreferenceTable::Hooks hooks;
    hooks.machinesRunning       = [store] { return store->model()->getActiveMachineCount() > 0; };
    hooks.machineFolderChanged  = [store] { store->reload(); };
    hooks.romSet                = &romSet;
    hooks.updates               = makeUpdates(&engine);
    AppPreferences *preferences = makePreferences(hooks, &engine);
    QObject::connect(preferences, &AppPreferences::changed, store, [store] { store->settingsSaved(); });
    QObject::connect(store, &VMManagerStore::settingsChanged, preferences, &AppPreferences::reload);
    QObject::connect(store->model(), &QAbstractItemModel::dataChanged, preferences, &AppPreferences::reload);
    QObject::connect(&romSet, &RomSet::stateChanged, preferences, &AppPreferences::reload);
    if (hooks.updates)
        QObject::connect(hooks.updates, &Updates::changed, preferences, &AppPreferences::reload);

    QVariantMap properties;
    properties.insert(QStringLiteral("library"), QVariant::fromValue<QObject *>(&library));
    properties.insert(QStringLiteral("romSet"), QVariant::fromValue<QObject *>(&romSet));
    properties.insert(QStringLiteral("preferences"), QVariant::fromValue<QObject *>(preferences));
    properties.insert(QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME));
    properties.insert(QStringLiteral("about"), QVariant::fromValue<QObject *>(makeAbout(&engine)));
    properties.insert(QStringLiteral("updates"), QVariant::fromValue<QObject *>(hooks.updates.data()));

    if (!loadWindow(&engine, "LibraryWindow", properties))
        return 1;

    /* A check at start says what it found in the library's foot only */
    if (auto *appUpdates = qobject_cast<AppUpdates *>(hooks.updates.data()))
        appUpdates->checkAtStart(vmm_update_check);

    return QGuiApplication::exec();
}

bool
runHardware(const std::function<void()> &saved, const QString &place)
{
    /* A new machine has no configuration yet: it is made by Create */
    HardwarePage          page(nullptr, nullptr, QFileInfo::exists(QString::fromLocal8Bit(cfg_path)));
    QQmlApplicationEngine engine;
    if (saved)
        QObject::connect(&page, &HardwarePage::configurationSaved, &page, saved);

    QVariantMap properties;
    properties.insert(QStringLiteral("hardware"), QVariant::fromValue<QObject *>(&page));
    properties.insert(QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME));

    QQuickWindow *window = loadWindow(&engine, "HardwareWindow", properties);
    if (!window)
        return false;
    showPlace(window, HardwarePlace::parse(place));

    QGuiApplication::exec();
    return page.startWanted();
}

void
openHardware(RunningMachine *machine, const std::function<void()> &saved, const QString &place)
{
    static QPointer<QQuickWindow> shown;
    openOwnWindow(shown, "HardwareWindow", [machine, &saved](QQmlApplicationEngine *engine) {
        auto *page = new HardwarePage(machine, engine);
        if (saved)
            QObject::connect(page, &HardwarePage::configurationSaved, page, saved);
        return QVariantMap {
            { QStringLiteral("hardware"),    QVariant::fromValue<QObject *>(page) },
            { QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME)     },
        };
    });
    showPlace(shown, HardwarePlace::parse(place));
}

void
openPreferences(const std::function<void()> &changed, const QString &section)
{
    static QPointer<QQuickWindow> shown;
    AppPreferences               *preferences = nullptr;
    openOwnWindow(shown, "PreferencesWindow", [&](QQmlApplicationEngine *engine) {
        /* Another process may have changed them since they were loaded */
        config_load_global();

        /* This machine runs, so the machine folder stays as it is */
        auto *romSet = new UserRomSet(QUrl(QStringLiteral(EMU_ROMS_API_URL)), engine);

        PreferenceTable::Hooks hooks;
        hooks.machinesRunning = [] { return true; };
        hooks.romSet          = romSet;
        hooks.updates         = makeUpdates(engine);
        preferences           = makePreferences(hooks, engine);
        QObject::connect(preferences, &AppPreferences::changed, engine, [engine, changed] {
            applySettings(engine);
            if (changed)
                changed();
        });
        QObject::connect(romSet, &RomSet::stateChanged, preferences, &AppPreferences::reload);
        if (hooks.updates)
            QObject::connect(hooks.updates, &Updates::changed, preferences, &AppPreferences::reload);

        return QVariantMap {
            { QStringLiteral("preferences"), QVariant::fromValue<QObject *>(preferences) },
            { QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME)            },
            /* Opened for the shortcuts alone, it goes with them */
            { QStringLiteral("listOnly"), section == QStringLiteral("shortcuts")    },
        };
    });
    showSection(shown, section);

    /* Shows what the VM manager passed on while it was in the background */
    if (shown && preferences) {
        QObject::connect(shown, &QWindow::activeChanged, preferences, [preferences, window = shown.data()] {
            if (window->isActive())
                preferences->reload();
        });
    }
}

void
openAbout(bool checkNow)
{
    static QPointer<QQuickWindow> shown;
    if (shown && checkNow) {
        if (auto *updates = qobject_cast<Updates *>(shown->property("updates").value<QObject *>())) {
            shown->setProperty("checkNow", true);
            updates->check();
        }
    }
    openOwnWindow(shown, "AboutWindow", [checkNow](QQmlApplicationEngine *engine) {
        return QVariantMap {
            { QStringLiteral("about"),    QVariant::fromValue<QObject *>(makeAbout(engine))   },
            { QStringLiteral("updates"),  QVariant::fromValue<QObject *>(makeUpdates(engine)) },
            { QStringLiteral("checkNow"), checkNow                                            },
        };
    });
}

void
openMemoryViewer()
{
    static QPointer<QQuickWindow> shown;
    openOwnWindow(shown, "MemoryWindow", [](QQmlApplicationEngine *engine) {
        return QVariantMap {
            { QStringLiteral("memory"), QVariant::fromValue<QObject *>(new AppGuestMemory(engine)) },
        };
    });
}

void
openSlotList(const QString &bus)
{
    static QPointer<QQuickWindow> shown;
    openOwnWindow(shown, "SlotListWindow", [](QQmlApplicationEngine *engine) {
        return QVariantMap {
            { QStringLiteral("machine"), QVariant::fromValue<QObject *>(new AppMachineSlots(engine)) },
        };
    });
    if (shown && !bus.isEmpty())
        QMetaObject::invokeMethod(shown, "showBus", Q_ARG(QVariant, bus));
}
}
