/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the debugger's helpers on a stand-in debugger core:
 *          the address and search syntax, the mapped runs, the memory
 *          search and the dump.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <QBuffer>

#include <gtest/gtest.h>

#include "debugger_core_stubs.hpp"
#include "qt_tools_debugger.hpp"

extern "C" {
#include <86box/debugger.h>
}

using namespace stub;

class DebuggerHelpers : public testing::Test {
protected:
    void SetUp() override { reset(); }
    void TearDown() override { EXPECT_EQ(lockDepth, 0); }
};

TEST_F(DebuggerHelpers, HexTakesAPrefixOrASuffixAndAtMostEightDigits)
{
    uint32_t value = 0;
    EXPECT_TRUE(debugger::parseHex(QStringLiteral("0x1F"), &value));
    EXPECT_EQ(value, 0x1fu);
    EXPECT_TRUE(debugger::parseHex(QStringLiteral(" 20h "), &value));
    EXPECT_EQ(value, 0x20u);
    EXPECT_FALSE(debugger::parseHex(QStringLiteral("123456789"), &value));
    EXPECT_FALSE(debugger::parseHex(QStringLiteral("xyz"), &value));
}

TEST_F(DebuggerHelpers, AddressesTakeSegmentAndOffsetAndSayWhyNot)
{
    uint32_t address = 0;
    QString  error;
    EXPECT_TRUE(debugger::parseAddress(QStringLiteral("1000:0010"), DEBUGGER_SPACE_LINEAR, &address, &error));
    EXPECT_EQ(address, 0x10010u);
    EXPECT_FALSE(debugger::parseAddress(QStringLiteral("1000:zz"), DEBUGGER_SPACE_LINEAR, &address, &error));
    EXPECT_TRUE(error.contains(QStringLiteral("offset")));
    EXPECT_FALSE(debugger::parseAddress(QString(), DEBUGGER_SPACE_LINEAR, &address, &error));
    busy = true;
    EXPECT_FALSE(debugger::parseAddress(QStringLiteral("20"), DEBUGGER_SPACE_LINEAR, &address, &error));
    EXPECT_TRUE(error.contains(QStringLiteral("busy")));
}

TEST_F(DebuggerHelpers, SearchPatternsAreBytesTextOrLittleEndianValues)
{
    QString error;
    EXPECT_EQ(debugger::searchPattern(QStringLiteral("hex"), QStringLiteral("8B 44,24"), &error), QByteArray::fromHex("8b4424"));
    EXPECT_EQ(debugger::searchPattern(QStringLiteral("ascii"), QStringLiteral("BIOS"), &error), QByteArray("BIOS"));
    EXPECT_EQ(debugger::searchPattern(QStringLiteral("w"), QStringLiteral("1234"), &error), QByteArray::fromHex("3412"));
    EXPECT_TRUE(debugger::searchPattern(QStringLiteral("hex"), QStringLiteral("8B4"), &error).isEmpty());
    EXPECT_TRUE(debugger::searchPattern(QStringLiteral("b"), QStringLiteral("100"), &error).isEmpty());
    EXPECT_TRUE(error.contains(QStringLiteral("too large")));
}

TEST_F(DebuggerHelpers, MappedRunsFollowThePageTables)
{
    const QVector<debugger::Range> runs = debugger::mappedRanges(DEBUGGER_SPACE_PHYSICAL);
    ASSERT_EQ(runs.size(), 1);
    EXPECT_EQ(runs[0].start, 0u);
    EXPECT_EQ(runs[0].length, 4096u);
}

TEST_F(DebuggerHelpers, FindLooksAfterTheCursorAndWraps)
{
    memory[0x100] = memory[0x200] = 0xab;
    memory[0x101] = memory[0x201]       = 0xcd;
    const QVector<debugger::Range> runs = {
        { 0, 4096 }
    };
    const QByteArray ab = QByteArray::fromHex("abcd");

    debugger::Found found = debugger::find(DEBUGGER_SPACE_PHYSICAL, runs, ab, true, 0x100);
    EXPECT_EQ(found.result, debugger::Found::Hit);
    EXPECT_EQ(found.at, 0x200u);
    found = debugger::find(DEBUGGER_SPACE_PHYSICAL, runs, ab, true, 0x200);
    EXPECT_EQ(found.at, 0x100u);
    found = debugger::find(DEBUGGER_SPACE_PHYSICAL, runs, ab, false, 0x200);
    EXPECT_EQ(found.at, 0x100u);
    found = debugger::find(DEBUGGER_SPACE_PHYSICAL, runs, ab, false, 0x100);
    EXPECT_EQ(found.at, 0x200u);
    found = debugger::find(DEBUGGER_SPACE_PHYSICAL, runs, ab, true, 0, 0x300, 0x3ff);
    EXPECT_EQ(found.result, debugger::Found::Missing);
    found = debugger::find(DEBUGGER_SPACE_PHYSICAL, runs, ab, true, 0, 0x2000, 0x3000);
    EXPECT_EQ(found.result, debugger::Found::NothingInRange);
    found = debugger::find(DEBUGGER_SPACE_PHYSICAL, runs, ab, true, 0, 0, 0xffffffffU, [](uint64_t, uint64_t) { return false; });
    EXPECT_EQ(found.result, debugger::Found::Cancelled);
}

TEST_F(DebuggerHelpers, DumpFillsWhatCannotBeRead)
{
    memory[4095] = 0x5a;
    QBuffer file;
    file.open(QIODevice::WriteOnly);
    const debugger::Dumped dumped = debugger::dump(DEBUGGER_SPACE_PHYSICAL, 4095, 3, 0xee, &file);
    EXPECT_FALSE(dumped.failed);
    EXPECT_EQ(dumped.written, 3u);
    EXPECT_EQ(dumped.unreadable, 2u);
    EXPECT_EQ(file.data(), QByteArray::fromHex("5aeeee"));
}

TEST_F(DebuggerHelpers, StatusSaysWhetherItRuns)
{
    state = DEBUGGER_BREAK;
    EXPECT_TRUE(debugger::statusText().startsWith(QStringLiteral("Stopped.")));
    state = DEBUGGER_RUN;
    EXPECT_TRUE(debugger::statusText().startsWith(QStringLiteral("Running.")));
}
