/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Windows of the Qt Quick UI.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick.hpp"

#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_util.hpp"

#include <QApplication>
#include <QQmlApplicationEngine>
#include <QtQml/QQmlExtensionPlugin>

/* Beigebox.Ui is a static plugin, linked in */
Q_IMPORT_QML_PLUGIN(Beigebox_UiPlugin)

namespace quick {

namespace {

    /* Sets up an engine for the app's Qt Quick windows. The first call also
       lets the widget windows follow color scheme changes made in them. */
    void
    setupEngine(QQmlEngine *engine)
    {
        static const bool following = [] {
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

    /* Loads a window by its type in Beigebox.Ui, with initial values for
       its properties. Importing the module by name registers its C++ types. */
    bool
    loadWindow(QQmlApplicationEngine *engine, const QByteArray &type, const QVariantMap &properties = {})
    {
        setupEngine(engine);
        engine->setInitialProperties(properties);
        engine->loadData("import Beigebox.Ui\n" + type + " {}\n");
        return !engine->rootObjects().isEmpty();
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

}
