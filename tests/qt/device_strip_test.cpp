/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the device strip of the Qt Quick UI on fixed devices
 *          (StaticDevices): the rows it shows and folds, the menus it
 *          builds from data, and what reaches invoke and insert.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_staticdevices.hpp"

#include <QColor>
#include <QGuiApplication>
#include <QMimeData>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QSignalSpy>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

#include <algorithm>
#include <functional>
#include <memory>

Q_IMPORT_QML_PLUGIN(Beigebox_UiPlugin)

/* The setting the emulator keeps in 86box.c */
extern "C" {
int color_scheme = 0;
}

namespace {

QStringList complaints;

void
collectMessages(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    if ((type != QtDebugMsg) && (type != QtInfoMsg))
        complaints << message;
}

/* Rows of a machine as Devices describes them, in QML: two floppy drives,
   a CD drive, an IDE bus, a network card, the sound, Num Lock and the
   picture's size */
const QByteArray machineRows = R"(
    readonly property var floppyMenu: [
        { "id": "insert", "text": "Insert an image…", "iconName": "floppy", "ask": "open" },
        { "kind": "history", "id": "history", "text": "Used lately",
          "items": [{ "text": "one.img", "file": "/i/one.img" }, { "text": "two.img", "file": "/i/two.img" }],
          "clear": { "id": "clear", "text": "Clear the used-lately lists…" } },
        { "kind": "separator" },
        { "kind": "section", "text": "Section line" },
        { "kind": "header", "text": "Header line", "subtext": "Under the header" },
        { "id": "protect", "kind": "check", "text": "Write-protected", "checked": true },
        { "id": "plugged", "kind": "radio", "text": "Cable plugged in", "checked": true },
        { "id": "unplugged", "kind": "radio", "text": "Cable unplugged" },
        { "id": "mode", "kind": "choice", "text": "The deck is set to", "choices": ["Play", "Record"], "current": 1 },
        { "kind": "submenu", "text": "More things", "entries": [{ "id": "deep", "text": "Deep thing" }] },
        { "id": "new", "text": "New blank disk…", "ask": "image" },
        { "id": "gone", "text": "Greyed", "enabled": false },
        { "id": "eject", "text": "Eject", "iconName": "eject" }
    ]
    readonly property var machine: [
        { "id": "floppy:0", "kind": "floppy", "place": Devices.Drive, "label": "A:", "title": "A: Floppy", "image": "DISK1.IMG",
          "light": Devices.Idle, "status": "Idle", "accepts": ["*.img", "*.bin"], "dumps": ["*.img", "*.bin"], "menu": floppyMenu },
        { "id": "floppy:1", "kind": "floppy", "place": Devices.Drive, "label": "B:", "title": "B: Floppy",
          "light": Devices.Empty, "status": "Empty", "accepts": ["*.img", "*.bin"], "dumps": ["*.img", "*.bin"], "menu": floppyMenu },
        { "id": "cd:0", "kind": "cd", "place": Devices.Drive, "label": "D:", "title": "D: CD-ROM", "image": "WIN98SE",
          "light": Devices.Reading, "status": "Reading", "accepts": ["*.iso", "*.bin"], "menu": [{ "id": "eject", "text": "Eject" }] },
        { "id": "hdd:ide", "kind": "bus", "place": Devices.Disk, "label": "IDE", "title": "IDE", "iconName": "hdd",
          "light": Devices.Idle, "status": "Idle", "opens": Devices.ByFirstEntry,
          "menu": [{ "id": "hardware", "text": "Open Hardware at this disk" }] },
        { "id": "net:0", "kind": "network", "place": Devices.Network, "title": "Network 1", "iconName": "net",
          "light": Devices.Idle, "status": "Connected", "menu": [{ "id": "connect", "text": "Cable plugged in" }] },
        { "id": "sound", "kind": "sound", "place": Devices.Audio, "iconName": "volume", "title": "Sound", "opens": Devices.BySound },
        { "id": "key:num", "kind": "keyboard", "place": Devices.Keyboard, "label": "Num", "lit": true },
        { "id": "screen", "kind": "screen", "place": Devices.Screen, "label": "640 × 480", "image": "60 Hz" }
    ]
)";

class DeviceStrip : public ::testing::Test {
protected:
    void SetUp() override
    {
        complaints.clear();
        previous     = qInstallMessageHandler(collectMessages);
        color_scheme = ColorSchemeSetting::Light;
    }

    void TearDown() override
    {
        qInstallMessageHandler(previous);
        color_scheme = ColorSchemeSetting::System;
    }

    /* A window with a strip of the given width on the machine's rows, and
       a picker that answers every question with /picked/file.img */
    void open(int width = 1100, const QByteArray &more = {})
    {
        bbquick::setupEngine(&engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport Beigebox.Ui\n"
                          "Window {\n"
                          "    width: "
                              + QByteArray::number(width + 20) + "; height: 900; visible: true\n"
                              + machineRows + "    property alias strip: strip\n"
                                              "    property alias devices: fixedDevices\n"
                                              "    property var asked: null\n"
                                              "    Sound { id: machineSound; sources: [{ \"name\": \"CD audio\", \"gain\": -6 }]; midiDevices: [\"Synth\"]; midiDevice: 0 }\n"
                                              "    StaticDevices { id: fixedDevices; list: machine; sound: machineSound\n"
                                              "        forms: ({ \"new\": { \"title\": \"New floppy disk\", \"fields\": [\n"
                                              "            { \"id\": \"name\", \"kind\": \"name\", \"label\": \"Name\", \"value\": \"blank.img\" },\n"
                                              "            { \"id\": \"type\", \"kind\": \"segmented\", \"label\": \"File type\", \"value\": \"img\",\n"
                                              "              \"options\": [{ \"text\": \"Plain image\", \"value\": \"img\" }, { \"text\": \"86F\", \"value\": \"86f\" }] }] } }) }\n"
                                              "    DeviceStrip {\n"
                                              "        id: strip\n"
                                              "        y: parent.height - height; x: 10; width: "
                              + QByteArray::number(width) + "\n"
                                                            "        devices: fixedDevices\n"
                                                            "        filePicker: ({ open: (request, done) => { asked = request; done(\"file:///picked/file.img\") } })\n"
                                                            "    }\n"
                              + more + "}\n",
                          QUrl(QStringLiteral("qrc:/strip-test.qml")));
        root.reset(component.create());
        ASSERT_NE(root, nullptr) << qPrintable(component.errorString());
        window  = qobject_cast<QQuickWindow *>(root.get());
        strip   = root->property("strip").value<QQuickItem *>();
        devices = root->property("devices").value<StaticDevices *>();
        ASSERT_NE(window, nullptr);
        ASSERT_NE(devices, nullptr);
        settle();
    }

    void settle()
    {
        for (int i = 0; i < 3; i++)
            QCoreApplication::processEvents();
        window->grabWindow();
    }

    static QQuickItem *find(QQuickItem *item, const std::function<bool(const QQuickItem *)> &wanted)
    {
        if (!item->isVisible())
            return nullptr;
        if (wanted(item))
            return item;
        for (QQuickItem *child : item->childItems()) {
            if (QQuickItem *found = find(child, wanted))
                return found;
        }
        return nullptr;
    }

