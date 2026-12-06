/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of Beigebox.Ui, the Qt Quick UI: its theme, controls
 *          and windows.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_quick_appearance.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_format.hpp"
#include "qt_quick_icon.hpp"
#include "qt_quick_library.hpp"
#include "qt_quick_modelrow.hpp"
#include "qt_quick_romset.hpp"
#include "qt_quick_sortfiltermodel.hpp"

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
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTest>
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

/* A ROM set in memory: the test says how it stands, and sees what was asked */
class FakeRomSet final : public RomSet {
public:
    explicit FakeRomSet(State state = Ready) { setState(state); }

    using RomSet::setProgress;
    using RomSet::setState;

    void get() override { asked << QStringLiteral("get"); }
    void useFolder() override { asked << QStringLiteral("useFolder"); }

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

/* Machines for the Library window, in memory, and the actions asked of them */
class FakeLibrary final : public Library {
public:
    FakeLibrary()
    {
        rows.setItemRoleNames(Library::roleNames());
        setupRows.setItemRoleNames(Library::setupRoleNames());
    }

    /* Adds a machine, its roles by their QML names */
    void add(const QVariantMap &machine) { append(rows, machine); }
    /* Adds a ready-made setup, its roles by their QML names */
    void addSetup(const QVariantMap &setup) { append(setupRows, setup); }

    QAbstractItemModel *machines() const override { return const_cast<QStandardItemModel *>(&rows); }
    QAbstractItemModel *setups() const override { return const_cast<QStandardItemModel *>(&setupRows); }
    bool                searching() const override { return false; }
    bool                removesToTrash() const override { return true; }
    QString             lastSelectedId() const override { return last; }
    void                setLastSelectedId(const QString &id) override
    {
        if (id != last) {
            last = id;
            emit lastSelectedIdChanged();
        }
    }

    void start(const QString &id) override { asked << "start " + id; }
    void editHardware(const QString &id) override { asked << "editHardware " + id; }
    void duplicate(const QString &id) override { asked << "duplicate " + id; }
    void remove(const QString &id) override { asked << "remove " + id; }
    void openFolder(const QString &id) override { asked << "openFolder " + id; }
    void openScreenshots(const QString &id) override { asked << "openScreenshots " + id; }
    void newMachine() override { asked << QStringLiteral("newMachine"); }
    void importMachines() override { asked << QStringLiteral("importMachines"); }
    void createFrom(const QString &setupId, bool customise) override { asked << (customise ? "customise " : "createFrom ") + setupId; }

    QStringList asked;
    QString     last;

private:
    static void append(QStandardItemModel &model, const QVariantMap &values)
    {
        auto *row = new QStandardItem;
        for (auto it = values.constBegin(); it != values.constEnd(); ++it)
            row->setData(it.value(), model.roleNames().key(it.key().toUtf8()));
        model.appendRow(row);
    }

