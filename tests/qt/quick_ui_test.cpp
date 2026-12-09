/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of Beigebox.Ui, the Qt Quick UI: its theme, controls and
 *          windows, driven offscreen against a fake Library and RomSet.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "fake_library.hpp"
#include "fake_updates.hpp"
#include "menu_bar_reader.hpp"
#include "qstring_print.hpp"
#include "qt_quick_appearance.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_format.hpp"
#include "qt_quick_icon.hpp"
#include "qt_quick_library.hpp"
#include "qt_quick_modelrow.hpp"
#include "qt_quick_preferences.hpp"
#include "qt_quick_romset.hpp"
#include "qt_quick_sortfiltermodel.hpp"
#include "qt_quick_systemwords.hpp"
#include "qt_quick_textsearch.hpp"

#include <QColor>
#include <QDeadlineTimer>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QJSEngine>
#include <QPainter>
#include <QPalette>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>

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

/* A ROM set in memory: the test says how it stands, and sees what was asked */
class FakeRomSet final : public RomSet {
public:
    explicit FakeRomSet(State state = Ready) { setState(state); }

    using RomSet::setProgress;
    using RomSet::setState;

    void get() override { asked << QStringLiteral("get"); }
    void useFolder(const QUrl &folder) override { asked << "useFolder " + folder.toLocalFile(); }

    QStringList asked;
};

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

    /* Creates an object from QML that imports the module, with initial
       values for its properties */
    std::unique_ptr<QObject> create(QQmlEngine &engine, const QByteArray &qml, const QVariantMap &properties = {})
    {
        bbquick::setupEngine(&engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport Beigebox.Ui\n" + qml, QUrl(QStringLiteral("qrc:/test.qml")));
        /* Qt 6.4 crashes making a component that has errors */
        if (component.isError()) {
            ADD_FAILURE() << qPrintable(component.errorString());
            return nullptr;
        }
        std::unique_ptr<QObject> object(component.createWithInitialProperties(properties));
        EXPECT_NE(object, nullptr) << qPrintable(component.errorString());
        return object;
    }

    /* Opens the Library window on a library, laid out and drawn, with a ROM
       set that is ready unless one is given */
    std::unique_ptr<QObject> openLibrary(QQmlEngine &engine, Library &library, RomSet *romSet = nullptr);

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
    FakeRomSet       readyRoms;
};

/* A ready-made setup as the Library gives it */
QVariantMap
setup(const QString &id, const QString &name, int year, bool suggested = false)
{
    const QVariantMap board {
        { "name",  "Board"         },
        { "value", name + " board" }
    };
    const QVariantMap memory {
        { "name",  "Memory" },
        { "value", "64 MB"  }
    };
    const QVariantMap rom {
        { "ok",   true           },
        { "text", "ROMs present" }
    };
    return {
        { "id",        id                                              },
        { "name",      name                                            },
        { "year",      year                                            },
        { "spec",      name + " spec"                                  },
        { "note",      QStringLiteral("You need your own %1.").arg(id) },
        { "suggested", suggested                                       },
        { "hardware",  QVariantList { board, memory }                  },
        { "checks",    QVariantList { rom }                            },
    };
}

/* What the table shows of a machine besides its name and state, last used
   some days ago */
QVariantMap
tableValues(const QString &processor, qint64 memorySize, int daysAgo)
{
    const QVariantMap parts {
        { "board",     "i440BX"                                      },
        { "processor", processor                                     },
        { "memory",    QStringLiteral("%1 MB").arg(memorySize >> 20) },
        { "graphics",  "S3 Trio64"                                   },
        { "sound",     "Sound Blaster 16"                            },
    };
    return {
        { "parts",      parts                                          },
        { "memorySize", memorySize                                     },
        { "diskSize",   qint64(2) << 30                                },
        { "lastUsed",   QDateTime::currentDateTime().addDays(-daysAgo) },
    };
}

/* The texts of the visible items of a class with room to show them, in an
   item and the items in it. Walks the visual tree, as a Repeater's items are
   no QObject children. */
QStringList
textsOf(QQuickItem *item, const char *className)
{
    QStringList texts;
    if (!item->isVisible())
        return texts;
    if (item->inherits(className) && (item->width() > 0) && (item->height() > 0))
        texts << item->property("text").toString();
    for (QQuickItem *child : item->childItems())
        texts << textsOf(child, className);
    return texts;
}

/* The texts an item and the items in it show */
QStringList
shownTexts(QQuickItem *item)
{
    return textsOf(item, "QQuickText");
}

/* What the fields in an item and the items in it hold */
QStringList
fieldTexts(QQuickItem *item)
{
    return textsOf(item, "QQuickTextInput");
}

QStringList
shownTexts(QQuickWindow *window)
{
    return shownTexts(window->contentItem());
}

/* The item a window's popups open in */
QQuickItem *
overlayOf(QQuickWindow *window)
{
    for (QQuickItem *item : window->contentItem()->childItems())
        if (item->inherits("QQuickOverlay"))
            return item;
    return nullptr;
}

/* The texts the popups open over a window show */
QStringList
popupTexts(QQuickWindow *window)
{
    QQuickItem *overlay = overlayOf(window);
    return overlay ? shownTexts(overlay) : QStringList();
}

/* The items that reach past the right edge of the layout they are in, in
   an item and the items in it: a layout keeps its items inside it */
QStringList
overflowing(QQuickItem *item)
{
    QStringList found;
    if (!item->isVisible())
        return found;
    const QQuickItem *parent = item->parentItem();
    if (parent && parent->inherits("QQuickLayout") && (item->x() + item->width() > parent->width() + 0.5))
        found << QString::fromLatin1(item->metaObject()->className()) + QStringLiteral(" in ") + QString::fromLatin1(parent->metaObject()->className());
    for (QQuickItem *child : item->childItems())
        found << overflowing(child);
    return found;
}

/* The first visible item, in an item and the items in it, that is what a
   test looks for, or null */
QQuickItem *
findItem(QQuickItem *item, const std::function<bool(const QQuickItem *)> &wanted)
{
    if (!item->isVisible())
        return nullptr;
    if (wanted(item))
        return item;
    for (QQuickItem *child : item->childItems())
        if (QQuickItem *found = findItem(child, wanted))
            return found;
    return nullptr;
}

/* The first visible item a test looks for in the nearest item around an
   item that holds one, such as the check box in the row of a text */
QQuickItem *
findNear(QQuickItem *item, const std::function<bool(const QQuickItem *)> &wanted)
{
    for (QQuickItem *around = item; around; around = around->parentItem())
        if (QQuickItem *found = findItem(around, wanted))
            return found;
    return nullptr;
}

/* An item of a class, or one made from it, whose property has a value */
std::function<bool(const QQuickItem *)>
itemWith(const char *className, const char *property, const QVariant &value)
{
    return [=](const QQuickItem *item) { return item->inherits(className) && (item->property(property) == value); };
}

/* Adds the visible texts in an item that reach out of a card */
void
addTextsOutside(QQuickItem *item, const QQuickItem *card, QStringList &found)
{
    if (!item->isVisible())
        return;
    const QRectF shown = item->mapRectToItem(card, QRectF(0, 0, item->width(), item->height()));
    if (item->inherits("QQuickText") && !QRectF(0, 0, card->width(), card->height()).adjusted(-0.5, -0.5, 0.5, 0.5).contains(shown))
        found << item->property("text").toString();
    for (QQuickItem *child : item->childItems())
        addTextsOutside(child, card, found);
}

/* The texts in the open popups over a window that reach out of their card */
QStringList
outsideTheirPopup(QQuickWindow *window)
{
    QStringList found;
    if (QQuickItem *overlay = overlayOf(window))
        for (QQuickItem *popup : overlay->childItems())
            if (popup->inherits("QQuickPopupItem"))
                addTextsOutside(popup, popup, found);
    return found;
}

/* The visible text item showing text, or null */
QQuickItem *
textItem(QQuickItem *item, const QString &text)
{
    return findItem(item, itemWith("QQuickText", "text", text));
}

/* The texts of the open menu's items that show a tick */
QStringList
tickedMenuItems(QQuickItem *item)
{
    QStringList ticked;
    if (!item->isVisible())
        return ticked;
    if (item->inherits("QQuickMenuItem") && findItem(item, itemWith("QQuickItem", "name", QStringLiteral("check"))))
        ticked << item->property("text").toString();
    for (QQuickItem *child : item->childItems())
        ticked << tickedMenuItems(child);
    return ticked;
}

/* Picks a path in the system's dialog that the picker named, a
   PathPickerLoader, has opened: the dialog must be there */
bool
pickPath(QQuickWindow *window, const char *picker, const QString &path)
{
    QObject *dialog = nullptr;
    QTest::qWaitFor([&] {
        /* The one asked, where several have the name */
        const auto loaders = window->findChildren<QObject *>(QLatin1String(picker));
        for (const bool waiting : { true, false })
            for (QObject *loader : loaders)
                if ((!waiting || loader->property("waiting").toBool()) && (dialog = loader->property("item").value<QObject *>()))
                    return true;
        return false;
    },
                    2000);
    return dialog && QMetaObject::invokeMethod(dialog, "picked", Q_ARG(QUrl, QUrl::fromLocalFile(path)));
}

