/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the emulator's messages: the queue, a thread waiting
 *          for its answer, and the cards and window that show them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_ui_helpers.hpp"
#include "qstring_print.hpp"
#include "qt_quick_messages.hpp"

#include <QClipboard>
#include <QDeadlineTimer>
#include <QGuiApplication>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <memory>

using namespace machineui;

namespace {

MessageContent
question()
{
    MessageContent content;
    content.kind          = MessageContent::Question;
    content.title         = QStringLiteral("Start it?");
    content.text          = QStringLiteral("It has parts this version doesn't know.");
    content.items         = { QStringLiteral("Video card \"Voodoo\"") };
    content.choices       = { { QStringLiteral("Remove them and start") }, { QStringLiteral("Don't start") } };
    content.defaultChoice = 1;
    content.escapeChoice  = 1;
    return content;
}

/* Runs events until the condition holds, for at most a few seconds */
bool
waitFor(const std::function<bool()> &condition)
{
    QDeadlineTimer deadline(5000);
    while (!condition() && !deadline.hasExpired())
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return condition();
}

}

TEST(Messages, AMessageWithoutChoicesGetsAnOk)
{
    MessageContent content;
    content.title = QStringLiteral("Done");
    Message message(content);
    ASSERT_EQ(message.choiceList().size(), 1);
    EXPECT_EQ(message.choiceList().first().toMap().value("text").toString(), QStringLiteral("OK"));
}

TEST(Messages, AMessageWithoutATitleIsTitledByItsKind)
{
    QStringList titles;
    for (const MessageContent::Kind kind : { MessageContent::Info, MessageContent::Warning, MessageContent::Error, MessageContent::Question }) {
        MessageContent content;
        content.kind = kind;
        titles << Message(content).title();
    }
    EXPECT_EQ(titles.at(2), QStringLiteral("Something went wrong"));
    EXPECT_FALSE(titles.contains(QString()));
    EXPECT_FALSE(titles.contains(QStringLiteral("Beigebox")));
    EXPECT_EQ(titles.removeDuplicates(), 0) << titles.join(" | ").toStdString();

    MessageContent titled;
    titled.kind  = MessageContent::Warning;
    titled.title = QStringLiteral("The disk image can't be opened");
    EXPECT_EQ(Message(titled).title(), titled.title);
}

TEST(Messages, AWaitHasNoChoices)
{
    MessageContent content;
    content.kind = MessageContent::Wait;
    Message message(content);
    EXPECT_TRUE(message.choiceList().isEmpty());
}

TEST(Messages, AnswersOnce)
{
    Message message(question());
    int     answers = 0;
    QObject::connect(&message, &Message::answered, [&answers] { answers++; });
    message.choose(0);
    message.choose(1);
    EXPECT_EQ(message.answer(), 0);
    EXPECT_EQ(answers, 1);
}

TEST(Messages, ShowsOneAtATimeInTurn)
{
    Messages messages;
    EXPECT_EQ(messages.current(), nullptr);
    messages.post(question());
    MessageContent second;
    second.title = QStringLiteral("Second");
    messages.post(second);

    ASSERT_NE(messages.current(), nullptr);
    EXPECT_EQ(messages.current()->title(), QStringLiteral("Start it?"));
    messages.current()->choose(0);
    ASSERT_NE(messages.current(), nullptr);
    EXPECT_EQ(messages.current()->title(), QStringLiteral("Second"));
    messages.current()->choose(0);
    EXPECT_EQ(messages.current(), nullptr);
}

TEST(Messages, AskOnTheGuiThreadWaitsForTheAnswer)
{
    Messages messages;
    QTimer::singleShot(0, &messages, [&messages] { messages.current()->choose(0); });
    EXPECT_EQ(messages.ask(question()), 0);
}

TEST(Messages, AskFromAnotherThreadBlocksItUntilAnswered)
{
    Messages                 messages;
    std::atomic_int          answer { -1 };
    std::atomic_bool         done { false };
    std::unique_ptr<QThread> asker(QThread::create([&] {
        answer = messages.ask(question());
        done   = true;
    }));
    asker->start();

    ASSERT_TRUE(waitFor([&messages] { return messages.current() != nullptr; }));
    QThread::msleep(50);
    EXPECT_FALSE(done);
    messages.current()->choose(0);
    ASSERT_TRUE(waitFor([&done] { return done.load(); }));
    asker->wait();
    EXPECT_EQ(answer, 0);
}

TEST(Messages, AThreadStillWaitingWhenTheyGoGetsTheEscapeAnswer)
{
    auto                     messages = std::make_unique<Messages>();
    std::atomic_int          answer { -1 };
    std::unique_ptr<QThread> asker(QThread::create([&] { answer = messages->ask(question()); }));
    asker->start();
    ASSERT_TRUE(waitFor([&messages] { return messages->current() != nullptr; }));
    messages.reset();
    asker->wait();
    EXPECT_EQ(answer, 1);
}

