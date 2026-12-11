/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Hardware page's parts engine on a fake table:
 *          fitting after a change, wishes coming back, what differs and
 *          waits for a restart, undo, and the rows the page draws.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_parts.hpp"

#include <gtest/gtest.h>

using namespace parts;

namespace {

/* A pretend emulator: two boards, one with ISA slots and up to 16 MB, one
   with PCI slots and up to 64 MB */
struct Machine {
    QString board   = QStringLiteral("isa");
    QString card    = QStringLiteral("sb16");
    int     memory  = 8;
    bool    fast    = false;
    int     volume  = 3;
    int     written = 0;
};

class Fake : public ::testing::Test {
protected:
    void SetUp() override
    {
        Part board("board", "system", "choice", "Board");
        board.read    = [this] { return m.board; };
        board.write   = [this](const QVariant &v) { m.board = v.toString(); m.written++; };
        board.choices = [](const Draft &) {
            return Choices {
                { QStringLiteral("isa"), QStringLiteral("ISA board") },
                { QStringLiteral("pci"), QStringLiteral("PCI board") }
            };
        };
        parts.add(board);

        Part card("card", "sound", "choice", "Sound card");
        card.read      = [this] { return m.card; };
        card.write     = [this](const QVariant &v) { m.card = v.toString(); m.written++; };
        card.byDefault = QStringLiteral("none");
        card.choices   = [](const Draft &d) {
            const bool pci = d.value("board") == QStringLiteral("pci");
            return Choices {
                  { QStringLiteral("none"), QStringLiteral("None") },
                  { QStringLiteral("sb16"), QStringLiteral("Sound Blaster 16"), {}, QStringLiteral("ISA"), !pci },
                  { QStringLiteral("es1371"), QStringLiteral("AudioPCI"), {}, QStringLiteral("PCI"), pci },
            };
        };
        parts.add(card);

        Part memory("memory", "system", "number", "Memory");
        memory.read  = [this] { return m.memory; };
        memory.write = [this](const QVariant &v) { m.memory = v.toInt(); m.written++; };
        memory.fit   = [](const Draft &d, const QVariant &wish) {
            const int most = (d.value("board") == QStringLiteral("pci")) ? 64 : 16;
            return QVariant(qBound(1, wish.toInt(), most));
        };
        memory.usualAfter = "board";
        memory.usual      = [](const Draft &d) { return QVariant((d.value("board") == QStringLiteral("pci")) ? 32 : 4); };
        memory.text   = [](const Draft &, const QVariant &v) { return QStringLiteral("%1 MB").arg(v.toInt()); };
        memory.extras = [](const Draft &d) { return QVariantMap {
                                                 { "max", (d.value("board") == QStringLiteral("pci")) ? 64 : 16 }
 }; };
        parts.add(memory);

        Part timing("timing", "system", "fold", "Timing and accuracy");
        parts.add(timing);

        Part fast("fast", "system", "check", "Fast CPU mode");
        fast.fold      = "timing";
        fast.byDefault = false;
        fast.read      = [this] { return m.fast; };
        fast.write     = [this](const QVariant &v) { m.fast = v.toBool(); m.written++; };
        fast.editable  = [](const Draft &d) { return d.value("board") == QStringLiteral("pci"); };
        fast.fit       = [](const Draft &d, const QVariant &wish) { return QVariant((d.value("board") == QStringLiteral("pci")) && wish.toBool()); };
        parts.add(fast);

        Part volume("volume", "sound", "number", "Volume");
        volume.read  = [this] { return m.volume; };
        volume.write = [this](const QVariant &v) { m.volume = v.toInt(); m.written++; };
        volume.apply = Apply::Live;
        volume.shown = [](const Draft &d) { return d.value("card") != QStringLiteral("none"); };
        parts.add(volume);

        parts.load();
    }

    QVariantMap row(const QString &key, bool running = false) const
    {
        for (const QVariantMap &r : parts.rows(running)) {
            if (r.value("key") == key)
                return r;
        }
        return {};
    }

    Machine m;
    Engine  parts;
};

}

TEST_F(Fake, LoadsWhatTheEmulatorHolds)
{
    EXPECT_EQ(parts.value("board"), QStringLiteral("isa"));
    EXPECT_EQ(parts.value("card"), QStringLiteral("sb16"));
    EXPECT_EQ(parts.value("memory"), 8);
    EXPECT_TRUE(parts.differing().isEmpty());
}

TEST_F(Fake, ACardThatNoLongerFitsGoesAndComesBack)
{
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    EXPECT_EQ(parts.value("card"), QStringLiteral("none"));

    ASSERT_TRUE(parts.set("board", QStringLiteral("isa")));
    EXPECT_EQ(parts.value("card"), QStringLiteral("sb16"));
}

