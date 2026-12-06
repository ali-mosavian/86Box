/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the memory viewer's model over memory kept in the
 *          test: the page it reads, what changed, the selection, the
 *          search, and copying and saving bytes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "fake_memory.hpp"
#include "qstring_print.hpp"

#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QTest>

/* The setting the emulator keeps in 86box.c, which the module reads */
extern "C" {
int color_scheme = 0;
}

namespace {

class MemoryViewTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        view.setLive(false);
        view.setRows(4);
        view.setMemory(&memory);
    }

    QVariant role(int row, MemoryView::Role role) const { return view.data(view.index(row), role); }

    /* Searches and waits for the search to end */
    void find(const QString &text, MemoryView::FindKind kind = MemoryView::HexBytes)
    {
        view.setFindKind(kind);
        view.setFindText(text);
        view.findNext();
        ASSERT_TRUE(QTest::qWaitFor([this] { return !view.searching(); }, 5000));
    }

    FakeMemory memory;
    MemoryView view;
};

}

/* Addresses are written in hex, with or without a mark, or as segment and
   offset */
TEST(MemoryViewAddress, ReadsTheWaysAddressesAreWritten)
{
    EXPECT_EQ(MemoryView::toAddress(QStringLiteral("B8000")), 0xb8000);
    EXPECT_EQ(MemoryView::toAddress(QStringLiteral("000b8000h")), 0xb8000);
    EXPECT_EQ(MemoryView::toAddress(QStringLiteral(" 0xB8000 ")), 0xb8000);
    EXPECT_EQ(MemoryView::toAddress(QStringLiteral("B800:0010")), 0xb8010);
    EXPECT_EQ(MemoryView::toAddress(QStringLiteral("FFFFFFFF")), 0xffffffffLL);
    EXPECT_EQ(MemoryView::toAddress(QStringLiteral("100000000")), -1);
    EXPECT_EQ(MemoryView::toAddress(QStringLiteral("B8000x")), -1);
    EXPECT_EQ(MemoryView::toAddress(QString()), -1);
    EXPECT_EQ(MemoryView::textOf(0xb8000), QStringLiteral("000B8000"));
}

/* A page is rows of sixteen bytes from the address gone to, in hex and as
   text; nothing mapped shows as --, what can't be read as ?? */
TEST_F(MemoryViewTest, ShowsAPageInRowsOfSixteen)
{
    memory.poke(0x9fff0, QByteArrayLiteral("Hello, memory!\x01\x7f"));
    ASSERT_TRUE(view.goTo(QStringLiteral("9fff0")));

    ASSERT_EQ(view.rowCount(), 4);
    EXPECT_EQ(view.address(), 0x9fff0);
    EXPECT_EQ(role(0, MemoryView::AddressTextRole), QStringLiteral("0009FFF0"));
    const QStringList hex = role(0, MemoryView::HexRole).toStringList();
    ASSERT_EQ(hex.size(), 16);
    EXPECT_EQ(hex.first(), QStringLiteral("48"));
    EXPECT_EQ(hex.last(), QStringLiteral("7F"));
    EXPECT_EQ(role(0, MemoryView::TextRole), QStringLiteral("Hello, memory!.."));
    EXPECT_EQ(role(1, MemoryView::HexRole).toStringList().first(), QStringLiteral("??"));

    ASSERT_TRUE(view.goTo(QStringLiteral("C0000")));
    EXPECT_EQ(role(0, MemoryView::HexRole).toStringList().first(), QStringLiteral("--"));
    EXPECT_EQ(memory.lastSpace, GuestMemory::Physical);

    view.setSpace(GuestMemory::Linear);
    EXPECT_EQ(memory.lastSpace, GuestMemory::Linear);
}

/* The last page ends at the top of memory */
TEST_F(MemoryViewTest, StopsAtTheTopOfMemory)
{
    ASSERT_TRUE(view.goTo(QStringLiteral("FFFFFFFF")));
    EXPECT_EQ(view.address(), 0xffffffc0LL);
    EXPECT_EQ(view.selectionStart(), 0xffffffffLL);
    view.scrollBy(10);
    EXPECT_EQ(view.address(), 0xffffffc0LL);
    view.scrollBy(-1);
    EXPECT_EQ(view.address(), 0xffffffb0LL);
}

/* A byte that changed between two reads is marked until the next */
TEST_F(MemoryViewTest, MarksWhatChangedSinceTheLastRefresh)
{
    view.refresh();
    EXPECT_EQ(role(0, MemoryView::ChangedRole).toInt(), 0);

    memory.poke(0x12, QByteArrayLiteral("\x55"));
    view.refresh();
    EXPECT_EQ(role(1, MemoryView::ChangedRole).toInt(), 1 << 2);

    view.refresh();
    EXPECT_EQ(role(1, MemoryView::ChangedRole).toInt(), 0);
}

/* While the machine can't be read, the page stays as last read */
TEST_F(MemoryViewTest, KeepsThePageWhileBusy)
{
    memory.poke(0, QByteArrayLiteral("\x11"));
    view.refresh();
    memory.busy = true;
    memory.poke(0, QByteArrayLiteral("\x22"));
    view.refresh();

    EXPECT_TRUE(view.busy());
    EXPECT_EQ(role(0, MemoryView::HexRole).toStringList().first(), QStringLiteral("11"));

    memory.busy = false;
    view.refresh();
    EXPECT_FALSE(view.busy());
    EXPECT_EQ(role(0, MemoryView::HexRole).toStringList().first(), QStringLiteral("22"));
}