    static QStringList texts(QQuickItem *item, const char *className = "QQuickText")
    {
        QStringList found;
        if (!item->isVisible())
            return found;
        if (item->inherits(className) && (item->width() > 0))
            found << item->property("text").toString();
        for (QQuickItem *child : item->childItems())
            found << texts(child, className);
        return found;
    }

    /* The strip's buttons, by the text they show */
    QQuickItem *button(const QString &text)
    {
        QQuickItem *label = find(strip, [&](const QQuickItem *item) {
            return item->inherits("QQuickText") && (item->property("text").toString() == text);
        });
        while (label && !label->inherits("QQuickAbstractButton"))
            label = label->parentItem();
        return label;
    }

    /* The strip's button that opens All devices */
    QQuickItem *moreButton()
    {
        QQuickItem *more = find(strip, [](const QQuickItem *item) {
            return item->inherits("QQuickText") && item->property("text").toString().endsWith(QStringLiteral(" more"));
        });
        while (more && !more->inherits("QQuickAbstractButton"))
            more = more->parentItem();
        return more;
    }

    QQuickItem *overlay() const
    {
        for (QQuickItem *item : window->contentItem()->childItems()) {
            if (item->inherits("QQuickOverlay"))
                return item;
        }
        return nullptr;
    }

    QQuickItem *menuItem(const QString &text)
    {
        return find(overlay(), [&](const QQuickItem *item) {
            return item->inherits("QQuickMenuItem") && (item->property("text").toString() == text);
        });
    }

    /* Waits for the open popups' closing fade to end */
    void waitClosed()
    {
        EXPECT_TRUE(QTest::qWaitFor([this] {
            const auto items = overlay()->childItems();
            return std::none_of(items.begin(), items.end(), [](const QQuickItem *item) { return item->isVisible(); });
        }));
        settle();
    }

    /* Drags the data to a point and drops it there, as a file manager
       does; whether the drop was taken */
    bool dropAt(const QPoint &at, const QMimeData &data)
    {
        QDragEnterEvent enter(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &enter);
        QDragMoveEvent move(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &move);
        QDropEvent drop(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &drop);
        settle();
        return drop.isAccepted();
    }

    static QPoint middleOf(const QQuickItem *item)
    {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    }

    void click(QQuickItem *item, Qt::MouseButton button = Qt::LeftButton)
    {
        ASSERT_NE(item, nullptr);
        QTest::mouseClick(window, button, {}, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
        settle();
    }

    QQmlEngine               engine;
    std::unique_ptr<QObject> root;
    QQuickWindow            *window   = nullptr;
    QQuickItem              *strip    = nullptr;
    StaticDevices           *devices  = nullptr;
    QtMessageHandler         previous = nullptr;
};

}

TEST_F(DeviceStrip, ShowsEachRowWithWhatIsInIt)
{
    open();
    const QStringList shown = texts(strip);
    for (const char *text : { "A: DISK1.IMG", "B: Empty", "D: WIN98SE", "IDE", "Num", "640 × 480 · 60 Hz" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << " in " << qPrintable(shown.join(QStringLiteral(", ")));
    EXPECT_FALSE(shown.contains(QStringLiteral("1 more")));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join(QStringLiteral("\n")));
}

TEST_F(DeviceStrip, FoldsDevicesWhenNarrowKeepingTheSound)
{
    open(400);
    const QStringList shown = texts(strip);
    EXPECT_TRUE(shown.contains(QStringLiteral("A: DISK1.IMG"))) << qPrintable(shown.join(QStringLiteral(", ")));
    EXPECT_FALSE(shown.contains(QStringLiteral("Num")));
    EXPECT_TRUE(std::any_of(shown.begin(), shown.end(), [](const QString &text) { return text.endsWith(QStringLiteral(" more")); }))
        << qPrintable(shown.join(QStringLiteral(", ")));
    EXPECT_NE(find(strip, [](const QQuickItem *item) { return item->property("name").toString() == QStringLiteral("volume"); }), nullptr);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join(QStringLiteral("\n")));
}

TEST_F(DeviceStrip, FoldedNetworkCardsLeaveOneIconUntilTheDrivesFold)
{
    open();
    /* A second card, busy, behind the first */
    QVariantList rows             = devices->list();
    QVariantMap  card             = rows.at(4).toMap();
    card[QStringLiteral("id")]    = QStringLiteral("net:1");
    card[QStringLiteral("title")] = QStringLiteral("Network 2");
    card[QStringLiteral("light")] = int(Devices::Writing);
    rows.insert(5, card);
    devices->setList(rows);
    settle();

    QQuickItem *summary = strip->property("networkItem").value<QQuickItem *>();
    ASSERT_NE(summary, nullptr);
    EXPECT_FALSE(summary->isVisible());

    const auto modes  = [this] { return strip->property("plan").toMap().value(QStringLiteral("modes")).toStringList(); };
    bool       summed = false, busFolded = false, drivesFolded = false;
    for (int width = 1100; (width > 200) && !drivesFolded; width -= 10) {
        strip->setWidth(width);
        settle();
        const QStringList now = modes();
        drivesFolded          = now.mid(0, 3).contains(QStringLiteral("folded"));
        if (drivesFolded) {
            EXPECT_FALSE(summary->isVisible()) << "at " << width;
            break;
        }
        if ((now.value(4) == QStringLiteral("full")) && (now.value(5) == QStringLiteral("full")))
            continue;
        /* Both cards went together; the icon stands for them */
        EXPECT_EQ(now.value(4), now.value(5)) << "at " << width;
        if (now.value(4) != QStringLiteral("summed"))
            continue;
        EXPECT_TRUE(summary->isVisible()) << "at " << width;
        EXPECT_EQ(summary->property("light").toInt(), int(Devices::Writing));
        EXPECT_TRUE(summary->property("tip").toString().contains(QStringLiteral("2 cards")));
        if (!summed) {
            /* A click lists every device, both cards among them */
            click(summary);
            const QStringList listed = texts(overlay());
            EXPECT_TRUE(listed.contains(QStringLiteral("Network 2"))) << qPrintable(listed.join(QStringLiteral(", ")));
            QTest::keyClick(window, Qt::Key_Escape);
            waitClosed();
        }
        summed = true;
        /* The icon outlasts the IDE bus */
        busFolded |= now.value(3) == QStringLiteral("folded");
    }
    EXPECT_TRUE(summed);
    EXPECT_TRUE(busFolded);
    EXPECT_TRUE(drivesFolded);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join(QStringLiteral("\n")));
}

/* Where the system has no chooser of its own and Qt's needs a module the
   machine lacks, Qt 6.4 crashed opening it; the picker asks for a typed
   path instead */
