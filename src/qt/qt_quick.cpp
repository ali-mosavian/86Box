/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Starts the Qt Quick UI: the Library window, which qt_main opens
 *          as the VM manager unless BEIGEBOX_CLASSIC_UI is set, the
 *          developer gallery, and the windows a machine's process opens,
 *          such as Preferences. It joins the app's VMManagerLibrary,
 *          UserRomSet and global settings to the Beigebox.Ui module.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick.hpp"

#include "qt_preferences.hpp"
#include "qt_preferences_table.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_format.hpp"
#include "qt_quick_preferences.hpp"
#include "qt_quick_snapshot.hpp"
#include "qt_userromset.hpp"
#include "qt_util.hpp"
#include "qt_vmmanager_library.hpp"
#include "qt_vmmanager_model.hpp"
#include "qt_vmmanager_store.hpp"

#include <QApplication>
#include <QDesktopServices>
#include <QQmlApplicationEngine>
#include <QKeyEvent>
#include <QPointer>
#include <QQuickWindow>
#include <QUrl>
#include <QtQml/QQmlExtensionPlugin>

extern "C" {
#include <86box/config.h>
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
       takes the UI's language and lets the widget windows follow color
       scheme changes made in them. */
    void
    setupEngine(QQmlEngine *engine)
    {
        static const bool following = [] {
            applyLanguage();
            QObject::connect(ColorSchemeSetting::instance(), &ColorSchemeSetting::changed, qApp, [] {
#ifdef HAS_COLOR_SCHEME_HINT
                util::applyColorScheme();
#endif
                util::applyStyle();
            });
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

    /* Loads a window by its type in Beigebox.Ui, with initial values for
       its properties, and returns it, or null when it could not be loaded.
       Importing the module by name registers its C++ types. */
    QQuickWindow *
    loadWindow(QQmlApplicationEngine *engine, const QByteArray &type, const QVariantMap &properties = {})
    {
        setupEngine(engine);
        engine->setInitialProperties(properties);
        engine->loadData("import Beigebox.Ui\n" + type + " {}\n");

        auto *window = qobject_cast<QQuickWindow *>(engine->rootObjects().value(0));
        if (window)
            snapshotOnKey(window, QString::fromLatin1(type));
        return window;
    }

    /* Makes the app and an engine's windows take the global settings in
       memory: the translations, the language and the color scheme */
    void
    applySettings(QQmlEngine *engine)
    {
        Preferences::loadTranslators(QCoreApplication::instance());
        Preferences::reloadStrings();
        applyLanguage();
        ColorSchemeSetting::instance()->refresh();
        engine->retranslate();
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

    /* Preferences over the global settings, each saved as it changes, with
       what the process gives in hooks */
    AppPreferences *
    makePreferences(PreferenceTable::Hooks hooks, QObject *parent)
    {
        hooks.openFolder = [](const QString &folder) { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); };
        hooks.romFolder  = UserRomSet::folder();
        return new AppPreferences(PreferenceTable::sections(), PreferenceTable::preferences(hooks),
                                  new Shortcuts(PreferenceTable::shortcutGroups(), PreferenceTable::keyBindings()),
                                  PreferenceTable::shortcutsSection(), parent);
    }
}

int
runGallery()
{
    QQmlApplicationEngine engine;

    /* Developer switch: a folder to save pictures of the gallery in */
    QVariantMap properties;
    properties.insert(QStringLiteral("snapshotFolder"), qEnvironmentVariable("BEIGEBOX_UI_SNAPSHOTS"));

    if (!loadWindow(&engine, "Gallery", properties))
        return 1;

    return QApplication::exec();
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
       folder as it is. */
    PreferenceTable::Hooks hooks;
    hooks.machinesRunning       = [store] { return store->model()->getActiveMachineCount() > 0; };
    hooks.machineFolderChanged  = [store] { store->reload(); };
    hooks.romSet                = &romSet;
    AppPreferences *preferences = makePreferences(hooks, &engine);
    QObject::connect(preferences, &AppPreferences::changed, store, [store] { store->settingsSaved(); });
    QObject::connect(store, &VMManagerStore::settingsChanged, preferences, &AppPreferences::reload);
    QObject::connect(store->model(), &QAbstractItemModel::dataChanged, preferences, &AppPreferences::reload);
    QObject::connect(&romSet, &RomSet::stateChanged, preferences, &AppPreferences::reload);

    QVariantMap properties;
    properties.insert(QStringLiteral("library"), QVariant::fromValue<QObject *>(&library));
    properties.insert(QStringLiteral("romSet"), QVariant::fromValue<QObject *>(&romSet));
    properties.insert(QStringLiteral("preferences"), QVariant::fromValue<QObject *>(preferences));
    properties.insert(QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME));

    if (!loadWindow(&engine, "LibraryWindow", properties))
        return 1;

    return QApplication::exec();
}

void
openPreferences(const std::function<void()> &changed, const QString &section)
{
    static QPointer<QQuickWindow> shown;
    if (shown) {
        shown->show();
        shown->raise();
        shown->requestActivate();
        return;
    }

    /* Another process may have changed them since they were loaded */
    config_load_global();

    /* The window's own engine, gone when the window closes. This machine
       runs, so the machine folder stays as it is. */
    auto *engine = new QQmlApplicationEngine;
    auto *romSet = new UserRomSet(QUrl(QStringLiteral(EMU_ROMS_API_URL)), engine);

    PreferenceTable::Hooks hooks;
    hooks.machinesRunning       = [] { return true; };
    hooks.romSet                = romSet;
    AppPreferences *preferences = makePreferences(hooks, engine);
    QObject::connect(preferences, &AppPreferences::changed, engine, [engine, changed] {
        applySettings(engine);
        if (changed)
            changed();
    });
    QObject::connect(romSet, &RomSet::stateChanged, preferences, &AppPreferences::reload);

    QVariantMap properties;
    properties.insert(QStringLiteral("preferences"), QVariant::fromValue<QObject *>(preferences));
    properties.insert(QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME));
    properties.insert(QStringLiteral("section"), section);
    shown = loadWindow(engine, "PreferencesWindow", properties);
    if (!shown) {
        delete engine;
        return;
    }

    /* Shows what the VM manager passed on while it was in the background */
    QObject::connect(shown, &QWindow::activeChanged, preferences, [preferences, window = shown.data()] {
        if (window->isActive())
            preferences->reload();
    });
    QObject::connect(shown, &QWindow::visibleChanged, engine, [engine](bool visible) {
        if (!visible)
            engine->deleteLater();
    });
    shown->show();
    shown->requestActivate();
}
}