/* A click selects a byte, Shift a run of them; one byte is told in hex,
   decimal and as a character */
TEST_F(MemoryViewTest, SelectsBytesAndSaysWhatTheyAre)
{
    memory.poke(0x20, QByteArrayLiteral("ABCD"));
    view.refresh();

    view.select(0x20);
    EXPECT_EQ(view.selectionInfo(), QString::fromUtf8("00000020 · 41h · 65 · \"A\""));
    view.select(0x23, true);
    EXPECT_EQ(view.selectionStart(), 0x20);
    EXPECT_EQ(view.selectionLength(), 4);
    EXPECT_EQ(role(2, MemoryView::SelectedRole).toInt(), 0xf);
    EXPECT_EQ(view.selectionInfo(), QString::fromUtf8("00000020–00000023 · 4 byte(s)"));

    view.moveSelection(1, true);
    EXPECT_EQ(view.selectionLength(), 5);
    view.moveSelection(16);
    EXPECT_EQ(view.selectionStart(), 0x30);
    EXPECT_EQ(view.selectionLength(), 1);

    view.select(0xa0000);
    EXPECT_EQ(view.selectionInfo(), QString::fromUtf8("000A0000 · can't be read"));
    EXPECT_EQ(view.address(), 0xa0000 - 3 * 16);
}

/* The search finds hex bytes and text through mapped memory, across the
   pieces it reads at once, starting from the selection */
TEST_F(MemoryViewTest, FindsBytesThroughMappedMemory)
{
    memory.poke(0x100, QByteArrayLiteral("Setup"));
    memory.poke(0xfffe, QByteArrayLiteral("Setup"));
    memory.poke(0xb8000, QByteArrayLiteral("Setup"));
    view.select(0x200);

    find(QStringLiteral("53 65 74 75 70"));
    EXPECT_EQ(view.matchCount(), 3);
    EXPECT_EQ(view.matchIndex(), 1);
    EXPECT_EQ(view.selectionStart(), 0xfffe);
    EXPECT_EQ(view.selectionLength(), 5);
    EXPECT_NE(role(view.selectionStart() / 16 - view.address() / 16, MemoryView::MatchedRole).toInt(), 0);

    view.findNext();
    EXPECT_EQ(view.selectionStart(), 0xb8000);
    view.findNext();
    EXPECT_EQ(view.selectionStart(), 0x100);
    view.findPrevious();
    EXPECT_EQ(view.selectionStart(), 0xb8000);

    find(QStringLiteral("Setup"), MemoryView::Text);
    EXPECT_EQ(view.matchCount(), 3);
}

/* A match never takes in a byte the viewer can't read */
TEST_F(MemoryViewTest, FindsNothingItCantRead)
{
    memory.poke(FakeMemory::ramSize - 1, QByteArrayLiteral("\xff"));
    find(QStringLiteral("FF FF"));
    EXPECT_EQ(view.matchCount(), 0);
    EXPECT_EQ(view.matchIndex(), -1);
}

/* Odd digits or other letters make no bytes to look for */
TEST_F(MemoryViewTest, SaysWhenHexIsNotBytes)
{
    view.setFindText(QStringLiteral("4 17"));
    EXPECT_FALSE(view.findValid());
    view.setFindText(QStringLiteral("44 1G"));
    EXPECT_FALSE(view.findValid());
    view.setFindText(QStringLiteral("4417"));
    EXPECT_TRUE(view.findValid());
}

/* The selection copies as hex, and a range saves to a file with FF for
   what can't be read */
TEST_F(MemoryViewTest, CopiesAndSavesBytes)
{
    memory.poke(0x9fffe, QByteArrayLiteral("AB"));
    view.select(0x9fffe);
    view.select(0xa0001, true);
    EXPECT_EQ(view.selectionHex(), QStringLiteral("41 42 ?? ??"));
    view.copySelection();
    EXPECT_EQ(QGuiApplication::clipboard()->text(), QStringLiteral("41 42 ?? ??"));

    QTemporaryDir folder;
    ASSERT_TRUE(folder.isValid());
    const QString file = folder.filePath(QStringLiteral("range.bin"));
    EXPECT_EQ(view.saveRange(0x9fffe, 4, QUrl::fromLocalFile(file)), QString());
    QFile saved(file);
    ASSERT_TRUE(saved.open(QIODevice::ReadOnly));
    EXPECT_EQ(saved.readAll(), QByteArrayLiteral("AB\xff\xff"));

    EXPECT_FALSE(view.saveRange(0xfffffffe, 4, QUrl::fromLocalFile(file)).isEmpty());
}

/* Live, it reads the page again while the machine runs, and stops while
   it is paused */
TEST_F(MemoryViewTest, RefreshesWhileTheMachineRuns)
{
    view.setRate(50);
    view.setLive(true);
    memory.poke(0, QByteArrayLiteral("\x33"));
    ASSERT_TRUE(QTest::qWaitFor([this] { return role(0, MemoryView::HexRole).toStringList().first() == QStringLiteral("33"); }, 2000));

    memory.setRunning(false);
    const int reads = memory.reads;
    QTest::qWait(100);
    EXPECT_EQ(memory.reads, reads);
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