TEST_F(DeviceStrip, ImagePickerAsksWithoutCrashing)
{
    open(1100, "    ImagePicker { id: realPicker }\n    property alias realPicker: realPicker\n"
               "    ImagePicker { id: typingPicker; systemChoosers: false }\n    property alias typingPicker: typingPicker\n");
    QObject *picker = root->property("realPicker").value<QObject *>();
    ASSERT_NE(picker, nullptr);

    const QVariantMap request {
        { QStringLiteral("mode"),  QStringLiteral("open")            },
        { QStringLiteral("title"), QStringLiteral("Insert an image") }
    };
    ASSERT_TRUE(QMetaObject::invokeMethod(picker, "open", Q_ARG(QVariant, request), Q_ARG(QVariant, QVariant())));
    settle();

    if (!picker->property("systemChoosers").toBool()) {
        const QStringList shown = texts(overlay());
        EXPECT_TRUE(shown.contains(QStringLiteral("Type the file's path."))) << qPrintable(shown.join(QStringLiteral(", ")));
    }

    /* Without the system's chooser, a typed path; several for "files" */
    QObject *typing = root->property("typingPicker").value<QObject *>();
    ASSERT_NE(typing, nullptr);
    const QVariantMap several {
        { QStringLiteral("mode"), QStringLiteral("files") }
    };
    ASSERT_TRUE(QMetaObject::invokeMethod(typing, "open", Q_ARG(QVariant, several), Q_ARG(QVariant, QVariant())));
    settle();
    const QStringList shown = texts(overlay());
    EXPECT_TRUE(shown.contains(QStringLiteral("Type the file's path."))) << qPrintable(shown.join(QStringLiteral(", ")));

    /* The filters find upper-case names too, except on Windows */
    QVariant both;
    ASSERT_TRUE(QMetaObject::invokeMethod(typing, "bothCases", Q_RETURN_ARG(QVariant, both),
                                          Q_ARG(QVariant, QStringLiteral("Disk images (*.img *.86f)"))));
    EXPECT_EQ(both.toString(), QStringLiteral("Disk images (*.img *.IMG *.86f *.86F)"));
}

TEST_F(DeviceStrip, EmptyDrivesShrinkToTheirLetterFirst)
{
    open(560);
    const QStringList shown = texts(strip);
    EXPECT_TRUE(shown.contains(QStringLiteral("B:"))) << qPrintable(shown.join(QStringLiteral(", ")));
    EXPECT_TRUE(shown.contains(QStringLiteral("A: DISK1.IMG")));
}

TEST_F(DeviceStrip, MenuShowsEntriesOfEachKind)
{
    open();
    click(button(QStringLiteral("A: DISK1.IMG")));
    const QStringList shown = texts(overlay());
    for (const char *text : { "Insert an image…", "Used lately", "one.img", "two.img", "Clear the used-lately lists…", "Section line",
                              "Header line", "Under the header", "Write-protected", "Cable plugged in", "The deck is set to",
                              "Record", "More things", "Greyed", "Eject" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << " in " << qPrintable(shown.join(QStringLiteral(", ")));

    /* Two used images need no list of them all */
    EXPECT_FALSE(shown.contains(QStringLiteral("All of them…")));
    EXPECT_TRUE(menuItem(QStringLiteral("Write-protected"))->property("checked").toBool());
    EXPECT_TRUE(menuItem(QStringLiteral("Cable plugged in"))->property("checked").toBool());
    EXPECT_FALSE(menuItem(QStringLiteral("Cable unplugged"))->property("checked").toBool());
    EXPECT_FALSE(menuItem(QStringLiteral("Greyed"))->isEnabled());
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join(QStringLiteral("\n")));
}

/* A header's long lines, such as a card image's name, end short of the
   menu's edge */
TEST_F(DeviceStrip, LongHeaderLinesStayInsideTheMenu)
{
    open();
    const QString longer       = QStringLiteral("CompactFlash card, a-card-image-with-a-rather-long-name.img");
    QVariantList  rows         = devices->list();
    QVariantMap   cd           = rows.at(2).toMap();
    cd[QStringLiteral("menu")] = QVariantList {
        QVariantMap { { QStringLiteral("kind"), QStringLiteral("header") }, { QStringLiteral("text"), longer }, { QStringLiteral("subtext"), longer } },
        QVariantMap { { QStringLiteral("id"), QStringLiteral("eject") }, { QStringLiteral("text"), QStringLiteral("Eject") } }
    };
    rows[2] = cd;
    devices->setList(rows);
    settle();

    click(button(QStringLiteral("D: WIN98SE")));
    QQuickItem *card = menuItem(QStringLiteral("Eject"));
    ASSERT_NE(card, nullptr);
    while (card->parentItem() != overlay())
        card = card->parentItem();
    const qreal edge = card->mapToScene(QPointF(card->width(), 0)).x();

    int lines = 0;
    find(card, [&](const QQuickItem *item) {
        if (item->inherits("QQuickText") && (item->property("text").toString() == longer)) {
            lines++;
            EXPECT_LE(item->mapToScene(QPointF(item->property("contentWidth").toReal(), 0)).x(), edge);
        }
        return false;
    });
    EXPECT_EQ(lines, 2);
}

/* All devices gives the names the room they take, up to a limit, before
   any is cut */
TEST_F(DeviceStrip, ListShowsWholeNamesUpToALimit)
{
    const QStringList names { QStringLiteral("A: floppy drive, 3.5\" 1.44M"), QStringLiteral("USB port 1.1, on the hub"),
                              QStringLiteral("Network on card 1") };
    const QString     tooLong = QStringLiteral("A: floppy drive, with a name far longer than any drive has");
    const auto        retitle = [this](int index, const QString &title) {
        QVariantList rows            = devices->list();
        QVariantMap  row             = rows.at(index).toMap();
        row[QStringLiteral("title")] = title;
        rows[index]                  = row;
        devices->setList(rows);
        settle();
    };
    const auto label = [this](const QString &text) {
        return find(overlay(), [&](const QQuickItem *item) {
            return item->inherits("QQuickText") && (item->property("text").toString() == text);
        });
    };
    open(400);
    retitle(0, names.at(0));
    retitle(1, names.at(1));
    retitle(4, names.at(2));
    click(moreButton());

    for (const QString &name : names) {
        const QQuickItem *title = label(name);
        ASSERT_NE(title, nullptr) << qPrintable(name);
        EXPECT_FALSE(title->property("truncated").toBool()) << qPrintable(name);
    }

    retitle(1, tooLong);
    const QQuickItem *title = label(tooLong);
    ASSERT_NE(title, nullptr);
    EXPECT_TRUE(title->property("truncated").toBool());
    EXPECT_LE(title->width(), 240);
    EXPECT_FALSE(label(names.at(0))->property("truncated").toBool());
}

/* A row of All devices shows its whole tip on hover, as the strip's button
   does: the hard disks' places and geometry, cut short in the row */
TEST_F(DeviceStrip, ListRowsShowTheirTipOnHover)
{
    const QString tip = QStringLiteral("IDE hard disks, idle\n0:0: c.img (C:H:S = 8322:16:63, 4.0 GB)");
    open(400);
    QVariantList rows          = devices->list();
    QVariantMap  row           = rows.at(3).toMap();
    row[QStringLiteral("tip")] = tip;
    rows[3]                    = row;
    devices->setList(rows);
    settle();
    click(moreButton());

    QQuickItem *entry = find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickText") && (item->property("text").toString() == QStringLiteral("IDE"));
    });
    while (entry && !entry->inherits("QQuickAbstractButton"))
        entry = entry->parentItem();
    ASSERT_NE(entry, nullptr);
    QTest::mouseMove(window, entry->mapToScene(QPointF(entry->width() / 2, entry->height() / 2)).toPoint());

    EXPECT_TRUE(QTest::qWaitFor([this, &tip] { return texts(overlay()).contains(tip); }, 3000)) << qPrintable(texts(overlay()).join(", "));
}

