/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of Beigebox.Ui, the theme and base controls of the
 *          Qt Quick UI.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_quick_appearance.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_icon.hpp"

#include <QColor>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtQml/QQmlExtensionPlugin>

#include <cmath>
#include <memory>

Q_IMPORT_QML_PLUGIN(Beigebox_UiPlugin)

/* The setting the emulator keeps in 86box.c */
extern "C" {
int color_scheme = 0;
}

namespace {

const QString moduleRoot = QStringLiteral(":/qt/qml/Beigebox/Ui/");

/* What the QML engine and Qt complained about while a test ran */
QStringList complaints;
QStringList infos;

void
collectMessages(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    if (type == QtInfoMsg)
        infos << message;
    else if (type != QtDebugMsg)
        complaints << message;
}

class QuickUi : public ::testing::Test {
protected:
    void SetUp() override
    {
        complaints.clear();
        infos.clear();
        previous     = qInstallMessageHandler(collectMessages);
        color_scheme = ColorSchemeSetting::Light;
    }

    void TearDown() override
    {
        qInstallMessageHandler(previous);
        color_scheme = ColorSchemeSetting::System;
    }

    /* Creates an object from QML that imports the module */
    std::unique_ptr<QObject> create(QQmlEngine &engine, const QByteArray &qml)
    {
        bbquick::setupEngine(&engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport Beigebox.Ui\n" + qml, QUrl(QStringLiteral("qrc:/test.qml")));
        std::unique_ptr<QObject> object(component.create());
        EXPECT_NE(object, nullptr) << qPrintable(component.errorString());
        return object;
    }

    /* The Theme and Appearance singletons of an engine */
    std::unique_ptr<QObject> singletons(QQmlEngine &engine)
    {
        return create(engine, "QtObject { property QtObject theme: Theme; property QtObject appearance: Appearance }\n");
    }

    static QObject *theme(const std::unique_ptr<QObject> &holder)
    {
        return holder->property("theme").value<QObject *>();
    }

    static QObject *appearance(const std::unique_ptr<QObject> &holder)
    {
        return holder->property("appearance").value<QObject *>();
    }

    QtMessageHandler previous = nullptr;
};

double
luminance(const QColor &color)
{
    auto channel = [](double c) { return (c <= 0.03928) ? (c / 12.92) : std::pow((c + 0.055) / 1.055, 2.4); };
    return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) + 0.0722 * channel(color.blueF());
}

double
contrast(const QColor &a, const QColor &b)
{
    const double la = luminance(a);
    const double lb = luminance(b);
    return (qMax(la, lb) + 0.05) / (qMin(la, lb) + 0.05);
}

}

/* The design asks for text contrast of at least 4.5:1, in light and in dark.
   These are the text colors and the surfaces the design puts them on. On the
   selection color dim text steps up to fg2, so fg3 is not used there. */
TEST_F(QuickUi, TextMeetsTheContrastRuleInBothSchemes)
{
    const char *const texts[]    = { "fg", "fg2", "fg3", "accent", "ok", "warn", "bad" };
    const char *const surfaces[] = { "bg", "panel", "surface", "hover" };
    const char *const pairs[][2] = {
        { "fg",       "sel"        },
        { "fg2",      "sel"        },
        { "accent",   "sel"        },
        { "fg",       "well"       },
        { "fg2",      "well"       },
        { "fg3",      "well"       },
        { "accentOn", "accentFill" },
        { "warn",     "warnSoft"   },
        { "bad",      "badSoft"    },
    };

    for (int scheme : { ColorSchemeSetting::Light, ColorSchemeSetting::Dark }) {
        QQmlEngine engine;
        const auto holder = singletons(engine);
        ASSERT_NE(holder, nullptr);
        appearance(holder)->setProperty("scheme", scheme);
        ASSERT_EQ(theme(holder)->property("dark").toBool(), scheme == ColorSchemeSetting::Dark);

        auto check = [&](const char *text, const char *surface) {
            const QColor fg = theme(holder)->property(text).value<QColor>();
            const QColor bg = theme(holder)->property(surface).value<QColor>();
            ASSERT_TRUE(fg.isValid() && bg.isValid()) << text << " on " << surface;
            EXPECT_GE(contrast(fg, bg), 4.5) << (scheme == ColorSchemeSetting::Dark ? "dark " : "light ") << text << " on " << surface;
        };
        for (const char *text : texts)
            for (const char *surface : surfaces)
                check(text, surface);
        for (const auto &pair : pairs)
            check(pair[0], pair[1]);
    }
}

/* The theme follows the color_scheme setting, and a change made in one
   engine reaches the windows of every other engine at once */
