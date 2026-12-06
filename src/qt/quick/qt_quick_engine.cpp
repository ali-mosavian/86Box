/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Sets up a QML engine for the Beigebox.Ui module: the bundled
 *          fonts and Qt Quick's global options. The app and the tests call
 *          it before they load QML.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_engine.hpp"

#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlEngine>
#include <QQuickImageProvider>
#include <QQuickStyle>
#include <QQuickWindow>

namespace bbquick {

namespace {

    const char *const fontFiles[] = {
        "IBMPlexSans-Regular.ttf",
        "IBMPlexSans-Medium.ttf",
        "IBMPlexSans-SemiBold.ttf",
        "IBMPlexMono-Regular.ttf",
        "IBMPlexMono-Medium.ttf",
    };

    /* "image://appicon/" is the application's icon, in the build type's color */
    class AppIconProvider : public QQuickImageProvider {
    public:
        AppIconProvider()
            : QQuickImageProvider(QQuickImageProvider::Pixmap)
        {
        }

        QPixmap requestPixmap(const QString &, QSize *size, const QSize &requestedSize) override
        {
            const QSize wanted = requestedSize.isValid() ? requestedSize : QSize(64, 64);
            QPixmap     pixmap = QGuiApplication::windowIcon().pixmap(wanted);
            if (pixmap.isNull()) {
                /* Without an icon, show nothing rather than a broken image */
                pixmap = QPixmap(wanted);
                pixmap.fill(Qt::transparent);
            }
            if (size != nullptr)
                *size = pixmap.size();
            return pixmap;
        }
    };

    bool
    loadFonts()
    {
        bool loaded = true;

        for (const char *file : fontFiles) {
            const QString path = QStringLiteral(":/qt/qml/Beigebox/Ui/fonts/") + QLatin1String(file);
            if (QFontDatabase::addApplicationFont(path) < 0) {
                qWarning("Beigebox.Ui: could not load the font %s", qPrintable(path));
                loaded = false;
            }
        }

        return loaded;
    }

}

bool
setupEngine(QQmlEngine *engine)
{
    static const bool fontsLoaded = [] {
        /* The design is drawn for crisp text at 11 to 14 px, as browsers draw it */
        QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
        /* Anything taken from Qt Quick Controls gets the style that is made to be
           restyled, unless the user picked one */
        if (QQuickStyle::name().isEmpty())
            QQuickStyle::setStyle(QStringLiteral("Basic"));
        return loadFonts();
    }();

    engine->addImportPath(QStringLiteral("qrc:/qt/qml"));
    engine->addImageProvider(QStringLiteral("appicon"), new AppIconProvider);
    return fontsLoaded;
}

}
