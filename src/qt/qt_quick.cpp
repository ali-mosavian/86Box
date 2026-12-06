/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Starts the Qt Quick UI: the Library window, which qt_main opens
 *          as the VM manager unless BEIGEBOX_CLASSIC_UI is set, and the
 *          developer gallery. It joins the app's VMManagerLibrary and
 *          UserRomSet to the Beigebox.Ui module.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick.hpp"

#include "qt_hardware_page.hpp"

#include "qt_preferences.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_format.hpp"
#include "qt_quick_snapshot.hpp"
#include "qt_userromset.hpp"
#include "qt_util.hpp"
#include "qt_vmmanager_library.hpp"
#include "qt_vmmanager_store.hpp"

#include <QApplication>
#include <QQmlApplicationEngine>
#include <QKeyEvent>
#include <QQuickWindow>
#include <QtQml/QQmlExtensionPlugin>

extern "C" {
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
    Preferences::loadTranslators(QCoreApplication::instance());
    Preferences::reloadStrings();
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

    QVariantMap properties;
    properties.insert(QStringLiteral("library"), QVariant::fromValue<QObject *>(&library));
    properties.insert(QStringLiteral("romSet"), QVariant::fromValue<QObject *>(&romSet));
    properties.insert(QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME));

    if (!loadWindow(&engine, "LibraryWindow", properties))
        return 1;

    return QApplication::exec();
}

bool
runHardware()
{
    HardwarePage          page;
    QQmlApplicationEngine engine;

    QVariantMap properties;
    properties.insert(QStringLiteral("hardware"), QVariant::fromValue<QObject *>(&page));
    properties.insert(QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME));

    if (!loadWindow(&engine, "HardwareWindow", properties))
        return false;

    QApplication::exec();
    return page.startWanted();
}

QQuickWindow *
openHardware(RunningMachine *machine)
{
    auto *engine = new QQmlApplicationEngine;
    auto *page   = new HardwarePage(machine, engine);

    QVariantMap properties;
    properties.insert(QStringLiteral("hardware"), QVariant::fromValue<QObject *>(page));
    properties.insert(QStringLiteral("productName"), QStringLiteral(EMU_DISPLAY_NAME));

    if (!loadWindow(engine, "HardwareWindow", properties)) {
        delete engine;
        return nullptr;
    }

    auto *window = qobject_cast<QQuickWindow *>(engine->rootObjects().value(0));
    QObject::connect(window, &QWindow::visibleChanged, engine, [engine](bool visible) {
        if (!visible)
            engine->deleteLater();
    });
    return window;
}
}
