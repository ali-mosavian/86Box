/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Hardware page's QML, driven offscreen against a
 *          fake Hardware and fake forms: the page, its sections, folds
 *          and search, edits reaching the interface, and a form with a
 *          field of every kind.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qstring_print.hpp"
#include "qt_quick_colorscheme.hpp"
#include "qt_quick_engine.hpp"
#include "qt_quick_fieldlist.hpp"
#include "qt_quick_form.hpp"
#include "qt_quick_hardware.hpp"
#include "qt_quick_windowframe.hpp"

#include <QGuiApplication>
#include <QJSValue>
#include <QMimeData>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

#include <gtest/gtest.h>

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

QVariantMap
field(const QString &key, const QString &kind, const QString &label, const QVariantMap &more = {})
{
    QVariantMap f {
        { "key",   key   },
        { "kind",  kind  },
        { "label", label }
    };
    for (auto it = more.cbegin(); it != more.cend(); ++it)
        f.insert(it.key(), it.value());
    return f;
}

QVariantList
choiceList(const QStringList &texts)
{
    QVariantList list;
    for (const QString &text : texts)
        list << QVariantMap {
            { "value", text.toLower() },
            { "text",  text           }
        };
    return list;
}

/* A form with a field of every kind */
class FakeForm final : public Form {
public:
    FakeForm()
    {
        setTitle(QStringLiteral("Sound Blaster 16 options"), QStringLiteral("In the first ISA slot"));
        setResettable(true);
        show({
            field("address", "choice", "Address", { { "value", "220h" }, { "choices", choiceList({ "220h", "240h", "260h", "280h" }) } }
               ),
            field("rate", "choice", "Rate", { { "value", "44" }, { "choices", choiceList({ "44", "48" }) } }
               ),
            field("mode", "segmented", "Mode", { { "value", "a" }, { "choices", choiceList({ "A", "B", "C", "D" }) } }
               ),
            field("opl", "check", "Built-in synth", { { "value", true } }
               ),
            field("irq", "number", "IRQ", { { "value", 5 }, { "min", 2 }, { "max", 15 } }
               ),
            field("chs", "numbers", "Geometry", { { "value", QVariantList { 1024, 16, 63 } }, { "labels", QStringList { "C", "H", "S" } } }
               ),
            field("disk", "size", "Size", { { "value", 2048 }, { "units", QVariantList { QVariantMap { { "text", "MB" }, { "factor", 1 } }, QVariantMap { { "text", "GB" }, { "factor", 1024 } } } } }
               ),
            field("name", "text", "Name", { { "value", "card" } }
               ),
            field("base", "hex", "Base", { { "value", "0220" } }
               ),
            field("mac", "mac", "MAC", { { "value", "00:11:22" } }
               ),
            field("rom", "file", "ROM", { { "value", "/roms/sb16.bin" } }
               ),
            field("image", "file", "New image", { { "value", "" }, { "mode", "save" }, { "folder", "/vms/lab" } }
               ),
            field("copy", "file", "Copy", { { "value", "disks/c.img" }, { "folder", "/vms/lab" } }
               ),
            field("more", "fold", "More"),
            field("kind", "tiles", "Kind", { { "fold", "more" }, { "value", "hdd" }, { "choices", QVariantList { QVariantMap { { "value", "hdd" }, { "text", "Hard disk" }, { "iconName", "hdd" } } } } }
               ),
            field("ports", "list", "Ports", { { "value", QVariantList { QVariantMap { { "port", 80 }, { "on", true } } } }, { "columns", QVariantList { QVariantMap { { "key", "port" }, { "label", "Port" }, { "kind", "number" }, { "width", 300 } }, QVariantMap { { "key", "name" }, { "label", "Service" }, { "width", 400 } }, QVariantMap { { "key", "on" }, { "label", "On" }, { "kind", "check" }, { "width", 40 } } } }, { "addText", "Add a port" } }
               ),
            field("media", "list", "Media", { { "value", QVariantList { QVariantMap { { "kind", "file" }, { "path", "a.mp4" } }, QVariantMap { { "kind", "stream" }, { "path", "rtsp://x" } } } }, { "columns", QVariantList { QVariantMap { { "key", "kind" }, { "label", "Kind" }, { "kind", "choice" }, { "width", 120 }, { "choices", choiceList({ "File", "Stream" }) } }, QVariantMap { { "key", "path" }, { "label", "Plays" }, { "width", 300 }, { "choose", QVariantMap { { "by", "kind" }, { "modes", QVariantMap { { "file", QVariantMap { { "filters", QStringList { "Video files (*.mp4)" } } } } } } } } } } } }
               ),
            field("none", "list", "Nothing", { { "value", QVariantList {} }, { "columns", QVariantList { QVariantMap { { "key", "a" }, { "label", "Heading A" } }, QVariantMap { { "key", "b" }, { "label", "Heading B" } } } }, { "empty", "Nothing listed." } }
               ),
            field("postcard", "item", "POST card", { { "help", "Shows the BIOS's codes" } }
               ),
            field("generate", "button", "", { { "text", "Generate" } }
               ),
            field("tip", "note", "Takes effect after a restart", { { "warn", true } }
               ),
            field("fromFile", "button", "", { { "text", "Hard disk from a file…" }, { "choose", QVariantMap { { "filters", QStringList { "Hard disk images (*.vhd)" } } } } }
               ),
        });
    }

    void setValue(const QString &key, const QVariant &value) override { edits << qMakePair(key, value); }
    void accept() override
    {
        accepted++;
        emit finished(true);
    }

    using Form::setBusy;
    using Form::setCancellable;
    using Form::setProgress;

    QList<QPair<QString, QVariant>> edits;
    int                             accepted = 0;
};