/* The menu sits above its button the first time too, when its height is
   only known once its items are made */
TEST_F(DeviceStrip, MenuOpensAboveItsButton)
{
    open();
    window->requestActivate();
    ASSERT_TRUE(QTest::qWaitForWindowActive(window));
    for (const char *name : { "A: DISK1.IMG", "IDE" }) {
        QQuickItem *drive = button(QString::fromUtf8(name));
        click(drive, Qt::RightButton);
        QQuickItem *entry = find(overlay(), [](const QQuickItem *item) { return item->inherits("QQuickMenuItem"); });
        ASSERT_NE(entry, nullptr) << name;
        QQuickItem *card = entry;
        while (card->parentItem() != overlay())
            card = card->parentItem();
        const qreal bottom = card->mapToScene(QPointF(0, card->height())).y();
        EXPECT_LE(bottom, drive->mapToScene(QPointF(0, 0)).y()) << name;

        /* The keys still move through it */
        QObject *menu = entry->property("menu").value<QObject *>();
        ASSERT_NE(menu, nullptr) << name;
        QTest::keyClick(window, Qt::Key_Down);
        settle();
        EXPECT_GE(menu->property("currentIndex").toInt(), 0) << name;
        QTest::keyClick(window, Qt::Key_Escape);
        waitClosed();
    }
}

/* A device's menu from the list opens over the strip, with the window's
   height above it, not over its row, where a long menu runs out of room */
TEST_F(DeviceStrip, MenuFromTheListOpensOverTheStrip)
{
    open(400);
    window->requestActivate();
    ASSERT_TRUE(QTest::qWaitForWindowActive(window));
    QQuickItem *more = moreButton();
    click(more);

    QQuickItem *row = find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickText") && (item->property("text").toString() == QStringLiteral("B: Floppy"));
    });
    while (row && !row->inherits("QQuickAbstractButton"))
        row = row->parentItem();
    click(row, Qt::RightButton);

    QQuickItem *entry = nullptr;
    ASSERT_TRUE(QTest::qWaitFor([&] { return (entry = menuItem(QStringLiteral("Eject"))) != nullptr; }));
    QQuickItem *card = entry;
    while (card->parentItem() != overlay())
        card = card->parentItem();
    const qreal bottom  = card->mapToScene(QPointF(0, card->height())).y();
    const qreal moreTop = more->mapToScene(QPointF(0, 0)).y();
    EXPECT_LE(bottom, moreTop);
    EXPECT_GE(bottom, moreTop - 8);
}

/* Up with nothing highlighted goes to the last entry, as Down goes to the
   first */
TEST_F(DeviceStrip, MenuKeysStartFromEitherEnd)
{
    open();
    window->requestActivate();
    ASSERT_TRUE(QTest::qWaitForWindowActive(window));
    for (const char *name : { "A: DISK1.IMG", "IDE" }) {
        for (const Qt::Key key : { Qt::Key_Up, Qt::Key_Down }) {
            click(button(QString::fromUtf8(name)), Qt::RightButton);
            QQuickItem *entry = find(overlay(), [](const QQuickItem *item) { return item->inherits("QQuickMenuItem"); });
            ASSERT_NE(entry, nullptr) << name;
            QObject *menu = entry->property("menu").value<QObject *>();
            ASSERT_NE(menu, nullptr) << name;

            /* The enabled entries the keys stop at, first and last */
            int first = -1, last = -1;
            for (int i = 0; i < menu->property("count").toInt(); i++) {
                QQuickItem *item = nullptr;
                QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, i));
                if (item && item->activeFocusOnTab() && item->isEnabled()) {
                    first = (first < 0) ? i : first;
                    last  = i;
                }
            }
            QTest::keyClick(window, key);
            settle();
            EXPECT_EQ(menu->property("currentIndex").toInt(), (key == Qt::Key_Up) ? last : first) << name;
            QTest::keyClick(window, Qt::Key_Escape);
            waitClosed();
        }
    }
}

TEST_F(DeviceStrip, ActionsReachInvoke)
{
    open();
    QSignalSpy invoked(devices, &StaticDevices::invoked);
    click(button(QStringLiteral("A: DISK1.IMG")));
    click(menuItem(QStringLiteral("Eject")));
    waitClosed();
    ASSERT_EQ(invoked.count(), 1);
    EXPECT_EQ(invoked.at(0).at(0).toInt(), 0);
    EXPECT_EQ(invoked.at(0).at(1).toString(), QStringLiteral("eject"));

    click(button(QStringLiteral("A: DISK1.IMG")));
    click(menuItem(QStringLiteral("two.img")));
    ASSERT_EQ(invoked.count(), 2);
    EXPECT_EQ(invoked.at(1).at(1).toString(), QStringLiteral("history"));
    EXPECT_EQ(invoked.at(1).at(2).toMap().value(QStringLiteral("file")).toString(), QStringLiteral("/i/two.img"));
}

/* Insert an image starts in the folder the devices name, which follows
   Preferences, as the old chooser did */
TEST_F(DeviceStrip, ChooserStartsInTheImageFolder)
{
    open();
    devices->setProperty("startFolder", QStringLiteral("/images"));
    click(button(QStringLiteral("B: Empty")));
    click(menuItem(QStringLiteral("Insert an image…")));
    EXPECT_EQ(root->property("asked").toMap().value(QStringLiteral("folder")).toString(), QStringLiteral("/images"));
}

TEST_F(DeviceStrip, AsksForTheFileBeforeInvoking)
{
    open();
    QSignalSpy invoked(devices, &StaticDevices::invoked);
    click(button(QStringLiteral("B: Empty")));
    click(menuItem(QStringLiteral("Insert an image…")));
    ASSERT_EQ(invoked.count(), 1);
    EXPECT_EQ(invoked.at(0).at(0).toInt(), 1);
    EXPECT_EQ(invoked.at(0).at(1).toString(), QStringLiteral("insert"));
    EXPECT_EQ(Devices::pathOf(invoked.at(0).at(2).toMap().value(QStringLiteral("file"))), QStringLiteral("/picked/file.img"));
    EXPECT_EQ(root->property("asked").toMap().value(QStringLiteral("mode")).toString(), QStringLiteral("open"));
}

TEST_F(DeviceStrip, ChoiceInAMenuInvokesWithItsIndex)
{
    open();
    QSignalSpy invoked(devices, &StaticDevices::invoked);
    click(button(QStringLiteral("A: DISK1.IMG")));
    QQuickItem *play = find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickText") && item->property("text").toString() == QStringLiteral("Play");
    });
    click(play);
    ASSERT_EQ(invoked.count(), 1);
    EXPECT_EQ(invoked.at(0).at(1).toString(), QStringLiteral("mode"));
    EXPECT_EQ(invoked.at(0).at(2).toMap().value(QStringLiteral("index")).toInt(), 0);
}