/* Clicks the middle of an item, if there is one */
bool
clickItem(QQuickWindow *window, const QQuickItem *item, Qt::MouseButton button = Qt::LeftButton)
{
    if (!item)
        return false;
    QTest::mouseClick(window, button, {}, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
    return true;
}

/* Clicks the middle of the text, as on the button or link that shows it */
bool
clickText(QQuickWindow *window, const QString &text)
{
    return clickItem(window, textItem(window->contentItem(), text));
}

/* Clicks the item of the open menu that shows the text */
bool
clickMenuItem(QQuickWindow *window, const QString &text)
{
    return clickItem(window, findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", text)));
}

/* Clicks the icon, as on the button that shows it */
bool
clickIcon(QQuickWindow *window, const QString &name)
{
    return clickItem(window, findItem(window->contentItem(), itemWith("QQuickItem", "name", name)));
}

/* Texts the window shows, in the order it shows them from the top */
QStringList
topToBottom(QQuickWindow *window, QStringList texts)
{
    const auto top = [window](const QString &text) {
        const QQuickItem *item = textItem(window->contentItem(), text);
        return item ? item->mapToScene(QPointF()).y() : -1.0;
    };
    std::sort(texts.begin(), texts.end(), [&top](const QString &a, const QString &b) { return top(a) < top(b); });
    return texts;
}

/* Lets a window lay itself out and draw */
void
settle(QQuickWindow *window)
{
    QCoreApplication::processEvents();
    window->grabWindow();
}

/* The window's menu bar where the system draws it, as on macOS; none where
   the window's own bar holds its menus */
QObject *
systemMenuBar(QQuickWindow *window)
{
    return findItem(window->contentItem(), [](const QQuickItem *item) { return item->inherits("QQuickMenuBar"); });
}

/* The texts of one of the window's menus, wherever the system puts them;
   the window's own is opened and closed again */
QStringList
menuTexts(QQuickWindow *window, const QString &menu)
{
    if (QObject *bar = systemMenuBar(window))
        return menubar::lines(bar, { menu });
    if (!clickText(window, menu))
        return {};
    settle(window);
    const QStringList texts = popupTexts(window);
    QTest::keyClick(window, Qt::Key_Escape);
    settle(window);
    return texts;
}

/* Picks a line of one of the window's menus, wherever the system puts them */
bool
pickMenuLine(QQuickWindow *window, const QString &menu, const QString &line)
{
    if (QObject *bar = systemMenuBar(window))
        return menubar::pick(bar, { menu }, line);
    if (!clickText(window, menu))
        return false;
    settle(window);
    return clickMenuItem(window, line);
}

std::unique_ptr<QObject>
QuickUi::openLibrary(QQmlEngine &engine, Library &library, RomSet *romSet)
{
    const QVariantMap properties {
        { "library", QVariant::fromValue<QObject *>(&library)                     },
        { "romSet",  QVariant::fromValue<QObject *>(romSet ? romSet : &readyRoms) },
    };
    auto window = create(engine, "LibraryWindow {}\n", properties);
    if (auto *quick = qobject_cast<QQuickWindow *>(window.get()))
        settle(quick);
    return window;
}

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

    /* such as loading the settings again, which reaches every engine */
    color_scheme = ColorSchemeSetting::Light;
    ColorSchemeSetting::instance()->refresh();
    EXPECT_FALSE(theme(one)->property("dark").toBool());
    EXPECT_FALSE(theme(two)->property("dark").toBool());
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

/* A dialog taller than its window keeps its title and buttons in the
   window; what it holds scrolls between them, with a bar at the edge that
   says so. One that fits shows no bar. */
TEST_F(QuickUi, DialogTallerThanItsWindowShowsThatItScrolls)
{
    QByteArray qml = "Window {\n"
                     "    property alias tall: tall\n"
                     "    property alias brief: brief\n"
                     "    width: 600; height: 400; visible: true\n"
                     "    Dialog {\n        id: tall\n        title: \"Tall\"\n";
    for (int i = 1; i <= 30; ++i)
        qml += "        Label { text: \"Row " + QByteArray::number(i) + "\" }\n";
    qml += "        buttons: [ Button { text: \"Done\" } ]\n    }\n"
           "    Dialog {\n        id: brief\n        title: \"Short\"\n"
           "        Label { text: \"One row\" }\n"
           "        buttons: [ Button { text: \"Fine\" } ]\n    }\n}\n";
    QQmlEngine engine;
    const auto object = create(engine, qml);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    settle(window);

    /* The visible scroll bar over the window, or null */
    const auto bar = [window] {
        QQuickItem *overlay = overlayOf(window);
        return overlay ? findItem(overlay, [](const QQuickItem *item) { return item->inherits("QQuickScrollIndicator"); }) : nullptr;
    };
    /* The bottom of a text's item, in the window */
    const auto bottomOf = [window](const char *text) {
        const QQuickItem *item = textItem(overlayOf(window), QString::fromUtf8(text));
        return item ? item->mapToScene(QPointF(0, item->height())).y() : -1;
    };

    QMetaObject::invokeMethod(object->property("brief").value<QObject *>(), "open");
    settle(window);
    EXPECT_EQ(bar(), nullptr);
    QMetaObject::invokeMethod(object->property("brief").value<QObject *>(), "close");
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));

    QMetaObject::invokeMethod(object->property("tall").value<QObject *>(), "open");
    settle(window);
    EXPECT_NE(bar(), nullptr);
    EXPECT_GT(bottomOf("Done"), 0);
    EXPECT_LE(bottomOf("Done"), window->height());
    EXPECT_GE(textItem(overlayOf(window), QStringLiteral("Tall"))->mapToScene(QPointF()).y(), 0);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* What a dialog hides, over, in or under its content, leaves no gap, and
   shows when it is shown again */
TEST_F(QuickUi, DialogLeavesNoGapForWhatItHides)
{
    QQmlEngine engine;
    const auto object = create(engine, "Window {\n"
                                       "    property alias plain: plain\n"
                                       "    property alias hiding: hiding\n"
                                       "    property alias inside: inside\n"
                                       "    width: 600; height: 400; visible: true\n"
                                       "    Dialog {\n        id: plain\n        title: \"Plain\"\n"
                                       "        buttons: [ Button { text: \"Fine\" } ]\n    }\n"
                                       "    Dialog {\n        id: hiding\n        title: \"Hiding\"\n"
                                       "        above: Label { visible: false; text: \"Over\" }\n"
                                       "        Label { id: inside; visible: false; text: \"In\" }\n"
                                       "        below: Label { visible: false; text: \"Under\" }\n"
                                       "        buttons: [ Button { text: \"Fine\" } ]\n    }\n}\n");
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    settle(window);

    /* How tall a dialog is when open */
    const auto heightOf = [window, &object](const char *name) {
        QObject *dialog = object->property(name).value<QObject *>();
        QMetaObject::invokeMethod(dialog, "open");
        settle(window);
        const qreal height = dialog->property("height").toReal();
        QMetaObject::invokeMethod(dialog, "close");
        EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));
        return height;
    };
    const qreal plain = heightOf("plain");
    EXPECT_EQ(heightOf("hiding"), plain);
    object->property("inside").value<QObject *>()->setProperty("visible", true);
    EXPECT_GT(heightOf("hiding"), plain);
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

/* A number field takes a typed number on Enter or when it loses the focus,
   kept to its range. The arrow keys step it, Page Up and Page Down by ten
   steps; Esc puts back the number it holds. It says only of numbers that
   change, and its owner gives it the new one. */