/* A machine with a few parts in two sections */
class FakeHardware final : public Hardware {
public:
    FakeHardware()
    {
        show({
            field("board", "choice", "Board", { { "section", "system" }, { "help", "Intel 440BX, Slot 1. One AGP, five PCI and two ISA slots, with a long line of help that has to wrap onto a second line in the row." }, { "value", "a" }, { "text", "Board A" }, { "choices", choiceList({ "Board A", "Board B" }) } }
               ),
            field("date", "choice", "Clock: date", { { "section", "system" }, { "value", "today" }, { "text", "Today" }, { "choices", choiceList({ "Today", "Years from today", "A fixed year" }) }, { "inline", QVariantMap { { "key", "year" }, { "kind", QString() } } } }
               ),
            field("cache", "check", "External cache", { { "section", "system" }, { "value", false } }
               ),
            field("timing", "fold", "Timing and accuracy", { { "section", "system" } }
               ),
            field("fast", "check", "Fast CPU mode", { { "section", "system" }, { "fold", "timing" }, { "value", false } }
               ),
            field("card", "choice", "Sound card", { { "section", "sound" }, { "value", "sb16" }, { "text", "Sound Blaster 16" }, { "help", "ISA." }, { "lazy", true }, { "options", true }, { "removable", true }, { "links", QVariantList { QVariantMap { { "key", "export" }, { "text", "Export…" } } } } }
               ),
            field("card.clash.0", "note", "IRQ 5 is also used by fast CPU mode, Turbo.", { { "section", "sound" }, { "warn", true }, { "goTo", "fast" }, { "goToText", "Go to System" } }
               ),
            field("addcard", "button", "", { { "section", "sound" }, { "text", "Add a sound card" }, { "help", "Up to four." } }
               ),
            field("accuracy", "heading", "Accuracy", { { "section", "sound" } }
               ),
            field("slow", "note", "These can make the machine much slower.", { { "section", "sound" }, { "warn", true } }
               ),
            field("com1", "port", "COM1", { { "section", "sound" }, { "value", "none" }, { "choices", choiceList({ "None", "Serial mouse" }) }, { "check", QVariantMap { { "key", "com1.on" }, { "kind", "check" }, { "value", true } } } }
               ),
            field("adddrive", "button", "", { { "section", "sound" }, { "text", "Add a drive" }, { "drop", true }, { "dropText", "Drop to add %1 as a hard disk" } }
               ),
            field("hdd.0", "drive", "C: Hard disk", { { "section", "sound" }, { "help", "win98.vhd · 8 GB · IDE 0:0" }, { "mono", true }, { "drop", true }, { "actions", QVariantList { QVariantMap { { "key", "change" }, { "text", "Change…" } } } }, { "menu", QVariantList { QVariantMap { { "key", "remove" }, { "text", "Remove" }, { "subtext", "The image file stays" } } } } }
               ),
        });
    }

    QString      machineName() const override { return QStringLiteral("Windows 98"); }
    bool         running() const override { return isRunning; }
    bool         made() const override { return isMade; }
    QVariantList sections() const override
    {
        return {
            QVariantMap { { "key", "system" }, { "label", "System" } },
             QVariantMap { { "key", "sound" },  { "label", "Sound" }  }
        };
    }
    QStringList pending() const override { return waiting; }
    QString     lastSaved() const override { return saved; }
    bool        canUndo() const override { return !saved.isEmpty(); }

    void setValue(const QString &key, const QVariant &value) override
    {
        edits << qMakePair(key, value);
        saved = key;
        emit savedChanged();
    }
    QVariantList choices(const QString &, bool all) override { return choiceList(all ? QStringList { "None", "Sound Blaster 16", "AudioPCI" } : QStringList { "None", "Sound Blaster 16" }); }
    Form        *act(const QString &key, const QString &action) override
    {
        acts << key + QLatin1Char(':') + action;
        if (action != QLatin1String("options"))
            return nullptr;
        form = std::make_unique<FakeForm>();
        return form.get();
    }
    Form *addFile(const QUrl &file) override
    {
        acts << QStringLiteral("addFile:") + file.toLocalFile();
        form = std::make_unique<FakeForm>();
        return form.get();
    }
    void undo() override { acts << QStringLiteral("undo"); }
    void start() override { acts << QStringLiteral("start"); }
    void create() override { acts << QStringLiteral("create"); }
    void discardPending() override { acts << QStringLiteral("discard"); }

    void run(const QStringList &changes)
    {
        isRunning = true;
        waiting   = changes;
        emit machineChanged();
        emit pendingChanged();
    }

    QList<QPair<QString, QVariant>> edits;
    QStringList                     acts;
    std::unique_ptr<FakeForm>       form;
    bool                            isRunning = false;
    bool                            isMade    = true;
    QStringList                     waiting;
    QString                         saved;
};

QStringList
textsOf(QQuickItem *item)
{
    QStringList texts;
    if (!item->isVisible())
        return texts;
    if (item->inherits("QQuickText") && (item->width() > 0) && (item->height() > 0))
        texts << item->property("text").toString();
    for (QQuickItem *child : item->childItems())
        texts << textsOf(child);
    return texts;
}

QQuickItem *
findItem(QQuickItem *item, const std::function<bool(const QQuickItem *)> &wanted)
{
    if (!item->isVisible())
        return nullptr;
    if (wanted(item))
        return item;
    for (QQuickItem *child : item->childItems()) {
        if (QQuickItem *found = findItem(child, wanted))
            return found;
    }
    return nullptr;
}

QQuickItem *
named(QQuickItem *item, const QString &name)
{
    return findItem(item, [&name](const QQuickItem *i) { return i->objectName() == name; });
}