TEST_F(DeviceStrip, MenusOfOtherDevicesReplaceTheLastOne)
{
    open();
    for (int i = 0; i < 3; i++) {
        click(button(QStringLiteral("A: DISK1.IMG")));
        QTest::keyClick(window, Qt::Key_Escape);
        waitClosed();
        click(button(QStringLiteral("D: WIN98SE")));
        EXPECT_NE(menuItem(QStringLiteral("Eject")), nullptr);
        EXPECT_EQ(menuItem(QStringLiteral("Write-protected")), nullptr);
        QTest::keyClick(window, Qt::Key_Escape);
        waitClosed();
    }
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join(QStringLiteral("\n")));
}

/* Regression: the menu's items and submenus were left to the garbage
   collector, which took them while the menu still showed them */
TEST_F(DeviceStrip, MenusOutliveGarbageCollection)
{
    open();
    for (int i = 0; i < 2; i++) {
        click(button(QStringLiteral("A: DISK1.IMG")));
        QTest::keyClick(window, Qt::Key_Escape);
        waitClosed();
        engine.collectGarbage();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        click(button(QStringLiteral("D: WIN98SE")));
        QTest::keyClick(window, Qt::Key_Escape);
        waitClosed();
    }
    click(button(QStringLiteral("A: DISK1.IMG")));
    EXPECT_NE(menuItem(QStringLiteral("More things")), nullptr);
}

TEST_F(DeviceStrip, HardDiskClickInvokesItsFirstEntry)
{
    open();
    QSignalSpy invoked(devices, &StaticDevices::invoked);
    click(button(QStringLiteral("IDE")));
    ASSERT_EQ(invoked.count(), 1);
    EXPECT_EQ(invoked.at(0).at(1).toString(), QStringLiteral("hardware"));
}

/* A Qt 6.4 button clicks on the right button too; a right-click on the
   hard disks opened Hardware as well as the menu */
TEST_F(DeviceStrip, RightClickOpensOnlyTheMenu)
{
    open();
    QSignalSpy invoked(devices, &StaticDevices::invoked);
    click(button(QStringLiteral("IDE")), Qt::RightButton);
    EXPECT_EQ(invoked.count(), 0);
    const QStringList shown = texts(overlay());
    EXPECT_TRUE(shown.contains(QStringLiteral("Open Hardware at this disk"))) << qPrintable(shown.join(QStringLiteral(", ")));
}

/* Drive A: holding the second of three setup disks */
void
holdSet(StaticDevices *devices, bool hasNext = true)
{
    const auto disk = [](const char *text, const char *state) {
        return QVariantMap {
            { QStringLiteral("text"),  QString::fromUtf8(text)                               },
            { QStringLiteral("file"),  QStringLiteral("/m/setup/") + QString::fromUtf8(text) },
            { QStringLiteral("state"), QString::fromUtf8(state)                              }
        };
    };
    devices->change(0, {
                           { QStringLiteral("image"),   QStringLiteral("Disk 2 of 3")                                                                                                                                                                                                                                                        },
                           { QStringLiteral("opens"),   Devices::BySet                                                                                                                                                                                                                                                                       },
                           { QStringLiteral("diskSet"), QVariantMap { { QStringLiteral("name"), QStringLiteral("setup") }, { QStringLiteral("at"), 1 }, { QStringLiteral("hasNext"), hasNext }, { QStringLiteral("disks"), QVariantList { disk("DISK1.IMG", "done"), disk("DISK2.IMG", "in"), disk("DISK3.IMG", hasNext ? "next" : "") } } } }
    });
}

TEST_F(DeviceStrip, DiskSetOpensOnAClickAndItsMenuOnRightClick)
{
    open();
    holdSet(devices);
    settle();
    QSignalSpy invoked(devices, &StaticDevices::invoked);

    click(button(QStringLiteral("A: Disk 2 of 3")));
    QStringList shown = texts(overlay());
    for (const char *text : { "setup, 3 disks", "DISK1.IMG", "Done", "In the drive", "Next", "Next disk", "Eject", "Add images…" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << " in " << qPrintable(shown.join(QStringLiteral(", ")));

    /* A disk of the list goes in with a click */
    QQuickItem *third = find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickItemDelegate") && (item->property("text").toString() == QStringLiteral("DISK3.IMG"));
    });
    click(third);
    ASSERT_EQ(invoked.count(), 1);
    EXPECT_EQ(invoked.at(0).at(1).toString(), QStringLiteral("setDisk"));
    EXPECT_EQ(invoked.at(0).at(2).toMap().value(QStringLiteral("disk")).toInt(), 2);
    QTest::keyClick(window, Qt::Key_Escape);
    waitClosed();

    click(button(QStringLiteral("A: Disk 2 of 3")), Qt::RightButton);
    shown = texts(overlay());
    EXPECT_TRUE(shown.contains(QStringLiteral("Insert an image…"))) << qPrintable(shown.join(QStringLiteral(", ")));
    EXPECT_FALSE(shown.contains(QStringLiteral("Add images…"))) << qPrintable(shown.join(QStringLiteral(", ")));
}

/* A click on a drive holding a set always leads to everything: the set's
   card ends with More for this drive, which opens the drive's menu */
TEST_F(DeviceStrip, ASetsCardEndsWithTheWayToTheDrivesMenu)
{
    open();
    holdSet(devices);
    settle();

    click(button(QStringLiteral("A: Disk 2 of 3")));
    QQuickItem *more = find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickItemDelegate") && (item->property("text").toString() == QStringLiteral("More for this drive"));
    });
    ASSERT_NE(more, nullptr) << qPrintable(texts(overlay()).join(QStringLiteral(", ")));
    click(more);
    /* The card fades as the menu comes */
    EXPECT_TRUE(QTest::qWaitFor([this] { return !texts(overlay()).contains(QStringLiteral("Add images…")); }));
    settle();
    const QStringList shown = texts(overlay());
    EXPECT_TRUE(shown.contains(QStringLiteral("Insert an image…"))) << qPrintable(shown.join(QStringLiteral(", ")));
    EXPECT_FALSE(shown.contains(QStringLiteral("Add images…"))) << qPrintable(shown.join(QStringLiteral(", ")));
}

/* Add images… asks in the folder the set's disks came from */
TEST_F(DeviceStrip, AddImagesAsksInTheSetsFolder)
{
    open();
    holdSet(devices);
    settle();
    QSignalSpy invoked(devices, &StaticDevices::invoked);

    click(button(QStringLiteral("A: Disk 2 of 3")));
    QQuickItem *add = find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickAbstractButton") && (item->property("text").toString() == QStringLiteral("Add images…"));
    });
    click(add);
    const QVariantMap asked = root->property("asked").toMap();
    EXPECT_EQ(asked.value(QStringLiteral("mode")).toString(), QStringLiteral("files"));
    EXPECT_EQ(asked.value(QStringLiteral("folder")).toString(), QStringLiteral("/m/setup"));
    ASSERT_EQ(invoked.count(), 1);
    EXPECT_EQ(invoked.at(0).at(1).toString(), QStringLiteral("addImages"));
}