TEST_F(QuickUi, NumberFieldTakesTypedAndSteppedNumbers)
{
    QQmlEngine engine;
    const auto object = create(engine, "Window {\n"
                                       "    property var modified: []\n"
                                       "    width: 320; height: 120; visible: true\n"
                                       "    NumberField {\n"
                                       "        objectName: \"rate\"\n"
                                       "        from: 15; to: 240; value: 60; unit: \"fps\"\n"
                                       "        onValueModified: number => { value = number; modified = modified.concat([number]) }\n"
                                       "    }\n"
                                       "    TextField { objectName: \"other\"; y: 60 }\n"
                                       "}\n");
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();
    settle(window);
    auto *field = window->findChild<QQuickItem *>(QStringLiteral("rate"));
    auto *other = window->findChild<QQuickItem *>(QStringLiteral("other"));
    ASSERT_TRUE(field && other);
    EXPECT_EQ(field->property("text").toString(), QStringLiteral("60"));
    EXPECT_TRUE(shownTexts(field).contains(QStringLiteral("fps")));

    const auto shown = [field] { return std::make_pair(field->property("value").toInt(), field->property("text").toString()); };
    const auto type  = [window, field](const char *keys) {
        field->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        for (const char *key = keys; *key; key++)
            QTest::keyClick(window, *key);
    };

    field->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Up);
    QTest::keyClick(window, Qt::Key_PageUp);
    QTest::keyClick(window, Qt::Key_Down);
    EXPECT_EQ(shown(), std::make_pair(70, QStringLiteral("70")));

    /* Typed past the end: kept to the range, once Enter is pressed */
    type("300");
    EXPECT_EQ(field->property("value").toInt(), 70);
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(shown(), std::make_pair(240, QStringLiteral("240")));

    /* Only digits go in; Esc puts the number back */
    type("5x0");
    EXPECT_EQ(field->property("text").toString(), QStringLiteral("50"));
    QTest::keyClick(window, Qt::Key_Escape);
    EXPECT_EQ(shown(), std::make_pair(240, QStringLiteral("240")));

    /* Left empty, it takes its number back; a typed one counts on leaving */
    type("");
    QTest::keyClick(window, Qt::Key_Backspace);
    other->forceActiveFocus();
    EXPECT_EQ(shown(), std::make_pair(240, QStringLiteral("240")));
    type("100");
    other->forceActiveFocus();
    EXPECT_EQ(shown(), std::make_pair(100, QStringLiteral("100")));

    /* At an end a step goes no further */
    type("1");
    QTest::keyClick(window, Qt::Key_Enter);
    QTest::keyClick(window, Qt::Key_Down);
    QTest::keyClick(window, Qt::Key_PageDown);
    EXPECT_EQ(shown(), std::make_pair(15, QStringLiteral("15")));

    QList<int> modified;
    for (const QVariant &number : window->property("modified").toList())
        modified << number.toInt();
    EXPECT_EQ(modified, QList<int>({ 61, 71, 70, 240, 100, 15 }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A ticked menu item shows the choice it follows, also when the user picks
   the one that is ticked */
TEST_F(QuickUi, MenuTicksFollowTheirChoice)
{
    QQmlEngine engine;
    const auto object = create(engine, "Window {\n"
                                       "    property bool byName: false\n"
                                       "    function openMenu() { menu.popup(0, 0) }\n"
                                       "    width: 320; height: 240; visible: true\n"
                                       "    Menu {\n"
                                       "        id: menu\n"
                                       "        MenuItem { text: \"Newest first\"; checkable: true; ticked: !byName; onTriggered: byName = false }\n"
                                       "        MenuItem { text: \"By name\"; checkable: true; ticked: byName; onTriggered: byName = true }\n"
                                       "    }\n"
                                       "}\n");
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);

    /* Opens the menu, picks an item and says what is ticked after */
    const auto pick = [window](const QString &text) {
        QMetaObject::invokeMethod(window, "openMenu");
        settle(window);
        EXPECT_TRUE(clickMenuItem(window, text)) << qPrintable(text);
        QMetaObject::invokeMethod(window, "openMenu");
        settle(window);
        const QStringList ticked = tickedMenuItems(window->contentItem());
        QTest::keyClick(window, Qt::Key_Escape);
        settle(window);
        return ticked;
    };

    for (const char *text : { "Newest first", "By name", "By name", "Newest first" })
        EXPECT_EQ(pick(QString::fromUtf8(text)), QStringList({ QString::fromUtf8(text) })) << text;
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A tooltip comes on the popovers' card, in the theme's colours in either
   scheme, not in the style's own: dark text on yellow in the dark scheme too */
TEST_F(QuickUi, TipsWearTheTheme)
{
    for (int scheme : { ColorSchemeSetting::Light, ColorSchemeSetting::Dark }) {
        const char *name = (scheme == ColorSchemeSetting::Dark) ? "dark" : "light";
        QQmlEngine  engine;
        const auto  holder = singletons(engine);
        ASSERT_NE(holder, nullptr);
        appearance(holder)->setProperty("scheme", scheme);
        const auto object = create(engine, "Window {\n"
                                           "    width: 320; height: 240; visible: true; color: Theme.bg\n"
                                           "    Button { x: 140; y: 40; iconName: \"camera\"; Accessible.name: \"Take a screenshot\" }\n"
                                           "}\n");
        auto      *window = qobject_cast<QQuickWindow *>(object.get());
        ASSERT_NE(window, nullptr);
        settle(window);
        const QQuickItem *button = findItem(window->contentItem(), itemWith("QQuickItem", "iconName", QStringLiteral("camera")));
        ASSERT_NE(button, nullptr);
        /* From off the button, as the pointer may be where the last
           scheme's window left it */
        QTest::mouseMove(window, QPoint(1, 1));
        QTest::mouseMove(window, button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());

        QQuickItem *text = nullptr;
        ASSERT_TRUE(QTest::qWaitFor([&] { return (text = textItem(window->contentItem(), QStringLiteral("Take a screenshot"))) != nullptr; }, 3000)) << name;
        /* Once its card has faded in */
        QQuickItem *card = text;
        while (card && !card->inherits("QQuickPopupItem"))
            card = card->parentItem();
        ASSERT_NE(card, nullptr) << name;
        ASSERT_TRUE(QTest::qWaitFor([card] { return qFuzzyCompare(card->opacity(), 1.0); }, 3000)) << name;
        settle(window);
        EXPECT_EQ(text->property("color").value<QColor>(), theme(holder)->property("fg").value<QColor>()) << name;
        const QImage  picture = window->grabWindow();
        const QPointF inside  = text->mapToScene(QPointF(-3, text->height() / 2)) * picture.devicePixelRatio();
        EXPECT_EQ(picture.pixelColor(inside.toPoint()).rgb(), theme(holder)->property("surface").value<QColor>().rgb()) << name;
        EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
    }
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

/* How long ago, counted in calendar days, as people say it */
TEST_F(QuickUi, FormatSaysHowLongAgo)
{
    const QDateTime now(QDate(2026, 12, 6), QTime(9, 0));
    auto            ago = [&](int days, bool inSentence = false) { return Format::ago(now.addDays(-days), now, inSentence); };

    EXPECT_EQ(ago(0), QStringLiteral("Today"));
    EXPECT_EQ(Format::ago(QDateTime(QDate(2026, 12, 5), QTime(23, 50)), now, false), QStringLiteral("Yesterday"));
    EXPECT_EQ(ago(1, true), QStringLiteral("yesterday"));
    EXPECT_EQ(ago(3), QStringLiteral("3 days ago"));
    EXPECT_EQ(ago(8), QStringLiteral("Last week"));
    EXPECT_EQ(ago(20), QStringLiteral("2 weeks ago"));
    EXPECT_EQ(ago(45), QStringLiteral("Last month"));
    EXPECT_EQ(ago(100), QStringLiteral("3 months ago"));
    EXPECT_EQ(ago(400), QStringLiteral("Last year"));
    EXPECT_EQ(ago(800), QStringLiteral("2 years ago"));
    EXPECT_EQ(Format::ago(QDateTime(), now, true), QStringLiteral("never"));

    /* QML may pass anything: all but a date is unknown */
    EXPECT_EQ(Format::ago(QVariant()), QStringLiteral("Never"));
    EXPECT_EQ(Format::ago(QVariant(QStringLiteral("2026-12-05"))), QStringLiteral("Never"));
    EXPECT_FALSE(Format::known(QVariant()));
    EXPECT_TRUE(Format::known(QVariant(now)));
}

/* A moment in a sentence: the day in words when near, the date when not */
TEST_F(QuickUi, FormatSaysAMoment)
{
    const QLocale previousLocale = Format::locale();
    Format::setLocale(QLocale(QLocale::English, QLocale::UnitedKingdom));
    const QDateTime now(QDate(2026, 12, 6), QTime(9, 0));

    EXPECT_EQ(Format::moment(QDateTime(QDate(2026, 12, 6), QTime(8, 5)), now), QStringLiteral("today 08:05"));
    EXPECT_EQ(Format::moment(QDateTime(QDate(2026, 12, 5), QTime(21, 40)), now), QStringLiteral("yesterday 21:40"));
    EXPECT_EQ(Format::moment(QDateTime(QDate(2026, 11, 3), QTime(21, 40)), now), QStringLiteral("3 Nov 21:40"));
    EXPECT_EQ(Format::moment(QDateTime(QDate(2025, 11, 3), QTime(21, 40)), now), QStringLiteral("03/11/2025"));
    EXPECT_TRUE(Format::moment(QVariant()).isEmpty());

    Format::setLocale(previousLocale);
}

/* The library's lists sort and filter by role name, strings as people read
   them, and keep up as the machines change */
TEST_F(QuickUi, SortFilterModelSortsAndFiltersByRoleName)
{
    FakeLibrary       library;
    const QVariantMap running {
        { "status", Library::Running }
    };
    const QVariantMap romMissing {
        { "problem", "ROM missing" }
    };
    library.add(machine("a", "beta"));
    library.add(machine("b", "Alpha", running));
    library.add(machine("c", "Gamma", romMissing));

    SortFilterModel model;
    model.setSourceModel(library.machines());
    auto names = [&] {
        QStringList list;
        for (int row = 0; row < model.count(); row++)
            list << model.get(row, QStringLiteral("name")).toString();
        return list;
    };

    EXPECT_EQ(names(), QStringList({ "beta", "Alpha", "Gamma" }));
    model.setSortRoleName(QStringLiteral("name"));
    EXPECT_EQ(names(), QStringList({ "Alpha", "beta", "Gamma" }));
    model.setDescending(true);
    EXPECT_EQ(names(), QStringList({ "Gamma", "beta", "Alpha" }));

    model.setFilterRoleName(QStringLiteral("status"));
    model.setFilterValue(int(Library::Running));
    EXPECT_EQ(names(), QStringList({ "Alpha" }));

    model.setFilterRoleName(QStringLiteral("problem"));
    model.setFilterValue(QString());
    model.setInvertFilter(true);
    EXPECT_EQ(names(), QStringList({ "Gamma" }));
    EXPECT_EQ(model.indexOf(QStringLiteral("id"), QStringLiteral("c")), 0);
    EXPECT_EQ(model.indexOf(QStringLiteral("id"), QStringLiteral("a")), -1);

    library.machines()->setData(library.machines()->index(0, 0), QStringLiteral("Image missing"), Library::Problem);
    EXPECT_EQ(names(), QStringList({ "Gamma", "beta" }));
}

/* A role that holds maps sorts by one of their entries. Numbers sort as
   numbers, and names with numbers in them as people read them. */
TEST_F(QuickUi, SortFilterModelSortsByAnEntryOfAMapAndNumbersInNames)
{
    FakeLibrary library;
    library.add(machine("a", "Machine 10", tableValues("Pentium 133", 64 << 20, 1)));
    library.add(machine("b", "Machine 9", tableValues("486DX2 66", 640 << 10, 1)));
    library.add(machine("c", "Machine 100", tableValues("Pentium II 450", 4 << 20, 1)));

    SortFilterModel model;
    model.setSourceModel(library.machines());
    auto names = [&] {
        QStringList list;
        for (int row = 0; row < model.count(); row++)
            list << model.get(row, QStringLiteral("name")).toString();
        return list;
    };

    model.setSortRoleName(QStringLiteral("name"));
    EXPECT_EQ(names(), QStringList({ "Machine 9", "Machine 10", "Machine 100" }));

    model.setSortRoleName(QStringLiteral("parts"));
    model.setSortKey(QStringLiteral("processor"));
    EXPECT_EQ(names(), QStringList({ "Machine 9", "Machine 10", "Machine 100" }));
    model.setDescending(true);
    EXPECT_EQ(names(), QStringList({ "Machine 100", "Machine 10", "Machine 9" }));

    model.setSortKey(QString());
    model.setSortRoleName(QStringLiteral("memorySize"));
    model.setDescending(false);
    EXPECT_EQ(names(), QStringList({ "Machine 9", "Machine 100", "Machine 10" }));
}

/* A text matches a search when it holds every word, in any case and order */
TEST_F(QuickUi, TextSearchMatchesEveryWordInAnyCase)
{
    const QString text = QStringLiteral("Windows 98 SE gaming\nPentium III 600");

    for (const char *search : { "", "  ", "98", "pentium 98", "GAMING  iii" })
        EXPECT_TRUE(TextSearch::matches(text, QString::fromUtf8(search))) << search;
    for (const char *search : { "95", "98 amd" })
        EXPECT_FALSE(TextSearch::matches(text, QString::fromUtf8(search))) << search;

    const QVariantMap parts {
        { "processor", "Pentium III 600"  },
        { "sound",     "Sound Blaster 16" },
    };
    EXPECT_EQ(TextSearch::textOf(QVariantList { "Gaming", parts }), QStringLiteral("Gaming\nPentium III 600\nSound Blaster 16"));

    /* As QML gives them */
    QJSEngine      script;
    const QJSValue values = script.evaluate(QStringLiteral("['Gaming', { processor: 'Pentium III 600', sound: 'Sound Blaster 16' }]"));
    EXPECT_EQ(TextSearch::textOf(QVariant::fromValue(values)), QStringLiteral("Gaming\nPentium III 600\nSound Blaster 16"));
}

/* A search keeps the rows whose search roles together hold its words */
TEST_F(QuickUi, SortFilterModelKeepsTheRowsTheSearchFinds)
{
    FakeLibrary library;
    library.add(machine("a", "Alpha", tableValues("Pentium II 450", 128 << 20, 1)));
    library.add(machine("b", "Beta", tableValues("486DX2 66", 16 << 20, 1)));

    SortFilterModel model;
    model.setSourceModel(library.machines());
    model.setSearchRoleNames({ QStringLiteral("name"), QStringLiteral("parts") });
    auto found = [&model](const char *search) {
        model.setSearchText(QString::fromUtf8(search));
        QStringList names;
        for (int row = 0; row < model.count(); row++)
            names << model.get(row, QStringLiteral("name")).toString();
        return names;
    };

    EXPECT_EQ(found("pentium alpha"), QStringList({ "Alpha" }));
    EXPECT_EQ(found("blaster"), QStringList({ "Alpha", "Beta" }));
    EXPECT_EQ(found("pentium beta"), QStringList());
    EXPECT_EQ(found(""), QStringList({ "Alpha", "Beta" }));
}

/* A model row follows its machine by key as the list sorts and changes, and
   is empty once the machine is gone */
TEST_F(QuickUi, ModelRowFollowsItsKey)
{
    FakeLibrary library;
    library.add(machine("a", "Second"));
    library.add(machine("b", "First"));

    SortFilterModel sorted;
    sorted.setSourceModel(library.machines());
    sorted.setSortRoleName(QStringLiteral("name"));

    ModelRow row;
    row.setModel(&sorted);
    row.setKeyRole(QStringLiteral("id"));
    row.setKey(QStringLiteral("a"));
    EXPECT_EQ(row.row(), 1);
    EXPECT_EQ(row.values().value(QStringLiteral("name")).toString(), QStringLiteral("Second"));

    library.machines()->setData(library.machines()->index(0, 0), QStringLiteral("Alpha"), Library::Name);
    EXPECT_EQ(row.row(), 0);
    EXPECT_EQ(row.values().value(QStringLiteral("name")).toString(), QStringLiteral("Alpha"));

    library.machines()->removeRow(0);
    EXPECT_EQ(row.row(), -1);
    EXPECT_TRUE(row.values().isEmpty());
}

/* The library opens on the machine picked last, lists every machine and
   shows the picked one in full: its state, its checks, each part and drive.
   Its layouts keep everything inside as the picked machine changes. */
TEST_F(QuickUi, LibraryShowsEveryMachineAndThePickedOneInFull)
{
    const QVariantMap shortGraphics {
        { "name",  "Graphics"  },
        { "value", "S3 Trio64" }
    };
    const QVariantMap usedYesterday {
        { "lastUsed", QDateTime::currentDateTime().addDays(-1) },
        { "hardware", QVariantList { shortGraphics }           },
    };
    const QVariantMap romMissing {
        { "problem", "ROM missing"             },
        { "notice",  "Second is missing a ROM" },
    };

    FakeLibrary library;
    library.add(machine("a", "First", usedYesterday));
    library.add(machine("b", "Second", romMissing));
    library.last = QStringLiteral("a");

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("a"));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("S3 Trio64")));
    EXPECT_EQ(overflowing(window->contentItem()), QStringList());

    window->setProperty("selectedId", QStringLiteral("b"));
    settle(window);
    const QStringList texts = shownTexts(window);
    for (const char *text : { "First", "Yesterday", "Second", "ROM missing", "ROMs present", "Second board", "i440BX", "128 MB", "Hard disk",
                              "Second is missing a ROM" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(texts.contains(QStringLiteral("S3 Trio64")));
    EXPECT_EQ(overflowing(window->contentItem()), QStringList());
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Each key the window's hints name does what they say, on the picked
   machine; removing asks first */
TEST_F(QuickUi, LibraryKeysDoWhatTheirHintsSay)
{
    FakeLibrary library;
    library.add(machine("a", "First"));

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();

    QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(library.asked, QStringList({ "create machine=a", "editHardware a", "start a" }));

    QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
    settle(window);
    EXPECT_TRUE(popupTexts(window).contains(QStringLiteral("New machine")));
    QTest::keyClick(window, Qt::Key_Escape);
    EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));

    QTest::keyClick(window, Qt::Key_Delete);
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Remove First?")));
    EXPECT_EQ(outsideTheirPopup(window), QStringList());
    EXPECT_FALSE(library.asked.contains(QStringLiteral("remove a")));

    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Removing says what happens to the folder as the settings say now, also
   when they change with the question open */
TEST_F(QuickUi, LibraryRemoveTakesAChangedSettingAtOnce)
{
    FakeLibrary library;
    library.add(machine("a", "First"));

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();

    QTest::keyClick(window, Qt::Key_Delete);
    settle(window);
    const QString trash   = QStringLiteral("Its folder, with its disks and screenshots, goes to the %1.").arg(SystemWords::trash());
    const QString deleted = QStringLiteral("Its folder, with its disks and screenshots, is deleted. This cannot be undone.");
    EXPECT_TRUE(shownTexts(window).contains(trash));

    library.toTrash = false;
    emit library.settingsChanged();
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(deleted)) << qPrintable(shownTexts(window).join(", "));
    EXPECT_FALSE(shownTexts(window).contains(trash));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The window selects what an action added, shows what failed, and keeps the
   machine picked for next time */
TEST_F(QuickUi, LibraryFollowsWhatItsActionsDid)
{
    FakeLibrary library;
    library.add(machine("a", "First"));
    library.add(machine("b", "Second"));

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("a"));

    library.add(machine("c", "Second copy"));
    emit library.added(QStringLiteral("c"));
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("c"));

    emit library.failed(QStringLiteral("The copy could not be made."));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("The copy could not be made.")));

    window->close();
    EXPECT_EQ(library.last, QStringLiteral("c"));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* F2 asks for a machine's new name, and Enter gives it; the window's keys
   wait while the dialog is open */