void
settle(QQuickWindow *window)
{
    QCoreApplication::processEvents();
    window->grabWindow();
}

void
click(QQuickWindow *window, const QQuickItem *item)
{
    QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
    settle(window);
}

class HardwareUi : public ::testing::Test {
protected:
    void SetUp() override
    {
        complaints.clear();
        previous     = qInstallMessageHandler(collectMessages);
        color_scheme = ColorSchemeSetting::Light;
    }

    void TearDown() override
    {
        window.reset();
        qInstallMessageHandler(previous);
        EXPECT_TRUE(complaints.isEmpty()) << qPrintable(complaints.join(QLatin1Char('\n')));
    }

    /* first runs on the new window before it is laid out, as its opener
       does */
    QQuickWindow *open(QVariantMap properties = {}, const std::function<void(QObject *)> &first = {})
    {
        bbquick::setupEngine(&engine);
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport Beigebox.Ui\nHardwareWindow {}\n", QUrl(QStringLiteral("qrc:/test.qml")));
        properties.insert(QStringLiteral("hardware"), QVariant::fromValue<QObject *>(&hardware));
        window.reset(component.createWithInitialProperties(properties));
        EXPECT_NE(window, nullptr) << qPrintable(component.errorString());
        auto *quick = qobject_cast<QQuickWindow *>(window.get());
        if (quick && first)
            first(quick);
        if (quick)
            settle(quick);
        return quick;
    }

    QtMessageHandler         previous = nullptr;
    FakeHardware             hardware;
    QQmlEngine               engine;
    std::unique_ptr<QObject> window;
};

}

TEST(FieldList, TellsViewsOnlyWhatChanged)
{
    FieldList  list;
    QSignalSpy resets(&list, &QAbstractItemModel::modelReset);
    QSignalSpy inserted(&list, &QAbstractItemModel::rowsInserted);
    QSignalSpy removed(&list, &QAbstractItemModel::rowsRemoved);
    QSignalSpy changed(&list, &QAbstractItemModel::dataChanged);

    list.replace({ field("a", "check", "A"), field("b", "check", "B"), field("c", "check", "C") });
    EXPECT_EQ(list.count(), 3);
    inserted.clear();

    list.replace({ field("a", "check", "A"), field("c", "check", "C!"), field("d", "check", "D") });
    EXPECT_EQ(resets.count(), 0);
    EXPECT_EQ(removed.count(), 1);
    EXPECT_EQ(inserted.count(), 1);
    EXPECT_EQ(changed.count(), 1);
    EXPECT_EQ(list.field("c").value("label"), QStringLiteral("C!"));
    EXPECT_EQ(list.at(2).value("key"), QStringLiteral("d"));
    EXPECT_EQ(list.indexOf("b"), -1);

    /* Kept rows that change their order start the views again */
    list.replace({ field("d", "check", "D"), field("a", "check", "A") });
    EXPECT_EQ(resets.count(), 1);
    EXPECT_EQ(list.count(), 2);
}

TEST_F(HardwareUi, ShowsTheSectionsAndTheirParts)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    const QStringList texts = textsOf(quick->contentItem());
    for (const char *text : { "Hardware", "System", "Sound", "Board", "Board A", "External cache", "Timing and accuracy", "Sound card", "Sound Blaster 16", "Add a sound card", "The machine is off, so changes are saved as you make them." })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;

    /* A fold starts closed */
    EXPECT_FALSE(texts.contains(QStringLiteral("Fast CPU mode")));
}

TEST_F(HardwareUi, AnEditReachesTheHardware)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QQuickItem *check = named(quick->contentItem(), QStringLiteral("check"));
    ASSERT_NE(check, nullptr);
    click(quick, check);
    ASSERT_EQ(hardware.edits.size(), 1);
    EXPECT_EQ(hardware.edits.first().first, QStringLiteral("cache"));
    EXPECT_EQ(hardware.edits.first().second, true);
    EXPECT_TRUE(textsOf(quick->contentItem()).contains(QStringLiteral("Saved: cache")));
}

TEST_F(HardwareUi, AFoldOpensAndFindLooksInside)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QQuickItem *fold = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickAbstractButton") && (i->property("height").toDouble() == 44);
    });
    ASSERT_NE(fold, nullptr);
    click(quick, fold);
    EXPECT_TRUE(textsOf(quick->contentItem()).contains(QStringLiteral("Fast CPU mode")));
    click(quick, fold);
    EXPECT_FALSE(textsOf(quick->contentItem()).contains(QStringLiteral("Fast CPU mode")));

    window->setProperty("search", QStringLiteral("fast"));
    settle(quick);
    const QStringList texts = textsOf(quick->contentItem());
    EXPECT_TRUE(texts.contains(QStringLiteral("Fast CPU mode")));
    EXPECT_FALSE(texts.contains(QStringLiteral("Board")));
    EXPECT_FALSE(texts.contains(QStringLiteral("Sound")));
}

TEST_F(HardwareUi, TheLastSectionIsCurrentOnceItsLinkIsPressed)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QQuickItem *link = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickAbstractButton") && (i->property("text").toString() == QLatin1String("Sound")) && (i->property("height").toDouble() == 30);
    });
    ASSERT_NE(link, nullptr);
    click(quick, link);
    EXPECT_EQ(window->property("currentSection").toString(), QStringLiteral("sound"));
}

/* Scrolled to the page's end, the last section is current, though its
   heading cannot reach the top; back at the top, the first is */