TEST_F(QuickUi, SchemeFollowsTheSettingInEveryEngine)
{
    QQmlEngine first;
    QQmlEngine second;
    const auto one = singletons(first);
    const auto two = singletons(second);
    ASSERT_NE(one, nullptr);
    ASSERT_NE(two, nullptr);

    EXPECT_FALSE(theme(one)->property("dark").toBool());
    EXPECT_FALSE(theme(two)->property("dark").toBool());

    appearance(one)->setProperty("scheme", ColorSchemeSetting::Dark);
    EXPECT_EQ(color_scheme, ColorSchemeSetting::Dark);
    EXPECT_TRUE(theme(one)->property("dark").toBool());
    EXPECT_TRUE(theme(two)->property("dark").toBool());
    EXPECT_EQ(appearance(two)->property("scheme").toInt(), ColorSchemeSetting::Dark);

    appearance(two)->setProperty("scheme", ColorSchemeSetting::Light);
    EXPECT_FALSE(theme(one)->property("dark").toBool());
    EXPECT_FALSE(theme(two)->property("dark").toBool());

    /* A setting changed outside the UI shows after a refresh */
    color_scheme = ColorSchemeSetting::Dark;
    QMetaObject::invokeMethod(appearance(one), "refresh");
    EXPECT_TRUE(theme(one)->property("dark").toBool());
}

/* "Match the system" goes by the system, and switches when the system does */
TEST_F(QuickUi, SystemSchemeFollowsTheSystemPalette)
{
    QQmlEngine engine;
    const auto holder = singletons(engine);
    ASSERT_NE(holder, nullptr);

    const QPalette original = QGuiApplication::palette();
    appearance(holder)->setProperty("scheme", ColorSchemeSetting::System);
    EXPECT_EQ(theme(holder)->property("dark").toBool(), Appearance::systemIsDark());

    QPalette dark = original;
    dark.setColor(QPalette::Window, QColor(0x20, 0x20, 0x20));
    dark.setColor(QPalette::WindowText, QColor(0xf0, 0xf0, 0xf0));
    QGuiApplication::setPalette(dark);
    QCoreApplication::processEvents();
    EXPECT_TRUE(theme(holder)->property("dark").toBool());

    QPalette light = original;
    light.setColor(QPalette::Window, QColor(0xf0, 0xf0, 0xf0));
    light.setColor(QPalette::WindowText, QColor(0x20, 0x20, 0x20));
    QGuiApplication::setPalette(light);
    QCoreApplication::processEvents();
    EXPECT_FALSE(theme(holder)->property("dark").toBool());

    QGuiApplication::setPalette(original);
}

/* IBM Plex Sans and Mono ship inside the app, with their licence */
TEST_F(QuickUi, BundledFontsLoadWithTheirLicence)
{
    QQmlEngine engine;
    EXPECT_TRUE(bbquick::setupEngine(&engine));

    const struct {
        const char *file;
        const char *family;
    } fonts[] = {
        { "IBMPlexSans-Regular.ttf",  "IBM Plex Sans" },
        { "IBMPlexSans-Medium.ttf",   "IBM Plex Sans" },
        { "IBMPlexSans-SemiBold.ttf", "IBM Plex Sans" },
        { "IBMPlexMono-Regular.ttf",  "IBM Plex Mono" },
        { "IBMPlexMono-Medium.ttf",   "IBM Plex Mono" },
    };
    for (const auto &font : fonts) {
        const int id = QFontDatabase::addApplicationFont(moduleRoot + "fonts/" + font.file);
        ASSERT_GE(id, 0) << font.file;
        EXPECT_TRUE(QFontDatabase::applicationFontFamilies(id).contains(QLatin1String(font.family))) << font.file;
        QFontDatabase::removeApplicationFont(id);
    }

    QFile licence(moduleRoot + "fonts/OFL.txt");
    ASSERT_TRUE(licence.open(QIODevice::ReadOnly));
    EXPECT_TRUE(licence.readAll().contains("SIL OPEN FONT LICENSE Version 1.1"));
}

/* Every icon draws, in the color it is given */
TEST_F(QuickUi, EveryIconDrawsInItsColor)
{
    const QStringList files = QDir(moduleRoot + "icons").entryList({ QStringLiteral("*.svg") });
    ASSERT_FALSE(files.isEmpty());

    const QColor color(0x0B, 0x6E, 0x69);
    for (const QString &file : files) {
        const QString name = file.chopped(4);
        Icon          icon;
        icon.setName(name);
        icon.setColor(color);
        icon.setSize(QSizeF(48, 48));

        QImage image(48, 48, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            icon.paint(&painter);
        }

        int strokes = 0;
        for (int y = 0; y < image.height(); y++)
            for (int x = 0; x < image.width(); x++) {
                const QColor pixel = image.pixelColor(x, y);
                if (pixel.alpha() == 255) {
                    EXPECT_EQ(pixel.rgb(), color.rgb()) << qPrintable(name);
                    strokes++;
                }
            }
        EXPECT_GT(strokes, 20) << qPrintable(name);
    }
}

/* Every icon the module's QML asks for exists */
TEST_F(QuickUi, IconNamesInTheModuleExist)
{
    const QRegularExpression use(QStringLiteral("(?:iconName|trailingIcon): \"([a-z]+)\""));
    const QStringList        files = QDir(moduleRoot).entryList({ QStringLiteral("*.qml") });
    ASSERT_FALSE(files.isEmpty());

    int uses = 0;
    for (const QString &file : files) {
        QFile source(moduleRoot + file);
        ASSERT_TRUE(source.open(QIODevice::ReadOnly)) << qPrintable(file);
        const QString text = QString::fromUtf8(source.readAll());
        for (auto match = use.globalMatch(text); match.hasNext();) {
            const QString name = match.next().captured(1);
            EXPECT_TRUE(Icon::exists(name)) << qPrintable(file) << ": " << qPrintable(name);
            uses++;
        }
    }
    EXPECT_GT(uses, 0);
}