TEST(MessageWindow, ShowsTheMessageAndTakesTheAnswer)
{
    Complaints collecting;
    QQmlEngine engine;
    Messages   messages;
    auto       object = create(engine, "MessageWindow {}\n",
                               {
                             { "messages",    QVariant::fromValue<QObject *>(&messages) },
                             { "productName", QStringLiteral("Beigebox")                }
    });
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    EXPECT_FALSE(window->isVisible());

    messages.post(question());
    settle(window);
    EXPECT_TRUE(window->isVisible());
    const QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains("Start it?")) << texts.join(", ").toStdString();
    EXPECT_TRUE(texts.contains("Video card \"Voodoo\""));
    EXPECT_TRUE(texts.contains("Don't start"));

    QPointer<Message> message = messages.current();
    ASSERT_TRUE(clickText(window, QStringLiteral("Remove them and start")));
    EXPECT_TRUE(message.isNull() || message->answer() == 0);
    settle(window);
    EXPECT_FALSE(window->isVisible());
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}

/* It keeps the size of its message, as About does: the system offers no
   resizing and no maximise */
TEST(MessageWindow, KeepsTheSizeOfItsMessage)
{
    Complaints collecting;
    QQmlEngine engine;
    Messages   messages;
    auto       object = create(engine, "MessageWindow {}\n", {
                                                           { "messages", QVariant::fromValue<QObject *>(&messages) }
    });
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    messages.post(question());
    settle(window);
    ASSERT_TRUE(window->isVisible());
    EXPECT_EQ(window->minimumSize(), window->size());
    EXPECT_EQ(window->maximumSize(), window->size());
    EXPECT_TRUE(complaints().isEmpty()) << complaints().join("\n").toStdString();
}

TEST(MessageWindow, HidesWhenTheMachineWindowTakesTheMessages)
{
    QQmlEngine engine;
    Messages   messages;
    auto       object = create(engine, "MessageWindow {}\n", {
                                                           { "messages", QVariant::fromValue<QObject *>(&messages) }
    });
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    messages.post(question());
    settle(window);
    EXPECT_TRUE(window->isVisible());
    // Once the machine's window shows, its own dialog shows them
    EXPECT_TRUE(window->setProperty("shownElsewhere", true));
    settle(window);
    EXPECT_FALSE(window->isVisible());
    window->setProperty("shownElsewhere", false);
    settle(window);
    EXPECT_TRUE(window->isVisible());
}

TEST(MessageWindow, EscapeLeavesThingsAsTheyAre)
{
    QQmlEngine engine;
    Messages   messages;
    auto       object = create(engine, "MessageWindow {}\n", {
                                                           { "messages", QVariant::fromValue<QObject *>(&messages) }
    });
    auto      *window = qobject_cast<QQuickWindow *>(object.get());
    ASSERT_NE(window, nullptr);
    messages.post(question());
    settle(window);
    QPointer<Message> message = messages.current();
    int               answer  = -1;
    QObject::connect(message, &Message::answered, [&answer](int choice) { answer = choice; });
    QTest::keyClick(window, Qt::Key_Escape);
    EXPECT_EQ(answer, 1);
}

TEST(MessageWindow, AFatalErrorShowsItsDetails)
{
    QQmlEngine     engine;
    Messages       messages;
    auto           object = create(engine, "MessageWindow {}\n", {
                                                           { "messages", QVariant::fromValue<QObject *>(&messages) }
    });
    auto          *window = qobject_cast<QQuickWindow *>(object.get());
    MessageContent content;
    content.kind    = MessageContent::Fatal;
    content.title   = QStringLiteral("DOS had to stop");
    content.details = QStringLiteral("Fatal: unknown opcode");
    messages.post(content);
    settle(window);
    const QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains("Fatal: unknown opcode")) << texts.join(", ").toStdString();
    // No log to show in a window of its own
    EXPECT_FALSE(texts.contains("Open the log"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Copy")));
    EXPECT_EQ(QGuiApplication::clipboard()->text(), content.details);
}

TEST(MessageWindow, AnErrorFoldsItsDetailsAway)
{
    QQmlEngine     engine;
    Messages       messages;
    auto           object = create(engine, "MessageWindow {}\n", {
                                                           { "messages", QVariant::fromValue<QObject *>(&messages) }
    });
    auto          *window = qobject_cast<QQuickWindow *>(object.get());
    MessageContent content;
    content.kind    = MessageContent::Error;
    content.title   = QStringLiteral("The disk image can't be opened");
    content.details = QStringLiteral("cdrom_image: bad header");
    messages.post(content);
    settle(window);
    EXPECT_FALSE(shownTexts(window).contains("cdrom_image: bad header"));
    ASSERT_TRUE(clickText(window, QStringLiteral("Details")));
    settle(window);
    EXPECT_TRUE(shownTexts(window).contains("cdrom_image: bad header"));
}

TEST(MessageWindow, AWaitShowsHowFarItIs)
{
    QQmlEngine     engine;
    Messages       messages;
    auto           object = create(engine, "MessageWindow {}\n", {
                                                           { "messages", QVariant::fromValue<QObject *>(&messages) }
    });
    auto          *window = qobject_cast<QQuickWindow *>(object.get());
    MessageContent content;
    content.kind  = MessageContent::Wait;
    content.title = QStringLiteral("Preparing");
    Message *wait = messages.show(content);
    wait->setProgress(0.4, QStringLiteral("40% done"), QStringLiteral("About a minute left"));
    settle(window);
    const QStringList texts = shownTexts(window);
    EXPECT_TRUE(texts.contains("40% done"));
    EXPECT_TRUE(texts.contains("About a minute left"));
    EXPECT_FALSE(texts.contains("OK"));
    messages.dismiss(wait);
    settle(window);
    EXPECT_FALSE(window->isVisible());
}