TEST_F(HardwareUi, TheLastSectionIsCurrentAtThePagesEnd)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    /* Short enough to scroll, too tall for the last heading to reach the top */
    quick->resize(quick->width(), 500);
    settle(quick);
    QQuickItem *page = named(quick->contentItem(), QStringLiteral("page"));
    ASSERT_NE(page, nullptr);
    const double end = page->property("contentHeight").toDouble() - page->height();
    ASSERT_GT(end, 0);
    page->setProperty("contentY", end);
    settle(quick);
    EXPECT_EQ(window->property("currentSection").toString(), QStringLiteral("sound"));

    /* In one jump, as Home does */
    window->setProperty("currentSection", QStringLiteral("sound"));
    page->setProperty("contentY", 0);
    settle(quick);
    EXPECT_EQ(window->property("currentSection").toString(), QStringLiteral("system"));
}

/* At any size one column of at most 880 px, centred in its pane, beside a
   sections list that grows from 200 to 240 (sheet AB) */
TEST_F(HardwareUi, OneColumnCentredAtAnySize)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);
    const QQuickItem *page     = named(quick->contentItem(), QStringLiteral("page"));
    const QQuickItem *column   = named(quick->contentItem(), QStringLiteral("pageColumn"));
    const QQuickItem *sections = named(quick->contentItem(), QStringLiteral("sections"));
    ASSERT_NE(page, nullptr);
    ASSERT_NE(column, nullptr);
    ASSERT_NE(sections, nullptr);
    EXPECT_EQ(sections->width(), 200);
    quick->resize(1920, 1050);
    settle(quick);
    EXPECT_EQ(sections->width(), 240);
    EXPECT_EQ(column->width(), 880);
    EXPECT_NEAR(column->x() + column->width() / 2, page->width() / 2, 1);
}

/* Opened from a machine's device, the page starts at that device's
   section, and goes to the section asked for while it is open */
TEST_F(HardwareUi, OpensAtTheSectionAskedFor)
{
    const auto showSound = [](QObject *window) { QMetaObject::invokeMethod(window, "showSection", Q_ARG(QVariant, QStringLiteral("sound"))); };
    QQuickWindow *quick     = open({ { "height", 500 } }, showSound);
    ASSERT_NE(quick, nullptr);
    QQuickItem *page = named(quick->contentItem(), QStringLiteral("page"));
    ASSERT_NE(page, nullptr);
    EXPECT_EQ(window->property("currentSection").toString(), QStringLiteral("sound"));
    EXPECT_GT(page->property("contentY").toDouble(), 0);

    page->setProperty("contentY", 0);
    settle(quick);
    ASSERT_EQ(window->property("currentSection").toString(), QStringLiteral("system"));
    showSound(window.get());
    settle(quick);
    EXPECT_EQ(window->property("currentSection").toString(), QStringLiteral("sound"));
    EXPECT_GT(page->property("contentY").toDouble(), 0);
}

TEST_F(HardwareUi, AnAddedPartHasItsLinksUnderItsNameAndItsOptionsLeftOfItsList)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QQuickItem *help = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickText") && i->property("text").toString().startsWith(QLatin1String("ISA."));
    });
    ASSERT_NE(help, nullptr);
    const QString text = help->property("text").toString();
    EXPECT_TRUE(text.contains(QStringLiteral("<a href=\"remove\">Remove</a>"))) << qPrintable(text);
    EXPECT_TRUE(text.contains(QStringLiteral("<a href=\"export\">Export…</a>"))) << qPrintable(text);
    QMetaObject::invokeMethod(help, "linkActivated", Q_ARG(QString, QStringLiteral("remove")));
    EXPECT_EQ(hardware.acts, QStringList { "card:remove" });

    QQuickItem *sliders = findItem(quick->contentItem(), [](const QQuickItem *i) { return i->property("name").toString() == QLatin1String("sliders"); });
    QQuickItem *pick    = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return (i->objectName() == QLatin1String("pick")) && (i->property("text").toString() == QLatin1String("Sound Blaster 16"));
    });
    ASSERT_NE(sliders, nullptr);
    ASSERT_NE(pick, nullptr);
    EXPECT_LT(sliders->mapToScene(QPointF()).x(), pick->mapToScene(QPointF()).x());
    EXPECT_GE(pick->width(), 220);
}

TEST_F(HardwareUi, AnInlineFieldWithoutAKindTakesNoRoom)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    const auto pickOf = [&](const char *text) {
        return findItem(quick->contentItem(), [text](const QQuickItem *i) {
            return (i->objectName() == QLatin1String("pick")) && (i->property("text").toString() == QLatin1String(text));
        });
    };
    QQuickItem *card = pickOf("Sound Blaster 16");
    QQuickItem *date = pickOf("Today");
    ASSERT_NE(card, nullptr);
    ASSERT_NE(date, nullptr);
    EXPECT_EQ(date->mapToScene(QPointF(date->width(), 0)).x(), card->mapToScene(QPointF(card->width(), 0)).x());
}

TEST_F(HardwareUi, AListEndsAtItsRowsRightEdge)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QQuickItem *pick = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return (i->objectName() == QLatin1String("pick")) && (i->property("text").toString() == QLatin1String("Sound Blaster 16"));
    });
    ASSERT_NE(pick, nullptr);
    QQuickItem *row = pick->parentItem();
    while (row && !QString::fromLatin1(row->metaObject()->className()).startsWith(QLatin1String("FieldRow")))
        row = row->parentItem();
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(pick->mapToScene(QPointF(pick->width(), 0)).x(), row->mapToScene(QPointF(row->width(), 0)).x());
}