/* The pick's search narrows the list by name or detail, in any case */
TEST_F(QuickUi, PickSearchNarrowsTheList)
{
    QQmlEngine engine;
    const auto pick = create(engine,
                             "Pick {\n"
                             "    model: [{ text: \"NVIDIA RIVA TNT2 Ultra\", detail: \"AGP · 1999\" },\n"
                             "            { text: \"NVIDIA GeForce 256 DDR\", detail: \"AGP · 1999\" },\n"
                             "            { text: \"NVIDIA GeForce 256\", detail: \"AGP · 1999\" },\n"
                             "            { text: \"NVIDIA GeForce2 GTS\", detail: \"AGP · 2000\" },\n"
                             "            { text: \"S3 Trio64\", detail: \"PCI · 1995\" }]\n"
                             "    currentIndex: 1\n"
                             "}\n");
    ASSERT_NE(pick, nullptr);

    auto matches = [&](const char *search) {
        pick->setProperty("searchText", QString::fromUtf8(search));
        QList<int> found;
        for (const QVariant &index : pick->property("matches").toList())
            found << index.toInt();
        return found;
    };

    EXPECT_EQ(pick->property("currentText").toString(), QStringLiteral("NVIDIA GeForce 256 DDR"));
    EXPECT_EQ(matches(""), QList<int>({ 0, 1, 2, 3, 4 }));
    EXPECT_EQ(matches("gef"), QList<int>({ 1, 2, 3 }));
    EXPECT_EQ(matches("GEF"), QList<int>({ 1, 2, 3 }));
    EXPECT_EQ(matches("pci"), QList<int>({ 4 }));
    EXPECT_EQ(matches(" 2000 "), QList<int>({ 3 }));
    EXPECT_EQ(matches("voodoo"), QList<int>());

    QMetaObject::invokeMethod(pick.get(), "choose", Q_ARG(QVariant, 3));
    EXPECT_EQ(pick->property("currentIndex").toInt(), 3);
    EXPECT_EQ(pick->property("currentText").toString(), QStringLiteral("NVIDIA GeForce2 GTS"));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A segmented control moves only to segments it has, and says so */
TEST_F(QuickUi, SegmentedSelectsOnlyItsSegments)
{
    QQmlEngine engine;
    const auto segmented = create(engine,
                                  "Segmented {\n"
                                  "    property var picked: []\n"
                                  "    model: [\"Match the system\", \"Light\", \"Dark\"]\n"
                                  "    onActivated: index => picked = picked.concat([index])\n"
                                  "}\n");
    ASSERT_NE(segmented, nullptr);

    for (int index : { 2, 2, 5, -1, 0 })
        QMetaObject::invokeMethod(segmented.get(), "select", Q_ARG(QVariant, index));

    EXPECT_EQ(segmented->property("currentIndex").toInt(), 0);
    QList<int> picked;
    for (const QVariant &index : segmented->property("picked").toList())
        picked << index.toInt();
    EXPECT_EQ(picked, QList<int>({ 2, 0 }));
}

/* Every control loads and draws without a QML warning, with the menus and
   the pick's list open, and the window redraws in dark the moment the
   setting changes */
TEST_F(QuickUi, GalleryDrawsEveryControlAndSwitchesSchemeLive)
{
    QTemporaryDir folder;
    ASSERT_TRUE(folder.isValid());

    /* Waits for the gallery to save a snapshot, and loads it */
    auto snapshot = [&](const char *name) {
        const QString        path = folder.filePath(QLatin1String(name) + ".png");
        const QString        line = "Snapshot: " + path;
        const QDeadlineTimer limit(20000);
        while (!infos.contains(line) && !limit.hasExpired())
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        EXPECT_TRUE(infos.contains(line)) << name;
        return QImage(path);
    };

    QQmlEngine engine;
    const auto holder  = singletons(engine);
    const auto gallery = create(engine, "Gallery { snapshotFolder: \"" + folder.path().toUtf8() + "\" }\n");
    ASSERT_NE(gallery, nullptr);

    /* A corner of the page, clear of every control, shows the page color */
    const QPoint corner(4, 900);
    auto         page = [&] { return theme(holder)->property("bg").value<QColor>(); };

    const QImage light = snapshot("gallery-light");
    ASSERT_FALSE(light.isNull());
    EXPECT_EQ(light.pixelColor(corner), page());

    ColorSchemeSetting::instance()->setScheme(ColorSchemeSetting::Dark);
    const QImage dark = snapshot("gallery-dark");
    ASSERT_FALSE(dark.isNull());
    EXPECT_NE(page(), light.pixelColor(corner));
    EXPECT_EQ(dark.pixelColor(corner), page());

    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