TEST_F(QuickUi, LibraryRenamesAMachine)
{
    FakeLibrary library;
    library.add(machine("a", "First"));
    library.last = QStringLiteral("a");

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();

    QTest::keyClick(window, Qt::Key_F2);
    settle(window);
    EXPECT_TRUE(popupTexts(window).contains(QStringLiteral("Rename First")));
    EXPECT_EQ(outsideTheirPopup(window), QStringList());
    for (const char key : std::string("Gaming PC"))
        QTest::keyClick(window, key);
    QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(library.asked, QStringList({ "rename a to Gaming PC" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A right click on a machine, in the list or the table, picks it and shows
   what can be done with it */
TEST_F(QuickUi, LibraryShowsAMachinesMenuOnARightClick)
{
    FakeLibrary library;
    library.add(machine("a", "First"));
    library.add(machine("b", "Second"));
    library.last = QStringLiteral("a");

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);

    /* Right-clicks a machine's name and picks an item of its menu */
    const auto pick = [window](const char *name, const char *item) {
        EXPECT_TRUE(clickItem(window, textItem(window->contentItem(), QString::fromUtf8(name)), Qt::RightButton)) << name;
        settle(window);
        const QStringList texts = popupTexts(window);
        EXPECT_EQ(outsideTheirPopup(window), QStringList());
        EXPECT_TRUE(clickMenuItem(window, QString::fromUtf8(item))) << item;
        settle(window);
        return texts;
    };

    const QStringList texts = pick("Second", "Rename");
    for (const char *text : { "Start", "Change hardware…", "Rename", "Duplicate", "Open its folder", "Screenshots", "Remove…" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("b"));
    EXPECT_TRUE(popupTexts(window).contains(QStringLiteral("Rename Second")));
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));

    window->setProperty("view", QStringLiteral("table"));
    settle(window);
    pick("First", "Duplicate");
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("a"));
    EXPECT_EQ(library.asked, QStringList({ "create machine=a" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A machine with only its Hardware page open says so, in its row and its
   detail, and cannot be removed */
TEST_F(QuickUi, LibraryShowsAMachineChangingItsHardware)
{
    QVariantMap changing;
    changing.insert("status", Library::ChangingHardware);

    FakeLibrary library;
    library.add(machine("a", "First", changing));
    library.last = QStringLiteral("a");

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();
    settle(window);

    EXPECT_EQ(shownTexts(window).count(QStringLiteral("Changing hardware")), 2);
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Paused")));
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Off")));

    ASSERT_TRUE(clickItem(window, textItem(window->contentItem(), QStringLiteral("First")), Qt::RightButton));
    settle(window);
    const QQuickItem *remove = findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", QStringLiteral("Remove…")));
    ASSERT_NE(remove, nullptr);
    EXPECT_FALSE(remove->isEnabled());
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));
    QTest::keyClick(window, Qt::Key_Delete);
    settle(window);
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Remove First?")));
    EXPECT_EQ(library.asked, QStringList());
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A running or paused machine offers the machine window's Pause or Resume,
   Ctrl+Alt+Del, Restart and Turn off now, with its keys, in its menu, the
   palette and by the keys; a machine that is off offers none of them */
TEST_F(QuickUi, LibraryControlsARunningMachine)
{
    QVariantMap running;
    running.insert("status", Library::Running);
    QVariantMap paused;
    paused.insert("status", Library::Paused);
    FakeLibrary library;
    library.add(machine("a", "Alpha", running));
    library.add(machine("b", "Beta", paused));
    library.add(machine("c", "Gamma"));
    library.last = QStringLiteral("a");

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();
    settle(window);

    const QStringList power { "Pause", "Resume", "Ctrl+Alt+Del", "Restart", "Turn off now" };
    /* Right-clicks a machine; says which of those its menu offers */
    const auto offered = [window, &power](const char *name) {
        EXPECT_TRUE(clickItem(window, textItem(window->contentItem(), QString::fromUtf8(name)), Qt::RightButton)) << name;
        settle(window);
        QStringList found;
        for (const QString &text : power)
            if (popupTexts(window).contains(text))
                found << text;
        return found;
    };
    const auto pick = [window](const char *item) {
        EXPECT_TRUE(clickMenuItem(window, QString::fromUtf8(item))) << item;
        EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));
    };
    const auto menuItem = [window](const char *text) {
        return findItem(window->contentItem(), itemWith("QQuickMenuItem", "text", QString::fromUtf8(text)));
    };

    EXPECT_EQ(offered("Gamma"), QStringList());
    QTest::keyClick(window, Qt::Key_Escape);
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));

    /* Without the machine window's keys, which work only there */
    EXPECT_EQ(offered("Alpha"), QStringList({ "Pause", "Ctrl+Alt+Del", "Restart", "Turn off now" }));
    for (const char *hint : { "Ctrl Shift P", "Ctrl Shift F12", "Ctrl F12" })
        EXPECT_FALSE(popupTexts(window).contains(QString::fromUtf8(hint))) << hint;
    pick("Pause");

    /* A paused machine takes no keys, as in its window */
    EXPECT_EQ(offered("Beta"), QStringList({ "Resume", "Ctrl+Alt+Del", "Restart", "Turn off now" }));
    ASSERT_NE(menuItem("Ctrl+Alt+Del"), nullptr);
    EXPECT_FALSE(menuItem("Ctrl+Alt+Del")->isEnabled());
    pick("Restart");
    EXPECT_EQ(library.asked, QStringList({ "pauseOrResume a", "restart b" }));
    library.asked.clear();

    /* Turn off now goes to the machine, whose window asks as its own Turn
       off now does; the Library asks nothing */
    offered("Alpha");
    pick("Turn off now");
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Turn Alpha off now?")));
    EXPECT_EQ(library.asked, QStringList({ "turnOff a" }));
    library.asked.clear();

    /* The machine window's keys do nothing here */
    QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    QTest::keyClick(window, Qt::Key_F12, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_F12, Qt::ControlModifier | Qt::ShiftModifier);
    EXPECT_EQ(library.asked, QStringList());

    /* The palette offers those that apply to the machine it acts on */
    const auto search = [window](const char *words) {
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        for (const char *key = words; *key; key++)
            QTest::keyClick(window, *key);
        settle(window);
        const QStringList texts = popupTexts(window);
        QTest::keyClick(window, Qt::Key_Escape);
        EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));
        return texts;
    };
    const QStringList restart = search("restart");
    EXPECT_TRUE(restart.contains(QStringLiteral("Restart")));
    EXPECT_FALSE(restart.contains(QStringLiteral("Ctrl Shift F12")));
    const QStringList beta = search("beta");
    EXPECT_TRUE(beta.contains(QStringLiteral("Resume")));
    EXPECT_FALSE(beta.contains(QStringLiteral("Ctrl+Alt+Del")));
    const QStringList gamma = search("gamma");
    for (const QString &text : power)
        EXPECT_FALSE(gamma.contains(text)) << qPrintable(text);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The table shows the parts in the columns picked, sorted by the column
   whose title was clicked last, the other way round on a second click */