TEST_F(HardwareUi, WhileRunningItListsWhatWaits)
{
    hardware.run({ QStringLiteral("Memory, from 16 MB to 32 MB"), QStringLiteral("Sound card, from A to B") });
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    const QStringList texts = textsOf(quick->contentItem());
    for (const char *text : { "Running", "2 change(s) waiting", "Restart now", "2 change(s) wait for a restart", "Discard both", "Memory, from 16 MB to 32 MB" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(texts.contains(QStringLiteral("Start")));
}

TEST_F(HardwareUi, AFormShowsAFieldOfEveryKind)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    ASSERT_NE(hardware.form, nullptr);
    EXPECT_EQ(hardware.acts, QStringList { "card:options" });

    QQuickItem       *overlay = quick->contentItem();
    const QStringList texts   = textsOf(overlay);
    for (const char *text : { "Sound Blaster 16 options", "In the first ISA slot", "Address", "220h", "Rate", "44", "48", "Mode", "Built-in synth", "IRQ", "Geometry", "C", "Size", "GB", "Name", "Base", "h", "MAC", "ROM", "Choose…", "More", "Ports", "Port", "Add a port", "POST card", "Add", "Generate", "Takes effect after a restart", "Defaults", "Cancel", "Done" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    /* Tiles sit in the closed fold */
    EXPECT_FALSE(texts.contains(QStringLiteral("Hard disk")));

    for (const char *name : { "pick", "segmented", "check", "number", "size", "text", "hex", "mac", "file" })
        EXPECT_NE(named(overlay, QString::fromUtf8(name)), nullptr) << name;

    /* An edit and the main button reach the form */
    QQuickItem *check = findItem(overlay, [](const QQuickItem *i) { return (i->objectName() == QLatin1String("check")) && i->property("checked").toBool(); });
    ASSERT_NE(check, nullptr);
    click(quick, check);
    ASSERT_EQ(hardware.form->edits.size(), 1);
    EXPECT_EQ(hardware.form->edits.first().first, QStringLiteral("opl"));
    EXPECT_EQ(hardware.form->edits.first().second, false);
}

/* Keys can reach a form's hidden search field, as when the dialog shows
   a form that cannot be searched after one that could */
TEST_F(HardwareUi, AFormThatCannotBeSearchedIgnoresAnySearch)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    QObject *dialog = nullptr;
    for (QObject *child : window->findChildren<QObject *>()) {
        if (QString::fromLatin1(child->metaObject()->className()).startsWith(QLatin1String("FormDialog")))
            dialog = child;
    }
    ASSERT_NE(dialog, nullptr);
    dialog->setProperty("search", QStringLiteral("n"));
    settle(quick);
    EXPECT_TRUE(textsOf(quick->contentItem()).contains(QStringLiteral("Address")));

    /* Hidden, and unable to take keys */
    QQuickItem *search = nullptr;
    for (QQuickItem *item : window->findChildren<QQuickItem *>()) {
        if (item->property("placeholderText").toString() == QLatin1String("Type to find"))
            search = item;
    }
    ASSERT_NE(search, nullptr);
    EXPECT_FALSE(search->isEnabled());
}

/* Columns wider than the form shrink to fit it */
TEST_F(HardwareUi, AListFitsItsColumnsInTheForm)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    QQuickItem *head = findItem(quick->contentItem(), [](const QQuickItem *i) { return i->inherits("QQuickText") && (i->property("text").toString() == QLatin1String("Service")); });
    ASSERT_NE(head, nullptr);
    QQuickItem *list = head->parentItem();
    while (list && !QString::fromLatin1(list->metaObject()->className()).startsWith(QLatin1String("ListField")))
        list = list->parentItem();
    ASSERT_NE(list, nullptr);
    EXPECT_LE(head->mapToScene(QPointF(head->width(), 0)).x(), list->mapToScene(QPointF(list->width(), 0)).x());
}

/* A dialog widens for a list wider than it, so the list's columns keep
   their widths while the window has room */
TEST_F(HardwareUi, ADialogWidensForAWideList)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    QQuickItem *head = findItem(quick->contentItem(), [](const QQuickItem *i) { return i->inherits("QQuickText") && (i->property("text").toString() == QLatin1String("Service")); });
    ASSERT_NE(head, nullptr);
    QQuickItem *list = head->parentItem();
    while (list && !QString::fromLatin1(list->metaObject()->className()).startsWith(QLatin1String("ListField")))
        list = list->parentItem();
    ASSERT_NE(list, nullptr);
    EXPECT_EQ(list->property("shrink").toReal(), 1.0);
    EXPECT_EQ(head->width(), 400);
}

/* Every cell of a table row sits on the row's middle line */
TEST_F(HardwareUi, AListRowsCellsShareTheirMiddle)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    QQuickItem *list = findItem(quick->contentItem(), [](const QQuickItem *i) { return QString::fromLatin1(i->metaObject()->className()).startsWith(QLatin1String("ListField")); });
    ASSERT_NE(list, nullptr);
    QQuickItem *port = findItem(list, [](const QQuickItem *i) { return i->inherits("QQuickTextInput") && (i->property("text").toString() == QLatin1String("80")); });
    QQuickItem *on   = findItem(list, [](const QQuickItem *i) { return QString::fromLatin1(i->metaObject()->className()).startsWith(QLatin1String("CheckBox")) && i->property("checked").toBool(); });
    ASSERT_NE(port, nullptr);
    ASSERT_NE(on, nullptr);
    EXPECT_NEAR(port->mapToScene(QPointF(0, port->height() / 2)).y(), on->mapToScene(QPointF(0, on->height() / 2)).y(), 1);
}

/* The page deletes a form once it finishes, while its dialog still closes */
TEST_F(HardwareUi, AFormDeletedAsItsDialogClosesLeavesNoComplaint)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    ASSERT_NE(hardware.form, nullptr);
    QObject::connect(hardware.form.get(), &Form::finished, hardware.form.get(), [this] { hardware.form.release()->deleteLater(); });
    hardware.form->accept();
    settle(quick);
    QTest::qWait(400);
    EXPECT_EQ(hardware.form, nullptr);
}