TEST_F(Fake, AValueIsKeptWithinWhatTheRestAllows)
{
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    ASSERT_TRUE(parts.set("memory", 48.0));
    EXPECT_EQ(parts.value("memory").typeId(), QMetaType::Int);
    EXPECT_EQ(parts.value("memory"), 48);

    ASSERT_TRUE(parts.set("board", QStringLiteral("isa")));
    EXPECT_EQ(parts.value("memory"), 16);
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    EXPECT_EQ(parts.value("memory"), 48);
}

TEST_F(Fake, APartThatCannotBeEditedRefusesEdits)
{
    EXPECT_FALSE(parts.set("fast", true));
    EXPECT_FALSE(parts.set("nothing", 1));
    /* A hidden part can be filled from code */
    ASSERT_TRUE(parts.set("card", QStringLiteral("none")));
    EXPECT_TRUE(parts.set("volume", 5));
}

TEST_F(Fake, WritesOnlyWhatDiffers)
{
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    EXPECT_EQ(parts.differing(), (QStringList { "board", "card" }));

    parts.write(parts.differing());
    EXPECT_EQ(m.board, QStringLiteral("pci"));
    EXPECT_EQ(m.card, QStringLiteral("none"));
    EXPECT_EQ(m.written, 2);
    EXPECT_TRUE(parts.differing().isEmpty());
}

TEST_F(Fake, SplitsWhatWaitsFromWhatChangesAtOnce)
{
    ASSERT_TRUE(parts.set("memory", 12));
    ASSERT_TRUE(parts.set("volume", 7));
    EXPECT_EQ(parts.differing(Apply::Restart), QStringList { "memory" });
    EXPECT_EQ(parts.differing(Apply::Live), QStringList { "volume" });
    EXPECT_EQ(parts.change("memory"), QStringLiteral("Memory, from 8 MB to 12 MB"));

    parts.forget(parts.differing(Apply::Restart));
    EXPECT_EQ(parts.value("memory"), 8);
    EXPECT_EQ(parts.value("volume"), 7);
}

TEST_F(Fake, ASnapshotTakesEverythingBack)
{
    const Engine::Snapshot before = parts.snapshot();
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    parts.restore(before);
    EXPECT_EQ(parts.value("board"), QStringLiteral("isa"));
    EXPECT_EQ(parts.value("card"), QStringLiteral("sb16"));

    /* The wishes came back too: the card stays after a round trip */
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    ASSERT_TRUE(parts.set("board", QStringLiteral("isa")));
    EXPECT_EQ(parts.value("card"), QStringLiteral("sb16"));
}

TEST_F(Fake, RowsShowOnlyShownPartsWithTheirChoices)
{
    QStringList keys;
    for (const QVariantMap &r : parts.rows())
        keys.append(r.value("key").toString());
    EXPECT_EQ(keys, (QStringList { "board", "card", "memory", "timing", "fast", "volume" }));

    const QVariantMap card = row("card");
    EXPECT_EQ(card.value("text"), QStringLiteral("Sound Blaster 16"));
    const QVariantList choices = card.value("choices").toList();
    ASSERT_EQ(choices.size(), 3);
    EXPECT_FALSE(choices.at(2).toMap().value("fits", true).toBool());
    EXPECT_EQ(choices.at(1).toMap().value("group"), QStringLiteral("ISA"));
    EXPECT_EQ(parts.choices("card", false).size(), 2);

    EXPECT_EQ(row("memory").value("text"), QStringLiteral("8 MB"));
    EXPECT_EQ(row("memory").value("max"), 16);
    EXPECT_FALSE(row("fast").value("enabled").toBool());
    EXPECT_EQ(row("fast").value("fold"), QStringLiteral("timing"));

    ASSERT_TRUE(parts.set("card", QStringLiteral("none")));
    EXPECT_TRUE(row("volume").isEmpty());
}

TEST_F(Fake, AFoldShowsADotWhileAPartInItIsNotAtItsDefault)
{
    EXPECT_FALSE(row("timing").value("changed").toBool());
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    ASSERT_TRUE(parts.set("fast", true));
    EXPECT_TRUE(row("timing").value("changed").toBool());
}

TEST_F(Fake, WhileRunningAWaitingPartSaysSo)
{
    ASSERT_TRUE(parts.set("memory", 16));
    ASSERT_TRUE(parts.set("volume", 5));

    const QVariantMap memory = row("memory", true);
    EXPECT_EQ(memory.value("tagKind"), QStringLiteral("wait"));
    EXPECT_TRUE(memory.value("waiting").toBool());
    EXPECT_EQ(memory.value("help"), QStringLiteral("8 MB now. 16 MB after the restart."));

    EXPECT_FALSE(row("volume", true).value("waiting").toBool());
    EXPECT_FALSE(row("memory", false).value("waiting").toBool());
}