/* Next disk is a click beside the drive; Ctrl PgDn stays the guest's */
TEST_F(DeviceStrip, NextDiskBesideTheDriveLeavesTheKeysToTheGuest)
{
    open();
    window->requestActivate();
    ASSERT_TRUE(QTest::qWaitForWindowActive(window));
    holdSet(devices);
    settle();
    QSignalSpy invoked(devices, &StaticDevices::invoked);

    QQuickItem *next = button(QStringLiteral("Next disk"));
    ASSERT_NE(next, nullptr);
    EXPECT_EQ(next->property("hint").toString(), QString());
    click(next);
    ASSERT_EQ(invoked.count(), 1);
    EXPECT_EQ(invoked.at(0).at(0).toInt(), 0);
    EXPECT_EQ(invoked.at(0).at(1).toString(), QStringLiteral("nextDisk"));

    QTest::keyClick(window, Qt::Key_PageDown, Qt::ControlModifier);
    settle();
    EXPECT_EQ(invoked.count(), 1);

    /* At the last disk there is no next one */
    holdSet(devices, false);
    settle();
    EXPECT_EQ(button(QStringLiteral("Next disk")), nullptr);
}

TEST_F(DeviceStrip, SeveralDroppedImagesMakeASet)
{
    open();
    QSignalSpy         invoked(devices, &StaticDevices::invoked);
    const QVariantList files { QUrl(QStringLiteral("file:///m/setup/DISK1.IMG")), QUrl(QStringLiteral("file:///m/setup/DISK2.IMG")) };

    QVariant done;
    ASSERT_TRUE(QMetaObject::invokeMethod(strip, "dropFiles", Q_RETURN_ARG(QVariant, done), Q_ARG(QVariant, files)));
    EXPECT_TRUE(done.toBool());
    ASSERT_EQ(invoked.count(), 1);
    /* The empty B: takes them */
    EXPECT_EQ(invoked.at(0).at(0).toInt(), 1);
    EXPECT_EQ(invoked.at(0).at(1).toString(), QStringLiteral("diskSet"));
    EXPECT_EQ(invoked.at(0).at(2).toMap().value(QStringLiteral("files")).toList().size(), 2);
}

TEST_F(DeviceStrip, DropReachesInsertOfADriveThatTakesIt)
{
    open();
    QSignalSpy inserted(devices, &StaticDevices::inserted);
    QVariant   result;
    QMetaObject::invokeMethod(strip, "dropFile", Q_RETURN_ARG(QVariant, result),
                              Q_ARG(QVariant, QUrl(QStringLiteral("file:///images/DISK3.IMG"))));
    EXPECT_TRUE(result.toBool());
    ASSERT_EQ(inserted.count(), 1);
    // The empty drive first
    EXPECT_EQ(inserted.at(0).at(0).toInt(), 1);
    EXPECT_EQ(inserted.at(0).at(1).toString(), QStringLiteral("/images/DISK3.IMG"));

    QMetaObject::invokeMethod(strip, "dropFile", Q_RETURN_ARG(QVariant, result),
                              Q_ARG(QVariant, QUrl(QStringLiteral("file:///images/notes.txt"))));
    EXPECT_FALSE(result.toBool());
    EXPECT_EQ(inserted.count(), 1);
}

/* A drop goes to the button under the pointer as the drag left it, wide
   with "Drop to insert", though the button narrows as the drag ends */
TEST_F(DeviceStrip, ADropLandsOnTheWideButtonUnderThePointer)
{
    open();
    QSignalSpy inserted(devices, &StaticDevices::inserted);
    QMimeData  data;
    data.setUrls({ QUrl(QStringLiteral("file:///images/GAME.BIN")) });
    QQuickItem *a = button(QStringLiteral("A: DISK1.IMG"));
    ASSERT_NE(a, nullptr);
    const QPoint    start = middleOf(a);
    QDragEnterEvent enter(start, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &enter);
    QDragMoveEvent move(start, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(window, &move);
    settle();
    a = button(QStringLiteral("A: Drop to insert GAME.BIN"));
    ASSERT_NE(a, nullptr);

    EXPECT_TRUE(dropAt(a->mapToScene(QPointF(a->width() - 6, a->height() / 2)).toPoint(), data));
    ASSERT_EQ(inserted.count(), 1);
    EXPECT_EQ(inserted.at(0).at(0).toInt(), 0);
}

/* A file dropped on no drive in particular goes to a drive that takes it
   as an image of its own before one that reads it only as a plain dump: a
   .bin goes to the CD, though B: is empty. Dropped on A:, it goes there. */
TEST_F(DeviceStrip, ADropGoesFirstToADriveWhoseOwnImageItIs)
{
    open();
    QSignalSpy  inserted(devices, &StaticDevices::inserted);
    const QUrl  game(QStringLiteral("file:///images/GAME.BIN"));
    QVariant    result;
    QQuickItem *a = button(QStringLiteral("A: DISK1.IMG"));
    ASSERT_NE(a, nullptr);

    QMetaObject::invokeMethod(strip, "dropFile", Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, game));
    EXPECT_TRUE(result.toBool());
    ASSERT_EQ(inserted.count(), 1);
    EXPECT_EQ(inserted.at(0).at(0).toInt(), 2);

    QMimeData data;
    data.setUrls({ game });
    EXPECT_TRUE(dropAt(middleOf(a), data));
    ASSERT_EQ(inserted.count(), 2);
    EXPECT_EQ(inserted.at(1).at(0).toInt(), 0);
}

/* A drop leaves no tip under a pointer that has not moved since; the tip
   shows again once it does */
TEST_F(DeviceStrip, NoTipComesUpAfterADropUntilThePointerMoves)
{
    const QString tip = QStringLiteral("CD-ROM drive, reading");
    open();
    QVariantList rows          = devices->list();
    QVariantMap  row           = rows.at(2).toMap();
    row[QStringLiteral("tip")] = tip;
    rows[2]                    = row;
    devices->setList(rows);
    settle();
    QQuickItem *cd = button(QStringLiteral("D: WIN98SE"));
    ASSERT_NE(cd, nullptr);
    const QPoint at = middleOf(cd);
    QTest::mouseMove(window, at);

    QMimeData data;
    data.setUrls({ QUrl::fromLocalFile(QStringLiteral("/images/game.iso")) });
    ASSERT_TRUE(dropAt(at, data));

    QTest::qWait(1200);
    EXPECT_FALSE(texts(overlay()).contains(tip));

    QTest::mouseMove(window, at + QPoint(4, 0));
    EXPECT_TRUE(QTest::qWaitFor([this, &tip] { return texts(overlay()).contains(tip); }, 3000));
}

/* A drop that says it holds files but names none, as when the program it
   came from has gone, does nothing and says nothing, on a drive or on a
   row of All devices */