/* A form with nothing to cancel, as Add a device whose cards go in at
   once, takes Escape as its main button */
TEST_F(HardwareUi, EscapeFinishesAFormThatCannotBeCancelled)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    ASSERT_NE(hardware.form, nullptr);
    hardware.form->setCancellable(false);
    quick->requestActivate();
    ASSERT_TRUE(QTest::qWaitForWindowActive(quick));
    settle(quick);
    QTest::keyClick(quick, Qt::Key_Escape);
    /* Closed once its closing transition ends */
    EXPECT_TRUE(QTest::qWaitFor([this] { return hardware.form->accepted == 1; }, 2000));
}

TEST_F(HardwareUi, AMenuEntrySaysWhatItLeaves)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QQuickItem *more = findItem(quick->contentItem(), [](const QQuickItem *i) { return i->property("iconName").toString() == QLatin1String("more"); });
    ASSERT_NE(more, nullptr);
    /* The drive's row is at the foot of the page */
    QMetaObject::invokeMethod(more, "clicked");
    QQuickItem *remove = nullptr;
    EXPECT_TRUE(QTest::qWaitFor([&] {
        remove = findItem(quick->contentItem(), [](const QQuickItem *i) {
            return i->inherits("QQuickMenuItem") && (i->property("text").toString() == QLatin1String("Remove"));
        });
        return remove != nullptr;
    },
                                2000));
    ASSERT_NE(remove, nullptr);
    EXPECT_EQ(remove->property("subtext").toString(), QStringLiteral("The image file stays"));
    EXPECT_TRUE(QTest::qWaitFor([&] { return textsOf(remove).contains(QStringLiteral("The image file stays")); }, 2000));
}

/* A list that is empty says what it is for and shows only its Add button */
TEST_F(HardwareUi, AnEmptyListShowsNoColumnHeads)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    const QStringList texts = textsOf(quick->contentItem());
    EXPECT_TRUE(texts.contains(QStringLiteral("Nothing listed.")));
    EXPECT_FALSE(texts.contains(QStringLiteral("Heading A")));
    EXPECT_TRUE(texts.contains(QStringLiteral("Plays")));
}

/* A file cell offers Choose… on the rows whose kind takes a file, and
   Choose… opens the system's file dialog */
TEST_F(HardwareUi, AListOffersChooseOnTheRowsThatTakeAFile)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    QQuickItem *file = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickTextInput") && (i->property("text").toString() == QLatin1String("a.mp4"));
    });
    ASSERT_NE(file, nullptr);
    QQuickItem *list = file->parentItem();
    while (list && !QString::fromLatin1(list->metaObject()->className()).startsWith(QLatin1String("ListField")))
        list = list->parentItem();
    ASSERT_NE(list, nullptr);

    QList<QQuickItem *>                     chooses;
    const std::function<void(QQuickItem *)> collect = [&](QQuickItem *item) {
        if (!item->isVisible())
            return;
        if (QString::fromLatin1(item->metaObject()->className()).startsWith(QLatin1String("Button")) && (item->property("text").toString() == QStringLiteral("Choose…")))
            chooses << item;
        for (QQuickItem *child : item->childItems())
            collect(child);
    };
    collect(list);
    ASSERT_EQ(chooses.size(), 1);
    EXPECT_NEAR(chooses.first()->mapToScene(QPointF(0, chooses.first()->height() / 2)).y(), file->mapToScene(QPointF(0, file->height() / 2)).y(), 1);

    /* The list may lie below the dialog's fold */
    QObject *picker = chooses.first()->findChild<QObject *>(QStringLiteral("picker"));
    ASSERT_NE(picker, nullptr);
    QMetaObject::invokeMethod(chooses.first(), "clicked");
    ASSERT_TRUE(QTest::qWaitFor([picker] { return picker->property("item").value<QObject *>() != nullptr; }, 2000));

    /* With the row's kinds of file */
    const QVariantMap field = picker->property("item").value<QObject *>()->property("field").value<QJSValue>().toVariant().toMap();
    EXPECT_EQ(field.value(QStringLiteral("filters")).toStringList(), QStringList { "Video files (*.mp4)" });
}

/* Choose… opens where the field's file is */
TEST_F(HardwareUi, ChooseOpensWhereTheFileIs)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    QQuickItem *file = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickTextInput") && (i->property("text").toString() == QLatin1String("/roms/sb16.bin"));
    });
    ASSERT_NE(file, nullptr);
    QObject *picker = nullptr;
    for (QQuickItem *up = file; up && !picker; up = up->parentItem())
        picker = up->findChild<QObject *>(QStringLiteral("picker"));
    ASSERT_NE(picker, nullptr);
    picker->setProperty("active", true);
    ASSERT_TRUE(QTest::qWaitFor([picker] { return picker->property("item").value<QObject *>() != nullptr; }, 2000));
    EXPECT_EQ(picker->property("item").value<QObject *>()->property("folder").toString(), QStringLiteral("file:///roms"));
}

/* Without a whole path Choose… opens in the field's folder, the machine's,
   where a relative path is */
TEST_F(HardwareUi, ChooseStartsInTheMachinesFolder)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    /* Where the picker of the row with that label opens */
    const auto opensIn = [quick](const char *label) {
        QQuickItem *text   = findItem(quick->contentItem(), [label](const QQuickItem *i) {
            return i->inherits("QQuickText") && (i->property("text").toString() == QLatin1String(label));
        });
        QObject    *picker = nullptr;
        for (QQuickItem *up = text; up && !picker; up = up->parentItem())
            picker = up->findChild<QObject *>(QStringLiteral("picker"));
        if (!picker)
            return QStringLiteral("no picker");
        picker->setProperty("active", true);
        if (!QTest::qWaitFor([picker] { return picker->property("item").value<QObject *>() != nullptr; }, 2000))
            return QStringLiteral("not loaded");
        return picker->property("item").value<QObject *>()->property("folder").toString();
    };
    EXPECT_EQ(opensIn("New image"), QStringLiteral("file:///vms/lab"));
    EXPECT_EQ(opensIn("Copy"), QStringLiteral("file:///vms/lab/disks"));
}