    QStandardItemModel rows;
    QStandardItemModel setupRows;
};

/* A ready-made setup as the Library gives it */
QVariantMap
setup(const QString &id, const QString &name, int year, bool suggested = false)
{
    return {
        { "id",        id                                              },
        { "name",      name                                            },
        { "year",      year                                            },
        { "spec",      name + " spec"                                  },
        { "note",      QStringLiteral("You need your own %1.").arg(id) },
        { "suggested", suggested                                       },
    };
}

/* A machine as the Library gives it */
QVariantMap
machine(const QString &id, const QString &name, const QVariantMap &more = {})
{
    const QVariantMap board {
        { "name",   "Board"         },
        { "value",  name + " board" },
        { "detail", "i440BX"        }
    };
    const QVariantMap memory {
        { "name",  "Memory" },
        { "value", "128 MB" }
    };
    const QVariantMap graphics {
        { "name",   "Graphics"                                                       },
        { "value",  "Cirrus Logic GD5446, 3Dfx Voodoo Graphics, IBM 8514/A Graphics" },
        { "detail", "PCI"                                                            },
    };
    const QVariantMap disk {
        { "kind",   "hdd"       },
        { "name",   "Hard disk" },
        { "image",  "c.img"     },
        { "detail", "2.0 GB"    }
    };
    const QVariantMap rom {
        { "ok",   true                },
        { "text", "Board ROM present" }
    };

    QVariantMap machine {
        { "id",          id                                       },
        { "name",        name                                     },
        { "status",      Library::Off                             },
        { "lastUsed",    QDateTime()                              },
        { "spec",        "Pentium II 450 MHz · 128 MB"           },
        { "problem",     QString()                                },
        { "notice",      QString()                                },
        { "screenshots", 0                                        },
        { "hardware",    QVariantList { board, memory, graphics } },
        { "drives",      QVariantList { disk }                    },
        { "checks",      QVariantList { rom }                     },
    };
    machine.insert(more);
    return machine;
}

/* The texts an item and the items in it show: those of the visible text
   items with room to show them. Walks the visual tree, as a Repeater's items
   are no QObject children. */
QStringList
shownTexts(QQuickItem *item)
{
    QStringList texts;
    if (!item->isVisible())
        return texts;
    if (item->inherits("QQuickText") && (item->width() > 0) && (item->height() > 0))
        texts << item->property("text").toString();
    for (QQuickItem *child : item->childItems())
        texts << shownTexts(child);
    return texts;
}

QStringList
shownTexts(QQuickWindow *window)
{
    return shownTexts(window->contentItem());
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

/* The visible text item showing text, or null */
QQuickItem *
textItem(QQuickItem *item, const QString &text)
{
    if (!item->isVisible())
        return nullptr;
    if (item->inherits("QQuickText") && (item->property("text").toString() == text))
        return item;
    for (QQuickItem *child : item->childItems())
        if (QQuickItem *found = textItem(child, text))
            return found;
    return nullptr;
}

/* Clicks the middle of the text, as on the button or link that shows it */
bool
clickText(QQuickWindow *window, const QString &text)
{
    QQuickItem *item = textItem(window->contentItem(), text);
    if (!item)
        return false;
    QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
    return true;
}

/* Lets a window lay itself out and draw */
void
settle(QQuickWindow *window)
{
    QCoreApplication::processEvents();
    window->grabWindow();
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
    for (const char *text : { "First", "Yesterday", "Second", "ROM missing", "Board ROM present", "Second board", "i440BX", "128 MB", "Hard disk",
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
    QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_Return);
    EXPECT_EQ(library.asked, QStringList({ "duplicate a", "editHardware a", "newMachine", "start a" }));

    QTest::keyClick(window, Qt::Key_Delete);
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Remove First?")));
    EXPECT_FALSE(library.asked.contains(QStringLiteral("remove a")));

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
                              "You need your own win98. The machine starts as soon as the ROM set is ready.", "Create and start",
                              "Customise first…", "Bring in machines from 86Box or a folder…", "Start with an empty machine" })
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
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("You need your own pc. The machine starts as soon as the ROM set is ready.")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Customise first…")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Start with an empty machine")));
    ASSERT_TRUE(clickText(window, QStringLiteral("Bring in machines from 86Box or a folder…")));
    EXPECT_EQ(library.asked, QStringList({ "customise pc", "newMachine", "importMachines" }));
    EXPECT_EQ(roms.asked, QStringList());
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
    EXPECT_EQ(library.asked, QStringList({ "createFrom win98" }));

    library.add(machine("m", "Windows 98 with 3D"));
    emit library.added(QStringLiteral("m"));
    settle(window);
    EXPECT_EQ(window->property("selectedId").toString(), QStringLiteral("m"));
    EXPECT_FALSE(shownTexts(window).contains(QStringLiteral("Pick a computer to start with")));
    EXPECT_TRUE(shownTexts(window).contains(QStringLiteral("Getting the ROM set")));
    EXPECT_EQ(library.asked, QStringList({ "createFrom win98" }));

    roms.setState(RomSet::Ready);
    settle(window);
    EXPECT_EQ(library.asked, QStringList({ "createFrom win98", "start m" }));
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
    EXPECT_EQ(roms.asked, QStringList({ "get", "get", "useFolder" }));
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
    const QStringList        texts = collect(source, { QStringLiteral("*.cpp") }, plural)
        + collect(QDir(source.filePath(QStringLiteral("quick"))), { QStringLiteral("*.cpp"), QStringLiteral("*.qml") }, plural);
    EXPECT_FALSE(texts.isEmpty());

    const QRegularExpression msgid(QStringLiteral(R"re(^msgid "(.*)"$)re"), QRegularExpression::MultilineOption);
    for (const char *language : { "en-US", "en-GB" }) {
        const QStringList ids = collect(QDir(source.filePath(QStringLiteral("languages"))), { QLatin1String(language) + QStringLiteral(".po") }, msgid);
        EXPECT_FALSE(ids.isEmpty()) << language;
        for (const QString &text : texts)
            EXPECT_TRUE(ids.contains(text)) << language << ": " << qPrintable(text);
    }
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