TEST_F(DeviceStrip, ADropNamingNoFilesDoesNothing)
{
    open(400);
    QSignalSpy inserted(devices, &StaticDevices::inserted);
    QSignalSpy invoked(devices, &StaticDevices::invoked);
    QMimeData  nothing;
    nothing.setData(QStringLiteral("text/uri-list"), QByteArray());
    ASSERT_TRUE(nothing.hasUrls());
    QQuickItem *drive = button(QStringLiteral("A: DISK1.IMG"));
    ASSERT_NE(drive, nullptr);

    EXPECT_FALSE(dropAt(middleOf(drive), nothing));
    click(moreButton());
    QQuickItem *row = find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickText") && (item->property("text").toString() == QStringLiteral("B: Floppy"));
    });
    ASSERT_NE(row, nullptr);
    EXPECT_FALSE(dropAt(middleOf(row), nothing));

    EXPECT_EQ(inserted.count(), 0);
    EXPECT_EQ(invoked.count(), 0);
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join(QStringLiteral("\n")));
}

TEST_F(DeviceStrip, DraggedFileLightsTheDrivesThatTakeIt)
{
    open();
    strip->setProperty("dragged", QUrl(QStringLiteral("file:///images/DISK3.IMG")));
    settle();
    const QStringList shown = texts(strip);
    EXPECT_TRUE(shown.contains(QStringLiteral("A: Drop to insert DISK3.IMG"))) << qPrintable(shown.join(QStringLiteral(", ")));
    EXPECT_EQ(button(QStringLiteral("D: WIN98SE"))->property("dropState").toString(), QStringLiteral("off"));
}

TEST_F(DeviceStrip, LightChangesShowInPlace)
{
    open();
    devices->change(0, {
                           { QStringLiteral("light"), Devices::Writing          },
                           { QStringLiteral("image"), QStringLiteral("NEW.IMG") }
    });
    settle();
    QQuickItem *a = button(QStringLiteral("A: NEW.IMG"));
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a->property("light").toInt(), int(Devices::Writing));
}

/* Each light has a look of its own, as each has a word: plain activity
   looks like neither a read nor a write, nor like idle */
TEST_F(DeviceStrip, EachLightLooksItsOwn)
{
    open(1100, "    property alias probe: probe\n    DeviceLight { id: probe }\n");
    auto *probe = root->property("probe").value<QQuickItem *>();
    ASSERT_NE(probe, nullptr);
    const QQuickItem *dot = probe->childItems().value(0);
    ASSERT_NE(dot, nullptr);

    QSet<QString> looks;
    for (const int light : { Devices::Idle, Devices::Reading, Devices::Writing, Devices::Active }) {
        probe->setProperty("light", light);
        looks.insert(QStringLiteral("%1 %2").arg(dot->property("color").value<QColor>().name()).arg(dot->property("radius").toReal()));
    }
    EXPECT_EQ(looks.size(), 4);
}

/* A name already taken asks to replace the file, over the dialog, and
   makes the image again with replace once the user says so */
TEST_F(DeviceStrip, NewImageDialogAsksBeforeReplacingAFile)
{
    open();
    QSignalSpy asked(devices, &StaticDevices::makeAsked);
    click(button(QStringLiteral("A: DISK1.IMG")));
    click(menuItem(QStringLiteral("New blank disk…")));
    click(find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickText") && item->property("text").toString() == QStringLiteral("Create and insert");
    }));
    ASSERT_EQ(asked.count(), 1);
    EXPECT_FALSE(asked.at(0).at(2).toMap().contains(QStringLiteral("replace")));

    emit devices->imageExists(QStringLiteral("blank.img"));
    settle();
    const QStringList shown = texts(overlay());
    EXPECT_TRUE(shown.contains(QStringLiteral("blank.img is already there"))) << qPrintable(shown.join(QStringLiteral(", ")));
    click(find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickText") && item->property("text").toString() == QStringLiteral("Replace");
    }));
    ASSERT_EQ(asked.count(), 2);
    EXPECT_TRUE(asked.at(1).at(2).toMap().value(QStringLiteral("replace")).toBool());
    EXPECT_EQ(asked.at(1).at(2).toMap().value(QStringLiteral("name")).toString(), QStringLiteral("blank.img"));
    EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join(QStringLiteral("\n")));
}

TEST_F(DeviceStrip, NewImageDialogSendsWhatWasFilledIn)
{
    open();
    QSignalSpy asked(devices, &StaticDevices::makeAsked);
    click(button(QStringLiteral("A: DISK1.IMG")));
    click(menuItem(QStringLiteral("New blank disk…")));
    const QStringList shown = texts(overlay());
    EXPECT_TRUE(shown.contains(QStringLiteral("New floppy disk"))) << qPrintable(shown.join(QStringLiteral(", ")));
    click(find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickText") && item->property("text").toString() == QStringLiteral("86F");
    }));
    click(find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickText") && item->property("text").toString() == QStringLiteral("Create and insert");
    }));
    ASSERT_EQ(asked.count(), 1);
    EXPECT_EQ(asked.at(0).at(1).toString(), QStringLiteral("new"));
    const QVariantMap values = asked.at(0).at(2).toMap();
    EXPECT_EQ(values.value(QStringLiteral("name")).toString(), QStringLiteral("blank.img"));
    EXPECT_EQ(values.value(QStringLiteral("type")).toString(), QStringLiteral("86f"));
}

TEST_F(DeviceStrip, SoundPanelMutesAndResetsASource)
{
    open();
    click(find(strip, [](const QQuickItem *item) { return item->property("name").toString() == QStringLiteral("volume"); }));
    const QStringList shown = texts(overlay());
    for (const char *text : { "Sound", "Mute", "100%", "CD audio", "−6 dB", "MIDI music", "Send a reset" })
        EXPECT_TRUE(shown.contains(QString::fromUtf8(text))) << text << " in " << qPrintable(shown.join(QStringLiteral(", ")));

    auto *sound = devices->sound();
    click(find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickText") && item->property("text").toString() == QStringLiteral("Mute");
    }));
    EXPECT_TRUE(sound->muted());

    click(find(overlay(), [](const QQuickItem *item) { return item->property("name").toString() == QStringLiteral("undo"); }));
    EXPECT_EQ(sound->sources().at(0).toMap().value(QStringLiteral("gain")).toInt(), 0);
}

/* During fast forward the sound button keeps its icon, greyed */
TEST_F(DeviceStrip, SilencedSoundKeepsItsIconGreyed)
{
    open();
    QVariantMap silenced;
    silenced.insert(QStringLiteral("mark"), Devices::Silenced);
    devices->change(devices->find(QStringLiteral("sound")), silenced);
    settle();
    QQuickItem *sound = find(strip, [](const QQuickItem *item) {
        return item->inherits("QQuickAbstractButton") && item->property("iconName").toString() == QStringLiteral("volume");
    });
    ASSERT_TRUE(sound);
    EXPECT_EQ(sound->property("shownIcon").toString(), QStringLiteral("volume"));
    EXPECT_TRUE(sound->property("markReplaces").toBool());
}

/* With None, or System MIDI, there is nothing to restart; with no output
   open, nothing to send a reset to. The old MIDI menu greyed both. */