TEST_F(HardwareUi, ABusyFormShowsOnlyItsProgress)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    hardware.form->setBusy(true, QStringLiteral("Making winxp.vhd"), QStringLiteral("This takes a while."));
    hardware.form->setProgress(0.4, QStringLiteral("3.2 of 8 GB"));
    settle(quick);

    const QStringList texts = textsOf(quick->contentItem());
    for (const char *text : { "Making winxp.vhd", "This takes a while.", "3.2 of 8 GB" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    for (const char *text : { "Cancel", "Done", "Address" })
        EXPECT_FALSE(texts.contains(QString::fromUtf8(text))) << text;
}

/* A slip on Start or Restart now can't minimise the window: 16 px and the
   bar's divider stand before the system's buttons (boards 6 and 10) */
TEST_F(HardwareUi, ADividerKeepsTheSystemsButtonsApart)
{
    const Host::System   other = Host::System::Other;
    FramePolicy::Desktop desktop;
    NativeFrame::readSettingWith([] { return int(FramePolicy::Choice::Automatic); });
    NativeFrame::pretend(&other, &desktop);
    QQuickWindow *quick = open();
    NativeFrame::pretend(nullptr, nullptr);
    NativeFrame::readSettingWith({});
    ASSERT_NE(quick, nullptr);

    const QQuickItem *start    = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickAbstractButton") && (i->property("text").toString() == QLatin1String("Start"));
    });
    const QQuickItem *minimize = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickAbstractButton") && (i->property("modelData").toString() == QLatin1String("minimize"));
    });
    const QQuickItem *divider  = named(quick->contentItem(), QStringLiteral("systemDivider"));
    ASSERT_NE(start, nullptr);
    ASSERT_NE(minimize, nullptr);
    ASSERT_NE(divider, nullptr);
    const qreal startEnd = start->mapToScene(QPointF(start->width(), 0)).x();
    const qreal line     = divider->mapToScene(QPointF(divider->width() / 2, 0)).x();
    EXPECT_GE(minimize->mapToScene({}).x() - 8 - startEnd, 16);
    EXPECT_GT(line, startEnd);
    EXPECT_LT(line, minimize->mapToScene({}).x());
}

/* A Library row opens the page at its part with the part's list open; a
   clash's Go to takes the page to the other part, out of its fold, and
   marks it for a moment */
TEST_F(HardwareUi, OpensAtAPartWithItsListOpen)
{
    QQuickWindow *quick = open({ { "height", 500 } }, [](QObject *window) {
        QMetaObject::invokeMethod(window, "openList", Q_ARG(QVariant, QStringLiteral("card")));
    });
    ASSERT_NE(quick, nullptr);
    EXPECT_EQ(window->property("currentSection").toString(), QStringLiteral("sound"));
    QQuickItem *pick = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return (i->objectName() == QLatin1String("pick")) && (i->property("text").toString() == QLatin1String("Sound Blaster 16"));
    });
    ASSERT_NE(pick, nullptr);
    ASSERT_TRUE(QTest::qWaitFor([pick] { return pick->property("popup").value<QObject *>()->property("visible").toBool(); }, 2000));
}

TEST_F(HardwareUi, GoToBringsAPartOutOfItsFoldAndMarksIt)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);
    EXPECT_FALSE(textsOf(quick->contentItem()).contains(QStringLiteral("Fast CPU mode")));

    QMetaObject::invokeMethod(window.get(), "goTo", Q_ARG(QVariant, QStringLiteral("fast")));
    settle(quick);
    EXPECT_TRUE(textsOf(quick->contentItem()).contains(QStringLiteral("Fast CPU mode")));
    EXPECT_EQ(window->property("markedKey").toString(), QStringLiteral("fast"));
    const QQuickItem *mark = named(quick->contentItem(), QStringLiteral("partMark"));
    ASSERT_NE(mark, nullptr);
    /* The mark goes by itself */
    ASSERT_TRUE(QTest::qWaitFor([this] { return window->property("markedKey").toString().isEmpty(); }, 4000));
}

/* A note that names another part, such as a clash, goes to it */
TEST_F(HardwareUi, ANotesGoToGoesToThePartItNames)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);
    quick->show();
    settle(quick);
    EXPECT_TRUE(textsOf(quick->contentItem()).contains(QStringLiteral("IRQ 5 is also used by fast CPU mode, Turbo.")));

    QQuickItem *go = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickAbstractButton") && (i->property("text").toString() == QLatin1String("Go to System"));
    });
    ASSERT_NE(go, nullptr);
    QMetaObject::invokeMethod(go, "clicked");
    settle(quick);
    EXPECT_EQ(window->property("markedKey").toString(), QStringLiteral("fast"));
    EXPECT_TRUE(textsOf(quick->contentItem()).contains(QStringLiteral("Fast CPU mode")));
}

/* The Library's disk image, or Hard disk from a file…: the page opens the
   dialog that adds it, filled in */
TEST_F(HardwareUi, AFileToAddOpensItsDialog)
{
    QQuickWindow *quick = open({}, [](QObject *window) {
        QMetaObject::invokeMethod(window, "addFile", Q_ARG(QVariant, QUrl::fromLocalFile(QStringLiteral("/vms/games.vhd"))));
    });
    ASSERT_NE(quick, nullptr);
    EXPECT_EQ(hardware.acts, QStringList { "addFile:/vms/games.vhd" });
    EXPECT_TRUE(textsOf(quick->contentItem()).contains(QStringLiteral("Sound Blaster 16 options")));
}

