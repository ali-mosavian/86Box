/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of EmulatorMessages, the emulator's messages as the
 *          design words them: a fatal error that can start the machine
 *          again, the questions before a machine with unknown parts or
 *          under WinBox starts, and a wait with its progress and time left.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QTimer>

#include "qt_machine_messages.hpp"
#include "qt_quick_format.hpp"
#include "qstring_print.hpp"

/* The emulator's words for an unknown part, as its string table has them */
extern "C" char *
plat_get_string(int)
{
    static char part[] = "Graphics card: %s";
    return part;
}

namespace {

QStringList
choiceTexts(const MessageContent &content)
{
    QStringList texts;
    for (const MessageChoice &choice : content.choices)
        texts << choice.text;
    return texts;
}

/* Answers the next message with the choice that reads text, and keeps
   what that message offered */
class Answer {
public:
    Answer(EmulatorMessages &emulator, const QString &text)
    {
        Messages *messages = emulator.messages();
        QObject::connect(messages, &Messages::currentChanged, messages, [this, messages, text] {
            Message *message = messages->current();
            if (!message || answered)
                return;
            answered = true;
            for (const QVariant &choice : message->choiceList())
                offered << choice.toMap().value(QStringLiteral("text")).toString();
            defaultText = offered.value(message->defaultChoice());
            QTimer::singleShot(0, message, [message, index = int(offered.indexOf(text))] { message->choose(index); });
        });
    }

    bool        answered = false;
    QStringList offered;
    QString     defaultText;
};

const ui_unsupported_hardware_t unknownParts[] = {
    { 0, "3dfx Voodoo5 6000" }
};

}

TEST(EmulatorMessages, AFatalErrorOffersToStartTheMachineAgain)
{
    EmulatorMessages messages;
    messages.setMachine(QStringLiteral("MS-DOS 6.22"), true);
    bool restarted = false;
    messages.setRestart([&restarted] { restarted = true; }, true);

    const MessageContent fatal = messages.content(MBX_ERROR | MBX_FATAL, {}, QStringLiteral("Fatal: unknown opcode"));
    EXPECT_EQ(fatal.title, QStringLiteral("MS-DOS 6.22 had to stop"));
    EXPECT_EQ(choiceTexts(fatal), QStringList({ "Start it again", "Back to the library" }));
    // Leaving things as they are is the safe answer
    EXPECT_EQ(fatal.defaultChoice, 1);
    EXPECT_EQ(fatal.escapeChoice, 1);

    Answer answer(messages, QStringLiteral("Start it again"));
    messages.box(MBX_ERROR | MBX_FATAL, {}, QStringLiteral("Fatal: unknown opcode"));
    EXPECT_TRUE(answer.answered);
    EXPECT_TRUE(restarted);
}

TEST(EmulatorMessages, AFatalErrorOffersAStartOnlyWhereItCanBeDone)
{
    EmulatorMessages messages;
    // Nothing that can start it again
    messages.setMachine(QStringLiteral("vm"), false);
    EXPECT_EQ(choiceTexts(messages.content(MBX_ERROR | MBX_FATAL, {}, QStringLiteral("x"))), QStringList({ "Close" }));

    // A new process would lose the library that follows this one
    messages.setRestart([] {}, false);
    messages.setMachine(QStringLiteral("vm"), true);
    EXPECT_EQ(choiceTexts(messages.content(MBX_ERROR | MBX_FATAL, {}, QStringLiteral("x"))), QStringList({ "Back to the library" }));
    messages.setMachine(QStringLiteral("vm"), false);
    EXPECT_EQ(choiceTexts(messages.content(MBX_ERROR | MBX_FATAL, {}, QStringLiteral("x"))), QStringList({ "Start it again", "Close" }));
}

TEST(EmulatorMessages, AMachineWithUnknownPartsCanHaveItsHardwareChanged)
{
    const struct {
        const char                   *choice;
        EmulatorMessages::StartAnswer answer;
    } cases[] = {
        { "Change hardware…",    EmulatorMessages::StartAnswer::ChangeHardware },
        { "Remove them and start", EmulatorMessages::StartAnswer::Start          },
        { "Don't start",           EmulatorMessages::StartAnswer::DontStart      },
    };
    for (const auto &each : cases) {
        EmulatorMessages messages;
        Answer           answer(messages, QString::fromUtf8(each.choice));
        EXPECT_EQ(messages.confirmUnsupported(unknownParts, 1, false), each.answer) << each.choice;
        EXPECT_EQ(answer.offered, QStringList({ "Change hardware…", "Remove them and start", "Don't start" }));
        EXPECT_EQ(answer.defaultText, QStringLiteral("Don't start"));
    }
}

/* A machine WinBox starts hears that WinBox is no longer supported, and
   goes on only when asked to */
TEST(EmulatorMessages, AMachineUnderWinBoxStartsOnlyWhenAskedTo)
{
    for (const QString &choice : { QStringLiteral("Continue"), QStringLiteral("Exit") }) {
        EmulatorMessages messages;
        Answer           answer(messages, choice);
        EXPECT_EQ(messages.startUnderWinBox(), choice == QStringLiteral("Continue")) << choice.toStdString();
        EXPECT_EQ(answer.offered, QStringList({ "Continue", "Exit" }));
        EXPECT_EQ(answer.defaultText, QStringLiteral("Continue"));
    }
}

TEST(EmulatorMessages, AWaitSaysHowFarItIsAndHowLongIsLeft)
{
    const MessageContent content = EmulatorMessages::waitContent(QStringLiteral("Preparing graphics acceleration"));
    EXPECT_EQ(content.kind, MessageContent::Wait);
    EXPECT_EQ(content.title, QStringLiteral("Preparing graphics acceleration"));
    EXPECT_EQ(content.text, QStringLiteral("This can't be stopped part-way; the window stays open until it is done."));
    EXPECT_EQ(content.note, QStringLiteral("No Cancel button: stopping would leave it half done."));

    Message wait(content);
    // 3 of 8 in 30 seconds: 50 seconds to go
    EmulatorMessages::showProgress(&wait, 3, 8, 30000);
    EXPECT_DOUBLE_EQ(wait.progress(), 3.0 / 8);
    EXPECT_EQ(wait.progressText(), QStringLiteral("3 of 8"));
    EXPECT_EQ(wait.timeLeft(), QStringLiteral("About a minute left"));
    // Too soon to tell
    EmulatorMessages::showProgress(&wait, 1, 8, 200);
    EXPECT_EQ(wait.timeLeft(), QString());
}

TEST(Format, SaysHowLongIsLeftInRoundWords)
{
    EXPECT_EQ(Format::timeLeft(-1), QString());
    EXPECT_EQ(Format::timeLeft(5), QStringLiteral("A few seconds left"));
    EXPECT_EQ(Format::timeLeft(30), QStringLiteral("Less than a minute left"));
    EXPECT_EQ(Format::timeLeft(70), QStringLiteral("About a minute left"));
    // The English forms of "minute(s)" come with the translations
    EXPECT_TRUE(Format::timeLeft(290).startsWith(QStringLiteral("About 5 minute"))) << Format::timeLeft(290).toStdString();
}