TEST_F(DeviceStrip, SoundPanelGreysWhatTheMidiOutputCannotDo)
{
    open();
    auto *sound = devices->sound();
    sound->setProperty("canRestartMidi", false);
    sound->setProperty("canSendMidi", false);
    click(find(strip, [](const QQuickItem *item) { return item->property("name").toString() == QStringLiteral("volume"); }));

    QQuickItem *restart = find(overlay(), [](const QQuickItem *item) {
        return item->inherits("QQuickAbstractButton") && item->property("text").toString() == QStringLiteral("Restart");
    });
    ASSERT_TRUE(restart);
    EXPECT_FALSE(restart->isEnabled());
    QQuickItem *reset = menuItem(QStringLiteral("Send a reset"));
    ASSERT_TRUE(reset);
    EXPECT_FALSE(reset->isEnabled());

    sound->setProperty("canRestartMidi", true);
    sound->setProperty("canSendMidi", true);
    settle();
    EXPECT_TRUE(restart->isEnabled());
    EXPECT_TRUE(reset->isEnabled());
}

/* The panel's volume and each source's gain share one range, the one the
   More menu's volume has too: -18 to +18 dB, as the old gain dialog had */
TEST_F(DeviceStrip, SoundPanelSlidersSpanTheWholeGainRange)
{
    open();
    click(find(strip, [](const QQuickItem *item) { return item->property("name").toString() == QStringLiteral("volume"); }));
    auto     *sound    = devices->sound();
    const int quietest = sound->property("minGain").toInt();
    const int loudest  = sound->property("maxGain").toInt();
    EXPECT_EQ(quietest, -18);
    EXPECT_EQ(loudest, 18);

    int sliders = 0;
    find(overlay(), [&](const QQuickItem *item) {
        if (item->inherits("QQuickSlider") && item->isVisible()) {
            sliders++;
            EXPECT_EQ(item->property("from").toInt(), quietest);
            EXPECT_EQ(item->property("to").toInt(), loudest);
        }
        return false;
    });
    /* The volume and CD audio */
    EXPECT_EQ(sliders, 2);

    /* Louder than the machine's own shows as more than 100% */
    sound->setVolume(6);
    settle();
    EXPECT_TRUE(texts(overlay()).contains(QStringLiteral("200%"))) << qPrintable(texts(overlay()).join(QStringLiteral(", ")));
}

TEST_F(DeviceStrip, ProblemsShowOverTheStrip)
{
    open();
    devices->tell(QStringLiteral("That image is not one this drive reads."));
    settle();
    EXPECT_TRUE(texts(overlay()).contains(QStringLiteral("That image is not one this drive reads.")));
}

TEST_F(DeviceStrip, WatchesOnlyWhileShown)
{
    open();
    EXPECT_TRUE(devices->watching());
    strip->setVisible(false);
    EXPECT_FALSE(devices->watching());
}

TEST(Devices, KeepRowsInPlaceWhenTheIdsStay)
{
    StaticDevices devices;
    devices.setList({
        QVariantMap { { "id", "a" }, { "label", "A:" } },
         QVariantMap { { "id", "b" }, { "label", "B:" } }
    });
    QSignalSpy reset(devices.rows(), &QAbstractItemModel::modelReset);
    QSignalSpy changed(devices.rows(), &QAbstractItemModel::dataChanged);

    devices.setList({
        QVariantMap { { "id", "a" }, { "label", "A:" } },
         QVariantMap { { "id", "b" }, { "label", "B:" }, { "image", "X" } }
    });
    EXPECT_EQ(reset.count(), 0);
    ASSERT_EQ(changed.count(), 1);
    EXPECT_EQ(changed.at(0).at(0).toModelIndex().row(), 1);

    devices.setList({ QVariantMap { { "id", "b" } } });
    EXPECT_EQ(reset.count(), 1);
    EXPECT_EQ(devices.count(), 1);
}

TEST(Devices, RowsHaveEveryRoleAndAcceptByPattern)
{
    StaticDevices devices;
    devices.setList({
        QVariantMap { { "id", "floppy:0" }, { "accepts", QStringList { "*.img", "*.86f" } } }
    });
    const QVariantMap row = devices.row(0);
    EXPECT_EQ(row.value("light").toInt(), int(Devices::NoLight));
    EXPECT_EQ(row.value("label").toString(), QString());
    EXPECT_TRUE(row.contains("menu"));
    EXPECT_EQ(devices.find("floppy:0"), 0);
    EXPECT_TRUE(devices.accepts(0, QUrl("file:///a/DISK.IMG")));
    EXPECT_TRUE(devices.accepts(0, QUrl::fromLocalFile("/a/b.86F")));
    EXPECT_FALSE(devices.accepts(0, QUrl("file:///a/b.iso")));
    EXPECT_FALSE(devices.accepts(1, QUrl("file:///a/b.img")));
}

/* A file dropped anywhere goes to a drive that takes it as an image of its
   own, full or not, before one that reads it only as a plain dump; among
   those, an empty one first, then the first */
TEST(Devices, ADropGoesToADriveWhoseOwnImageItIsThenAnEmptyOne)
{
    StaticDevices     devices;
    const QStringList dumps { "*.img", "*.bin" };
    const QStringList disc { "*.iso", "*.bin" };
    const auto        row = [](const char *id, Devices::Lights light, const QStringList &accepts, const QStringList &dumps = {}) {
        return QVariantMap {
                   { "id",      id         },
                   { "light",   int(light) },
                   { "accepts", accepts    },
                   { "dumps",   dumps      }
        };
    };
    const QVariantMap a = row("floppy:0", Devices::Idle, dumps, dumps);
    const QVariantMap b = row("floppy:1", Devices::Empty, dumps, dumps);
    const QVariantMap d = row("cd:0", Devices::Idle, disc);

    devices.setList({ a, b, d, row("cd:1", Devices::Empty, disc) });
    EXPECT_EQ(devices.driveFor(QUrl("file:///a/GAME.BIN")), 3);
    EXPECT_EQ(devices.driveFor(QUrl("file:///a/disk.img")), 1);
    EXPECT_EQ(devices.driveFor(QUrl("file:///a/game.iso")), 3);
    EXPECT_EQ(devices.driveFor(QUrl("file:///a/notes.txt")), -1);
    EXPECT_EQ(devices.driveFor(QUrl()), -1);

    devices.setList({ a, b, d, row("cd:1", Devices::Reading, disc) });
    EXPECT_EQ(devices.driveFor(QUrl("file:///a/GAME.BIN")), 2);
    devices.setList({ a, b });
    EXPECT_EQ(devices.driveFor(QUrl("file:///a/GAME.BIN")), 1);
}

TEST(Sound, GainsInPercentAndBounds)
{
    Sound sound;
    EXPECT_EQ(Sound::percentOf(0), 100);
    EXPECT_EQ(Sound::percentOf(-6), 50);
    sound.setVolume(40);
    EXPECT_EQ(sound.volume(), sound.maxGain());
    sound.setSources({
        QVariantMap { { "name", "CD" }, { "gain", 0 } }
    });
    sound.setGain(0, -30);
    EXPECT_EQ(sound.sources().at(0).toMap().value("gain").toInt(), sound.minGain());
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