TEST(Inner, APartCanBeDrawnInAnothersRow)
{
    bool   on    = true;
    int    years = 2;
    Engine parts;
    Part   port("port", "ports", "choice", "COM1");
    port.check   = "port.on";
    port.inlined = "port.years";
    parts.add(port);
    Part enabled("port.on", "ports", "check", "COM1");
    enabled.read  = [&on] { return on; };
    enabled.write = [&on](const QVariant &v) { on = v.toBool(); };
    parts.add(enabled);
    Part shift("port.years", "ports", "number");
    shift.read  = [&years] { return years; };
    shift.write = [&years](const QVariant &v) { years = v.toInt(); };
    parts.add(shift);
    parts.load();

    const QList<QVariantMap> rows = parts.rows();
    ASSERT_EQ(rows.size(), 1);
    EXPECT_EQ(rows.first().value("check").toMap().value("value"), true);
    EXPECT_EQ(rows.first().value("inline").toMap().value("value"), 2);

    ASSERT_TRUE(parts.set("port.on", false));
    parts.write(parts.differing());
    EXPECT_FALSE(on);
}

/* What a change did besides its own part: the parts the board change
   moved to fit are marked, with what they held before, until one is
   changed by hand */
TEST_F(Fake, ABoardChangeMarksThePartsItChangedToFit)
{
    const FitMarks::Marking changed { QStringLiteral("Changed to fit"), QStringLiteral("wait"), true };
    const auto              rowOf = [this](const FitMarks &marks, const char *key) {
        QList<QVariantMap> rows = parts.rows();
        marks.apply(rows);
        for (const QVariantMap &r : std::as_const(rows)) {
            if (r.value("key") == QLatin1String(key))
                return r;
        }
        return QVariantMap();
    };

    FitMarks    marks;
    const Draft before = parts.draft();
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    EXPECT_EQ(marks.note(parts, before, "board", changed), QStringList { "card" });
    EXPECT_EQ(rowOf(marks, "card").value("tag"), QStringLiteral("Changed to fit"));
    EXPECT_EQ(rowOf(marks, "card").value("tagKind"), QStringLiteral("wait"));
    EXPECT_EQ(rowOf(marks, "card").value("help"), QStringLiteral("Changed from Sound Blaster 16."));
    EXPECT_FALSE(rowOf(marks, "board").contains("tag"));

    /* A part picked by hand is no longer marked */
    const Draft again = parts.draft();
    ASSERT_TRUE(parts.set("card", QStringLiteral("es1371")));
    EXPECT_TRUE(marks.note(parts, again, "card", changed).isEmpty());
    EXPECT_FALSE(rowOf(marks, "card").contains("tag"));
}

/* A marking that says nothing of before, as a machine not yet made has its
   board's usual parts */
TEST_F(Fake, AMarkingCanLeaveOutWhatWasThere)
{
    FitMarks    marks;
    const Draft before = parts.draft();
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    marks.note(parts, before, "board", { QStringLiteral("Usual for this board"), QStringLiteral("live"), false });
    QList<QVariantMap> rows = parts.rows();
    marks.apply(rows);
    const auto card = std::find_if(rows.cbegin(), rows.cend(), [](const QVariantMap &r) { return r.value("key") == QLatin1String("card"); });
    ASSERT_NE(card, rows.cend());
    EXPECT_EQ(card->value("tag"), QStringLiteral("Usual for this board"));
    EXPECT_FALSE(card->contains("help"));
}

/* A machine not yet made takes its board's usual parts once the board is
   chosen; a made machine keeps what fits, and other choices fill nothing */
TEST_F(Fake, AChosenBoardFillsInItsUsualParts)
{
    ASSERT_TRUE(parts.set("board", QStringLiteral("pci")));
    EXPECT_EQ(parts.value("memory").toInt(), 8);

    parts.fillUsual("board");
    EXPECT_EQ(parts.value("memory").toInt(), 32);
    parts.fillUsual("card");
    EXPECT_EQ(parts.value("memory").toInt(), 32);

    /* The usual value is kept as the wish, as a value picked is */
    ASSERT_TRUE(parts.set("board", QStringLiteral("isa")));
    EXPECT_EQ(parts.value("memory").toInt(), 16);
    parts.fillUsual("board");
    EXPECT_EQ(parts.value("memory").toInt(), 4);
}

TEST(Like, TakesTheTypeOfTheModel)
{
    EXPECT_EQ(like(3.0, 1).typeId(), QMetaType::Int);
    EXPECT_EQ(like(QStringLiteral("x"), 1), QStringLiteral("x"));
    EXPECT_FALSE(like(QVariant(), 1).isValid());
}