/* A file dropped on a drive's row adds it the same way */
TEST_F(HardwareUi, AFileDroppedOnADriveOpensItsDialog)
{
    QQuickWindow *quick = open({ { "height", 1400 } });
    ASSERT_NE(quick, nullptr);

    const QQuickItem *drive = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickText") && (i->property("text").toString() == QLatin1String("C: Hard disk"));
    });
    ASSERT_NE(drive, nullptr);
    QMimeData mime;
    mime.setUrls({ QUrl::fromLocalFile(QStringLiteral("/vms/games.vhd")) });
    const QPoint at = drive->mapToScene(QPointF(drive->width() / 2, drive->height() / 2)).toPoint();
    QDragEnterEvent enter(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(quick, &enter);
    settle(quick);
    EXPECT_TRUE(textsOf(quick->contentItem()).contains(QStringLiteral("Drop to add games.vhd as a hard disk"))) << qPrintable(textsOf(quick->contentItem()).join('|'));
    QDropEvent drop(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(quick, &drop);
    settle(quick);
    EXPECT_EQ(hardware.acts, QStringList { "addFile:/vms/games.vhd" });
}

/* A button that asks for a file first: its value is the file picked */
TEST_F(HardwareUi, AFileButtonAsksForTheFileFirst)
{
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    QMetaObject::invokeMethod(window.get(), "act", Q_ARG(QVariant, QStringLiteral("card")), Q_ARG(QVariant, QStringLiteral("options")));
    settle(quick);
    QQuickItem *button = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickAbstractButton") && (i->property("text").toString() == QStringLiteral("Hard disk from a file…"));
    });
    ASSERT_NE(button, nullptr);
    /* Far down the tall dialog */
    QMetaObject::invokeMethod(button, "clicked");
    settle(quick);
    EXPECT_TRUE(hardware.form->edits.isEmpty());
    QObject *picker = nullptr;
    for (QQuickItem *up = button; up && !picker; up = up->parentItem())
        picker = up->findChild<QObject *>(QStringLiteral("picker"));
    ASSERT_NE(picker, nullptr);
    ASSERT_TRUE(QTest::qWaitFor([picker] { return picker->property("item").value<QObject *>() != nullptr; }, 2000));
    QObject *item = picker->property("item").value<QObject *>();
    EXPECT_EQ(item->property("field").value<QJSValue>().toVariant().toMap().value(QStringLiteral("filters")).toStringList(), QStringList { "Hard disk images (*.vhd)" });
    QMetaObject::invokeMethod(item, "chosen", Q_ARG(QString, QStringLiteral("/vms/games.vhd")));
    settle(quick);
    ASSERT_FALSE(hardware.form->edits.isEmpty());
    EXPECT_EQ(hardware.form->edits.last(), qMakePair(QStringLiteral("fromFile"), QVariant(QStringLiteral("/vms/games.vhd"))));
}

/* A machine not yet made: nothing is saved until Create the machine, which
   stands where Start is */
TEST_F(HardwareUi, AMachineNotYetMadeIsMadeByCreate)
{
    hardware.isMade     = false;
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);

    const QStringList texts = textsOf(quick->contentItem());
    for (const char *text : { "Not made yet", "Create the machine", "Nothing is made until you press Create the machine.", "Library" })
        EXPECT_TRUE(texts.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(texts.contains(QStringLiteral("Start")));

    QQuickItem *create = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickAbstractButton") && (i->property("text").toString() == QLatin1String("Create the machine"));
    });
    ASSERT_NE(create, nullptr);
    click(quick, create);
    EXPECT_EQ(hardware.acts, QStringList { "create" });
}

/* Back asks before forgetting what was chosen; Keep choosing stays,
   Discard it goes. With nothing chosen Back just goes. */
TEST_F(HardwareUi, BackAsksBeforeDiscardingTheNewMachine)
{
    hardware.isMade     = false;
    hardware.saved      = QStringLiteral("Board chosen. 3 parts filled in to fit");
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);
    quick->show();
    settle(quick);
    const auto button = [quick](const char *text) {
        return findItem(quick->contentItem(), [text](const QQuickItem *i) {
            return i->inherits("QQuickAbstractButton") && (i->property("text").toString() == QString::fromUtf8(text));
        });
    };

    ASSERT_NE(button("Library"), nullptr);
    click(quick, button("Library"));
    EXPECT_TRUE(textsOf(quick->contentItem()).contains(QStringLiteral("Discard the new machine?")));
    ASSERT_NE(button("Keep choosing"), nullptr);
    click(quick, button("Keep choosing"));
    EXPECT_TRUE(quick->isVisible());

    quick->close();
    settle(quick);
    EXPECT_TRUE(quick->isVisible());
    ASSERT_NE(button("Discard it"), nullptr);
    click(quick, button("Discard it"));
    EXPECT_FALSE(quick->isVisible());
}

TEST_F(HardwareUi, WithNothingChosenBackJustGoes)
{
    hardware.isMade     = false;
    QQuickWindow *quick = open();
    ASSERT_NE(quick, nullptr);
    quick->show();
    settle(quick);
    QQuickItem *back = findItem(quick->contentItem(), [](const QQuickItem *i) {
        return i->inherits("QQuickAbstractButton") && (i->property("text").toString() == QLatin1String("Library"));
    });
    ASSERT_NE(back, nullptr);
    click(quick, back);
    EXPECT_FALSE(quick->isVisible());
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