TEST_F(QuickUi, LibraryTableShowsThePartsSortedByAnyColumn)
{
    FakeLibrary library;
    library.add(machine("a", "Alpha", tableValues("Pentium II 450", 128 << 20, 3)));
    library.add(machine("b", "Beta", tableValues("486DX2 66", 16 << 20, 1)));
    library.add(machine("c", "Gamma", tableValues("AMD K6-2 350", 256 << 20, 2)));

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    ASSERT_TRUE(clickIcon(window, QStringLiteral("table")));
    settle(window);
    EXPECT_EQ(window->property("view").toString(), QStringLiteral("table"));

    const QStringList texts = shownTexts(window);
    for (const char *text : { "Name", "Status", "Processor", "Memory", "Graphics", "Sound", "Disk", "Last used", "Alpha", "Off",
                              "Pentium II 450", "128 MB", "S3 Trio64", "Sound Blaster 16", "Yesterday" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(texts.contains(QStringLiteral("i440BX")));

    const QStringList machines { "Alpha", "Beta", "Gamma" };
    EXPECT_EQ(topToBottom(window, machines), QStringList({ "Beta", "Gamma", "Alpha" }));
    for (const auto &[title, order] : std::vector<std::pair<const char *, QStringList>> {
             { "Memory",    { "Beta", "Alpha", "Gamma" } },
             { "Memory",    { "Gamma", "Alpha", "Beta" } },
             { "Processor", { "Beta", "Gamma", "Alpha" } },
    }) {
        ASSERT_TRUE(clickText(window, QString::fromUtf8(title))) << title;
        settle(window);
        EXPECT_EQ(topToBottom(window, machines), order) << title;
    }

    /* Columns come and go from their menu */
    for (const char *column : { "Board", "Sound" }) {
        ASSERT_TRUE(clickText(window, QStringLiteral("Columns")));
        settle(window);
        ASSERT_TRUE(clickMenuItem(window, QString::fromUtf8(column))) << column;
        settle(window);
    }
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("i440BX")));
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Sound Blaster 16")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The table checks machines with the keys and acts on the checked ones:
   Start all starts those that are off, and only machines that are off can
   be removed. Clicking an action leaves the keys with the table. */
TEST_F(QuickUi, LibraryTableActsOnTheCheckedMachines)
{
    QVariantMap running = tableValues("Pentium MMX 200", 64 << 20, 2);
    running.insert("status", Library::Running);

    FakeLibrary library;
    library.add(machine("a", "Alpha", tableValues("Pentium II 450", 128 << 20, 1)));
    library.add(machine("b", "Beta", running));
    library.add(machine("c", "Gamma", tableValues("486DX2 66", 16 << 20, 3)));
    library.last = QStringLiteral("a");

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->setProperty("view", QStringLiteral("table"));
    window->requestActivate();
    settle(window);

    const QString trash = QStringLiteral("Their folders, with their disks and screenshots, go to the %1.").arg(SystemWords::trash());
    const auto    press = [window](Qt::Key key, Qt::KeyboardModifiers modifiers = {}) {
        QTest::keyClick(window, key, modifiers);
        settle(window);
        return shownTexts(window);
    };

    EXPECT_TRUE(press(Qt::Key_A, Qt::ControlModifier).contains(QStringLiteral("3 selected")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Start all")));
    EXPECT_EQ(library.asked, QStringList({ "start a", "start c" }));
    ASSERT_TRUE(clickText(window, QStringLiteral("Remove…")));
    settle(window);
    EXPECT_FALSE(shownTexts(window).contains(trash));
    EXPECT_FALSE(press(Qt::Key_Escape).contains(QStringLiteral("3 selected")));

    /* Shift with the arrows checks the rows from where it started; a check
       made otherwise starts the next range from the keys' row */
    press(Qt::Key_Down);
    EXPECT_TRUE(press(Qt::Key_Up, Qt::ShiftModifier).contains(QStringLiteral("2 selected")));
    EXPECT_TRUE(press(Qt::Key_Down, Qt::ShiftModifier).contains(QStringLiteral("1 selected")));
    EXPECT_TRUE(press(Qt::Key_Up, Qt::ShiftModifier).contains(QStringLiteral("2 selected")));
    EXPECT_TRUE(press(Qt::Key_Space).contains(QStringLiteral("1 selected")));
    EXPECT_TRUE(press(Qt::Key_Down, Qt::ShiftModifier).contains(QStringLiteral("2 selected")));
    press(Qt::Key_Escape);

    /* A click on a row's box makes it the keys' row */
    const auto isCheckBox = [](const QQuickItem *item) { return item->inherits("QQuickCheckBox"); };
    ASSERT_TRUE(clickItem(window, findNear(textItem(window->contentItem(), QStringLiteral("Gamma")), isCheckBox)));
    EXPECT_TRUE(press(Qt::Key_Up, Qt::ShiftModifier).contains(QStringLiteral("2 selected")));
    press(Qt::Key_Escape);

    /* Space checks the row the keys are on */
    press(Qt::Key_Up);
    press(Qt::Key_Space);
    press(Qt::Key_Down);
    press(Qt::Key_Down);
    EXPECT_TRUE(press(Qt::Key_Space).contains(QStringLiteral("2 selected")));
    library.asked.clear();
    ASSERT_TRUE(clickText(window, QStringLiteral("Duplicate")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Remove…")));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(trash));
    ASSERT_TRUE(clickText(window, QStringLiteral("Remove")));
    EXPECT_EQ(library.asked, QStringList({ "create machine=a", "create machine=c", "remove a", "remove c" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Showing only the running machines holds in both views */
TEST_F(QuickUi, LibraryKeepsTheRunningFilterAcrossViews)
{
    QVariantMap running = tableValues("Pentium MMX 200", 64 << 20, 2);
    running.insert("status", Library::Running);

    FakeLibrary library;
    library.add(machine("a", "Alpha", tableValues("Pentium II 450", 128 << 20, 1)));
    library.add(machine("b", "Beta", running));

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);

    /* Picks a filter or a view and says which machines show */
    const auto pick = [window](const auto &click) {
        EXPECT_TRUE(click());
        settle(window);
        QStringList shown;
        for (const char *name : { "Alpha", "Beta" })
            if (shownTexts(window).contains(QString::fromUtf8(name)))
                shown << QString::fromUtf8(name);
        return shown;
    };
    const auto text = [window](const char *text) { return [=] { return clickText(window, QString::fromUtf8(text)); }; };
    const auto icon = [window](const char *name) { return [=] { return clickIcon(window, QString::fromUtf8(name)); }; };

    EXPECT_EQ(pick(text("Running")), QStringList({ "Beta" }));
    EXPECT_EQ(pick(icon("table")), QStringList({ "Beta" }));
    EXPECT_EQ(pick(text("All")), QStringList({ "Alpha", "Beta" }));
    EXPECT_EQ(pick(text("Running")), QStringList({ "Beta" }));
    EXPECT_EQ(pick(icon("list")), QStringList({ "Beta" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The palette finds machines, what to do with one and new machines by the
   words typed, and runs the row the keys are on. While it is open the
   window's keys wait. */
/* Tools, Preferences shows them in place of the machines; the way back, or
   Esc, shows the machines again */
TEST_F(QuickUi, LibraryShowsPreferencesInItsPlace)
{
    FakeLibrary library;
    library.add(machine("a", "First"));

    bool       paused = false;
    Preference pause;
    pause.key     = QStringLiteral("pause");
    pause.section = QStringLiteral("start");
    pause.kind    = Preference::Toggle;
    pause.label   = "Pause machines in the background";
    pause.read    = [&paused] { return paused; };
    pause.write   = [&paused](const QVariant &value) { paused = value.toBool(); };
    const QList<AppPreferences::Section> sections {
        { QStringLiteral("start"), "Starting and closing" }
    };
    AppPreferences preferences(sections, { pause });

    QQmlEngine engine;
    const auto object = create(engine, "LibraryWindow {}\n",
                               {
                                   { "library",     QVariant::fromValue<QObject *>(&library)     },
                                   { "romSet",      QVariant::fromValue<QObject *>(&readyRoms)   },
                                   { "preferences", QVariant::fromValue<QObject *>(&preferences) },
    });
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();
    settle(window);

    ASSERT_TRUE(pickMenuLine(window, QStringLiteral("Tools"), QStringLiteral("Preferences…")));
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));
    QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("Pause machines in the background")));
    EXPECT_FALSE(texts.contains(QStringLiteral("First")));

    ASSERT_TRUE(clickText(window, QStringLiteral("Library")));
    settle(window);
    texts = shownTexts(window);
    EXPECT_TRUE(texts.contains(QStringLiteral("First")));
    EXPECT_FALSE(texts.contains(QStringLiteral("Pause machines in the background")));

    QTest::keyClick(window, Qt::Key_Comma, Qt::ControlModifier);
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Pause machines in the background")));
    QTest::keyClick(window, Qt::Key_Escape);
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("First")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A newer version a check found shows in the library's foot, with its
   notes a click away; About is in the Help menu, and Documentation is not
   while the build names none */
TEST_F(QuickUi, LibraryTellsOfANewerVersion)
{
    FakeLibrary library;
    library.add(machine("a", "First"));
    AboutInfo   about({ QStringLiteral("Beigebox"), QStringLiteral("1.0") });
    FakeUpdates updates;
    updates.setState(Updates::Available, QStringLiteral("1.1"), QStringLiteral("* Faster floppy drives"));

    QQmlEngine engine;
    const auto object = create(engine, "LibraryWindow {}\n",
                               {
                                   { "library",     QVariant::fromValue<QObject *>(&library)   },
                                   { "romSet",      QVariant::fromValue<QObject *>(&readyRoms) },
                                   { "productName", QStringLiteral("Beigebox")                 },
                                   { "about",       QVariant::fromValue<QObject *>(&about)     },
                                   { "updates",     QVariant::fromValue<QObject *>(&updates)   },
    });
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();
    settle(window);

    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Beigebox 1.1 is out")));
    ASSERT_TRUE(clickText(window, QStringLiteral("See what's new")));
    settle(window);
    EXPECT_TRUE(popupTexts(window).contains(QStringLiteral("* Faster floppy drives")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Skip this version")));
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000));
    EXPECT_EQ(updates.skips, 1);
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Beigebox 1.1 is out")));

    const QStringList help = menuTexts(window, QStringLiteral("Help"));
    EXPECT_FALSE(help.contains(QStringLiteral("Documentation")));
    EXPECT_TRUE(help.contains(QStringLiteral("Check for updates…")));
    ASSERT_TRUE(pickMenuLine(window, QStringLiteral("Help"), QStringLiteral("About Beigebox")));
    settle(window);
    EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).contains(QStringLiteral("Old PCs, running on this one.")); }, 2000));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

TEST_F(QuickUi, CommandPaletteRunsWhatTheSearchFinds)
{
    FakeLibrary library;
    library.add(machine("a", "Windows 98 SE gaming", tableValues("Pentium III 600", 256 << 20, 2)));
    library.add(machine("b", "Windows XP", tableValues("Pentium III 800", 512 << 20, 1)));
    library.addSetup(setup("win98", "Windows 98 with 3D", 1999));
    library.last = QStringLiteral("b");

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();

    /* Opens the palette and types a search; says what the palette shows */
    const auto search = [window](const char *words) {
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        for (const char *key = words; *key; key++)
            QTest::keyClick(window, *key);
        settle(window);
        return popupTexts(window);
    };
    /* Presses a key in the palette; says whether it is still open */
    const auto press = [window](Qt::Key key, Qt::KeyboardModifiers modifiers = {}) {
        QTest::keyClick(window, key, modifiers);
        settle(window);
        return !popupTexts(window).isEmpty();
    };
    /* Presses a key that closes the palette; says whether it faded out */
    const auto pressToClose = [window](Qt::Key key) {
        QTest::keyClick(window, key);
        return QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000);
    };

    const QStringList texts = search("98");
    for (const char *text : { "Machines", "Windows 98 SE gaming", "Start", "Do something with Windows 98 SE gaming", "Change hardware…",
                              "Duplicate", "Open its folder", "Remove…", "New machine", "New machine from the setup \"Windows 98 with 3D\"" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(texts.contains(QStringLiteral("Windows XP")));
    EXPECT_EQ(overflowing(window->contentItem()), QStringList());
    EXPECT_EQ(outsideTheirPopup(window), QStringList());
    EXPECT_TRUE(press(Qt::Key_D, Qt::ControlModifier));
    EXPECT_TRUE(pressToClose(Qt::Key_Return));
    EXPECT_EQ(library.asked, QStringList({ "start a" }));

    /* With no machine found, the commands are the picked machine's */
    search("dup");
    EXPECT_TRUE(pressToClose(Qt::Key_Return));
    search("98 gaming");
    /* Past Show in the Library, to Change hardware… */
    EXPECT_TRUE(press(Qt::Key_Down));
    EXPECT_TRUE(press(Qt::Key_Down));
    EXPECT_TRUE(pressToClose(Qt::Key_Return));
    EXPECT_EQ(library.asked, QStringList({ "start a", "create machine=b", "editHardware a" }));

    /* A setup's row opens the new machine on it */
    search("setup 3d");
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).contains(QStringLiteral("Ready-made")); }, 2000));
    EXPECT_TRUE(fieldTexts(overlayOf(window)).contains(QStringLiteral("Windows 98 with 3D")));
    EXPECT_TRUE(pressToClose(Qt::Key_Escape));

    EXPECT_TRUE(search("nothing like it").contains(QStringLiteral("Nothing matches \"nothing like it\"")));
    EXPECT_TRUE(pressToClose(Qt::Key_Escape));

    /* The field in the top bar opens it too */
    ASSERT_TRUE(clickText(window, QStringLiteral("Search machines, parts and commands")));
    settle(window);
    EXPECT_TRUE(popupTexts(window).contains(QStringLiteral("Do something with Windows XP")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* The new machine starts from the suggested setup, named after what it
   starts from until the user names it, and makes it the way picked: from a
   setup, as a copy, empty or from a folder */
TEST_F(QuickUi, NewMachineMakesWhatItShows)
{
    FakeLibrary library;
    library.add(machine("a", "First"));
    library.addSetup(setup("pc", "The first PC", 1981));
    library.addSetup(setup("win98", "Windows 98 with 3D", 1999, true));

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();

    /* Opens it with a click on a text in the window; says whether it opened */
    const auto openWith = [window](const QString &text) {
        return clickText(window, text) && QTest::qWaitFor([window] { return popupTexts(window).contains(QStringLiteral("Ready-made")); }, 2000);
    };
    const auto closed = [window] { return QTest::qWaitFor([window] { return popupTexts(window).isEmpty(); }, 2000); };
    const auto name   = [window] { return fieldTexts(overlayOf(window)); };
    /* Clicks a text in the popups */
    const auto click = [window](const QString &text) { return clickItem(window, textItem(overlayOf(window), text)); };

    ASSERT_TRUE(openWith(QStringLiteral("New machine")));
    EXPECT_EQ(name(), QStringList({ "Windows 98 with 3D" }));
    for (const char *text : { "1981", "1999", "What you get", "Board", "Windows 98 with 3D board", "64 MB", "ROMs present", "Change hardware…",
                              "Create and start" })
        EXPECT_TRUE(popupTexts(window).contains(QString::fromUtf8(text))) << text;
    EXPECT_EQ(overflowing(window->contentItem()), QStringList());
    EXPECT_EQ(outsideTheirPopup(window), QStringList());

    /* The name follows the pick, until one is typed */
    QTest::keyClick(window, Qt::Key_Up);
    EXPECT_EQ(name(), QStringList({ "The first PC" }));
    ASSERT_TRUE(clickItem(window, findItem(overlayOf(window), [](const QQuickItem *item) { return item->inherits("QQuickTextInput"); })));
    QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
    for (const QChar character : QStringLiteral("Office PC"))
        QTest::keyClick(window, character.toLatin1());
    ASSERT_TRUE(click(QStringLiteral("1999")));
    EXPECT_EQ(name(), QStringList({ "Office PC" }));
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_TRUE(closed());
    EXPECT_EQ(library.asked, QStringList({ "create name=Office PC setup=win98" }));
    library.add(machine("m", "Office PC"));
    emit library.added(QStringLiteral("m"));
    EXPECT_EQ(library.asked, QStringList({ "create name=Office PC setup=win98", "start m" }));
    library.asked.clear();

    /* A copy is named after the machine */
    ASSERT_TRUE(openWith(QStringLiteral("New machine")));
    ASSERT_TRUE(click(QStringLiteral("Copy a machine")));
    settle(window);
    EXPECT_EQ(name(), QStringList({ "Office PC copy" }));
    ASSERT_TRUE(click(QStringLiteral("First")));
    EXPECT_EQ(name(), QStringList({ "First copy" }));
    ASSERT_TRUE(click(QStringLiteral("Change hardware…")));
    EXPECT_TRUE(closed());

    /* An empty machine is made in its hardware */
    QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).contains(QStringLiteral("Ready-made")); }, 2000));
    ASSERT_TRUE(click(QStringLiteral("Empty")));
    settle(window);
    EXPECT_EQ(name(), QStringList({ "New machine" }));
    ASSERT_TRUE(click(QStringLiteral("Change hardware…")));
    EXPECT_TRUE(closed());

    ASSERT_TRUE(openWith(QStringLiteral("New machine")));
    ASSERT_TRUE(click(QStringLiteral("Bring in a folder")));
    settle(window);
    EXPECT_EQ(name(), QStringList());
    ASSERT_TRUE(click(QStringLiteral("Choose a folder…")));
    /* It gives way to the system's dialog for the folder */
    EXPECT_TRUE(QTest::qWaitFor([window] { return !popupTexts(window).contains(QStringLiteral("Bring in a folder")); }, 2000));
    EXPECT_EQ(library.asked, QStringList({ "customise machine=a name=First copy", "customise name=New machine" }));
    ASSERT_TRUE(pickPath(window, "importPicker", QStringLiteral("/old/machines")));

    EXPECT_EQ(library.asked, QStringList({ "customise machine=a name=First copy", "customise name=New machine", "importMachines /old/machines" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* With no machines the window offers the setups, the suggested one picked,
   while the ROM set comes; the library's panes and keys wait */
TEST_F(QuickUi, FirstRunOffersSetupsWhileTheRomSetComes)
{
    FakeLibrary library;
    library.addSetup(setup("pc", "The first PC", 1981));
    library.addSetup(setup("win98", "Windows 98 with 3D", 1999, true));
    FakeRomSet roms(RomSet::Getting);
    roms.setProgress(0.62);

    QQmlEngine engine;
    const auto object = openLibrary(engine, library, &roms);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);

    const QStringList texts = shownTexts(window);
    for (const char *text : { "Getting the ROM set", "The firmware every emulated machine needs. 62% done.", "Pick a computer to start with",
                              "The first PC", "1981", "The first PC spec", "Windows 98 with 3D", "1999",
                              "You need your own win98. Give it under Install disc and the machine starts from it. The machine starts as soon as the ROM set is ready.", "Create and start",
                              "Change hardware…", "Bring in machines from 86Box or a folder…", "Start with an empty machine" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(texts.contains(QStringLiteral("Duplicate")));
    EXPECT_EQ(overflowing(window->contentItem()), QStringList());

    /* A size not yet known shows what has come */
    const QLocale previousLocale = Format::locale();
    Format::setLocale(QLocale(QLocale::English, QLocale::UnitedKingdom));
    roms.setProgress(-1, 38 * 1024 * 1024);
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("The firmware every emulated machine needs. 38.0 MB so far.")));
    Format::setLocale(previousLocale);

    ASSERT_TRUE(clickText(window, QStringLiteral("The first PC")));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("You need your own pc. Give it under Install disc and the machine starts from it. The machine starts as soon as the ROM set is ready.")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Change hardware…")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Start with an empty machine")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Bring in machines from 86Box or a folder…")));
    ASSERT_TRUE(pickPath(window, "importPicker", QStringLiteral("/old/machines")));
    EXPECT_EQ(library.asked, QStringList({ "customise setup=pc", "customise", "importMachines /old/machines" }));
    EXPECT_EQ(roms.asked, QStringList());
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* First run and New machine's ready-made page take an install disc, by
   its picker: the machine is made with it in its drive and starts from it */
TEST_F(QuickUi, AnInstallDiscGoesInTheNewMachine)
{
    FakeLibrary library;
    library.addSetup(setup("win98", "Windows 98 with 3D", 1999, true));

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);

    for (const char *text : { "Install disc", "Drop a CD or floppy image here", "Optional. You can insert one later.", "Insert an image…" })
        EXPECT_TRUE(shownTexts(window).contains(QString::fromUtf8(text))) << text;
    ASSERT_TRUE(clickText(window, QStringLiteral("Insert an image…")));
    ASSERT_TRUE(pickPath(window, "discPicker", QStringLiteral("/discs/win98.iso")));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("win98.iso")));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("You need your own win98. The machine starts from win98.iso.")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Create and start")));
    EXPECT_EQ(library.asked, QStringList({ "create disc=file:///discs/win98.iso setup=win98" }));
    library.asked.clear();

    /* New machine's ready-made page, once there are machines */
    library.add(machine("a", "First"));
    settle(window);
    QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).contains(QStringLiteral("Install disc")); }, 2000));
    ASSERT_TRUE(clickItem(window, textItem(overlayOf(window), QStringLiteral("Insert an image…"))));
    ASSERT_TRUE(pickPath(window, "discPicker", QStringLiteral("/disks/boot.img")));
    settle(window);
    EXPECT_TRUE(popupTexts(window).contains(QStringLiteral("boot.img")));
    ASSERT_TRUE(clickItem(window, textItem(overlayOf(window), QStringLiteral("Create and start"))));
    EXPECT_EQ(library.asked, QStringList({ "create disc=file:///disks/boot.img name=Windows 98 with 3D setup=win98" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* From settings text, the last way, makes a machine from the text of an
   86box.cfg, pasted or loaded from a file: What you get fills once the text
   is understood, and until then the page says why and nothing is made */
TEST_F(QuickUi, NewMachineFromSettingsText)
{
    FakeLibrary library;
    library.add(machine("a", "First"));
    library.addSetup(setup("win98", "Windows 98 with 3D", 1999, true));

    QQmlEngine engine;
    const auto object = openLibrary(engine, library);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    window->requestActivate();

    QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
    ASSERT_TRUE(QTest::qWaitFor([window] { return popupTexts(window).contains(QStringLiteral("Ready-made")); }, 2000));
    const QStringList ways = popupTexts(window);
    EXPECT_EQ(ways.indexOf(QStringLiteral("From settings text")), ways.indexOf(QStringLiteral("Empty")) + 1);
    ASSERT_TRUE(clickItem(window, textItem(overlayOf(window), QStringLiteral("From settings text"))));
    settle(window);
    EXPECT_TRUE(popupTexts(window).contains(QStringLiteral("Paste the text of an 86box.cfg here")));

    QQuickItem *box = findItem(overlayOf(window), [](const QQuickItem *item) { return item->inherits("QQuickTextEdit"); });
    ASSERT_NE(box, nullptr);
    box->setProperty("text", QStringLiteral("Hi all, this is the machine I use"));
    settle(window);
    QQuickItem *verdict = textItem(overlayOf(window), QStringLiteral("This isn't the text of an 86box.cfg. It needs section lines such as [Machine]."));
    ASSERT_NE(verdict, nullptr);
    EXPECT_FALSE(verdict->property("truncated").toBool());
    EXPECT_FALSE(popupTexts(window).contains(QStringLiteral("From text board")));
    ASSERT_TRUE(clickItem(window, textItem(overlayOf(window), QStringLiteral("Create and start"))));
    EXPECT_EQ(library.asked, QStringList());

    ASSERT_TRUE(clickItem(window, textItem(overlayOf(window), QStringLiteral("Load a file…"))));
    ASSERT_TRUE(pickPath(window, "settingsPicker", QStringLiteral("/old/86box.cfg")));
    settle(window);
    /* The text shows: a text edit draws only the lines inside its height */
    EXPECT_GE(box->height(), box->property("contentHeight").toReal());
    EXPECT_GT(box->property("contentHeight").toReal(), 0);
    for (const char *text : { "Understood: the settings of one machine", "What you get", "From text board", "Install disc" })
        EXPECT_TRUE(popupTexts(window).contains(QString::fromUtf8(text))) << text << ": " << qPrintable(popupTexts(window).join(" | "));
    ASSERT_TRUE(clickItem(window, textItem(overlayOf(window), QStringLiteral("Create and start"))));
    EXPECT_EQ(library.asked, QStringList({ "create name=New machine settings=[Machine]\n; /old/86box.cfg" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Create and start makes the machine, shows it in the library, and starts it
   once the ROM set is ready */
TEST_F(QuickUi, CreateAndStartWaitsForTheRomSet)
{
    FakeLibrary library;
    library.addSetup(setup("win98", "Windows 98 with 3D", 1999, true));
    FakeRomSet roms(RomSet::Getting);

    QQmlEngine engine;
    const auto object = openLibrary(engine, library, &roms);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);

    ASSERT_TRUE(clickText(window, QStringLiteral("Create and start")));
    EXPECT_EQ(library.asked, QStringList({ "create setup=win98" }));

    library.add(machine("m", "Windows 98 with 3D"));
    emit library.added(QStringLiteral("m"));
    settle(window);
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("m"));
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Pick a computer to start with")));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Getting the ROM set")));
    EXPECT_EQ(library.asked, QStringList({ "create setup=win98" }));

    roms.setState(RomSet::Ready);
    settle(window);
    EXPECT_EQ(library.asked, QStringList({ "create setup=win98", "start m" }));
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Getting the ROM set")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A missing ROM set is fetched as the window opens; a failure says why and
   offers another try or the user's own folder */
TEST_F(QuickUi, MissingRomSetIsFetchedAndAFailureOffersAnotherTry)
{
    FakeLibrary library;
    library.add(machine("a", "First"));
    FakeRomSet roms(RomSet::Missing);

    QQmlEngine engine;
    const auto object = openLibrary(engine, library, &roms);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    EXPECT_EQ(roms.asked, QStringList({ "get" }));

    roms.setState(RomSet::Failed, QStringLiteral("Could not download the ROM set: Host not found"));
    settle(window);
    const QStringList texts = shownTexts(window);
    for (const char *text : { "Could not get the ROM set", "Could not download the ROM set: Host not found", "Try again", "First" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_EQ(overflowing(window->contentItem()), QStringList());

    ASSERT_TRUE(clickText(window, QStringLiteral("Try again")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Use a folder I already have…")));
    EXPECT_EQ(roms.asked, QStringList({ "get", "get" }));
    ASSERT_TRUE(pickPath(window, "romFolderPicker", QStringLiteral("/my/roms")));
    EXPECT_EQ(roms.asked, QStringList({ "get", "get", "useFolder /my/roms" }));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* A drawing in SVG shows at the size of the box, like a screenshot */
TEST_F(QuickUi, ScreenPictureShowsDrawings)
{
    QTemporaryDir folder;
    QFile         drawing(folder.filePath(QStringLiteral("screen.svg")));
    ASSERT_TRUE(drawing.open(QIODevice::WriteOnly));
    drawing.write(R"(<svg xmlns="http://www.w3.org/2000/svg" width="40" height="30"><rect width="40" height="30" fill="#ff0000"/></svg>)");
    drawing.close();

    QQmlEngine        engine;
    const QVariantMap properties {
        { "source", QUrl::fromLocalFile(drawing.fileName()) }
    };
    const auto object = create(engine, "Window { property alias source: picture.source; width: 160; height: 120; visible: true\n"
                                       "    ScreenPicture { id: picture; anchors.fill: parent } }\n",
                               properties);
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    settle(window);

    const QImage shown = window->grabWindow();
    EXPECT_EQ(shown.pixelColor(shown.width() / 2, shown.height() / 2), QColor(Qt::red));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* Every setup has its configuration and its picture, and each picture draws
   from the resources */
TEST_F(QuickUi, EverySetupPictureDrawsFromTheResources)
{
    const QDir setups(QStringLiteral(QT_UI_SOURCE_DIR "/setups"));
    const auto names = [&setups](const QString &suffix) {
        return setups.entryList({ QStringLiteral("*") + suffix }).replaceInStrings(suffix, QString());
    };
    const QStringList pictures = setups.entryList({ QStringLiteral("*.svg") });
    ASSERT_FALSE(pictures.isEmpty());
    EXPECT_EQ(names(QStringLiteral(".cfg")), names(QStringLiteral(".svg")));

    QQmlEngine engine;
    const auto object = create(engine, "Window { property alias source: picture.source; width: 96; height: 72; visible: true\n"
                                       "    ScreenPicture { id: picture; anchors.fill: parent } }\n");
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);

    for (const QString &name : pictures) {
        window->setProperty("source", QUrl(QStringLiteral("qrc:/setups/") + name));
        settle(window);
        const QImage shown = window->grabWindow();
        bool         drawn = false;
        for (int y = 0; (y < shown.height()) && !drawn; y++)
            for (int x = 0; (x < shown.width()) && !drawn; x++)
                drawn = shown.pixelColor(x, y).lightness() > 60;
        EXPECT_TRUE(drawn) << qPrintable(name);
    }
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join('\n'));
}

/* English needs its own forms of a plural the source writes as "(s)", such as
   "%n disk(s)": the English translations hold them, for every such text in
   the Qt UI */
TEST(Translations, EveryPluralHasItsEnglishForms)
{
    const QDir source(QStringLiteral(QT_UI_SOURCE_DIR));

    /* Every match of a pattern's first group in the files of a folder */
    auto collect = [](const QDir &folder, const QStringList &filters, const QRegularExpression &pattern) {
        QStringList found;
        for (const QString &name : folder.entryList(filters, QDir::Files)) {
            QFile file(folder.filePath(name));
            EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << qPrintable(name);
            for (auto match = pattern.globalMatch(QString::fromUtf8(file.readAll())); match.hasNext();)
                found << match.next().captured(1);
        }
        return found;
    };

    const QRegularExpression plural(QStringLiteral(R"re(\b(?:qsTr|tr)\("((?:[^"\\]|\\.)*%n(?:[^"\\]|\\.)*\(s\)(?:[^"\\]|\\.)*)")re"));
    QStringList              texts = collect(source, { QStringLiteral("*.cpp") }, plural);
    /* The module and the windows in its folders */
    for (const char *folder : { "quick", "quick/preferences", "quick/tools" })
        texts += collect(QDir(source.filePath(QLatin1String(folder))), { QStringLiteral("*.cpp"), QStringLiteral("*.qml") }, plural);
    EXPECT_FALSE(texts.isEmpty());

    const QRegularExpression msgid(QStringLiteral(R"re(^msgid "(.*)"$)re"), QRegularExpression::MultilineOption);
    for (const char *language : { "en-US", "en-GB" }) {
        const QStringList ids = collect(QDir(source.filePath(QStringLiteral("languages"))), { QLatin1String(language) + QStringLiteral(".po") }, msgid);
        EXPECT_FALSE(ids.isEmpty()) << language;
        for (const QString &text : texts)
            EXPECT_TRUE(ids.contains(text)) << language << ": " << qPrintable(text);
    }
}

/* A text that leads on, such as "Choose…", ends in the one ellipsis
   character, never three full stops, in the Qt Quick UI's files */
TEST(Translations, EveryEllipsisIsOneCharacter)
{
    const QDir               source(QStringLiteral(QT_UI_SOURCE_DIR));
    const QRegularExpression dots(QStringLiteral(R"re("((?:[^"\\\n]|\\.)*\.\.\.(?:[^"\\\n]|\\.)*)")re"));
    const auto               check = [&dots](const QDir &folder, const QStringList &filters) {
        int files = 0;
        for (const QString &name : folder.entryList(filters, QDir::Files)) {
            QFile file(folder.filePath(name));
            EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << qPrintable(name);
            for (auto match = dots.globalMatch(QString::fromUtf8(file.readAll())); match.hasNext();)
                ADD_FAILURE() << qPrintable(name) << ": " << qPrintable(match.next().captured(1));
            files++;
        }
        return files;
    };

    int files = check(source, { QStringLiteral("qt_quick*.cpp"), QStringLiteral("qt_preferences_table.cpp"), QStringLiteral("qt_about_updates.cpp"), QStringLiteral("qt_tools_*.cpp"), QStringLiteral("qt_vmmanager_library.cpp"), QStringLiteral("qt_hardware_*.cpp") });
    for (const char *folder : { "quick", "quick/preferences", "quick/tools", "quick/hardware", "quick/machine" })
        files += check(QDir(source.filePath(QLatin1String(folder))), { QStringLiteral("*.cpp"), QStringLiteral("*.qml"), QStringLiteral("*.js") });
    EXPECT_GT(files, 50);
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
