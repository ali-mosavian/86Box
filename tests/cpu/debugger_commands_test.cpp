/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the debugger's command line (DebuggerConsole) on a
 *          stand-in debugger core and a fake window: what each command
 *          reads, writes and refuses, and the history.
 *
 * Authors: Cacodemon345
 *          Ali Mosavian
 *
 *          Copyright 2026 Cacodemon345.
 *          Copyright 2026 Ali Mosavian.
 */
#include <QCoreApplication>

#include <gtest/gtest.h>

#include "debugger_core_stubs.hpp"
#include "qt_tools_debugger.hpp"

extern "C" {
#include <86box/debugger.h>
}

using namespace stub;

namespace {

/* A window with a selection that goto moves */
class FakeView final : public DebuggerView {
public:
    int      space() const override { return space_; }
    void     setSpace(int space) override { space_ = space; }
    uint32_t selection() const override { return selected; }
    uint32_t selectionStart() const override { return selected; }
    uint64_t selectionLength() const override { return 1; }
    void     goTo(uint32_t address) override { selected = address; }
    void     refresh() override { ++refreshes; }
    void     showCpu(const QString &text) override { cpu = text; }
    void     setStepCount(int count) override { stepCount = count; }
    void     statusChanged() override { }
    void     stoppedAtBreakpoint() override { }
    void     disassemble(uint32_t) override { }
    void     setFollow(bool on) override { follow = on; }
    void     refreshDisassembly() override { }
    void     dump(uint32_t, uint64_t) override { ++dumps; }

    int      space_    = DEBUGGER_SPACE_PHYSICAL;
    uint32_t selected  = 0;
    int      refreshes = 0, stepCount = 1, dumps = 0;
    bool     follow = true;
    QString  cpu;
};

}

class DebuggerCommands : public testing::Test {
protected:
    FakeView         view;
    DebuggerConsole *console = nullptr;
    QString          output;

    void SetUp() override
    {
        reset();
        state   = DEBUGGER_BREAK;
        console = new DebuggerConsole(&view);
        QObject::connect(console, &DebuggerConsole::printed, [this](const QString &text) { output += text + QLatin1Char('\n'); });
        QObject::connect(console, &DebuggerConsole::cleared, [this] { output.clear(); });
    }
    void TearDown() override
    {
        delete console;
        EXPECT_EQ(lockDepth, 0);
    }
    void command(const char *text) { console->execute(QString::fromLatin1(text)); }
};

TEST_F(DebuggerCommands, AttachingRunsAndHistoryRestoresTheDraft)
{
    EXPECT_EQ(state, DEBUGGER_RUN);
    command("pause");
    EXPECT_EQ(state, DEBUGGER_BREAK);
    command("db 10 10");
    EXPECT_EQ(state, DEBUGGER_BREAK);
    EXPECT_EQ(console->recall(true, QStringLiteral("unfinished")), QStringLiteral("db 10 10"));
    EXPECT_EQ(console->recall(false, QStringLiteral("db 10 10")), QStringLiteral("unfinished"));
    command("step 10");
    EXPECT_EQ(steps, 10);
    EXPECT_EQ(view.stepCount, 10);
    EXPECT_EQ(state, DEBUGGER_STEP);
    command("step 1000001");
    EXPECT_EQ(steps, 10);
}

TEST_F(DebuggerCommands, MemoryCommandsShareSelectionAndValidateBeforeWriting)
{
    command("pause");
    command("goto 20");
    command("write . aa bb");
    EXPECT_EQ(memory[0x20], 0xaa);
    EXPECT_EQ(memory[0x21], 0xbb);
    command("write . cc 100");
    EXPECT_EQ(memory[0x20], 0xaa);
    command("db . 2");
    EXPECT_TRUE(output.contains(QStringLiteral("00000020  AA BB")));
    command("db ffffffff 2");
    EXPECT_TRUE(output.contains(QStringLiteral("no address wrap")));
    command("run");
    command("write . 00");
    EXPECT_EQ(memory[0x20], 0xaa);
    command("clear");
    EXPECT_TRUE(output.isEmpty());
}

TEST_F(DebuggerCommands, ExplicitMemorySideEffects)
{
    command("dbio 20 2");
    command("writeio 20 aa");
    EXPECT_EQ(memoryReads, 0);
    EXPECT_EQ(memoryWrites, 0);
    command("pause");
    command("writeio 20 aa bb");
    EXPECT_EQ(memoryWrites, 2);
    command("dbio 20 2");
    EXPECT_EQ(memoryReads, 2);
    command("db 20 2");
    EXPECT_EQ(memoryReads, 2);
    command("writeio 20 cc 100");
    EXPECT_EQ(memoryWrites, 2);
}

TEST_F(DebuggerCommands, IoWidthsRangeChecksAndPauseAreEnforced)
{
    command("peek 80");
    EXPECT_EQ(ioReads, 0);
    command("pause");
    command("peek 80");
    EXPECT_EQ(ioReads, 1);
    EXPECT_EQ(ioPort, 0x80);
    EXPECT_EQ(ioWidth, 1);
    command("peek 80 w");
    EXPECT_EQ(ioWidth, 2);
    command("peek 80 d");
    EXPECT_EQ(ioWidth, 4);
    command("poke 80 1234 w");
    EXPECT_EQ(ioWrites, 1);
    EXPECT_EQ(ioValue, 0x1234u);
    command("poke 80 100 b");
    command("poke 10000 01");
    command("poke 80 1 q");
    EXPECT_EQ(ioWrites, 1);
    busy = true;
    command("poke 80 01");
    EXPECT_EQ(ioWrites, 1);
    EXPECT_TRUE(output.contains(QStringLiteral("busy")));
}

TEST_F(DebuggerCommands, BreakpointsAreIdempotentAndPhysicalSelectionIsNotLinear)
{
    command("bp .");
    EXPECT_TRUE(breakpoints.isEmpty());
    command("bp 1234");
    command("bp 1234");
    EXPECT_EQ(breakpoints.size(), 1);
    command("bl");
    EXPECT_TRUE(output.contains(QStringLiteral("00001234")));
    command("bc 1234");
    command("bc 1234");
    EXPECT_TRUE(breakpoints.isEmpty());
}

TEST_F(DebuggerCommands, ViewCommandsReachTheWindow)
{
    command("space linear");
    EXPECT_EQ(view.space_, DEBUGGER_SPACE_LINEAR);
    command("space other");
    EXPECT_EQ(view.space_, DEBUGGER_SPACE_LINEAR);
    command("follow off");
    EXPECT_FALSE(view.follow);
    command("dump");
    EXPECT_EQ(view.dumps, 1);
    command("regs");
    EXPECT_EQ(view.cpu, QStringLiteral("EAX 12345678"));
    command("nonsense");
    EXPECT_TRUE(output.contains(QStringLiteral("Unknown command")));
}

int
main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
